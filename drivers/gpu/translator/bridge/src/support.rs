// SPDX-License-Identifier: GPL-2.0-or-later
//! Handles, errors and raw values at the C boundary.

use std::cell::RefCell;
use std::ffi::{c_char, CStr};
use std::fmt::Debug;
use std::sync::OnceLock;

thread_local! {
    static LAST_ERR: RefCell<Vec<u8>> = const { RefCell::new(Vec::new()) };
}

/// Whether every failed call is printed on stderr (`XNU_CPU_METAL_TRACE`).
fn trace_errors() -> bool {
    static ON: OnceLock<bool> = OnceLock::new();
    *ON.get_or_init(|| std::env::var_os("XNU_CPU_METAL_TRACE").is_some())
}

/// A line on stderr. A failed write is left at that: `eprintln!` panics on one, and the host process may have no
/// stderr to write to (a sandboxed service), where a panic's unwind ends an arm64e process.
pub fn stderr_line(line: &str) {
    use std::io::Write;
    let _ = writeln!(std::io::stderr().lock(), "{line}");
}

fn set_error(why: &str) {
    if trace_errors() {
        stderr_line(&format!("xm2v: {why}"));
    }
    LAST_ERR.with(|last| {
        let mut last = last.borrow_mut();
        last.clear();
        last.extend(why.bytes().filter(|&b| b != 0));
        last.push(0);
    });
}

#[no_mangle]
pub extern "C" fn xm2v_last_error() -> *const c_char {
    LAST_ERR.with(|last| {
        let last = last.borrow();
        match last.is_empty() {
            true => c"".as_ptr(),
            false => last.as_ptr().cast(),
        }
    })
}

/// Runs `body`; an error or a panic leaves its reason for [`xm2v_last_error`] and answers `fallback`.
pub fn guard<T>(fallback: T, body: impl FnOnce() -> Result<T, String>) -> T {
    let why = match std::panic::catch_unwind(std::panic::AssertUnwindSafe(body)) {
        Ok(Ok(value)) => return value,
        Ok(Err(why)) => why,
        Err(payload) => {
            let why = (payload.downcast_ref::<String>().map(String::as_str))
                .or_else(|| payload.downcast_ref::<&str>().copied())
                .unwrap_or("unknown panic");
            format!("panic: {why}")
        }
    };
    set_error(&why);
    fallback
}

/// [`guard`] for a call that answers whether it worked.
pub fn done(body: impl FnOnce() -> Result<(), String>) -> bool {
    guard(false, || body().map(|()| true))
}

/// [`guard`] for a call that makes a handle.
pub fn made<T>(body: impl FnOnce() -> Result<T, String>) -> *mut T {
    guard(std::ptr::null_mut(), || Ok(Box::into_raw(Box::new(body()?))))
}

/// What a failed call of the library is reported as.
pub fn failed<E: Debug>(what: &str) -> impl FnOnce(E) -> String + '_ {
    move |error| format!("{what}: {error:?}")
}

/// The object of a handle.
pub fn get<'a, T>(handle: *const T) -> Result<&'a T, String> {
    // SAFETY: a handle comes from `made` and lives until its release, by the header's contract.
    unsafe { handle.as_ref() }.ok_or_else(|| "null handle".to_string())
}

pub fn get_mut<'a, T>(handle: *mut T) -> Result<&'a mut T, String> {
    // SAFETY: as `get`; one thread at a time uses an encoder, by Metal's rule.
    unsafe { handle.as_mut() }.ok_or_else(|| "null handle".to_string())
}

/// The object of a handle that may be null: Metal's nil.
pub fn opt<'a, T>(handle: *const T) -> Result<Option<&'a T>, String> {
    // SAFETY: as `get`.
    Ok(unsafe { handle.as_ref() })
}

/// The object of a handle the call ends.
pub fn take<T>(handle: *mut T) -> Result<T, String> {
    match handle.is_null() {
        true => Err("null handle".to_string()),
        // SAFETY: from `made`, and ended once.
        false => Ok(*unsafe { Box::from_raw(handle) }),
    }
}

pub fn release<T>(handle: *mut T) {
    // A deallocator or a driver runs in here: its panic stops at the boundary too.
    guard((), || {
        if !handle.is_null() {
            drop(take(handle)?);
        }
        Ok(())
    })
}

/// The `count` values at `values`; none where the pointer is null.
pub fn slice<'a, T>(values: *const T, count: usize) -> &'a [T] {
    match values.is_null() || count == 0 {
        true => &[],
        // SAFETY: the caller gives `count` values, by the header's contract.
        false => unsafe { std::slice::from_raw_parts(values, count) },
    }
}

/// `text` into the `size` bytes at `out`, cut to fit and ended with a zero; the bytes the whole text has.
pub fn copy_str(text: &str, out: *mut c_char, size: usize) -> usize {
    if !out.is_null() && size > 0 {
        let n = text.len().min(size - 1);
        // SAFETY: the caller's buffer holds `size` bytes.
        unsafe {
            std::ptr::copy_nonoverlapping(text.as_ptr(), out.cast::<u8>(), n);
            *out.add(n) = 0;
        }
    }
    text.len()
}

/// The string at `text`, where there is one that is not empty.
pub fn string(text: *const c_char) -> Option<String> {
    if text.is_null() {
        return None;
    }
    // SAFETY: a C string, by the header's contract.
    let text = unsafe { CStr::from_ptr(text) }.to_string_lossy().into_owned();
    (!text.is_empty()).then_some(text)
}

/// One of Metal's raw enumeration values, through the translator's own checked conversion.
pub fn raw_enum<T: TryFrom<u32>>(value: u64, what: &str) -> Result<T, String> {
    (u32::try_from(value).ok())
        .and_then(|value| T::try_from(value).ok())
        .ok_or_else(|| format!("invalid {what}: {value}"))
}

/// A count, size or index of Metal's 64 bits in the runtime's 32.
pub fn narrow(value: u64) -> Result<u32, String> {
    u32::try_from(value).map_err(|_| format!("{value} is past 32 bits"))
}

pub fn narrow3(x: u64, y: u64, z: u64) -> Result<[u32; 3], String> {
    Ok([narrow(x)?, narrow(y)?, narrow(z)?])
}
