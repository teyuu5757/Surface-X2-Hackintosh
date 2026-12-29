// SPDX-License-Identifier: GPL-2.0-or-later
//! C ABI bridge over `metal2vulkan` and `metal2vulkan-runtime` for the Objective-C Metal front end
//! (`include/xnu_m2v.h`).
//!
//! The runtime is the Metal API on Vulkan, but leaves to its consumer what Metal's device does
//! behind the scenes, and that is what this crate adds:
//!
//! - which memory a buffer lies in, and which index a texture or sampler has in the shaders'
//!   tables ([`reclaim`]), each kept back after a release until no command buffer can name it;
//! - argument encoders ([`argument_encoder`]), over the translator's layouts;
//! - waits with a time limit, and events signalled as a command buffer is scheduled ([`commands`]).
//!
//! Every function returns a null handle, `false` or 0 where it fails, and leaves the reason for
//! `xm2v_last_error` on the calling thread. No panic crosses into C ([`support::guard`]).

// The C side states each pointer's contract in the header; repeating it on every function would
// say nothing more.
#![allow(clippy::missing_safety_doc, clippy::not_unsafe_ptr_arg_deref)]

mod abi;
mod argument_encoder;
mod blit;
mod buffer;
mod commands;
mod compute;
mod device;
mod library;
mod pipeline;
mod reclaim;
mod render;
mod support;
mod texture;
