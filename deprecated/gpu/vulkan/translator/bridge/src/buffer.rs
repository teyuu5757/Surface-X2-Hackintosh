// SPDX-License-Identifier: GPL-2.0-or-later
//! Buffers: small ones in a block they share, longer ones in a block of their own, and no-copy
//! ones in the caller's pages, imported by their address.

use crate::abi::Xm2vDeallocatorFn;
use crate::device::{Device, Shared};
use crate::reclaim::{Lease, SMALL_BUFFER};
use crate::support::{failed, get, guard, made, opt, release};
use metal2vulkan_runtime as rt;
use std::cell::Cell;
use std::ffi::c_void;
use std::ptr::NonNull;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, OnceLock, Weak};

/// `MTLResourceOptions`, checked.
#[derive(Clone, Copy)]
pub struct ResourceOptions {
    pub storage: rt::StorageMode,
}

impl ResourceOptions {
    pub fn of(raw: u64) -> Result<ResourceOptions, String> {
        let storage = match (raw >> 4) & 0xf {
            0 => rt::StorageMode::Shared,
            1 => rt::StorageMode::Managed,
            2 => rt::StorageMode::Private,
            3 => rt::StorageMode::Memoryless,
            _ => return Err(format!("resource options {raw:#x}: no storage mode")),
        };
        if raw & 0xf > 1 || (raw >> 8) & 0x3 > 2 {
            return Err(format!("resource options {raw:#x}: no cache or hazard tracking mode"));
        }
        Ok(ResourceOptions { storage })
    }
}

pub struct Buffer {
    pub raw: rt::Buffer,
    pub shared: Arc<Shared>,
    /// A small buffer's place in its block, which a texture over the buffer holds too.
    pub place: Option<Arc<Lease>>,
    /// The caller's own pages, which `contents` answers with.
    pages: Option<NonNull<u8>>,
    /// The number of those pages, where the caller waits for its deallocator to have them back.
    pub owed: Option<u64>,
}

// SAFETY: the pointer is an address handed back to the caller; nothing here reads through it.
unsafe impl Send for Buffer {}
// SAFETY: as above.
unsafe impl Sync for Buffer {}

fn page() -> u64 {
    static PAGE: OnceLock<u64> = OnceLock::new();
    // SAFETY: a question about the system.
    *PAGE.get_or_init(|| u64::try_from(unsafe { libc::sysconf(libc::_SC_PAGESIZE) }).unwrap_or(16 << 10))
}

impl Buffer {
    /// A buffer of `length` bytes that hold `bytes`, or zeros. `alone` gives it whole pages of a block of its own.
    fn new(
        shared: &Arc<Shared>,
        length: u64,
        options: ResourceOptions,
        bytes: Option<NonNull<u8>>,
        alone: bool,
    ) -> Result<Buffer, String> {
        let class = match options.storage {
            rt::StorageMode::Shared | rt::StorageMode::Managed => rt::MemoryClass::Shared,
            rt::StorageMode::Private => rt::MemoryClass::Private,
            _ => return Err("a buffer has no memoryless storage".to_string()),
        };
        if length == 0 || length > rt::MAX_BUFFER_LENGTH {
            return Err(format!("a buffer of {length} bytes"));
        }
        let device = &shared.device;
        // The runtime zeroes the bytes, as Metal does, but where this call writes each of them.
        let zero_from = (bytes.is_none() || class == rt::MemoryClass::Private).then_some(0);
        let (raw, place) = if length <= SMALL_BUFFER && !alone {
            let (lease, block, offset) = shared.pool.range(device, class, length)?;
            let raw = device.new_buffer(block, offset, length, zero_from);
            (raw.map_err(failed("new_buffer"))?, Some(Arc::new(lease)))
        } else {
            let room = if alone { length.next_multiple_of(page()) } else { length };
            let block = device.take_buffer_block(class, room).map_err(failed("new_buffer"))?;
            let raw = device.new_buffer(block.id, 0, length, zero_from);
            // The buffer holds the block from here on.
            (raw.map_err(failed("new_buffer"))?, None)
        };
        let buffer = Buffer {
            raw,
            shared: Arc::clone(shared),
            place,
            pages: None,
            owed: None,
        };
        if let Some(bytes) = bytes {
            buffer.write(bytes, length)?;
        }
        Ok(buffer)
    }

    /// A Shared buffer of `length` zeros, for this crate's own copies.
    pub fn shared(shared: &Arc<Shared>, length: u64) -> Result<Buffer, String> {
        let options = ResourceOptions {
            storage: rt::StorageMode::Shared,
        };
        Buffer::new(shared, length, options, None, false)
    }

    /// Fills a buffer nothing has used yet with the `length` bytes at `bytes`.
    fn write(&self, bytes: NonNull<u8>, length: u64) -> Result<(), String> {
        let Some(contents) = self.raw.contents() else {
            let staging = Buffer::shared(&self.shared, length)?;
            staging.write(bytes, length)?;
            return (self.shared).copy_now(|blit| {
                blit.copy_from_buffer_to_buffer(&staging.raw, 0, &self.raw, 0, length)
            });
        };
        // SAFETY: the caller gives `length` bytes, and the buffer is new, so nothing else reads or writes it.
        unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), contents.as_ptr(), length as usize) };
        Ok(())
    }

    /// Whether it lies in the caller's own pages.
    pub fn imported(&self) -> bool {
        self.pages.is_some()
    }

    /// A buffer over the caller's `length` bytes at `pointer`, `ended` called once the GPU's use of the pages is over.
    fn over_pages(
        shared: &Arc<Shared>,
        pointer: NonNull<u8>,
        length: u64,
        options: ResourceOptions,
        ended: Option<impl FnOnce() + Send + 'static>,
    ) -> Result<Buffer, String> {
        if !matches!(options.storage, rt::StorageMode::Shared | rt::StorageMode::Managed) {
            return Err("a no-copy buffer is Shared or Managed".to_string());
        }
        // Whole pages: what lies beside the bytes in their first and last page is mapped with them.
        let address = pointer.as_ptr() as u64;
        let inside = address % page();
        let whole = (inside.checked_add(length)).and_then(|end| end.checked_next_multiple_of(page()));
        let whole = whole.filter(|_| length > 0).ok_or("a no-copy buffer of no bytes, or too many")?;
        let first = NonNull::new((address - inside) as *mut u8).ok_or("null pages")?;
        static NUMBER: AtomicU64 = AtomicU64::new(0);
        let number = NUMBER.fetch_add(1, Ordering::Relaxed);
        let owed = ended.is_some().then_some(number);
        // The caller's deallocator runs only for a buffer this call makes.
        let made = Arc::new(OnceLock::new());
        let device = Arc::downgrade(shared);
        let release = {
            let made = Arc::clone(&made);
            Box::new(move || {
                if let Some(ended) = ended.filter(|_| made.get().is_some() && !lost(&device)) {
                    deallocate(number, ended);
                }
            })
        };
        // SAFETY: the pages stay mapped until the release runs, by the header's contract.
        let (block, _) = unsafe { shared.device.import_host_memory(first, whole, Some(release)) }
            .map_err(failed("new_buffer_no_copy"))?;
        let raw = (shared.device.new_buffer(block.id, inside, length, None))
            .map_err(failed("new_buffer_no_copy"))?;
        let _ = made.set(());
        Ok(Buffer {
            raw,
            shared: Arc::clone(shared),
            place: None,
            pages: Some(pointer),
            owed,
        })
    }
}

/// What this thread does with pages of callers'.
#[derive(Clone, Copy)]
enum Turn {
    Nothing,
    /// It released the last object over the pages of this number.
    Releasing(u64),
    /// It is inside a caller's deallocator, where the runtime takes no call.
    Deallocating,
}

thread_local! {
    static TURN: Cell<Turn> = const { Cell::new(Turn::Nothing) };
}

/// Has the pages numbered `number` go back to their caller, now that something over them was released, on this thread
/// where nothing else uses them. The runtime would do it within a second; Metal does it as the buffer goes, and its
/// callers count on that. What a deallocator releases itself waits for the runtime.
pub fn give_pages_back(shared: &Shared, number: u64) {
    if let Turn::Nothing = TURN.get() {
        TURN.set(Turn::Releasing(number));
        shared.device.free_given_back();
        TURN.set(Turn::Nothing);
    }
}

/// Runs the deallocator `ended` of the pages numbered `number`. Another caller's never runs inside a release that has
/// nothing to do with it, as that one may hold a lock the deallocator takes.
fn deallocate(number: u64, ended: impl FnOnce() + Send + 'static) {
    let before = TURN.get();
    if matches!(before, Turn::Releasing(released) if released != number) {
        // Without a thread to spare the pages stay with this process, which is safe.
        let _ = std::thread::Builder::new().name("m2v-deallocator".to_string()).spawn(ended);
        return;
    }
    TURN.set(Turn::Deallocating);
    ended();
    TURN.set(before);
}

/// Whether the device `of` was lost: its driver may still write to pages it was given, so they go back to nobody.
fn lost(of: &Weak<Shared>) -> bool {
    let Some(shared) = of.upgrade() else {
        return false;
    };
    let lost = shared.device.loss().is_some();
    // This runs on a thread of the runtime's, which cannot tear down the device it belongs to.
    if Arc::strong_count(&shared) == 1 {
        std::thread::spawn(move || drop(shared));
    }
    lost
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_new(
    dev: *mut Device,
    length: u64,
    resource_options: u64,
    bytes: *const c_void,
) -> *mut Buffer {
    made(|| {
        let bytes = NonNull::new(bytes.cast_mut().cast::<u8>());
        Buffer::new(&get(dev)?.0, length, ResourceOptions::of(resource_options)?, bytes, false)
    })
}

/// A buffer whose pages hold nothing else, so that the caller can map them a second time.
#[no_mangle]
pub extern "C" fn xm2v_buffer_new_page_aligned(
    dev: *mut Device,
    length: u64,
    resource_options: u64,
    bytes: *const c_void,
) -> *mut Buffer {
    made(|| {
        let bytes = NonNull::new(bytes.cast_mut().cast::<u8>());
        Buffer::new(&get(dev)?.0, length, ResourceOptions::of(resource_options)?, bytes, true)
    })
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_new_no_copy(
    dev: *mut Device,
    ptr: *mut c_void,
    length: u64,
    resource_options: u64,
) -> *mut Buffer {
    xm2v_buffer_new_no_copy_dealloc(dev, ptr, length, resource_options, None, std::ptr::null_mut())
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_new_no_copy_dealloc(
    dev: *mut Device,
    ptr: *mut c_void,
    length: u64,
    resource_options: u64,
    dealloc_fn: Option<Xm2vDeallocatorFn>,
    dealloc_ctx: *mut c_void,
) -> *mut Buffer {
    made(|| {
        let shared = &get(dev)?.0;
        let options = ResourceOptions::of(resource_options)?;
        let pointer = NonNull::new(ptr.cast::<u8>()).ok_or("null ptr")?;
        let (address, context) = (ptr as usize, dealloc_ctx as usize);
        let ended = dealloc_fn.map(|dealloc| {
            move || dealloc(address as *mut c_void, length, context as *mut c_void)
        });
        Buffer::over_pages(shared, pointer, length, options, ended)
    })
}

/// Whether the GPU uses the no-copy buffer's own pages: always, as a device that does not import them makes none.
#[no_mangle]
pub extern "C" fn xm2v_buffer_imported(buf: *const Buffer) -> bool {
    guard(false, || Ok(get(buf)?.imported()))
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_release(buf: *mut Buffer) {
    let owing = opt(buf).ok().flatten().and_then(|buffer| Some((Arc::clone(&buffer.shared), buffer.owed?)));
    release(buf);
    if let Some((shared, number)) = owing {
        guard((), || Ok(give_pages_back(&shared, number)));
    }
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_contents(buf: *const Buffer) -> *mut c_void {
    guard(std::ptr::null_mut(), || {
        let buffer = get(buf)?;
        let contents = buffer.pages.or_else(|| buffer.raw.contents());
        Ok(contents.map_or(std::ptr::null_mut(), |contents| contents.as_ptr().cast()))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_length(buf: *const Buffer) -> u64 {
    guard(0, || Ok(get(buf)?.raw.length()))
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_gpu_address(buf: *const Buffer) -> u64 {
    guard(0, || Ok(get(buf)?.raw.gpu_address()))
}

/// `didModifyRange:`. The CPU and the GPU share each buffer's one copy, on every device this crate opens, so there is
/// nothing to bring over; the runtime checks the range.
#[no_mangle]
pub extern "C" fn xm2v_buffer_did_modify_range(buf: *const Buffer, location: u64, length: u64) {
    guard((), || (get(buf)?.raw.did_modify_range(location, length)).map_err(failed("did_modify_range")))
}
