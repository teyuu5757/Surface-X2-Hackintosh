// SPDX-License-Identifier: GPL-2.0-or-later
//! Pipeline states, samplers and depth/stencil states.
//!
//! The runtime asks its consumer for the index of every sampler, those written into a shader
//! (`constexpr sampler`) included, and there are 3,999. Equal ones share an index here, as the
//! many pipelines of a window server write the same few samplers.

use crate::abi::{
    Xm2vDepthStencilDesc, Xm2vRenderPipelineDesc, Xm2vSamplerDesc, Xm2vStencilDesc,
};
use crate::device::{Device, Shared};
use crate::library::Function;
use crate::reclaim::Lease;
use crate::support::{failed, get, guard, made, raw_enum, release, slice};
use metal2vulkan::bind::SamplerDescriptor;
use metal2vulkan::metal::state::{DepthStencilDescriptor, StencilDescriptor};
use metal2vulkan::metal::{
    BlendFactor, BlendOperation, ColorWriteMask, CompareFunction, PixelFormat, PrimitiveTopologyClass,
    SamplerAddressMode, SamplerMinMagFilter, SamplerMipFilter, StencilOperation, VertexFormat, VertexStepFunction,
};
use metal2vulkan::pipeline::{
    ColorAttachmentDescriptor, ComputePipelineDescriptor, NumberedSampler, RenderPipelineDescriptor, StageSource,
    VertexAttributeDescriptor, VertexBufferLayoutDescriptor, VertexDescriptor,
};
use metal2vulkan_runtime as rt;
use std::sync::{Arc, PoisonError, Weak};

pub struct ComputePipeline {
    pub raw: rt::ComputePipelineState,
    _samplers: Vec<Arc<Lease>>,
}

pub struct RenderPipeline {
    pub raw: rt::RenderPipelineState,
    _samplers: Vec<Arc<Lease>>,
}

pub struct SamplerObject {
    pub raw: rt::SamplerState,
    _index: Lease,
}

/// A sampler's handle: equal descriptors answer one object.
pub type Sampler = Arc<SamplerObject>;

pub struct DepthStencil(pub rt::DepthStencilState);

/// The samplers written into live pipelines, each with its index; and those made as objects. The two never share an
/// index: a sampler object takes its index's elements from the pipelines that number it.
#[derive(Default)]
pub struct Samplers {
    /// By the two words that a shader's own state is in AIR.
    written: Vec<([u64; 2], Weak<Lease>)>,
    objects: Vec<(SamplerDescriptor, Weak<SamplerObject>)>,
}

/// The live entry of `table` for `state`; entries that nothing holds any more go.
fn known<K: PartialEq, T>(table: &mut Vec<(K, Weak<T>)>, state: &K) -> Option<Arc<T>> {
    table.retain(|(_, held)| held.strong_count() > 0);
    (table.iter())
        .find(|(of, _)| of == state)
        .and_then(|(_, held)| held.upgrade())
}

/// The indices of the samplers a pipeline numbers, each lease into `held`. The two stand-ins for a texture's plain reads
/// and writes take none.
fn number(shared: &Arc<Shared>, samplers: &[NumberedSampler], held: &mut Vec<Arc<Lease>>) -> Result<Vec<u32>, String> {
    let mut table = shared.samplers.lock().unwrap_or_else(PoisonError::into_inner);
    let mut index = |sampler: &NumberedSampler| {
        let NumberedSampler::Constexpr(state) = sampler else {
            return Ok(0);
        };
        let lease = match known(&mut table.written, state) {
            Some(lease) => lease,
            None => {
                let lease = Arc::new(shared.pool.sampler()?);
                table.written.push((*state, Arc::downgrade(&lease)));
                lease
            }
        };
        held.push(Arc::clone(&lease));
        Ok(lease.index())
    };
    samplers.iter().map(&mut index).collect()
}

/// Runs `make` with the call that numbers a pipeline's samplers, whose own refusal is the reason given where it refused.
fn numbered<T>(
    shared: &Arc<Shared>,
    make: impl FnOnce(&mut dyn FnMut(&[NumberedSampler]) -> Result<Vec<u32>, rt::Error>) -> Result<T, rt::Error>,
) -> Result<(T, Vec<Arc<Lease>>), String> {
    let (mut held, mut refused) = (Vec::new(), None);
    let made = make(&mut |samplers| {
        number(shared, samplers, &mut held).map_err(|why| {
            refused = Some(why);
            rt::Error::Refused(rt::Refusal::SamplerIds {
                numbered: samplers.len(),
                given: 0,
            })
        })
    });
    match made {
        Ok(made) => Ok((made, held)),
        Err(error) => Err(refused.unwrap_or_else(|| format!("{error:?}"))),
    }
}

/// The driver's compile belongs to the call that asked for the pipeline, as in Metal, not to its first draw: hence
/// `finish_pipeline`.
fn compute(shared: &Arc<Shared>, descriptor: &ComputePipelineDescriptor) -> Result<ComputePipeline, String> {
    let (raw, samplers) = numbered(shared, |ids| shared.device.new_compute_pipeline_state(descriptor, ids))
        .map_err(|why| format!("compute pipeline: {why}"))?;
    raw.finish_pipeline().map_err(failed("compute pipeline"))?;
    Ok(ComputePipeline {
        raw,
        _samplers: samplers,
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_pipeline_new(dev: *mut Device, f: *mut Function) -> *mut ComputePipeline {
    xm2v_compute_pipeline_new_with_linked(dev, f, std::ptr::null(), 0, std::ptr::null(), 0)
}

#[no_mangle]
pub extern "C" fn xm2v_compute_pipeline_new_with_linked(
    dev: *mut Device,
    f: *mut Function,
    linked_fns: *const *mut Function,
    linked_count: u32,
    private_fns: *const *mut Function,
    private_count: u32,
) -> *mut ComputePipeline {
    made(|| {
        let linked = (slice(linked_fns, linked_count as usize), slice(private_fns, private_count as usize));
        let kernel = get(f)?.stage(linked.0, linked.1)?;
        compute(&get(dev)?.0, &ComputePipelineDescriptor::new(StageSource::Function(kernel)))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_compute_pipeline_release(pso: *mut ComputePipeline) {
    release(pso);
}

#[no_mangle]
pub extern "C" fn xm2v_compute_pipeline_max_threads(pso: *const ComputePipeline) -> u64 {
    guard(0, || Ok(u64::from(get(pso)?.raw.max_total_threads_per_threadgroup())))
}

#[no_mangle]
pub extern "C" fn xm2v_compute_pipeline_thread_width(pso: *const ComputePipeline) -> u64 {
    guard(0, || Ok(u64::from(get(pso)?.raw.thread_execution_width())))
}

#[no_mangle]
pub extern "C" fn xm2v_compute_pipeline_static_tg_mem(pso: *const ComputePipeline) -> u64 {
    guard(0, || Ok(u64::from(get(pso)?.raw.static_threadgroup_memory_length())))
}

fn vertex_descriptor(d: &Xm2vRenderPipelineDesc) -> Result<Option<VertexDescriptor>, String> {
    let attributes = slice(d.vertex_attributes, d.vertex_attribute_count as usize);
    let layouts = slice(d.vertex_layouts, d.vertex_layout_count as usize);
    if attributes.is_empty() && layouts.is_empty() {
        return Ok(None);
    }
    let mut out = VertexDescriptor::new();
    for a in attributes {
        let format = raw_enum::<VertexFormat>(a.format, "VertexFormat")?;
        out.attributes.insert(a.index, VertexAttributeDescriptor::new(format, a.offset, a.buffer_index));
    }
    for l in layouts {
        let mut layout = VertexBufferLayoutDescriptor::new((!l.dynamic_stride).then_some(l.stride as u32));
        layout.step_function = raw_enum::<VertexStepFunction>(l.step_function, "VertexStepFunction")?;
        layout.step_rate = l.step_rate;
        out.layouts.insert(l.index, layout);
    }
    Ok(Some(out))
}

fn render_descriptor(d: &Xm2vRenderPipelineDesc) -> Result<RenderPipelineDescriptor, String> {
    let vertex = get(d.vertex_function)?.stage(
        slice(d.vertex_linked_functions, d.vertex_linked_function_count as usize),
        slice(d.vertex_private_linked_functions, d.vertex_private_linked_function_count as usize),
    )?;
    let mut out = RenderPipelineDescriptor::new(StageSource::Function(vertex));
    if !d.fragment_function.is_null() {
        let fragment = get(d.fragment_function)?.stage(
            slice(d.fragment_linked_functions, d.fragment_linked_function_count as usize),
            slice(d.fragment_private_linked_functions, d.fragment_private_linked_function_count as usize),
        )?;
        out.fragment = Some(StageSource::Function(fragment));
    }
    let count = (d.color_attachment_count as usize).min(d.color_attachments.len());
    for (slot, c) in out.color_attachments.iter_mut().zip(&d.color_attachments[..count]) {
        if c.pixel_format == 0 {
            continue;
        }
        let mut color = ColorAttachmentDescriptor::new(raw_enum::<PixelFormat>(c.pixel_format, "PixelFormat")?);
        color.blending_enabled = c.blending_enabled;
        if c.blending_enabled {
            color.rgb_blend_operation = raw_enum::<BlendOperation>(c.rgb_blend_op, "BlendOp")?;
            color.alpha_blend_operation = raw_enum::<BlendOperation>(c.alpha_blend_op, "BlendOp")?;
            color.source_rgb_blend_factor = raw_enum::<BlendFactor>(c.src_rgb_blend, "BlendFactor")?;
            color.destination_rgb_blend_factor = raw_enum::<BlendFactor>(c.dst_rgb_blend, "BlendFactor")?;
            color.source_alpha_blend_factor = raw_enum::<BlendFactor>(c.src_alpha_blend, "BlendFactor")?;
            color.destination_alpha_blend_factor = raw_enum::<BlendFactor>(c.dst_alpha_blend, "BlendFactor")?;
        }
        color.write_mask = raw_enum::<ColorWriteMask>(c.write_mask, "ColorWriteMask")?;
        *slot = Some(color);
    }
    if d.depth_attachment_pixel_format != 0 {
        out.depth_format = Some(raw_enum(d.depth_attachment_pixel_format, "DepthFormat")?);
    }
    if d.stencil_attachment_pixel_format != 0 {
        out.stencil_format = Some(raw_enum(d.stencil_attachment_pixel_format, "StencilFormat")?);
    }
    out.raster_sample_count = d.sample_count.max(1) as u32;
    out.alpha_to_coverage = d.alpha_to_coverage;
    out.alpha_to_one = d.alpha_to_one;
    out.rasterization_enabled = d.rasterization_enabled;
    out.input_primitive_topology =
        raw_enum::<PrimitiveTopologyClass>(d.input_primitive_topology, "PrimitiveTopologyClass")?;
    out.vertex_descriptor = vertex_descriptor(d)?;
    Ok(out)
}

/// The front end reads what is missing out of the reason, as the translator words it: `InvalidDescriptor(VertexAttribute
/// { attribute: 4 ...` and `InvalidDescriptor(ColorAttachment { index: 1 ...`.
#[no_mangle]
pub extern "C" fn xm2v_render_pipeline_new(
    dev: *mut Device,
    desc: *const Xm2vRenderPipelineDesc,
) -> *mut RenderPipeline {
    made(|| {
        let shared = &get(dev)?.0;
        let descriptor = render_descriptor(get(desc)?)?;
        let (raw, samplers) = numbered(shared, |ids| shared.device.new_render_pipeline_state(&descriptor, ids))
            .map_err(|why| format!("render pipeline: {why}"))?;
        raw.finish_pipeline().map_err(failed("render pipeline"))?;
        Ok(RenderPipeline {
            raw,
            _samplers: samplers,
        })
    })
}

#[no_mangle]
pub extern "C" fn xm2v_render_pipeline_release(pso: *mut RenderPipeline) {
    release(pso);
}

fn sampler_descriptor(d: &Xm2vSamplerDesc) -> Result<SamplerDescriptor, String> {
    // Metal's undeclared cubic filter, which the runtime would make and filter as nearest. Dock and CoreImage ask for it and end
    // where they get no sampler state (UniXNU's AdrenoMetal, whose answer this is): the nearest thing to it is linear.
    let filter = |raw: u64, which: &str| {
        raw_enum::<SamplerMinMagFilter>(raw, which).map(|filter| match filter {
            SamplerMinMagFilter::Cubic => SamplerMinMagFilter::Linear,
            filter => filter,
        })
    };
    let mut out = SamplerDescriptor::default();
    out.min_filter = filter(d.min_filter, "MinFilter")?;
    out.mag_filter = filter(d.mag_filter, "MagFilter")?;
    out.mip_filter = raw_enum::<SamplerMipFilter>(d.mip_filter, "MipFilter")?;
    out.s_address_mode = raw_enum::<SamplerAddressMode>(d.s_address_mode, "SAddressMode")?;
    out.t_address_mode = raw_enum::<SamplerAddressMode>(d.t_address_mode, "TAddressMode")?;
    out.r_address_mode = raw_enum::<SamplerAddressMode>(d.r_address_mode, "RAddressMode")?;
    out.max_anisotropy = d.max_anisotropy.max(1) as u32;
    out.compare_function = raw_enum::<CompareFunction>(d.compare_function, "CompareFunction")?;
    out.lod_min_clamp = d.lod_min_clamp;
    out.lod_max_clamp = d.lod_max_clamp;
    out.normalized_coordinates = d.normalized_coordinates;
    Ok(out)
}

#[no_mangle]
pub extern "C" fn xm2v_sampler_new(dev: *mut Device, desc: *const Xm2vSamplerDesc) -> *mut Sampler {
    made(|| {
        let shared = &get(dev)?.0;
        let descriptor = sampler_descriptor(get(desc)?).map_err(|why| format!("new_sampler_state: {why}"))?;
        let mut table = shared.samplers.lock().unwrap_or_else(PoisonError::into_inner);
        if let Some(sampler) = known(&mut table.objects, &descriptor) {
            return Ok(sampler);
        }
        let index = shared.pool.sampler()?;
        let raw = (shared.device.new_sampler_state(&descriptor, index.index())).map_err(failed("new_sampler_state"))?;
        let sampler = Arc::new(SamplerObject { raw, _index: index });
        table.objects.push((descriptor, Arc::downgrade(&sampler)));
        Ok(sampler)
    })
}

#[no_mangle]
pub extern "C" fn xm2v_sampler_release(s: *mut Sampler) {
    release(s);
}

#[no_mangle]
pub extern "C" fn xm2v_sampler_gpu_resource_id(s: *const Sampler) -> u64 {
    guard(0, || Ok(get(s)?.raw.gpu_resource_id().to_bits()))
}

fn stencil(s: &Xm2vStencilDesc) -> Result<StencilDescriptor, String> {
    let mut out = StencilDescriptor::default();
    if s.enabled {
        out.stencil_compare_function =
            raw_enum::<CompareFunction>(s.stencil_compare_function, "StencilCompareFunction")?;
        out.stencil_failure_operation = raw_enum::<StencilOperation>(s.stencil_failure_operation, "StencilFailureOp")?;
        out.depth_failure_operation = raw_enum::<StencilOperation>(s.depth_failure_operation, "DepthFailureOp")?;
        out.depth_stencil_pass_operation =
            raw_enum::<StencilOperation>(s.depth_stencil_pass_operation, "DepthStencilPassOp")?;
        out.read_mask = s.read_mask;
        out.write_mask = s.write_mask;
    }
    Ok(out)
}

#[no_mangle]
pub extern "C" fn xm2v_depth_stencil_new(dev: *mut Device, desc: *const Xm2vDepthStencilDesc) -> *mut DepthStencil {
    made(|| {
        let d = get(desc)?;
        let mut out = DepthStencilDescriptor::default();
        out.depth_compare_function = raw_enum::<CompareFunction>(d.depth_compare_function, "CompareFunction")?;
        out.depth_write_enabled = d.depth_write_enabled;
        out.front_face_stencil = stencil(&d.front_face_stencil)?;
        out.back_face_stencil = stencil(&d.back_face_stencil)?;
        Ok(DepthStencil(get(dev)?.0.device.new_depth_stencil_state(&out)))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_depth_stencil_release(ds: *mut DepthStencil) {
    release(ds);
}
