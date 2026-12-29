// SPDX-License-Identifier: GPL-2.0-or-later
//! What the runtime leaves to its consumer to number and to place: the indices of textures and
//! samplers in the shaders' tables, and the small buffers' ranges of a shared block of memory.
//!
//! A released one may still be named by a command buffer that is being encoded or runs, and the
//! runtime takes an index or a range again at once where it is asked to. So a released one is
//! held back until every command buffer that could name it has ended: each command buffer takes a
//! number at its first encoder ([`Pool::begin`]), a release is stamped with the next number, and
//! what was stamped is free once no lower number is out. That costs a lock per command buffer and
//! per release, and nothing per draw; the price is that a command buffer that is encoded and then
//! never committed nor released holds back everything released after it.

use metal2vulkan_runtime as rt;
use std::collections::{BTreeMap, VecDeque};
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};

/// A buffer up to this length shares a block; a longer one has a block of its own, which the
/// runtime gives in steps of 64 KiB and itself holds back until no command buffer uses it.
pub const SMALL_BUFFER: u64 = 32 << 10;
/// The length of a shared block.
const CHUNK: u32 = 64 << 10;
/// Every small buffer starts and ends at a multiple of this: Metal's rule for a buffer in a heap,
/// which holds for each use a buffer has, texture buffers included.
const STEP: u32 = 256;

/// A share of something that is limited, held until every use of it has ended.
#[derive(Clone, Copy)]
enum Share {
    Texture(u32),
    Sampler(u32),
    Range { chunk: u64, start: u32, length: u32 },
}

/// Gives its share back as it drops.
pub struct Lease {
    pool: Arc<Pool>,
    share: Share,
}

impl Lease {
    /// The index of a texture's or sampler's lease.
    pub fn index(&self) -> u32 {
        match self.share {
            Share::Texture(index) | Share::Sampler(index) => index,
            Share::Range { start, .. } => start,
        }
    }
}

impl Drop for Lease {
    fn drop(&mut self) {
        self.pool.give_back(self.share);
    }
}

/// The indices of one class that nothing holds: those given back, and those never given out.
struct Indices {
    back: Vec<u32>,
    unused: std::ops::Range<u32>,
}

impl Indices {
    fn of(class: rt::IndexClass) -> Indices {
        Indices {
            back: Vec::new(),
            unused: class.range(),
        }
    }

    fn take(&mut self) -> Option<u32> {
        self.back.pop().or_else(|| self.unused.next())
    }
}

/// A block that small buffers share.
struct Chunk {
    block: rt::Block,
    class: rt::MemoryClass,
    /// The free ranges, (start, length), in order; no two touch.
    free: Vec<(u32, u32)>,
}

impl Chunk {
    fn take(&mut self, length: u32) -> Option<u32> {
        let at = self.free.iter().position(|&(_, room)| room >= length)?;
        let (start, room) = self.free[at];
        match room == length {
            true => drop(self.free.remove(at)),
            false => self.free[at] = (start + length, room - length),
        }
        Some(start)
    }

    fn give_back(&mut self, start: u32, length: u32) {
        let at = self.free.partition_point(|&(other, _)| other < start);
        self.free.insert(at, (start, length));
        if (self.free.get(at + 1)).is_some_and(|&(next, _)| start + length == next) {
            self.free[at].1 += self.free.remove(at + 1).1;
        }
        if at > 0 && self.free[at - 1].0 + self.free[at - 1].1 == start {
            self.free[at - 1].1 += self.free.remove(at).1;
        }
    }

    fn is_empty(&self) -> bool {
        self.free == [(0, CHUNK)]
    }
}

struct State {
    /// The number the next command buffer takes, and the stamp of a release made now.
    next: u64,
    /// The numbers of the command buffers that have not ended, in order.
    live: Vec<u64>,
    /// What was released while a command buffer lived, with its stamp, in order.
    held: VecDeque<(u64, Share)>,
    textures: Indices,
    samplers: Indices,
    chunks: BTreeMap<u64, Chunk>,
    next_chunk: u64,
}

/// The device's indices and shared blocks. It holds no handle of the device, so a lease a
/// completion handler drops never ends the device.
pub struct Pool {
    state: Mutex<State>,
}

impl Pool {
    pub fn new() -> Arc<Pool> {
        Arc::new(Pool {
            state: Mutex::new(State {
                next: 0,
                live: Vec::new(),
                held: VecDeque::new(),
                textures: Indices::of(rt::IndexClass::Texture),
                samplers: Indices::of(rt::IndexClass::Sampler),
                chunks: BTreeMap::new(),
                next_chunk: 0,
            }),
        })
    }

    fn lock(&self) -> MutexGuard<'_, State> {
        self.state.lock().unwrap_or_else(PoisonError::into_inner)
    }

    fn lease(self: &Arc<Pool>, share: Share) -> Lease {
        Lease {
            pool: Arc::clone(self),
            share,
        }
    }

    pub fn texture(self: &Arc<Pool>) -> Result<Lease, String> {
        let index = self.lock().textures.take();
        let index = index.ok_or("no texture index is free: 65,535 textures are in use")?;
        Ok(self.lease(Share::Texture(index)))
    }

    pub fn sampler(self: &Arc<Pool>) -> Result<Lease, String> {
        let index = self.lock().samplers.take();
        let index = index.ok_or("no sampler index is free: 3,999 samplers are in use")?;
        Ok(self.lease(Share::Sampler(index)))
    }

    /// `length` bytes, at most [`SMALL_BUFFER`], of a block that small buffers of `class` share.
    pub fn range(
        self: &Arc<Pool>,
        device: &rt::Device,
        class: rt::MemoryClass,
        length: u64,
    ) -> Result<(Lease, rt::BlockId, u64), String> {
        let length = (length as u32).next_multiple_of(STEP);
        let placed = |chunk, state: &mut State| {
            let of: &mut Chunk = state.chunks.get_mut(&chunk)?;
            let start = of.take(length)?;
            let share = Share::Range {
                chunk,
                start,
                length,
            };
            Some((share, of.block.id, u64::from(start)))
        };
        let found = {
            let mut state = self.lock();
            let holds = |chunk: &Chunk| {
                chunk.class == class && chunk.free.iter().any(|&(_, room)| room >= length)
            };
            let chunk = (state.chunks.iter()).find_map(|(&number, chunk)| holds(chunk).then_some(number));
            chunk.and_then(|chunk| placed(chunk, &mut state))
        };
        let (share, block, start) = match found {
            Some(found) => found,
            None => {
                // Off the lock: the runtime may allocate memory in here.
                let block = (device.take_buffer_block(class, u64::from(CHUNK)))
                    .map_err(crate::support::failed("a block for small buffers"))?;
                let mut state = self.lock();
                let number = state.next_chunk;
                state.next_chunk += 1;
                let free = vec![(0, CHUNK)];
                state.chunks.insert(number, Chunk { block, class, free });
                placed(number, &mut state).ok_or("a new block has no room")?
            }
        };
        Ok((self.lease(share), block, start))
    }

    fn give_back(&self, share: Share) {
        let mut state = self.lock();
        let emptied = match state.live.is_empty() {
            true => state.take_back(share),
            false => {
                let stamp = state.next;
                state.held.push_back((stamp, share));
                None
            }
        };
        // The runtime takes a lock of its own as a block goes.
        drop(state);
        drop(emptied);
    }

    /// The number of a command buffer that opens its first encoder.
    pub fn begin(self: &Arc<Pool>) -> Ticket {
        let mut state = self.lock();
        let number = state.next;
        state.next += 1;
        state.live.push(number);
        Ticket {
            pool: Arc::clone(self),
            number,
        }
    }

    fn end(&self, number: u64) {
        let mut state = self.lock();
        if let Ok(at) = state.live.binary_search(&number) {
            state.live.remove(at);
        }
        let oldest = state.live.first().copied().unwrap_or(u64::MAX);
        let mut emptied = Vec::new();
        while (state.held.front()).is_some_and(|&(stamp, _)| stamp <= oldest) {
            if let Some((_, share)) = state.held.pop_front() {
                emptied.extend(state.take_back(share));
            }
        }
        drop(state);
        drop(emptied);
    }
}

impl State {
    /// Makes a share free; the block to give back to the runtime where it was the last of one that
    /// another empty one stands beside.
    fn take_back(&mut self, share: Share) -> Option<rt::Block> {
        match share {
            Share::Texture(index) => self.textures.back.push(index),
            Share::Sampler(index) => self.samplers.back.push(index),
            Share::Range {
                chunk,
                start,
                length,
            } => {
                let of = self.chunks.get_mut(&chunk)?;
                of.give_back(start, length);
                let class = of.class;
                let spare = |(&number, other): (&u64, &Chunk)| {
                    number != chunk && other.class == class && other.is_empty()
                };
                if self.chunks[&chunk].is_empty() && self.chunks.iter().any(spare) {
                    return self.chunks.remove(&chunk).map(|chunk| chunk.block);
                }
            }
        }
        None
    }
}

/// A command buffer's number; it has ended, or will never run, as this drops.
pub struct Ticket {
    pool: Arc<Pool>,
    number: u64,
}

impl Drop for Ticket {
    fn drop(&mut self) {
        self.pool.end(self.number);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_released_index_waits_for_the_command_buffers_that_could_name_it() {
        let pool = Pool::new();
        let first = pool.texture().unwrap();
        let index = first.index();
        let (earlier, later) = (pool.begin(), pool.begin());
        drop(first);
        let after = pool.begin();
        assert_ne!(pool.texture().unwrap().index(), index);
        drop(later);
        assert!(pool.lock().textures.back.is_empty());
        drop(earlier);
        assert!(pool.lock().textures.back.contains(&index));
        drop(after);
        assert!(pool.lock().held.is_empty());
    }

    #[test]
    fn with_no_command_buffer_out_an_index_is_free_at_once() {
        let pool = Pool::new();
        let index = pool.sampler().unwrap().index();
        assert_eq!(pool.sampler().unwrap().index(), index);
    }
}
