// SPDX-License-Identifier: GPL-2.0-or-later
//! Queues, command buffers, events and fences.

use crate::abi::Xm2vSharedEventNotifyFn;
use crate::device::{Device, Shared};
use crate::reclaim::Ticket;
use crate::support::{copy_str, done, failed, get, guard, made, release};
use metal2vulkan_runtime as rt;
use std::ffi::{c_char, c_void};
use std::sync::{Arc, Condvar, Mutex, MutexGuard, PoisonError};
use std::time::Duration;

pub struct Queue {
    raw: rt::CommandQueue,
    shared: Arc<Shared>,
}

pub struct CommandBuffer {
    pub raw: rt::CommandBuffer,
    queue: rt::CommandQueue,
    shared: Arc<Shared>,
    end: Arc<End>,
}

/// What waits for a command buffer's end: the runtime runs its completed handler, or drops it with a command buffer that
/// was never committed.
#[derive(Default)]
struct End {
    /// Its number among the command buffers that may name an index or a range, from its first encoder on.
    ticket: Mutex<Option<Ticket>>,
    reached: Mutex<bool>,
    changed: Condvar,
}

fn lock<T>(mutex: &Mutex<T>) -> MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(PoisonError::into_inner)
}

impl End {
    fn reach(&self) {
        drop(lock(&self.ticket).take());
        *lock(&self.reached) = true;
        self.changed.notify_all();
    }

    fn wait(&self, limit: Duration) {
        let reached = self.changed.wait_timeout_while(lock(&self.reached), limit, |reached| !*reached);
        drop(reached.unwrap_or_else(PoisonError::into_inner));
    }
}

impl CommandBuffer {
    /// Called before an encoder is made of it: what is released from now on may be named by its commands.
    pub fn encodes(&self) {
        lock(&self.end.ticket).get_or_insert_with(|| self.shared.pool.begin());
    }
}

#[no_mangle]
pub extern "C" fn xm2v_queue_new(dev: *mut Device) -> *mut Queue {
    made(|| {
        let shared = &get(dev)?.0;
        // Metal's own count for `newCommandQueue`.
        let raw = shared.device.new_command_queue(64).map_err(failed("new_command_queue"))?;
        Ok(Queue {
            raw,
            shared: Arc::clone(shared),
        })
    })
}

#[no_mangle]
pub extern "C" fn xm2v_queue_release(q: *mut Queue) {
    release(q);
}

#[no_mangle]
pub extern "C" fn xm2v_command_buffer_new(q: *mut Queue) -> *mut CommandBuffer {
    made(|| {
        let queue = get(q)?;
        let raw = queue.raw.command_buffer().map_err(failed("command_buffer"))?;
        let end = Arc::new(End::default());
        let handler = Arc::clone(&end);
        raw.add_completed_handler(move |_| handler.reach()).map_err(failed("command_buffer"))?;
        Ok(CommandBuffer {
            raw,
            queue: queue.raw.clone(),
            shared: Arc::clone(&queue.shared),
            end,
        })
    })
}

#[no_mangle]
pub extern "C" fn xm2v_command_buffer_release(cb: *mut CommandBuffer) {
    release(cb);
}

#[no_mangle]
pub extern "C" fn xm2v_command_buffer_commit(cb: *mut CommandBuffer) -> bool {
    done(|| get(cb)?.raw.commit().map_err(failed("commit")))
}

/// Whether the command buffer completed, waiting for its end; at most `timeout_ms`, where that is not 0.
#[no_mangle]
pub extern "C" fn xm2v_command_buffer_wait_until_completed(cb: *mut CommandBuffer, timeout_ms: u64) -> bool {
    guard(false, || {
        let command_buffer = get(cb)?;
        if timeout_ms == 0 {
            (command_buffer.raw.wait_until_completed()).map_err(failed("wait_until_completed"))?;
        } else {
            // The runtime may hold committed work back until somebody waits for it.
            command_buffer.queue.send_now(&command_buffer.raw);
            command_buffer.end.wait(Duration::from_millis(timeout_ms));
        }
        Ok(command_buffer.raw.status() == rt::CommandBufferStatus::Completed)
    })
}

#[no_mangle]
pub extern "C" fn xm2v_command_buffer_status(cb: *const CommandBuffer) -> u32 {
    guard(5, || {
        Ok(match get(cb)?.raw.status() {
            rt::CommandBufferStatus::NotEnqueued => 0,
            rt::CommandBufferStatus::Enqueued => 1,
            rt::CommandBufferStatus::Committed => 2,
            rt::CommandBufferStatus::Scheduled => 3,
            rt::CommandBufferStatus::Completed => 4,
            rt::CommandBufferStatus::Error => 5,
        })
    })
}

/// The command buffer's own error, and what lost the device where that is it. The front end looks for `DeviceLost`.
#[no_mangle]
pub extern "C" fn xm2v_command_buffer_error(cb: *const CommandBuffer, out: *mut c_char, size: usize) -> usize {
    guard(0, || {
        let command_buffer = get(cb)?;
        let Some(error) = command_buffer.raw.error() else {
            return Ok(0);
        };
        let text = match command_buffer.shared.loss() {
            Some(loss) => format!("{error:?}: {} answered {:?}", loss.call, loss.result),
            None => format!("{error:?}"),
        };
        Ok(copy_str(&text, out, size))
    })
}

/* ---- Events ---- */

pub struct Event(rt::Event);
pub struct SharedEvent(rt::SharedEvent);
pub struct SharedEventHandle(rt::SharedEventHandle);
pub struct Fence(pub rt::Fence);

fn signal(cb: *mut CommandBuffer, event: &rt::Event, value: u64, call: &str) -> Result<(), String> {
    get(cb)?.raw.encode_signal_event(event, value).map_err(failed(call))
}

fn wait(cb: *mut CommandBuffer, event: &rt::Event, value: u64, call: &str) -> Result<(), String> {
    get(cb)?.raw.encode_wait_for_event(event, value).map_err(failed(call))
}

#[no_mangle]
pub extern "C" fn xm2v_command_buffer_encode_signal_event(cb: *mut CommandBuffer, ev: *mut Event, value: u64) -> bool {
    done(|| signal(cb, &get(ev)?.0, value, "encode_signal_event"))
}

/// Only the GPU sees an event that is not shared, and it runs what waits for one after this command buffer's commands
/// either way: signalled at the end of the commands so far, as any other.
#[no_mangle]
pub extern "C" fn xm2v_command_buffer_encode_signal_event_scheduled(
    cb: *mut CommandBuffer,
    ev: *mut Event,
    value: u64,
) -> bool {
    done(|| signal(cb, &get(ev)?.0, value, "encode_signal_event_scheduled"))
}

#[no_mangle]
pub extern "C" fn xm2v_command_buffer_encode_wait_event(cb: *mut CommandBuffer, ev: *mut Event, value: u64) -> bool {
    done(|| wait(cb, &get(ev)?.0, value, "encode_wait_for_event"))
}

#[no_mangle]
pub extern "C" fn xm2v_command_buffer_encode_signal_shared_event(
    cb: *mut CommandBuffer,
    ev: *mut SharedEvent,
    value: u64,
) -> bool {
    done(|| signal(cb, get(ev)?.0.as_event(), value, "encode_signal_shared_event"))
}

/// Signals the event from the CPU as the command buffer is scheduled, ahead of its commands' end.
#[no_mangle]
pub extern "C" fn xm2v_command_buffer_encode_signal_shared_event_scheduled(
    cb: *mut CommandBuffer,
    ev: *mut SharedEvent,
    value: u64,
) -> bool {
    done(|| {
        let event = get(ev)?.0.clone();
        (get(cb)?.raw.add_scheduled_handler(move |_| event.set_signaled_value(value)))
            .map_err(failed("encode_signal_shared_event_scheduled"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_command_buffer_encode_wait_shared_event(
    cb: *mut CommandBuffer,
    ev: *mut SharedEvent,
    value: u64,
) -> bool {
    done(|| wait(cb, get(ev)?.0.as_event(), value, "encode_wait_shared_event"))
}

#[no_mangle]
pub extern "C" fn xm2v_event_new(dev: *mut Device) -> *mut Event {
    made(|| get(dev)?.0.device.new_event().map(Event).map_err(failed("new_event")))
}

#[no_mangle]
pub extern "C" fn xm2v_event_release(ev: *mut Event) {
    release(ev);
}

#[no_mangle]
pub extern "C" fn xm2v_shared_event_new(dev: *mut Device) -> *mut SharedEvent {
    made(|| get(dev)?.0.device.new_shared_event().map(SharedEvent).map_err(failed("new_shared_event")))
}

#[no_mangle]
pub extern "C" fn xm2v_shared_event_new_with_handle(
    dev: *mut Device,
    handle: *const SharedEventHandle,
) -> *mut SharedEvent {
    made(|| {
        (get(dev)?.0.device.new_shared_event_with_handle(&get(handle)?.0))
            .map(SharedEvent)
            .map_err(failed("new_shared_event_with_handle"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_shared_event_release(ev: *mut SharedEvent) {
    release(ev);
}

#[no_mangle]
pub extern "C" fn xm2v_shared_event_signaled_value(ev: *const SharedEvent) -> u64 {
    guard(0, || Ok(get(ev)?.0.signaled_value()))
}

#[no_mangle]
pub extern "C" fn xm2v_shared_event_set_signaled_value(ev: *const SharedEvent, value: u64) {
    guard((), || {
        get(ev)?.0.set_signaled_value(value);
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn xm2v_shared_event_wait_until(ev: *const SharedEvent, value: u64, timeout_ms: u64) -> bool {
    guard(false, || {
        let limit = match timeout_ms {
            u64::MAX => Duration::MAX,
            limit => Duration::from_millis(limit),
        };
        get(ev)?.0.wait_until_signaled_value(value, limit).map_err(failed("wait_until_signaled_value"))
    })
}

/// `notifyListener:atValue:block:`: `cb` runs once, on a thread of the runtime's, when the event reaches `value`.
#[no_mangle]
pub extern "C" fn xm2v_shared_event_notify(
    ev: *const SharedEvent,
    value: u64,
    cb: Option<Xm2vSharedEventNotifyFn>,
    ctx: *mut c_void,
) -> bool {
    done(|| {
        let notify = cb.ok_or("null notify callback")?;
        let context = ctx as usize;
        (get(ev)?.0)
            .notify_listener(value, move |reached| notify(context as *mut c_void, reached))
            .map_err(failed("notify_listener"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_shared_event_new_handle(ev: *const SharedEvent) -> *mut SharedEventHandle {
    made(|| Ok(SharedEventHandle(get(ev)?.0.new_shared_event_handle())))
}

#[no_mangle]
pub extern "C" fn xm2v_shared_event_handle_release(h: *mut SharedEventHandle) {
    release(h);
}

#[no_mangle]
pub extern "C" fn xm2v_fence_new(dev: *mut Device) -> *mut Fence {
    made(|| Ok(Fence(get(dev)?.0.device.new_fence())))
}

#[no_mangle]
pub extern "C" fn xm2v_fence_release(f: *mut Fence) {
    release(f);
}
