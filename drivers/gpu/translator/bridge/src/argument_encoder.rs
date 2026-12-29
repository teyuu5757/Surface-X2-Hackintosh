// SPDX-License-Identifier: GPL-2.0-or-later
//! `MTLArgumentEncoder`, which the runtime leaves to its consumer: the translator says where an
//! argument buffer holds each argument, and each argument is the word the runtime answers for it
//! (a buffer's address, a texture's or sampler's resource ID), as `docs/RESOURCE-ID.md` states.

use crate::buffer::Buffer;
use crate::library::Function;
use crate::pipeline::{ComputePipeline, RenderPipeline, Sampler};
use crate::support::{done, get, get_mut, guard, made, opt, release};
use crate::texture::Texture;
use metal2vulkan::bind::{ArgumentBufferLayout, ArgumentMember, ArgumentType};
use metal2vulkan::Budget;
use metal2vulkan_runtime as rt;
use std::ffi::c_void;
use std::ptr::NonNull;
use std::sync::Arc;

/// The bytes of every argument but a constant.
const WORD: u64 = 8;

pub struct ArgumentEncoder {
    layout: Arc<ArgumentBufferLayout>,
    target: Option<Target>,
}

/// The argument buffer, and where in it the arguments start.
struct Target {
    /// Held, so that `contents` stays valid.
    buffer: rt::Buffer,
    contents: NonNull<u8>,
    offset: u64,
}

// SAFETY: `contents` is the mapping of `buffer`, which lives as long; writes through it race only as Metal's do.
unsafe impl Send for ArgumentEncoder {}

/// The argument at `index` of `layout`: its offset, and the member it is one of. A member that is a struct held by value
/// spans several indices, its own layout naming each; of two members that hold an index, the later is meant.
fn argument(layout: &ArgumentBufferLayout, index: u32) -> Option<(u64, &ArgumentMember)> {
    layout.members.iter().rev().find_map(|member| {
        let past = index.checked_sub(member.id)?;
        let span = member.ids_per_element.max(1);
        let (element, inside) = (past / span, past % span);
        if element >= member.count {
            return None;
        }
        let at = member.offset + u64::from(element) * member.stride;
        match (&member.ty, &member.layout) {
            (ArgumentType::Struct, Some(of)) => argument(of, inside).map(|(within, inner)| (at + within, inner)),
            _ => Some((at, member)),
        }
    })
}

impl ArgumentEncoder {
    fn aim(&mut self, buffer: Option<&Buffer>, start: u64, element: u64) -> Result<(), String> {
        let Some(buffer) = buffer else {
            self.target = None;
            return Ok(());
        };
        let contents = buffer.raw.contents().ok_or("a Private buffer takes no arguments from the CPU")?;
        let (size, length) = (self.layout.encoded_length, buffer.raw.length());
        let offset = (element.checked_mul(size)).and_then(|past| past.checked_add(start));
        let offset = offset
            .filter(|offset| offset.checked_add(size).is_some_and(|end| end <= length))
            .ok_or_else(|| {
                format!("{size} bytes of arguments, element {element} from {start}, pass a buffer of {length} bytes")
            })?;
        self.target = Some(Target {
            buffer: buffer.raw.clone(),
            contents,
            offset,
        });
        Ok(())
    }

    /// Writes `word` as the argument at `index`, which is of type `ty`. At an index the layout does not have it goes to
    /// the arguments' first bytes, as Metal without its validation layer writes it.
    fn write(&self, index: u32, ty: ArgumentType, word: u64) -> Result<(), String> {
        let target = self.target.as_ref().ok_or("no argument buffer is set")?;
        let at = match argument(&self.layout, index) {
            Some((at, member)) if member.ty == ty => at,
            Some((_, member)) => return Err(format!("the argument is a {:?}, not a {ty:?}", member.ty)),
            None => 0,
        };
        let at = target.offset + at;
        if at + WORD > target.buffer.length() {
            return Err("the argument passes the buffer's end".to_string());
        }
        let word = word.to_le_bytes();
        // SAFETY: the eight bytes lie inside the buffer, which the CPU reaches at `contents`.
        unsafe { std::ptr::copy_nonoverlapping(word.as_ptr(), target.contents.as_ptr().add(at as usize), word.len()) };
        Ok(())
    }
}

#[no_mangle]
pub extern "C" fn xm2v_function_new_argument_encoder(f: *mut Function, buffer_index: u32) -> *mut ArgumentEncoder {
    made(|| {
        let descriptor = &get(f)?.descriptor;
        let layout = (descriptor.function)
            .argument_buffer_layout(buffer_index, &descriptor.constants, &Budget::standard())
            .map_err(|error| format!("new_argument_encoder({buffer_index}): {error:?}"))?;
        Ok(ArgumentEncoder {
            layout: Arc::new(layout),
            target: None,
        })
    })
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_release(enc: *mut ArgumentEncoder) {
    release(enc);
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_encoded_length(enc: *const ArgumentEncoder) -> u64 {
    guard(0, || Ok(get(enc)?.layout.encoded_length))
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_alignment(enc: *const ArgumentEncoder) -> u64 {
    guard(1, || Ok(get(enc)?.layout.alignment))
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_set_argument_buffer(
    enc: *mut ArgumentEncoder,
    buf: *mut Buffer,
    offset: u64,
) -> bool {
    done(|| (get_mut(enc)?.aim(opt(buf)?, offset, 0)).map_err(|why| format!("set_argument_buffer: {why}")))
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_set_argument_buffer_array_element(
    enc: *mut ArgumentEncoder,
    buf: *mut Buffer,
    start_offset: u64,
    array_element: u64,
) -> bool {
    done(|| {
        (get_mut(enc)?.aim(opt(buf)?, start_offset, array_element))
            .map_err(|why| format!("set_argument_buffer_array_element: {why}"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_set_buffer(
    enc: *const ArgumentEncoder,
    buf: *mut Buffer,
    offset: u64,
    index: u32,
) -> bool {
    done(|| {
        let word = match opt(buf)? {
            None => 0,
            Some(buffer) if offset >= buffer.raw.length() => {
                return Err(format!("arg_enc set_buffer({index}): offset {offset} passes the buffer"));
            }
            Some(buffer) => buffer.raw.gpu_address() + offset,
        };
        (get(enc)?.write(index, ArgumentType::Buffer, word)).map_err(|why| format!("arg_enc set_buffer({index}): {why}"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_set_texture(
    enc: *const ArgumentEncoder,
    tex: *mut Texture,
    index: u32,
) -> bool {
    done(|| {
        let word = opt(tex)?.map_or(0, |texture| texture.raw.gpu_resource_id().to_bits());
        (get(enc)?.write(index, ArgumentType::Texture, word))
            .map_err(|why| format!("arg_enc set_texture({index}): {why}"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_set_sampler(
    enc: *const ArgumentEncoder,
    samp: *mut Sampler,
    index: u32,
) -> bool {
    done(|| {
        let word = opt(samp)?.map_or(0, |sampler| sampler.raw.gpu_resource_id().to_bits());
        (get(enc)?.write(index, ArgumentType::Sampler, word))
            .map_err(|why| format!("arg_enc set_sampler({index}): {why}"))
    })
}

/// A state's resource ID is 0 unless it was made for indirect command buffers, which no pipeline of this interface is.
#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_set_compute_pipeline(
    enc: *const ArgumentEncoder,
    pso: *mut ComputePipeline,
    index: u32,
) -> bool {
    done(|| {
        opt(pso)?;
        (get(enc)?.write(index, ArgumentType::ComputePipelineState, 0))
            .map_err(|why| format!("arg_enc set_compute_pipeline({index}): {why}"))
    })
}

/// As [`xm2v_argument_encoder_set_compute_pipeline`].
#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_set_render_pipeline(
    enc: *const ArgumentEncoder,
    pso: *mut RenderPipeline,
    index: u32,
) -> bool {
    done(|| {
        opt(pso)?;
        (get(enc)?.write(index, ArgumentType::RenderPipelineState, 0))
            .map_err(|why| format!("arg_enc set_render_pipeline({index}): {why}"))
    })
}

/// `constantDataAtIndex:`: where the argument at `index` lies; the arguments' start for an index the layout lacks.
#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_constant_data(enc: *const ArgumentEncoder, index: u32) -> *mut c_void {
    guard(std::ptr::null_mut(), || {
        let encoder = get(enc)?;
        let target = (encoder.target.as_ref()).ok_or("arg_enc constant_data: no argument buffer is set")?;
        let at = target.offset + argument(&encoder.layout, index).map_or(0, |(at, _)| at);
        // SAFETY: the layout's arguments lie inside the buffer from `offset` on (`aim`).
        Ok(unsafe { target.contents.as_ptr().add(at as usize) }.cast())
    })
}

#[no_mangle]
pub extern "C" fn xm2v_argument_encoder_new_nested(enc: *const ArgumentEncoder, index: u32) -> *mut ArgumentEncoder {
    made(|| {
        let layout = argument(&get(enc)?.layout, index)
            .filter(|(_, member)| member.ty == ArgumentType::Buffer)
            .and_then(|(_, member)| member.layout.clone())
            .ok_or_else(|| format!("arg_enc new_nested({index}): the argument points to no argument buffer"))?;
        Ok(ArgumentEncoder {
            layout,
            target: None,
        })
    })
}
