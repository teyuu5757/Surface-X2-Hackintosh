// SPDX-License-Identifier: GPL-2.0-or-later
//! Compute encoders.

use crate::buffer::Buffer;
use crate::commands::{CommandBuffer, Fence};
use crate::pipeline::{ComputePipeline, Sampler};
use crate::support::{done, failed, get, get_mut, made, narrow3, opt, raw_enum, slice, take};
use crate::texture::Texture;
use metal2vulkan_runtime as rt;
use std::ffi::c_void;

pub type ComputeEncoder = rt::ComputeCommandEncoder;

/// `MTLResourceUsage` as the runtime takes it; `None` for no use at all.
pub fn resource_usage(raw: u64) -> Result<Option<rt::ResourceUsage>, String> {
    let usage = raw_enum::<metal2vulkan::metal::ResourceUsage>(raw, "ResourceUsage")?.as_raw();
    Ok([
        (1, rt::ResourceUsage::READ),
        (2, rt::ResourceUsage::WRITE),
        (4, rt::ResourceUsage::SAMPLE),
    ]
    .into_iter()
    .filter_map(|(bit, one)| (usage & bit != 0).then_some(one))
    .reduce(|a, b| a | b))
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_new(cb: *mut CommandBuffer) -> *mut ComputeEncoder {
    made(|| {
        let command_buffer = get(cb)?;
        command_buffer.encodes();
        (command_buffer.raw.compute_command_encoder(rt::DispatchType::Serial))
            .map_err(failed("compute_command_encoder"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_set_pipeline(enc: *mut ComputeEncoder, pso: *mut ComputePipeline) -> bool {
    done(|| {
        (get_mut(enc)?.set_compute_pipeline_state(&get(pso)?.raw)).map_err(failed("set_compute_pipeline_state"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_set_buffer(
    enc: *mut ComputeEncoder,
    buf: *mut Buffer,
    offset: u64,
    index: u32,
) -> bool {
    done(|| {
        let buffer = opt(buf)?.map(|buffer| &buffer.raw);
        get_mut(enc)?.set_buffer(buffer, offset, index).map_err(failed("set_buffer"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_set_bytes(
    enc: *mut ComputeEncoder,
    bytes: *const c_void,
    len: usize,
    index: u32,
) -> bool {
    done(|| get_mut(enc)?.set_bytes(slice(bytes.cast(), len), index).map_err(failed("set_bytes")))
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_set_texture(enc: *mut ComputeEncoder, tex: *mut Texture, index: u32) -> bool {
    done(|| {
        let texture = opt(tex)?.map(|texture| &texture.raw);
        get_mut(enc)?.set_texture(texture, index).map_err(failed("set_texture"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_set_sampler(enc: *mut ComputeEncoder, samp: *mut Sampler, index: u32) -> bool {
    done(|| {
        let sampler = opt(samp)?.map(|sampler| &sampler.raw);
        get_mut(enc)?.set_sampler_state(sampler, index).map_err(failed("set_sampler_state"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_set_threadgroup_memory_length(
    enc: *mut ComputeEncoder,
    length: u32,
    index: u32,
) -> bool {
    done(|| {
        (get_mut(enc)?.set_threadgroup_memory_length(length, index)).map_err(failed("set_threadgroup_memory_length"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_use_buffer(enc: *mut ComputeEncoder, buf: *mut Buffer, usage: u64) -> bool {
    done(|| {
        let (encoder, resource) = (get_mut(enc)?, rt::Resource::Buffer(&get(buf)?.raw));
        match resource_usage(usage)? {
            Some(usage) => encoder.use_resource(resource, usage).map_err(failed("compute use_buffer")),
            None => Ok(()),
        }
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_use_texture(enc: *mut ComputeEncoder, tex: *mut Texture, usage: u64) -> bool {
    done(|| {
        let (encoder, resource) = (get_mut(enc)?, rt::Resource::Texture(&get(tex)?.raw));
        match resource_usage(usage)? {
            Some(usage) => encoder.use_resource(resource, usage).map_err(failed("compute use_texture")),
            None => Ok(()),
        }
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_dispatch_threadgroups(
    enc: *mut ComputeEncoder,
    gx: u64,
    gy: u64,
    gz: u64,
    tx: u64,
    ty: u64,
    tz: u64,
) -> bool {
    done(|| {
        (get_mut(enc)?.dispatch_threadgroups(narrow3(gx, gy, gz)?, narrow3(tx, ty, tz)?))
            .map_err(failed("dispatch_threadgroups"))
    })
}

/// `dispatchThreadgroupsWithIndirectBuffer:indirectBufferOffset:threadsPerThreadgroup:`
#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_dispatch_threadgroups_indirect(
    enc: *mut ComputeEncoder,
    indirect: *mut Buffer,
    indirect_offset: u64,
    tx: u64,
    ty: u64,
    tz: u64,
) -> bool {
    done(|| {
        let threads = narrow3(tx, ty, tz)?;
        (get_mut(enc)?.dispatch_threadgroups_with_indirect_buffer(&get(indirect)?.raw, indirect_offset, threads))
            .map_err(failed("dispatch_threadgroups_indirect"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_dispatch_threads(
    enc: *mut ComputeEncoder,
    gx: u64,
    gy: u64,
    gz: u64,
    tx: u64,
    ty: u64,
    tz: u64,
) -> bool {
    done(|| {
        (get_mut(enc)?.dispatch_threads(narrow3(gx, gy, gz)?, narrow3(tx, ty, tz)?)).map_err(failed("dispatch_threads"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_update_fence(enc: *mut ComputeEncoder, fence: *mut Fence) -> bool {
    done(|| get_mut(enc)?.update_fence(&get(fence)?.0).map_err(failed("compute update_fence")))
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_wait_fence(enc: *mut ComputeEncoder, fence: *mut Fence) -> bool {
    done(|| get_mut(enc)?.wait_for_fence(&get(fence)?.0).map_err(failed("compute wait_for_fence")))
}

#[no_mangle]
pub extern "C" fn xm2v_compute_encoder_end(enc: *mut ComputeEncoder) -> bool {
    done(|| {
        take(enc)?.end_encoding();
        Ok(())
    })
}
