// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.7. What WindowServer does when a frame comes late.
//
// The logs up to 27.3-0.0.6 say that WindowServer is busy for 47 ms whenever a
// dragged window first reaches the top left corner, and that neither the GPU nor
// the panel is waited for. They do not say with what. So, in WindowServer alone:
//   - each call into the renderer that takes 5 ms or more leaves a line, and
//   - when frames have been coming and none is committed for 12 ms, the thread
//     that committed the last one, and every other that is running, are looked at
//     each 3 ms until the next commit; the calls they were in follow.
// The times are those of CLOCK_UPTIME_RAW in microseconds, as in SurfaceDrag's
// file and in the kernel's journals. A thread is stopped only while its registers and
// 24 frames of its stack are copied into memory that exists already.
//
// 27.3-0.0.11. The threads are looked at again, now after 20 ms without a commit: while a web page was read in 27.3-0.0.10,
// WindowServer let 20 ms and more pass between two frames 116 times in 80 s, and no slow call accounts for half of that time.
// The kernel's journal counts the same 20 ms. The stacks have a limit of their own, so that they cannot use up the lines of
// the slow calls. And each ten seconds whoever asked is called (SurfaceRoute.h: what the driver has copied).
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <thread>
#include <time.h>
#include <unistd.h>

namespace surface_watch {

inline uint64_t now() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000; }

struct Watch {
    std::atomic<bool> on{false};
    std::atomic<uint64_t> last{0};          // the last commit
    std::atomic<unsigned> count{0};         // commits so far
    std::atomic<unsigned> lines{0};
    std::atomic<mach_port_t> thread{0};     // that made it
    unsigned slowUs = 5000, lateUs = 12000, everyUs = 3000;
    static constexpr unsigned most = 4000;  // lines in one session
    unsigned stackUs = 20000;               // without a commit: look at the threads
    std::atomic<unsigned> stacks{0};
    static constexpr unsigned mostStacks = 6000;
    void (*beat)(uint64_t at, unsigned commits) = nullptr;
    uint64_t beatUs = 10000000;
    std::atomic<uint64_t> beatAt{0};
};
inline Watch &watch() {
    static Watch w;
    return w;
}
inline bool room() { return watch().lines.fetch_add(1, std::memory_order_relaxed) < Watch::most; }
inline bool stackRoom() { return watch().stacks.fetch_add(1, std::memory_order_relaxed) < Watch::mostStacks; }

inline void slow(const char *what, uint64_t begin, uint64_t us) {
    if (room()) fprintf(stderr, "SurfaceNative slow: at=%llu us=%llu op=%s\n", (unsigned long long)begin, (unsigned long long)us, what);
}
template<class F> inline decltype(auto) timed(const char *what, F &&call) {
    struct Scope {
        const char *what;
        uint64_t begin;
        ~Scope() {
            if (!begin) return;
            const uint64_t us = now() - begin;
            if (us >= watch().slowUs) slow(what, begin, us);
        }
    } scope{what, watch().on.load(std::memory_order_relaxed) ? now() : 0};
    return call();
}
// A wait for the GPU, only where it keeps the thread that commits: the front end
// waits for each command buffer on a queue of its own as well.
template<class F> inline decltype(auto) waited(const char *what, F &&call) {
    struct Scope {
        const char *what;
        uint64_t begin;
        ~Scope() {
            if (!begin) return;
            const uint64_t us = now() - begin;
            if (us >= watch().lateUs) slow(what, begin, us);
        }
    } scope{what, watch().on.load(std::memory_order_relaxed) &&
                      watch().thread.load(std::memory_order_relaxed) == pthread_mach_thread_np(pthread_self()) ? now() : 0};
    return call();
}
// A command buffer has been committed.
inline void committed() {
    Watch &w = watch();
    if (!w.on.load(std::memory_order_relaxed)) return;
    w.thread.store(pthread_mach_thread_np(pthread_self()), std::memory_order_relaxed);
    const uint64_t t = now();
    w.last.store(t, std::memory_order_relaxed);
    const unsigned commits = w.count.fetch_add(1, std::memory_order_release) + 1;
    uint64_t told = w.beatAt.load(std::memory_order_relaxed);
    if (w.beat && t - told >= w.beatUs && w.beatAt.compare_exchange_strong(told, t, std::memory_order_relaxed)) w.beat(t, commits);
}

struct Stack {
    static constexpr unsigned depth = 24;
    unsigned ms, frames;
    mach_port_t thread;
    bool running;
    uintptr_t pc[depth];
};
inline uintptr_t plain(uintptr_t p) { return p & ((uintptr_t(1) << 47) - 1); }     // without a signature

// Nothing here may allocate or take a lock: the thread may hold it.
inline bool look(mach_port_t thread, Stack &s) {
    s.frames = 0;
    if (thread_suspend(thread) != KERN_SUCCESS) return false;
    arm_thread_state64_t state;
    mach_msg_type_number_t n = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(thread, ARM_THREAD_STATE64, thread_state_t(&state), &n) == KERN_SUCCESS) {
        // The fields as they are: a signature that does not fit must not end WindowServer.
        uintptr_t reg[3];
#if __has_feature(ptrauth_calls)
        memcpy(reg, &state.__opaque_pc, 8);
        memcpy(reg + 1, &state.__opaque_lr, 8);
        memcpy(reg + 2, &state.__opaque_fp, 8);
#else
        reg[0] = state.__pc;
        reg[1] = state.__lr;
        reg[2] = state.__fp;
#endif
        s.pc[s.frames++] = plain(reg[0]);
        s.pc[s.frames++] = plain(reg[1]);
        uintptr_t fp = plain(reg[2]);
        while (s.frames < Stack::depth && fp && !(fp & 7)) {
            uintptr_t pair[2] = {};
            mach_vm_size_t got = 0;
            if (mach_vm_read_overwrite(mach_task_self(), fp, sizeof(pair), mach_vm_address_t(pair), &got) != KERN_SUCCESS ||
                got != sizeof(pair) || !pair[1]) break;
            s.pc[s.frames++] = plain(pair[1]);
            const uintptr_t up = plain(pair[0]);
            if (up <= fp) break;
            fp = up;
        }
    }
    thread_resume(thread);
    return s.frames != 0;
}

inline void tell(const Stack &s) {
    if (!stackRoom()) return;
    char line[3000];
    int n = snprintf(line, sizeof(line), "SurfaceNative stack: ms=%u thread=%u running=%u calls=", s.ms, s.thread, unsigned(s.running));
    for (unsigned i = 0; i < s.frames && n > 0 && size_t(n) < sizeof(line) - 200; ++i) {
        Dl_info is = {};
        const char *image = "?", *slash;
        uintptr_t base = 0;
        if (dladdr(reinterpret_cast<void *>(s.pc[i]), &is) && is.dli_fname) {
            image = (slash = strrchr(is.dli_fname, '/')) ? slash + 1 : is.dli_fname;
            base = uintptr_t(is.dli_fbase);
        }
        n += snprintf(line + n, sizeof(line) - size_t(n), "%s%.40s+%lx(%.90s)", i ? " | " : "", image, (unsigned long)(s.pc[i] - base),
                      is.dli_sname ? is.dli_sname : "");
    }
    fprintf(stderr, "%s\n", line);
}

struct Samples {
    static constexpr unsigned most = 96;
    unsigned used = 0;
    Stack stack[most];
};
inline void sample(Samples &all, unsigned ms, mach_port_t self) {
    const mach_port_t last = watch().thread.load(std::memory_order_relaxed);
    thread_act_array_t list = nullptr;
    mach_msg_type_number_t n = 0;
    if (task_threads(mach_task_self(), &list, &n) != KERN_SUCCESS) return;
    for (unsigned i = 0; i < n; ++i) {
        const mach_port_t t = list[i];
        thread_basic_info_data_t info = {};
        mach_msg_type_number_t size = THREAD_BASIC_INFO_COUNT;
        const bool known = t != self && thread_info(t, THREAD_BASIC_INFO, thread_info_t(&info), &size) == KERN_SUCCESS;
        const bool runs = known && info.run_state == TH_STATE_RUNNING;
        if (known && (t == last || runs) && all.used < Samples::most) {
            Stack &s = all.stack[all.used];
            if (look(t, s)) {
                s.ms = ms;
                s.thread = t;
                s.running = runs;
                ++all.used;
            }
        }
        mach_port_deallocate(mach_task_self(), t);
    }
    vm_deallocate(mach_task_self(), vm_address_t(list), n * sizeof(*list));
}

inline void follow() {
    pthread_setname_np("SurfaceNative watch");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    Watch &w = watch();
    const mach_port_t self = pthread_mach_thread_np(pthread_self());
    static Samples all;
    unsigned seen = 0, recent = 0;
    uint64_t since = 0;
    for (;;) {
        const unsigned count = w.count.load(std::memory_order_acquire);
        const uint64_t t = now();
        // Frames are coming: twenty commits within the last half second.
        if (t - since >= 500000) {
            recent = count - seen;
            seen = count;
            since = t;
        }
        const uint64_t last = w.last.load(std::memory_order_relaxed);
        if (recent < 20 || t < last || t - last < w.stackUs || t - last > 400000) {
            usleep(recent < 20 ? 50000 : w.everyUs);
            continue;
        }
        all.used = 0;
        uint64_t at = t;
        while (w.count.load(std::memory_order_acquire) == count && at - last < 400000) {
            sample(all, unsigned((at - last) / 1000), self);
            usleep(w.everyUs);
            at = now();
        }
        const uint64_t next = w.last.load(std::memory_order_relaxed);
        // Nobody had anything to draw: not a pause.
        if (w.count.load(std::memory_order_acquire) == count || next <= last) {
            recent = 0;
            continue;
        }
        if (stackRoom()) fprintf(stderr, "SurfaceNative pause: at=%llu us=%llu stacks=%u\n", (unsigned long long)last, (unsigned long long)(next - last), all.used);
        for (unsigned i = 0; i < all.used; ++i) tell(all.stack[i]);
    }
}
// STACKS: also look at the threads when a frame is late. It answered its question in 27.3-0.0.7, was off from 27.3-0.0.8 to
// 27.3-0.0.10 and is on again since 27.3-0.0.11; the times of slow calls stay throughout, to compare one version with the next.
// BEAT is called from the thread that commits, each ten seconds.
inline void start(bool stacks, void (*beat)(uint64_t at, unsigned commits)) {
    Watch &w = watch();
    if (w.on.exchange(true)) return;
    w.beat = beat;
    if (const char *text = issetugid() ? nullptr : getenv("SURFACE_WATCH_BEAT_US")) if (atoi(text) > 0) w.beatUs = unsigned(atoi(text));
    // SURFACE_WATCH_US: the limit for a slow call, for the host check.
    if (const char *text = issetugid() ? nullptr : getenv("SURFACE_WATCH_US")) if (atoi(text) > 0) w.slowUs = unsigned(atoi(text));
    if (stacks) std::thread(follow).detach();
}
} // namespace surface_watch

// The calls of the front end (XnuCpuMetalPlugin.mm) that may take long. A macro is
// not looked for again in its own text, so the function itself is called.
#ifdef SURFACE_WATCH_CALLS
#define SURFACE_TIMED(call, ...) ::surface_watch::timed(#call, [&]() -> decltype(auto) { return call(__VA_ARGS__); })
#define xm2v_blit_encoder_end(...) SURFACE_TIMED(xm2v_blit_encoder_end, __VA_ARGS__)
#define xm2v_blit_encoder_new(...) SURFACE_TIMED(xm2v_blit_encoder_new, __VA_ARGS__)
#define xm2v_blit_encoder_optimize_contents(...) SURFACE_TIMED(xm2v_blit_encoder_optimize_contents, __VA_ARGS__)
#define xm2v_blit_encoder_optimize_contents_slice_level(...) SURFACE_TIMED(xm2v_blit_encoder_optimize_contents_slice_level, __VA_ARGS__)
#define xm2v_buffer_new(...) SURFACE_TIMED(xm2v_buffer_new, __VA_ARGS__)
#define xm2v_buffer_new_linear_texture(...) SURFACE_TIMED(xm2v_buffer_new_linear_texture, __VA_ARGS__)
#define xm2v_buffer_new_no_copy_dealloc(...) SURFACE_TIMED(xm2v_buffer_new_no_copy_dealloc, __VA_ARGS__)
#define xm2v_buffer_new_page_aligned(...) SURFACE_TIMED(xm2v_buffer_new_page_aligned, __VA_ARGS__)
#define xm2v_buffer_new_texture(...) SURFACE_TIMED(xm2v_buffer_new_texture, __VA_ARGS__)
#define xm2v_buffer_new_texture_with_iosurface_plane(...) SURFACE_TIMED(xm2v_buffer_new_texture_with_iosurface_plane, __VA_ARGS__)
#define xm2v_buffer_new_texture_with_iosurface_ycbcr(...) SURFACE_TIMED(xm2v_buffer_new_texture_with_iosurface_ycbcr, __VA_ARGS__)
#define xm2v_command_buffer_new(...) SURFACE_TIMED(xm2v_command_buffer_new, __VA_ARGS__)
#define xm2v_compute_encoder_end(...) SURFACE_TIMED(xm2v_compute_encoder_end, __VA_ARGS__)
#define xm2v_compute_encoder_new(...) SURFACE_TIMED(xm2v_compute_encoder_new, __VA_ARGS__)
#define xm2v_compute_pipeline_new(...) SURFACE_TIMED(xm2v_compute_pipeline_new, __VA_ARGS__)
#define xm2v_compute_pipeline_new_with_linked(...) SURFACE_TIMED(xm2v_compute_pipeline_new_with_linked, __VA_ARGS__)
#define xm2v_depth_stencil_new(...) SURFACE_TIMED(xm2v_depth_stencil_new, __VA_ARGS__)
#define xm2v_function_new_argument_encoder(...) SURFACE_TIMED(xm2v_function_new_argument_encoder, __VA_ARGS__)
#define xm2v_library_new_extern_function(...) SURFACE_TIMED(xm2v_library_new_extern_function, __VA_ARGS__)
#define xm2v_library_new_function(...) SURFACE_TIMED(xm2v_library_new_function, __VA_ARGS__)
#define xm2v_library_new_function_specialized(...) SURFACE_TIMED(xm2v_library_new_function_specialized, __VA_ARGS__)
#define xm2v_library_new_function_specialized_zero_rest(...) SURFACE_TIMED(xm2v_library_new_function_specialized_zero_rest, __VA_ARGS__)
#define xm2v_library_new_function_with_descriptor(...) SURFACE_TIMED(xm2v_library_new_function_with_descriptor, __VA_ARGS__)
#define xm2v_library_new_with_data(...) SURFACE_TIMED(xm2v_library_new_with_data, __VA_ARGS__)
#define xm2v_queue_new(...) SURFACE_TIMED(xm2v_queue_new, __VA_ARGS__)
#define xm2v_render_encoder_end(...) SURFACE_TIMED(xm2v_render_encoder_end, __VA_ARGS__)
#define xm2v_render_encoder_new(...) SURFACE_TIMED(xm2v_render_encoder_new, __VA_ARGS__)
#define xm2v_render_pipeline_new(...) SURFACE_TIMED(xm2v_render_pipeline_new, __VA_ARGS__)
#define xm2v_sampler_new(...) SURFACE_TIMED(xm2v_sampler_new, __VA_ARGS__)
#define xm2v_shared_event_wait_until(...) SURFACE_TIMED(xm2v_shared_event_wait_until, __VA_ARGS__)
#define xm2v_texture_get_bytes(...) SURFACE_TIMED(xm2v_texture_get_bytes, __VA_ARGS__)
#define xm2v_texture_new(...) SURFACE_TIMED(xm2v_texture_new, __VA_ARGS__)
#define xm2v_texture_new_view(...) SURFACE_TIMED(xm2v_texture_new_view, __VA_ARGS__)
#define xm2v_texture_new_view_with_swizzle(...) SURFACE_TIMED(xm2v_texture_new_view_with_swizzle, __VA_ARGS__)
#define xm2v_texture_replace_region(...) SURFACE_TIMED(xm2v_texture_replace_region, __VA_ARGS__)
#define xm2v_command_buffer_wait_until_completed(...) ::surface_watch::waited("xm2v_command_buffer_wait_until_completed", \
    [&]() -> decltype(auto) { return xm2v_command_buffer_wait_until_completed(__VA_ARGS__); })
#define xm2v_command_buffer_commit(...) [&] { \
    const bool done = SURFACE_TIMED(xm2v_command_buffer_commit, __VA_ARGS__); \
    ::surface_watch::committed(); \
    return done; }()
#endif
