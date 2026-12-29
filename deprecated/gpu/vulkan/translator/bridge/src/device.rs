// SPDX-License-Identifier: GPL-2.0-or-later
//! The device: how it is opened, and what it answers about itself.

use crate::pipeline::Samplers;
use crate::reclaim::Pool;
use crate::support::{copy_str, done, failed, get, guard, made, release, stderr_line, string};
use ash::vk;
use metal2vulkan_runtime as rt;
use std::ffi::{c_char, c_void, OsString};
use std::path::PathBuf;
use std::sync::{Arc, Mutex, Once, OnceLock};

/// The device and what this crate keeps for it. Every object made from it holds it.
pub struct Shared {
    pub device: rt::Device,
    pub pool: Arc<Pool>,
    pub samplers: Mutex<Samplers>,
    /// `DeviceOptions::attachments_keep_padding`, as the device was made with it.
    pub attachments_keep_padding: bool,
    /// Tells the driver that what this thread allocates is a memoryless texture's.
    passing: Option<Passing>,
    /// The queue of the copies this crate makes itself, made at the first.
    own_queue: OnceLock<rt::CommandQueue>,
    loss_told: Once,
}

pub struct Device(pub Arc<Shared>);

impl Shared {
    fn new(device: rt::Device, attachments_keep_padding: bool, passing: Option<Passing>) -> Result<Arc<Shared>, String> {
        // One consumer, so the whole of both tables is its own to number.
        for class in [rt::IndexClass::Texture, rt::IndexClass::Sampler] {
            let range = class.range();
            device
                .grant_indices(class, range.start, range.end - range.start)
                .map_err(failed("grant_indices"))?;
        }
        Ok(Arc::new(Shared {
            device,
            pool: Pool::new(),
            samplers: Mutex::default(),
            attachments_keep_padding,
            passing,
            own_queue: OnceLock::new(),
            loss_told: Once::new(),
        }))
    }

    /// The runtime's texture of `d`, whose memory the driver keeps for the next one if nothing in it outlives a pass.
    pub fn new_texture(&self, d: &rt::TextureDescriptor, index: Option<u32>) -> Result<rt::Texture, rt::Error> {
        let passing = self.passing.filter(|_| matches!(d.storage_mode, rt::StorageMode::Memoryless));
        // SAFETY: the driver's function sets a flag of this thread's.
        let tell = |on| passing.iter().for_each(|passing| unsafe { passing(on) });
        tell(true);
        let made = self.device.new_texture(d, index);
        tell(false);
        made
    }

    /// Records `copies` into a command buffer of this crate's own, runs it and waits for its end.
    pub fn copy_now(
        &self,
        copies: impl FnOnce(&mut rt::BlitCommandEncoder) -> Result<(), rt::Error>,
    ) -> Result<(), String> {
        let queue = match self.own_queue.get() {
            Some(queue) => queue,
            None => {
                let queue = self.device.new_command_queue(64).map_err(failed("new_command_queue"))?;
                self.own_queue.get_or_init(|| queue)
            }
        };
        let command_buffer = queue.command_buffer().map_err(failed("command_buffer"))?;
        let mut encoder = (command_buffer.blit_command_encoder()).map_err(failed("blit_command_encoder"))?;
        copies(&mut encoder).map_err(failed("copy"))?;
        encoder.end_encoding();
        command_buffer.commit().map_err(failed("commit"))?;
        (command_buffer.wait_until_completed()).map_err(failed("wait_until_completed"))?;
        match command_buffer.error() {
            None => Ok(()),
            Some(error) => Err(format!("the copy ended with {error:?}")),
        }
    }

    /// Why the device was lost, where it was; said once on stderr too.
    pub fn loss(&self) -> Option<rt::DeviceLoss> {
        let loss = self.device.loss()?;
        self.loss_told.call_once(|| {
            stderr_line(&format!(
                "metal2vulkan: the device is lost: {} answered {:?}{}",
                loss.call,
                loss.result,
                (loss.fault.as_ref()).map_or(String::new(), |fault| format!("; {fault:?}"))
            ))
        });
        Some(loss)
    }
}

/// `$name` in megabytes, where it is a number of at least `least`.
fn megabytes(name: &str, least: u64, default: u64) -> u64 {
    (std::env::var(name).ok())
        .and_then(|value| value.parse().ok())
        .filter(|&value: &u64| value >= least)
        .unwrap_or(default)
}

/// The loader's variables name `icd` alone while this lives; then they are as they were.
struct NamedDriver([(&'static str, Option<OsString>); 2]);

impl NamedDriver {
    fn set(icd: &str) -> NamedDriver {
        NamedDriver(["VK_ICD_FILENAMES", "VK_DRIVER_FILES"].map(|name| {
            let before = std::env::var_os(name);
            std::env::set_var(name, icd);
            (name, before)
        }))
    }
}

impl Drop for NamedDriver {
    fn drop(&mut self) {
        for (name, before) in &self.0 {
            match before {
                Some(value) => std::env::set_var(name, value),
                None => std::env::remove_var(name),
            }
        }
    }
}

/// What the runtime asks its consumer's word for, as Vulkan leaves it open and only the driver's source answers it. Known
/// here are the two drivers this crate is shipped with, read in the sources of Mesa 26.3; of another nothing is claimed.
fn vouch(instance: &rt::Instance, physical: &rt::PhysicalDevice, options: &mut rt::DeviceOptions) {
    let mut driver = vk::PhysicalDeviceDriverProperties::default();
    let mut properties = vk::PhysicalDeviceProperties2::default().push_next(&mut driver);
    // SAFETY: the instance listed the device, whose Vulkan is 1.3 or later (`check` passed).
    unsafe { (instance.raw().1).get_physical_device_properties2(physical.raw(), &mut properties) };
    let turnip = driver.driver_id == vk::DriverId::MESA_TURNIP;
    let known = turnip || driver.driver_id == vk::DriverId::MESA_LLVMPIPE;
    // A linear image keeps its bytes as it leaves the undefined layout (Turnip's `tu_CmdPipelineBarrier2` makes cache
    // flushes of that move, lavapipe a wait), so a texture over a surface's pages is made without a copy of them.
    options.undefined_keeps_linear_bytes = known;
    // Nothing touches imported pages after `vkFreeMemory`, so a no-copy buffer that nothing used gives them back at once.
    options.imports_end_at_free = known;
    // Turnip loads and stores a linear attachment over imported pages within its rows (`tu_attachment_unpadded`, of
    // this project's driver). Lavapipe stores whole blocks of 4 by 4 texels.
    options.attachments_keep_padding = turnip;
}

type Passing = unsafe extern "C" fn(bool);

/// `tu_surface_passing` of this project's driver (native/patches/0012), from the library that `driver`, its
/// `vk_icdGetInstanceProcAddr`, lies in; `None` of another driver.
fn passing(driver: *mut c_void) -> Option<Passing> {
    if driver.is_null() {
        return None;
    }
    // An address of code may carry a signature above its 47 bits (arm64e).
    let at = (driver as usize & ((1 << 47) - 1)) as *const c_void;
    let mut image = std::mem::MaybeUninit::<libc::Dl_info>::zeroed();
    // SAFETY: `dladdr` fills `image` or answers 0; the library it names is loaded already and stays, by the header's contract.
    unsafe {
        if libc::dladdr(at, image.as_mut_ptr()) == 0 || image.assume_init().dli_fname.is_null() {
            return None;
        }
        let library = libc::dlopen(image.assume_init().dli_fname, libc::RTLD_NOLOAD | libc::RTLD_LAZY);
        if library.is_null() {
            return None;
        }
        let function = libc::dlsym(library, c"tu_surface_passing".as_ptr());
        libc::dlclose(library);
        (!function.is_null()).then(|| std::mem::transmute::<*mut c_void, Passing>(function))
    }
}

fn open(
    loader: Option<PathBuf>,
    driver: *mut c_void,
    icd: Option<String>,
    cache: Option<String>,
) -> Result<Arc<Shared>, String> {
    let drivers: Vec<vk::PFN_vkGetInstanceProcAddr> = match driver.is_null() {
        true => Vec::new(),
        // SAFETY: a driver's `vk_icdGetInstanceProcAddr`, by the header's contract.
        false => vec![unsafe { std::mem::transmute::<*mut c_void, vk::PFN_vkGetInstanceProcAddr>(driver) }],
    };
    let _named = icd.filter(|_| drivers.is_empty()).map(|icd| NamedDriver::set(&icd));
    // SAFETY: the loader is a Vulkan loader and the driver's library stays loaded, by the header's contract.
    let instance = unsafe { rt::Instance::with_drivers(loader.as_deref(), &[], &drivers) }
        .map_err(failed("device open: the instance"))?;
    let mut refused = Vec::new();
    for physical in instance.physical_devices().map_err(failed("device open: the devices"))? {
        if let Err(below) = physical.check() {
            refused.push(format!("below the floor: {below:?}"));
            continue;
        }
        let mut options = rt::DeviceOptions::default();
        // A folder of this runtime's own beside what an earlier one left in the same place. With none, or with one that
        // takes no write, the device keeps its shaders in memory.
        options.pipeline_cache_dir = cache.as_ref().map(|cache| PathBuf::from(cache).join("m2v-rt2"));
        options.pipeline_cache_cap = Some(megabytes("XNU_CPU_METAL_CACHE_MAX_MB", 16, 512) << 20);
        vouch(&instance, &physical, &mut options);
        let attachments_keep_padding = options.attachments_keep_padding;
        match rt::Device::new(&physical, options) {
            Ok(device) => return Shared::new(device, attachments_keep_padding, passing(driver)),
            Err(error) => refused.push(format!("{error:?}")),
        }
    }
    Err(match refused.is_empty() {
        true => "device open: the driver lists no device".to_string(),
        false => format!("device open: {}", refused.join("; ")),
    })
}

#[no_mangle]
pub extern "C" fn xm2v_device_open(
    loader_path: *const c_char,
    icd_json_path: *const c_char,
    cache_dir: *const c_char,
) -> *mut Device {
    xm2v_device_open_direct(loader_path, std::ptr::null_mut(), icd_json_path, cache_dir)
}

#[no_mangle]
pub extern "C" fn xm2v_device_open_direct(
    loader_path: *const c_char,
    direct_driver_pfn: *mut c_void,
    icd_json_path: *const c_char,
    cache_dir: *const c_char,
) -> *mut Device {
    made(|| {
        let loader = string(loader_path).map(PathBuf::from);
        open(loader, direct_driver_pfn, string(icd_json_path), string(cache_dir)).map(Device)
    })
}

#[no_mangle]
pub extern "C" fn xm2v_device_release(dev: *mut Device) {
    release(dev);
}

#[no_mangle]
pub extern "C" fn xm2v_device_name(dev: *const Device, out: *mut c_char, size: usize) -> usize {
    guard(0, || {
        let raw = get(dev)?.0.device.raw();
        // SAFETY: the runtime keeps both handles while the device lives.
        let properties = unsafe { raw.instance.get_physical_device_properties(raw.physical_device) };
        let name = properties.device_name_as_c_str().map_err(failed("device name"))?;
        Ok(copy_str(&name.to_string_lossy(), out, size))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_device_max_buffer_length(dev: *const Device) -> u64 {
    guard(0, || {
        let metal = get(dev)?.0.device.translator().metal_properties();
        Ok(metal.max_buffer_length.min(rt::MAX_BUFFER_LENGTH))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_device_max_threads_per_threadgroup(dev: *const Device, out: *mut u64) -> bool {
    done(|| {
        let size = get(dev)?.0.device.translator().metal_properties().max_threads_per_threadgroup;
        if out.is_null() {
            return Err("null out".to_string());
        }
        for (i, threads) in size.into_iter().enumerate() {
            // SAFETY: the caller gives three words.
            unsafe { *out.add(i) = u64::from(threads) };
        }
        Ok(())
    })
}

/// No family: the runtime judges none, and the one before it, which judged each family by every row of Apple's tables,
/// answered none on lavapipe or Turnip. The front end claims the families it can stand for itself.
#[no_mangle]
pub extern "C" fn xm2v_device_supports_family(dev: *const Device, _family: i64) -> bool {
    guard(false, || get(dev).map(|_| false))
}

/// `supportsTextureSampleCount:`
#[no_mangle]
pub extern "C" fn xm2v_device_supports_texture_sample_count(dev: *const Device, count: u64) -> bool {
    guard(false, || {
        let device = &get(dev)?.0.device;
        Ok(u32::try_from(count).is_ok_and(|count| device.supports_texture_sample_count(count)))
    })
}
