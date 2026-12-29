// SPDX-License-Identifier: GPL-2.0-or-later
//! Textures: of their own memory, over a buffer's bytes or a surface's pages, and views.
//!
//! A texture over a buffer is the driver's linear image bound in the buffer's own memory wherever
//! the driver lays such an image as the bytes lie, over imported pages too; nothing is copied for
//! its uses then. Elsewhere the runtime keeps an image beside the bytes and copies between them.

use crate::abi::Xm2vTextureDesc;
use crate::buffer::{give_pages_back, Buffer, ResourceOptions};
use crate::device::{Device, Shared};
use crate::reclaim::Lease;
use crate::support::{done, failed, get, guard, made, narrow, narrow3, opt, raw_enum, release, string};
use metal2vulkan::metal::format::is_depth_stencil;
use metal2vulkan_runtime as rt;
use metal2vulkan_runtime::{
    PixelFormat, TextureSwizzle, TextureSwizzleChannels, TextureType, TextureUsage, YCbCrMatrix,
    YCbCrRange,
};
use std::ffi::{c_char, c_void};
use std::ops::Range;
use std::sync::Arc;

pub struct Texture {
    pub raw: rt::Texture,
    shared: Arc<Shared>,
    /// Its index in the shaders' tables, held while a command buffer may name it.
    _index: Option<Lease>,
    under: Under,
}

/// What a texture over a buffer, and each view of it, keeps of the buffer beside the runtime's own hold of its bytes.
#[derive(Clone, Default)]
struct Under {
    /// A small buffer's place.
    _place: Option<Arc<Lease>>,
    /// The number of the caller's pages, whose deallocator waits for the last of them ([`Buffer::owed`]).
    owed: Option<u64>,
}

impl Under {
    fn of(buffer: &Buffer) -> Under {
        Under {
            _place: buffer.place.clone(),
            owed: buffer.owed,
        }
    }
}

/// Whether shaders reach a texture of `format` and `usage` through an index, which the runtime asks exactly then: it is
/// read or written, or a colour target, whose own pass may read it. No usage is Metal's unknown one, which is all of them.
fn indexed(format: PixelFormat, usage: TextureUsage) -> bool {
    let touched = TextureUsage::SHADER_READ | TextureUsage::SHADER_WRITE | TextureUsage::BLOCK_WRITES_ONLY;
    usage.is_empty()
        || usage.intersects(touched)
        || (usage.contains(TextureUsage::RENDER_TARGET) && !is_depth_stencil(format))
}

/// `MTLTextureSwizzleChannels` as the header packs it: a byte each, red lowest.
fn swizzle_channels(packed: u32) -> Result<TextureSwizzleChannels, String> {
    let channel = |shift: u32| raw_enum::<TextureSwizzle>(u64::from((packed >> shift) & 0xff), "TextureSwizzle");
    Ok(TextureSwizzleChannels {
        red: channel(0)?,
        green: channel(8)?,
        blue: channel(16)?,
        alpha: channel(24)?,
    })
}

fn descriptor(d: &Xm2vTextureDesc) -> Result<rt::TextureDescriptor, String> {
    let mut out = rt::TextureDescriptor::new(
        raw_enum::<TextureType>(d.texture_type, "TextureType")?,
        raw_enum::<PixelFormat>(d.pixel_format, "PixelFormat")?,
        narrow(d.width.max(1))?,
        narrow(d.height.max(1))?,
    );
    out.depth = narrow(d.depth.max(1))?;
    out.mipmap_level_count = narrow(d.mipmap_level_count.max(1))?;
    out.sample_count = narrow(d.sample_count.max(1))?;
    out.array_length = narrow(d.array_length.max(1))?;
    out.storage_mode = ResourceOptions::of(d.resource_options)?.storage;
    out.usage = raw_enum::<TextureUsage>(d.usage, "TextureUsage")?;
    out.swizzle = swizzle_channels(d.swizzle)?;
    Ok(out)
}

/// The usage a sampled texture is made with. Metal's validation asks for `RenderTarget` of a texture that a pass renders into, but
/// Metal itself renders into one declared without it, and so did the runtime before this one, by a copy; this one refuses the pass,
/// or the draw in it that reads its own target. So a texture of a format that desktops are drawn in is declared as both. It costs
/// nothing: Turnip compresses and tiles an image with the attachment usage as one without.
fn drawn_too(d: &rt::TextureDescriptor) -> TextureUsage {
    let drawn = matches!(
        d.pixel_format,
        PixelFormat::A8Unorm
            | PixelFormat::R8Unorm
            | PixelFormat::RG8Unorm
            | PixelFormat::R16Float
            | PixelFormat::RGBA8Unorm
            | PixelFormat::BGRA8Unorm
            | PixelFormat::BGRA8UnormSRGB
            | PixelFormat::RGB10A2Unorm
            | PixelFormat::BGR10A2Unorm
            | PixelFormat::RGBA16Float
            | PixelFormat::BGR10XR
            | PixelFormat::BGR10XRSRGB
            | PixelFormat::BGRA10XR
    );
    let sampled = d.usage.contains(TextureUsage::SHADER_READ) && d.texture_type == TextureType::Type2D;
    // Of the targets declared without a read the runtime reads all but this one.
    let mask = d.pixel_format == PixelFormat::A8Unorm && d.usage.contains(TextureUsage::RENDER_TARGET);
    match (drawn && sampled, mask) {
        (true, _) => d.usage | TextureUsage::RENDER_TARGET,
        (false, true) => d.usage | TextureUsage::SHADER_READ,
        (false, false) => d.usage,
    }
}

impl Texture {
    /// The texture `make` makes at the index it is given, which a texture of `format` and `usage` may need.
    fn at_an_index(
        shared: &Arc<Shared>,
        (format, usage): (PixelFormat, TextureUsage),
        under: Under,
        make: impl FnOnce(Option<u32>) -> Result<rt::Texture, rt::Error>,
    ) -> Result<Texture, String> {
        let index = match indexed(format, usage) {
            true => Some(shared.pool.texture()?),
            false => None,
        };
        let raw = make(index.as_ref().map(Lease::index)).map_err(|error| format!("{error:?}"))?;
        Ok(Texture {
            raw,
            shared: Arc::clone(shared),
            _index: index,
            under,
        })
    }

    /// `newTextureWithDescriptor:offset:bytesPerRow:`, and a surface's plane of the same bytes.
    fn over(buffer: &Buffer, d: &rt::TextureDescriptor, offset: u64, bytes_per_row: u64) -> Result<Texture, String> {
        let mut d = *d;
        // The driver lays out what may be drawn into in whole blocks of 4 rows, and what is only read to its last row. A
        // surface ends with its last page: one of 1574 rows has no room for the other two, so it is not declared a target
        // unless its owner did, and is read where it lies.
        let blocks = offset.saturating_add(bytes_per_row.saturating_mul(u64::from(d.height).next_multiple_of(4)));
        if buffer.imported() && buffer.shared.attachments_keep_padding && blocks <= buffer.raw.length() {
            d.usage = drawn_too(&d);
        }
        Texture::at_an_index(&buffer.shared, (d.pixel_format, d.usage), Under::of(buffer), |index| {
            buffer.raw.new_texture(&d, index, offset, bytes_per_row)
        })
    }

    fn view(
        &self,
        format: u64,
        texture_type: u64,
        (levels, slices): (Range<u32>, Range<u32>),
        swizzle: Option<TextureSwizzleChannels>,
    ) -> Result<Texture, String> {
        let format = raw_enum::<PixelFormat>(format, "PixelFormat")?;
        let texture_type = raw_enum::<TextureType>(texture_type, "TextureType")?;
        let kind = (format, self.raw.descriptor().usage);
        Texture::at_an_index(&self.shared, kind, self.under.clone(), |index| match swizzle {
            None => (self.raw).new_texture_view(format, texture_type, levels, slices, index),
            Some(swizzle) => {
                (self.raw).new_texture_view_with_swizzle(format, texture_type, levels, slices, swizzle, index)
            }
        })
    }
}

fn range(start: u64, length: u64) -> Result<Range<u32>, String> {
    Ok(narrow(start)?..narrow(start.saturating_add(length))?)
}

#[no_mangle]
pub extern "C" fn xm2v_texture_new(dev: *mut Device, desc: *const Xm2vTextureDesc) -> *mut Texture {
    made(|| {
        let shared = &get(dev)?.0;
        let mut d = descriptor(get(desc)?)?;
        d.usage = drawn_too(&d);
        let kind = (d.pixel_format, d.usage);
        Texture::at_an_index(shared, kind, Under::default(), |index| shared.new_texture(&d, index))
            .map_err(|why| format!("new_texture: {why}"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_new_texture(
    buf: *mut Buffer,
    desc: *const Xm2vTextureDesc,
    offset: u64,
    bytes_per_row: u64,
) -> *mut Texture {
    made(|| {
        Texture::over(get(buf)?, &descriptor(get(desc)?)?, offset, bytes_per_row)
            .map_err(|why| format!("buffer.new_texture(off={offset}, bpr={bytes_per_row}): {why}"))
    })
}

/// `newLinearTextureWithDescriptor:offset:bytesPerRow:bytesPerImage:`. The runtime lays out one image, so the distance
/// between images says nothing.
#[no_mangle]
pub extern "C" fn xm2v_buffer_new_linear_texture(
    buf: *mut Buffer,
    desc: *const Xm2vTextureDesc,
    offset: u64,
    bytes_per_row: u64,
    bytes_per_image: u64,
) -> *mut Texture {
    made(|| {
        Texture::over(get(buf)?, &descriptor(get(desc)?)?, offset, bytes_per_row).map_err(|why| {
            format!("buffer.new_linear_texture(off={offset}, bpr={bytes_per_row}, bpi={bytes_per_image}): {why}")
        })
    })
}

/// `newTextureWithDescriptor:iosurface:plane:` over the buffer that stands for the surface.
#[no_mangle]
pub extern "C" fn xm2v_buffer_new_texture_with_iosurface_plane(
    buf: *mut Buffer,
    desc: *const Xm2vTextureDesc,
    offset: u64,
    bytes_per_row: u64,
    _planar: bool,
) -> *mut Texture {
    made(|| {
        let d = descriptor(get(desc)?)?;
        Texture::over(get(buf)?, &d, offset, bytes_per_row).map_err(|why| {
            let format = d.pixel_format;
            format!("buffer.new_texture_with_iosurface_plane(fmt={format:?} off={offset} bpr={bytes_per_row}): {why}")
        })
    })
}

#[no_mangle]
pub extern "C" fn xm2v_pixel_format_is_ycbcr(pixel_format: u64) -> bool {
    guard(false, || {
        let format = raw_enum::<PixelFormat>(pixel_format, "PixelFormat")?;
        Ok(metal2vulkan::metal::format::ycbcr(format))
    })
}

/// The range of a surface's codes, which its OSType names: these are the full-range ones.
fn ycbcr_range(os_type: u32) -> YCbCrRange {
    const FULL: [&[u8; 4]; 9] = [
        b"420f", b"422f", b"444f", b"xf20", b"xf22", b"xf44", b"pf20", b"pf22", b"pf44",
    ];
    match FULL.contains(&&os_type.to_be_bytes()) {
        true => YCbCrRange::Full,
        false => YCbCrRange::Video,
    }
}

/// The matrix of a surface's `IOSurfaceYCbCrMatrix`; none, and one Metal does not know, read as BT.601.
fn ycbcr_matrix(name: Option<&str>) -> Result<YCbCrMatrix, String> {
    match name {
        Some("ITU_R_709_2" | "SMPTE_240M_1995") => Ok(YCbCrMatrix::Bt709),
        Some("ITU_R_2020") => Ok(YCbCrMatrix::Bt2020),
        // Metal reads such a surface's codes unconverted, which the runtime does not.
        Some(p3 @ ("DCI_P3" | "P3_D65")) => Err(format!("the runtime reads no surface of YCbCr matrix {p3}")),
        _ => Ok(YCbCrMatrix::Bt601),
    }
}

#[no_mangle]
pub extern "C" fn xm2v_buffer_new_texture_with_iosurface_ycbcr(
    buf: *mut Buffer,
    desc: *const Xm2vTextureDesc,
    luma_offset: u64,
    luma_bytes_per_row: u64,
    planar: bool,
    surface_pixel_format: u32,
    surface_plane: u64,
    _surface_width: u64,
    _surface_height: u64,
    chroma_offset: u64,
    chroma_bytes_per_row: u64,
    matrix: *const c_char,
) -> *mut Texture {
    made(|| {
        let buffer = get(buf)?;
        let d = descriptor(get(desc)?)?;
        let plan = || {
            if surface_pixel_format.to_be_bytes()[0] == b'&' {
                return Err("the surface is compressed".to_string());
            }
            // Metal reads chroma codes of 0 beside the codes of such a plane, which the runtime does not.
            if !planar || surface_plane != 0 {
                return Err("the runtime reads two planes, from plane 0 on".to_string());
            }
            let planes = [(luma_offset, luma_bytes_per_row), (chroma_offset, chroma_bytes_per_row)];
            Ok((planes, (ycbcr_range(surface_pixel_format), ycbcr_matrix(string(matrix).as_deref())?)))
        };
        let texture = plan().and_then(|(planes, conversion)| {
            let kind = (d.pixel_format, d.usage);
            Texture::at_an_index(&buffer.shared, kind, Under::of(buffer), |index| {
                buffer.raw.new_ycbcr_texture(&d, index, planes, conversion)
            })
        });
        texture.map_err(|why| {
            let format = d.pixel_format;
            format!(
                "buffer.new_texture_with_iosurface_plane(fmt={format:?} ostype=0x{surface_pixel_format:08x} \
                 plane={surface_plane} luma=({luma_offset},{luma_bytes_per_row}) \
                 chroma=({chroma_offset},{chroma_bytes_per_row})): {why}"
            )
        })
    })
}

/// `newTextureViewWithPixelFormat:textureType:levels:slices:`
#[no_mangle]
pub extern "C" fn xm2v_texture_new_view(
    tex: *mut Texture,
    pixel_format: u64,
    texture_type: u64,
    level_start: u64,
    level_len: u64,
    slice_start: u64,
    slice_len: u64,
) -> *mut Texture {
    made(|| {
        let part = (range(level_start, level_len)?, range(slice_start, slice_len)?);
        (get(tex)?.view(pixel_format, texture_type, part, None)).map_err(|why| format!("new_texture_view: {why}"))
    })
}

/// `newTextureViewWithPixelFormat:textureType:levels:slices:swizzle:`
#[no_mangle]
pub extern "C" fn xm2v_texture_new_view_with_swizzle(
    tex: *mut Texture,
    pixel_format: u64,
    texture_type: u64,
    level_start: u64,
    level_len: u64,
    slice_start: u64,
    slice_len: u64,
    swizzle: u32,
) -> *mut Texture {
    made(|| {
        let part = (range(level_start, level_len)?, range(slice_start, slice_len)?);
        let swizzle = Some(swizzle_channels(swizzle)?);
        (get(tex)?.view(pixel_format, texture_type, part, swizzle))
            .map_err(|why| format!("new_texture_view_with_swizzle: {why}"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_texture_release(tex: *mut Texture) {
    let owing = opt(tex).ok().flatten().and_then(|texture| Some((Arc::clone(&texture.shared), texture.under.owed?)));
    release(tex);
    if let Some((shared, number)) = owing {
        guard((), || Ok(give_pages_back(&shared, number)));
    }
}

#[no_mangle]
pub extern "C" fn xm2v_texture_gpu_resource_id(tex: *const Texture) -> u64 {
    guard(0, || Ok(get(tex)?.raw.gpu_resource_id().to_bits()))
}

/// The bytes `replaceRegion:` and `getBytes:` touch for a region of `[w, h, d]` texels of `texture`: those calls give
/// no length. A pitch of 0 means the bytes themselves; a PVRTC level takes its bytes whole.
fn region_bytes(texture: &Texture, [w, h, d]: [u64; 3], bytes_per_row: u64, bytes_per_image: u64) -> u64 {
    let format = u64::from(u32::from(texture.raw.descriptor().pixel_format));
    let info = (texture.shared.device).texture_level_info(&rt::TextureLevelQuery::plane_2d(format, w.max(1), h.max(1)));
    let pvrtc = (160..=167).contains(&format);
    let (across, rows) = match pvrtc {
        true => (info.blocks_across.max(2), info.blocks_down.max(2)),
        false => (info.blocks_across, info.blocks_down.max(1)),
    };
    let row = across * info.bytes_per_block;
    let pitch = if bytes_per_row == 0 || pvrtc { row } else { bytes_per_row };
    let image = pitch * (rows - 1) + row;
    let step = if bytes_per_image == 0 { pitch * rows } else { bytes_per_image };
    step * (d.max(1) - 1) + image
}

#[no_mangle]
pub extern "C" fn xm2v_texture_replace_region(
    tex: *const Texture,
    x: u64,
    y: u64,
    z: u64,
    w: u64,
    h: u64,
    d: u64,
    mip_level: u64,
    slice: u64,
    bytes: *const c_void,
    bytes_per_row: u64,
    bytes_per_image: u64,
) -> bool {
    done(|| {
        let texture = get(tex)?;
        if bytes.is_null() {
            return Err("null bytes".to_string());
        }
        let length = region_bytes(texture, [w, h, d], bytes_per_row, bytes_per_image);
        // SAFETY: the caller gives the region's bytes, which the runtime reads through raw copies: another thread or
        // process may write them meanwhile, as into a surface.
        let source = unsafe { rt::HostBytes::from_raw(bytes.cast(), length as usize) };
        let region = rt::Region {
            origin: narrow3(x, y, z)?,
            size: narrow3(w, h, d)?,
        };
        (texture.raw)
            .replace_region(region, narrow(mip_level)?, narrow(slice)?, source, bytes_per_row, bytes_per_image)
            .map_err(failed("replace_region"))
    })
}

/// `getBytes` of a multisampled texture: each pixel's samples one after another, a row every `bytes_per_row` (with 0,
/// each row over the one before), a combined depth/stencil format its depth alone, whatever the storage mode
/// (measured on an M4 Max, macOS 27.2). The runtime moves samples out of an image by a blit alone.
fn get_samples(
    texture: &Texture,
    out: *mut u8,
    bytes_per_row: u64,
    [x, y, w, h]: [u64; 4],
    level: u64,
    slice: u64,
) -> Result<(), String> {
    if w == 0 || h == 0 {
        return Ok(());
    }
    let d = texture.raw.descriptor();
    let (texel, option) = match d.pixel_format {
        PixelFormat::Depth32FloatStencil8 => (4, rt::BlitOption::DepthFromDepthStencil),
        format => {
            let one = rt::TextureLevelQuery::plane_2d(u64::from(u32::from(format)), 1, 1);
            (texture.shared.device.texture_level_info(&one).bytes_per_block, rt::BlitOption::None)
        }
    };
    let row = w * u64::from(d.sample_count) * texel;
    let samples = Buffer::shared(&texture.shared, row * h)?;
    let from = rt::TexturePlace {
        slice: narrow(slice)?,
        level: narrow(level)?,
        origin: narrow3(x, y, 0)?,
    };
    let layout = rt::BufferLayout {
        offset: 0,
        bytes_per_row: row,
        bytes_per_image: row * h,
    };
    let size = narrow3(w, h, 1)?;
    (texture.shared).copy_now(|blit| {
        blit.copy_from_texture_to_buffer_with_options(&texture.raw, from, size, &samples.raw, layout, option)
    })?;
    let source = samples.raw.contents().ok_or("the samples' buffer has no contents")?;
    for line in 0..h {
        // SAFETY: the buffer holds `h` rows of `row` bytes; the caller's bytes hold each row at `bytes_per_row`.
        unsafe {
            std::ptr::copy(
                source.as_ptr().add((line * row) as usize),
                out.add((line * bytes_per_row) as usize),
                row as usize,
            )
        };
    }
    Ok(())
}

#[no_mangle]
pub extern "C" fn xm2v_texture_get_bytes(
    tex: *const Texture,
    out_bytes: *mut c_void,
    bytes_per_row: u64,
    bytes_per_image: u64,
    x: u64,
    y: u64,
    z: u64,
    w: u64,
    h: u64,
    d: u64,
    mip_level: u64,
    slice: u64,
) -> bool {
    done(|| {
        let texture = get(tex)?;
        if out_bytes.is_null() {
            return Err("null out_bytes".to_string());
        }
        if texture.raw.descriptor().sample_count > 1 {
            return get_samples(texture, out_bytes.cast(), bytes_per_row, [x, y, w, h], mip_level, slice)
                .map_err(|why| format!("get_bytes: {why}"));
        }
        let length = region_bytes(texture, [w, h, d], bytes_per_row, bytes_per_image);
        // SAFETY: the caller gives the region's bytes to write.
        let out = unsafe { std::slice::from_raw_parts_mut(out_bytes.cast::<u8>(), length as usize) };
        let region = rt::Region {
            origin: narrow3(x, y, z)?,
            size: narrow3(w, h, d)?,
        };
        (texture.raw)
            .get_bytes(out, bytes_per_row, bytes_per_image, region, narrow(mip_level)?, narrow(slice)?)
            .map_err(failed("get_bytes"))
    })
}
