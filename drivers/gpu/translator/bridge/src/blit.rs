// SPDX-License-Identifier: GPL-2.0-or-later
//! Blit encoders.

use crate::buffer::Buffer;
use crate::commands::{CommandBuffer, Fence};
use crate::support::{done, failed, get, get_mut, made, narrow, narrow3, take};
use crate::texture::Texture;
use metal2vulkan_runtime as rt;

pub type BlitEncoder = rt::BlitCommandEncoder;

/// An `MTLBlitOption` value: none, or one of its bits. Metal takes one at a time.
fn blit_option(options: u64) -> Result<rt::BlitOption, String> {
    match options {
        0 => Ok(rt::BlitOption::None),
        1 => Ok(rt::BlitOption::DepthFromDepthStencil),
        2 => Ok(rt::BlitOption::StencilFromDepthStencil),
        4 => Err("the runtime has no copy of PVRTC blocks in rows".to_string()),
        other => Err(format!("blit options {other:#x}: not one MTLBlitOption")),
    }
}

fn place(slice: u64, level: u64, [x, y, z]: [u64; 3]) -> Result<rt::TexturePlace, String> {
    Ok(rt::TexturePlace {
        slice: narrow(slice)?,
        level: narrow(level)?,
        origin: narrow3(x, y, z)?,
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_new(cb: *mut CommandBuffer) -> *mut BlitEncoder {
    made(|| {
        let command_buffer = get(cb)?;
        command_buffer.encodes();
        command_buffer.raw.blit_command_encoder().map_err(failed("blit_command_encoder"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_copy_buffer_to_buffer(
    enc: *mut BlitEncoder,
    src: *mut Buffer,
    src_off: u64,
    dst: *mut Buffer,
    dst_off: u64,
    size: u64,
) -> bool {
    done(|| {
        (get_mut(enc)?.copy_from_buffer_to_buffer(&get(src)?.raw, src_off, &get(dst)?.raw, dst_off, size))
            .map_err(failed("copy_from_buffer_to_buffer"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_copy_buffer_to_texture(
    enc: *mut BlitEncoder,
    src: *mut Buffer,
    src_off: u64,
    src_bpr: u64,
    src_bpi: u64,
    w: u64,
    h: u64,
    d: u64,
    dst: *mut Texture,
    dst_slice: u64,
    dst_level: u64,
    dx: u64,
    dy: u64,
    dz: u64,
    options: u64,
) -> bool {
    done(|| {
        let layout = rt::BufferLayout {
            offset: src_off,
            bytes_per_row: src_bpr,
            bytes_per_image: src_bpi,
        };
        let (to, size) = (place(dst_slice, dst_level, [dx, dy, dz])?, narrow3(w, h, d)?);
        let option = blit_option(options)?;
        (get_mut(enc)?.copy_from_buffer_with_options(&get(src)?.raw, layout, size, &get(dst)?.raw, to, option))
            .map_err(failed("copy_from_buffer_to_texture"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_copy_texture_to_buffer(
    enc: *mut BlitEncoder,
    src: *mut Texture,
    src_slice: u64,
    src_level: u64,
    sx: u64,
    sy: u64,
    sz: u64,
    w: u64,
    h: u64,
    d: u64,
    dst: *mut Buffer,
    dst_off: u64,
    dst_bpr: u64,
    dst_bpi: u64,
    options: u64,
) -> bool {
    done(|| {
        let layout = rt::BufferLayout {
            offset: dst_off,
            bytes_per_row: dst_bpr,
            bytes_per_image: dst_bpi,
        };
        let (from, size) = (place(src_slice, src_level, [sx, sy, sz])?, narrow3(w, h, d)?);
        let option = blit_option(options)?;
        (get_mut(enc)?)
            .copy_from_texture_to_buffer_with_options(&get(src)?.raw, from, size, &get(dst)?.raw, layout, option)
            .map_err(failed("copy_from_texture_to_buffer"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_copy_texture_to_texture(
    enc: *mut BlitEncoder,
    src: *mut Texture,
    src_slice: u64,
    src_level: u64,
    sx: u64,
    sy: u64,
    sz: u64,
    w: u64,
    h: u64,
    d: u64,
    dst: *mut Texture,
    dst_slice: u64,
    dst_level: u64,
    dx: u64,
    dy: u64,
    dz: u64,
) -> bool {
    done(|| {
        let from = place(src_slice, src_level, [sx, sy, sz])?;
        let to = place(dst_slice, dst_level, [dx, dy, dz])?;
        (get_mut(enc)?.copy_from_texture(&get(src)?.raw, from, narrow3(w, h, d)?, &get(dst)?.raw, to))
            .map_err(failed("copy_from_texture_to_texture"))
    })
}

/// `copyFromTexture:toTexture:`
#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_copy_texture(enc: *mut BlitEncoder, src: *mut Texture, dst: *mut Texture) -> bool {
    done(|| {
        (get_mut(enc)?.copy_from_texture_to_texture(&get(src)?.raw, &get(dst)?.raw)).map_err(failed("copy_texture"))
    })
}

/// `copyFromTexture:sourceSlice:sourceLevel:toTexture:destinationSlice:destinationLevel:sliceCount:levelCount:`
#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_copy_texture_slices(
    enc: *mut BlitEncoder,
    src: *mut Texture,
    src_slice: u64,
    src_level: u64,
    dst: *mut Texture,
    dst_slice: u64,
    dst_level: u64,
    slice_count: u64,
    level_count: u64,
) -> bool {
    done(|| {
        let slices = narrow(src_slice)?..narrow(src_slice.saturating_add(slice_count))?;
        let levels = narrow(src_level)?..narrow(src_level.saturating_add(level_count))?;
        let to = (narrow(dst_slice)?, narrow(dst_level)?);
        (get_mut(enc)?)
            .copy_from_texture_slices_and_levels(&get(src)?.raw, slices, levels, &get(dst)?.raw, to.0, to.1)
            .map_err(failed("copy_texture_slices"))
    })
}

/// `optimizeContentsForGPUAccess:` (`for_gpu`) or `optimizeContentsForCPUAccess:`, of the whole texture
#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_optimize_contents(enc: *mut BlitEncoder, tex: *mut Texture, for_gpu: bool) -> bool {
    done(|| {
        let (encoder, texture) = (get_mut(enc)?, &get(tex)?.raw);
        match for_gpu {
            true => encoder.optimize_contents_for_gpu_access(texture),
            false => encoder.optimize_contents_for_cpu_access(texture),
        }
        .map_err(failed("optimize_contents"))
    })
}

/// `optimizeContentsForGPUAccess:slice:level:` (`for_gpu`) or `optimizeContentsForCPUAccess:slice:level:`
#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_optimize_contents_slice_level(
    enc: *mut BlitEncoder,
    tex: *mut Texture,
    slice: u64,
    level: u64,
    for_gpu: bool,
) -> bool {
    done(|| {
        let (encoder, texture) = (get_mut(enc)?, &get(tex)?.raw);
        let (slice, level) = (narrow(slice)?, narrow(level)?);
        match for_gpu {
            true => encoder.optimize_contents_for_gpu_access_of_level(texture, slice, level),
            false => encoder.optimize_contents_for_cpu_access_of_level(texture, slice, level),
        }
        .map_err(failed("optimize_contents_slice_level"))
    })
}

/// `synchronizeTexture:slice:level:`
#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_synchronize_texture_slice_level(
    enc: *mut BlitEncoder,
    tex: *mut Texture,
    slice: u64,
    level: u64,
) -> bool {
    done(|| {
        (get_mut(enc)?.synchronize_texture(&get(tex)?.raw, narrow(slice)?, narrow(level)?))
            .map_err(failed("synchronize_texture"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_fill_buffer(
    enc: *mut BlitEncoder,
    buf: *mut Buffer,
    location: u64,
    length: u64,
    value: u8,
) -> bool {
    done(|| {
        let range = location..location.saturating_add(length);
        get_mut(enc)?.fill_buffer(&get(buf)?.raw, range, value).map_err(failed("fill_buffer"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_generate_mipmaps(enc: *mut BlitEncoder, tex: *mut Texture) -> bool {
    done(|| get_mut(enc)?.generate_mipmaps(&get(tex)?.raw).map_err(failed("generate_mipmaps")))
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_synchronize_buffer(enc: *mut BlitEncoder, buf: *mut Buffer) -> bool {
    done(|| {
        (get_mut(enc)?.synchronize_resource(rt::Resource::Buffer(&get(buf)?.raw))).map_err(failed("synchronize_buffer"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_synchronize_texture(enc: *mut BlitEncoder, tex: *mut Texture) -> bool {
    done(|| {
        (get_mut(enc)?.synchronize_resource(rt::Resource::Texture(&get(tex)?.raw)))
            .map_err(failed("synchronize_texture"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_update_fence(enc: *mut BlitEncoder, fence: *mut Fence) -> bool {
    done(|| get_mut(enc)?.update_fence(&get(fence)?.0).map_err(failed("blit update_fence")))
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_wait_fence(enc: *mut BlitEncoder, fence: *mut Fence) -> bool {
    done(|| get_mut(enc)?.wait_for_fence(&get(fence)?.0).map_err(failed("blit wait_for_fence")))
}

#[no_mangle]
pub extern "C" fn xm2v_blit_encoder_end(enc: *mut BlitEncoder) -> bool {
    done(|| {
        take(enc)?.end_encoding();
        Ok(())
    })
}
