// SPDX-License-Identifier: GPL-2.0-or-later
//! The structs of `include/xnu_m2v.h`, as C lays them out.

use crate::buffer::Buffer;
use crate::library::Function;
use crate::texture::Texture;
use std::ffi::{c_char, c_void};

pub type Xm2vDeallocatorFn = extern "C" fn(*mut c_void, u64, *mut c_void);
pub type Xm2vSharedEventNotifyFn = extern "C" fn(*mut c_void, u64);

#[repr(C)]
pub struct Xm2vTextureDesc {
    pub texture_type: u64,
    pub pixel_format: u64,
    pub width: u64,
    pub height: u64,
    pub depth: u64,
    pub mipmap_level_count: u64,
    pub sample_count: u64,
    pub array_length: u64,
    pub resource_options: u64,
    pub usage: u64,
    /// `MTLTextureSwizzleChannels`: a byte each, red lowest
    pub swizzle: u32,
}

#[repr(C)]
pub struct Xm2vColorAttachmentDesc {
    pub pixel_format: u64,
    pub blending_enabled: bool,
    pub rgb_blend_op: u64,
    pub alpha_blend_op: u64,
    pub src_rgb_blend: u64,
    pub dst_rgb_blend: u64,
    pub src_alpha_blend: u64,
    pub dst_alpha_blend: u64,
    pub write_mask: u64,
}

#[repr(C)]
pub struct Xm2vVertexAttribute {
    pub index: u32,
    pub format: u64,
    pub offset: u32,
    pub buffer_index: u32,
}

#[repr(C)]
pub struct Xm2vVertexLayout {
    pub index: u32,
    pub stride: u64,
    pub step_function: u64,
    pub step_rate: u32,
    pub dynamic_stride: bool,
}

#[repr(C)]
pub struct Xm2vRenderPipelineDesc {
    pub vertex_function: *mut Function,
    pub fragment_function: *mut Function,
    pub color_attachment_count: u32,
    pub color_attachments: [Xm2vColorAttachmentDesc; 8],
    pub depth_attachment_pixel_format: u64,
    pub stencil_attachment_pixel_format: u64,
    pub sample_count: u64,
    pub alpha_to_coverage: bool,
    pub alpha_to_one: bool,
    pub rasterization_enabled: bool,
    pub input_primitive_topology: u64,
    pub vertex_linked_functions: *const *mut Function,
    pub vertex_linked_function_count: u32,
    pub vertex_private_linked_functions: *const *mut Function,
    pub vertex_private_linked_function_count: u32,
    pub fragment_linked_functions: *const *mut Function,
    pub fragment_linked_function_count: u32,
    pub fragment_private_linked_functions: *const *mut Function,
    pub fragment_private_linked_function_count: u32,
    pub vertex_attributes: *const Xm2vVertexAttribute,
    pub vertex_attribute_count: u32,
    pub vertex_layouts: *const Xm2vVertexLayout,
    pub vertex_layout_count: u32,
}

/// One attachment of a render pass: its texture, what it resolves into, and its actions.
#[repr(C)]
pub struct Xm2vRenderPassAttachment {
    pub texture: *mut Texture,
    pub level: u64,
    pub slice: u64,
    pub depth_plane: u64,
    pub resolve_texture: *mut Texture,
    pub resolve_level: u64,
    pub resolve_slice: u64,
    pub resolve_depth_plane: u64,
    pub load_action: u64,
    pub store_action: u64,
    pub store_action_options: u64,
}

#[repr(C)]
pub struct Xm2vRenderPassColorAttachment {
    pub at: Xm2vRenderPassAttachment,
    pub clear_r: f64,
    pub clear_g: f64,
    pub clear_b: f64,
    pub clear_a: f64,
}

#[repr(C)]
pub struct Xm2vRenderPassDesc {
    pub color_attachment_count: u32,
    pub color_attachments: [Xm2vRenderPassColorAttachment; 8],
    pub depth: Xm2vRenderPassAttachment,
    pub clear_depth: f64,
    pub depth_resolve_filter: u64,
    pub stencil: Xm2vRenderPassAttachment,
    pub clear_stencil: u32,
    pub stencil_resolve_filter: u64,
    pub visibility_result_buffer: *mut Buffer,
    pub render_target_array_length: u64,
    pub render_target_width: u64,
    pub render_target_height: u64,
    pub default_raster_sample_count: u64,
}

/// `MTLViewport`, as Metal lays it out.
#[repr(C)]
pub struct Xm2vViewport {
    pub x: f64,
    pub y: f64,
    pub w: f64,
    pub h: f64,
    pub znear: f64,
    pub zfar: f64,
}

/// `MTLScissorRect`, as Metal lays it out.
#[repr(C)]
pub struct Xm2vScissorRect {
    pub x: u64,
    pub y: u64,
    pub w: u64,
    pub h: u64,
}

#[repr(C)]
pub struct Xm2vSamplerDesc {
    pub min_filter: u64,
    pub mag_filter: u64,
    pub mip_filter: u64,
    pub s_address_mode: u64,
    pub t_address_mode: u64,
    pub r_address_mode: u64,
    pub max_anisotropy: u64,
    pub compare_function: u64,
    pub lod_min_clamp: f32,
    pub lod_max_clamp: f32,
    pub normalized_coordinates: bool,
}

#[repr(C)]
pub struct Xm2vStencilDesc {
    pub enabled: bool,
    pub stencil_compare_function: u64,
    pub stencil_failure_operation: u64,
    pub depth_failure_operation: u64,
    pub depth_stencil_pass_operation: u64,
    pub read_mask: u32,
    pub write_mask: u32,
}

#[repr(C)]
pub struct Xm2vDepthStencilDesc {
    pub depth_compare_function: u64,
    pub depth_write_enabled: bool,
    pub front_face_stencil: Xm2vStencilDesc,
    pub back_face_stencil: Xm2vStencilDesc,
}

#[repr(C)]
pub struct Xm2vConstant {
    pub data_type: u64,
    pub index: u32,
    pub name: *const c_char,
    pub bytes: *const c_void,
    pub length: usize,
}
