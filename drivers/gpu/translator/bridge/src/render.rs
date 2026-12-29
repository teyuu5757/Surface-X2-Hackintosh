// SPDX-License-Identifier: GPL-2.0-or-later
//! Render encoders.

use crate::abi::{Xm2vRenderPassAttachment, Xm2vRenderPassDesc, Xm2vScissorRect, Xm2vViewport};
use crate::buffer::Buffer;
use crate::commands::{CommandBuffer, Fence};
use crate::compute::resource_usage;
use crate::pipeline::{DepthStencil, RenderPipeline, Sampler};
use crate::support::{done, failed, get, get_mut, made, narrow, opt, raw_enum, slice, take};
use crate::texture::Texture;
use metal2vulkan::metal::RenderStages;
use metal2vulkan_runtime as rt;
use metal2vulkan_runtime::{CullMode, DepthClipMode, IndexType, PrimitiveType, TriangleFillMode, Winding};
use std::ffi::c_void;

pub type RenderEncoder = rt::RenderCommandEncoder;

/// Metal's raw value of an enumeration the runtime keeps no raw values for.
macro_rules! from_raw {
    ($name:ident, $ty:ident, $what:literal, [$($value:literal => $variant:ident),*]) => {
        fn $name(raw: u64) -> Result<rt::$ty, String> {
            match raw {
                $($value => Ok(rt::$ty::$variant),)*
                _ => Err(format!(concat!("invalid ", $what, ": {}"), raw)),
            }
        }
    };
}
from_raw!(load_action, LoadAction, "load_action", [0 => DontCare, 1 => Load, 2 => Clear]);
from_raw!(store_action, StoreAction, "store_action", [
    0 => DontCare, 1 => Store, 2 => MultisampleResolve, 3 => StoreAndMultisampleResolve, 4 => Unknown,
    5 => CustomSampleDepthStore
]);
from_raw!(depth_filter, MultisampleDepthResolveFilter, "depth_resolve_filter", [0 => Sample0, 1 => Min, 2 => Max]);
from_raw!(stencil_filter, MultisampleStencilResolveFilter, "stencil_resolve_filter", [
    0 => Sample0, 1 => DepthResolvedSample
]);
from_raw!(visibility_mode, VisibilityResultMode, "visibility result mode", [
    0 => Disabled, 1 => Boolean, 2 => Counting
]);

/// The fields every kind of attachment has, from the C struct into the runtime's.
macro_rules! attachment {
    ($to:expr, $from:expr) => {{
        let (to, from): (_, &Xm2vRenderPassAttachment) = (&mut $to, $from);
        to.texture = Some(get(from.texture)?.raw.clone());
        to.level = narrow(from.level)?;
        to.slice = narrow(from.slice)?;
        if let Some(resolve) = opt(from.resolve_texture)? {
            to.resolve_texture = Some(resolve.raw.clone());
            to.resolve_level = narrow(from.resolve_level)?;
            to.resolve_slice = narrow(from.resolve_slice)?;
            to.resolve_depth_plane = narrow(from.resolve_depth_plane)?;
        }
        to.load_action = load_action(from.load_action)?;
        to.store_action = store_action(from.store_action)?;
        // Its one option keeps samples at the positions a pass sets, which this interface has no call for.
        if from.store_action_options > 1 {
            return Err(format!("invalid store_action_options: {}", from.store_action_options));
        }
    }};
}

fn pass(d: &Xm2vRenderPassDesc) -> Result<rt::RenderPassDescriptor, String> {
    let mut out = rt::RenderPassDescriptor::default();
    let count = (d.color_attachment_count as usize).min(d.color_attachments.len());
    for (to, from) in out.color_attachments.iter_mut().zip(&d.color_attachments[..count]) {
        if from.at.texture.is_null() {
            continue;
        }
        attachment!(*to, &from.at);
        to.depth_plane = narrow(from.at.depth_plane)?;
        to.clear_color = rt::ClearColor::new(from.clear_r, from.clear_g, from.clear_b, from.clear_a);
    }
    if !d.depth.texture.is_null() {
        attachment!(out.depth_attachment, &d.depth);
        out.depth_attachment.clear_depth = d.clear_depth;
        out.depth_attachment.depth_resolve_filter = depth_filter(d.depth_resolve_filter)?;
    }
    if !d.stencil.texture.is_null() {
        attachment!(out.stencil_attachment, &d.stencil);
        out.stencil_attachment.clear_stencil = d.clear_stencil;
        out.stencil_attachment.stencil_resolve_filter = stencil_filter(d.stencil_resolve_filter)?;
    }
    out.visibility_result_buffer = opt(d.visibility_result_buffer)?.map(|buffer| buffer.raw.clone());
    out.render_target_array_length = narrow(d.render_target_array_length)?;
    out.render_target_width = narrow(d.render_target_width)?;
    out.render_target_height = narrow(d.render_target_height)?;
    out.default_raster_sample_count = narrow(d.default_raster_sample_count)?;
    Ok(out)
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_new(
    cb: *mut CommandBuffer,
    desc: *const Xm2vRenderPassDesc,
) -> *mut RenderEncoder {
    made(|| {
        let command_buffer = get(cb)?;
        let pass = pass(get(desc)?)?;
        command_buffer.encodes();
        command_buffer.raw.render_command_encoder(&pass).map_err(failed("render_command_encoder"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_pipeline(enc: *mut RenderEncoder, pso: *mut RenderPipeline) -> bool {
    done(|| get_mut(enc)?.set_render_pipeline_state(&get(pso)?.raw).map_err(failed("set_render_pipeline_state")))
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_depth_stencil(enc: *mut RenderEncoder, ds: *mut DepthStencil) -> bool {
    done(|| {
        let state = opt(ds)?.map(|state| &state.0);
        get_mut(enc)?.set_depth_stencil_state(state).map_err(failed("set_depth_stencil_state"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_stencil_reference_values(
    enc: *mut RenderEncoder,
    front: u32,
    back: u32,
) -> bool {
    done(|| {
        get_mut(enc)?.set_stencil_front_back_reference_value(front, back);
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_blend_color(
    enc: *mut RenderEncoder,
    r: f32,
    g: f32,
    b: f32,
    a: f32,
) -> bool {
    done(|| {
        get_mut(enc)?.set_blend_color(r, g, b, a);
        Ok(())
    })
}

fn viewport(v: &Xm2vViewport) -> rt::Viewport {
    rt::Viewport {
        origin_x: v.x,
        origin_y: v.y,
        width: v.w,
        height: v.h,
        znear: v.znear,
        zfar: v.zfar,
    }
}

fn scissor(r: &Xm2vScissorRect) -> rt::ScissorRect {
    rt::ScissorRect {
        x: r.x,
        y: r.y,
        width: r.w,
        height: r.h,
    }
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_viewport(
    enc: *mut RenderEncoder,
    x: f64,
    y: f64,
    w: f64,
    h: f64,
    znear: f64,
    zfar: f64,
) -> bool {
    done(|| {
        let one = viewport(&Xm2vViewport { x, y, w, h, znear, zfar });
        get_mut(enc)?.set_viewport(one).map_err(failed("set_viewport"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_scissor(
    enc: *mut RenderEncoder,
    x: u64,
    y: u64,
    w: u64,
    h: u64,
) -> bool {
    done(|| {
        get_mut(enc)?.set_scissor_rect(scissor(&Xm2vScissorRect { x, y, w, h }));
        Ok(())
    })
}

/// `setViewports:count:`
#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_viewports(
    enc: *mut RenderEncoder,
    viewports: *const Xm2vViewport,
    count: u64,
) -> bool {
    done(|| {
        let all: Vec<rt::Viewport> = slice(viewports, count as usize).iter().map(viewport).collect();
        get_mut(enc)?.set_viewports(&all).map_err(failed("set_viewports"))
    })
}

/// `setScissorRects:count:`
#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_scissor_rects(
    enc: *mut RenderEncoder,
    rects: *const Xm2vScissorRect,
    count: u64,
) -> bool {
    done(|| {
        let all: Vec<rt::ScissorRect> = slice(rects, count as usize).iter().map(scissor).collect();
        get_mut(enc)?.set_scissor_rects(&all).map_err(failed("set_scissor_rects"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_depth_bias(
    enc: *mut RenderEncoder,
    depth_bias: f32,
    slope_scale: f32,
    clamp: f32,
) -> bool {
    done(|| {
        get_mut(enc)?.set_depth_bias(depth_bias, slope_scale, clamp);
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_triangle_fill_mode(enc: *mut RenderEncoder, mode: u64) -> bool {
    done(|| {
        let mode = raw_enum::<TriangleFillMode>(mode, "TriangleFillMode")?;
        get_mut(enc)?.set_triangle_fill_mode(mode).map_err(failed("set_triangle_fill_mode"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_depth_clip_mode(enc: *mut RenderEncoder, mode: u64) -> bool {
    done(|| {
        let mode = raw_enum::<DepthClipMode>(mode, "DepthClipMode")?;
        get_mut(enc)?.set_depth_clip_mode(mode).map_err(failed("set_depth_clip_mode"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_cull_mode(enc: *mut RenderEncoder, mode: u64) -> bool {
    done(|| {
        get_mut(enc)?.set_cull_mode(raw_enum::<CullMode>(mode, "CullMode")?);
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_front_facing_winding(enc: *mut RenderEncoder, winding: u64) -> bool {
    done(|| {
        get_mut(enc)?.set_front_facing_winding(raw_enum::<Winding>(winding, "Winding")?);
        Ok(())
    })
}

/// `setVisibilityResultMode:offset:`
#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_visibility_result_mode(
    enc: *mut RenderEncoder,
    mode: u64,
    offset: u64,
) -> bool {
    done(|| {
        let mode = visibility_mode(mode)?;
        get_mut(enc)?.set_visibility_result_mode(mode, offset).map_err(failed("set_visibility_result_mode"))
    })
}

/// `setColorStoreAction:atIndex:`
#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_color_store_action(
    enc: *mut RenderEncoder,
    action: u64,
    index: u64,
) -> bool {
    done(|| {
        let action = store_action(action)?;
        get_mut(enc)?.set_color_store_action(action, index as usize).map_err(failed("set_color_store_action"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_depth_store_action(enc: *mut RenderEncoder, action: u64) -> bool {
    done(|| get_mut(enc)?.set_depth_store_action(store_action(action)?).map_err(failed("set_depth_store_action")))
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_stencil_store_action(enc: *mut RenderEncoder, action: u64) -> bool {
    done(|| get_mut(enc)?.set_stencil_store_action(store_action(action)?).map_err(failed("set_stencil_store_action")))
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_vertex_buffer(
    enc: *mut RenderEncoder,
    buf: *mut Buffer,
    offset: u64,
    index: u32,
) -> bool {
    done(|| {
        let buffer = opt(buf)?.map(|buffer| &buffer.raw);
        get_mut(enc)?.set_vertex_buffer(buffer, offset, index).map_err(failed("set_vertex_buffer"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_vertex_bytes(
    enc: *mut RenderEncoder,
    bytes: *const c_void,
    len: usize,
    index: u32,
) -> bool {
    done(|| get_mut(enc)?.set_vertex_bytes(slice(bytes.cast(), len), index).map_err(failed("set_vertex_bytes")))
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_vertex_texture(
    enc: *mut RenderEncoder,
    tex: *mut Texture,
    index: u32,
) -> bool {
    done(|| {
        let texture = opt(tex)?.map(|texture| &texture.raw);
        get_mut(enc)?.set_vertex_texture(texture, index).map_err(failed("set_vertex_texture"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_vertex_sampler(
    enc: *mut RenderEncoder,
    samp: *mut Sampler,
    index: u32,
) -> bool {
    done(|| {
        let sampler = opt(samp)?.map(|sampler| &sampler.raw);
        get_mut(enc)?.set_vertex_sampler_state(sampler, index).map_err(failed("set_vertex_sampler_state"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_vertex_sampler_lod(
    enc: *mut RenderEncoder,
    samp: *mut Sampler,
    lod_min: f32,
    lod_max: f32,
    index: u32,
) -> bool {
    done(|| {
        let sampler = opt(samp)?.map(|sampler| &sampler.raw);
        (get_mut(enc)?.set_vertex_sampler_state_with_lod_clamps(sampler, lod_min, lod_max, index))
            .map_err(failed("set_vertex_sampler_states(lod)"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_fragment_buffer(
    enc: *mut RenderEncoder,
    buf: *mut Buffer,
    offset: u64,
    index: u32,
) -> bool {
    done(|| {
        let buffer = opt(buf)?.map(|buffer| &buffer.raw);
        get_mut(enc)?.set_fragment_buffer(buffer, offset, index).map_err(failed("set_fragment_buffer"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_fragment_bytes(
    enc: *mut RenderEncoder,
    bytes: *const c_void,
    len: usize,
    index: u32,
) -> bool {
    done(|| get_mut(enc)?.set_fragment_bytes(slice(bytes.cast(), len), index).map_err(failed("set_fragment_bytes")))
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_fragment_texture(
    enc: *mut RenderEncoder,
    tex: *mut Texture,
    index: u32,
) -> bool {
    done(|| {
        let texture = opt(tex)?.map(|texture| &texture.raw);
        get_mut(enc)?.set_fragment_texture(texture, index).map_err(failed("set_fragment_texture"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_fragment_sampler(
    enc: *mut RenderEncoder,
    samp: *mut Sampler,
    index: u32,
) -> bool {
    done(|| {
        let sampler = opt(samp)?.map(|sampler| &sampler.raw);
        get_mut(enc)?.set_fragment_sampler_state(sampler, index).map_err(failed("set_fragment_sampler_state"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_set_fragment_sampler_lod(
    enc: *mut RenderEncoder,
    samp: *mut Sampler,
    lod_min: f32,
    lod_max: f32,
    index: u32,
) -> bool {
    done(|| {
        let sampler = opt(samp)?.map(|sampler| &sampler.raw);
        (get_mut(enc)?.set_fragment_sampler_state_with_lod_clamps(sampler, lod_min, lod_max, index))
            .map_err(failed("set_fragment_sampler_states(lod)"))
    })
}

/// The runtime orders a declared resource before and after the whole encoder, whichever stages use it.
fn use_resource(
    enc: *mut RenderEncoder,
    resource: rt::Resource<'_>,
    (usage, stages): (u64, u64),
    call: &str,
) -> Result<(), String> {
    raw_enum::<RenderStages>(stages, "RenderStages")?;
    match resource_usage(usage)? {
        Some(usage) => get_mut(enc)?.use_resource(resource, usage).map_err(failed(call)),
        None => Ok(()),
    }
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_use_buffer(
    enc: *mut RenderEncoder,
    buf: *mut Buffer,
    usage: u64,
    stages: u64,
) -> bool {
    done(|| use_resource(enc, rt::Resource::Buffer(&get(buf)?.raw), (usage, stages), "render use_buffer"))
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_use_texture(
    enc: *mut RenderEncoder,
    tex: *mut Texture,
    usage: u64,
    stages: u64,
) -> bool {
    done(|| use_resource(enc, rt::Resource::Texture(&get(tex)?.raw), (usage, stages), "render use_texture"))
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_draw_primitives(
    enc: *mut RenderEncoder,
    prim: u64,
    vertex_start: u64,
    vertex_count: u64,
    instance_count: u64,
    base_instance: u64,
) -> bool {
    done(|| {
        let primitive = raw_enum::<PrimitiveType>(prim, "PrimitiveType")?;
        let (start, count) = (narrow(vertex_start)?, narrow(vertex_count)?);
        (get_mut(enc)?.draw_primitives(primitive, start, count, narrow(instance_count)?, narrow(base_instance)?))
            .map_err(failed("draw_primitives"))
    })
}

fn indices<'a>(index_type: u64, buffer: *mut Buffer, offset: u64) -> Result<rt::IndexBuffer<'a>, String> {
    Ok(rt::IndexBuffer {
        buffer: &get(buffer)?.raw,
        offset,
        index_type: raw_enum::<IndexType>(index_type, "IndexType")?,
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_draw_indexed_primitives(
    enc: *mut RenderEncoder,
    prim: u64,
    index_count: u64,
    index_type: u64,
    index_buf: *mut Buffer,
    index_offset: u64,
    instance_count: u64,
    base_vertex: i64,
    base_instance: u64,
) -> bool {
    done(|| {
        let primitive = raw_enum::<PrimitiveType>(prim, "PrimitiveType")?;
        let indices = indices(index_type, index_buf, index_offset)?;
        let base_vertex = i32::try_from(base_vertex).map_err(failed("base vertex"))?;
        let (instances, base_instance) = (narrow(instance_count)?, narrow(base_instance)?);
        (get_mut(enc)?)
            .draw_indexed_primitives(primitive, narrow(index_count)?, indices, instances, base_vertex, base_instance)
            .map_err(failed("draw_indexed_primitives"))
    })
}

/// `drawPrimitives:indirectBuffer:indirectBufferOffset:`
#[no_mangle]
pub extern "C" fn xm2v_render_encoder_draw_primitives_indirect(
    enc: *mut RenderEncoder,
    prim: u64,
    indirect: *mut Buffer,
    indirect_offset: u64,
) -> bool {
    done(|| {
        let primitive = raw_enum::<PrimitiveType>(prim, "PrimitiveType")?;
        (get_mut(enc)?.draw_primitives_indirect(primitive, &get(indirect)?.raw, indirect_offset))
            .map_err(failed("draw_primitives_indirect"))
    })
}

/// `drawIndexedPrimitives:indexType:indexBuffer:indexBufferOffset:indirectBuffer:indirectBufferOffset:`
#[no_mangle]
pub extern "C" fn xm2v_render_encoder_draw_indexed_primitives_indirect(
    enc: *mut RenderEncoder,
    prim: u64,
    index_type: u64,
    index_buf: *mut Buffer,
    index_offset: u64,
    indirect: *mut Buffer,
    indirect_offset: u64,
) -> bool {
    done(|| {
        let primitive = raw_enum::<PrimitiveType>(prim, "PrimitiveType")?;
        let indices = indices(index_type, index_buf, index_offset)?;
        (get_mut(enc)?.draw_indexed_primitives_indirect(primitive, indices, &get(indirect)?.raw, indirect_offset))
            .map_err(failed("draw_indexed_primitives_indirect"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_update_fence(
    enc: *mut RenderEncoder,
    fence: *mut Fence,
    after_stages: u64,
) -> bool {
    done(|| {
        raw_enum::<RenderStages>(after_stages, "RenderStages")?;
        get_mut(enc)?.update_fence(&get(fence)?.0).map_err(failed("render update_fence"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_wait_fence(
    enc: *mut RenderEncoder,
    fence: *mut Fence,
    before_stages: u64,
) -> bool {
    done(|| {
        raw_enum::<RenderStages>(before_stages, "RenderStages")?;
        get_mut(enc)?.wait_for_fence(&get(fence)?.0).map_err(failed("render wait_for_fence"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_encoder_end(enc: *mut RenderEncoder) -> bool {
    done(|| {
        take(enc)?.end_encoding();
        Ok(())
    })
}
