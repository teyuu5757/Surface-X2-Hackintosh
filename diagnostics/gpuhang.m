// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.8.2. gpuhang [SECONDS]: gives the GPU a job that never ends, and says what becomes of it, of the program's other queue, and of the jobs
// behind it. With SECONDS the processor lets the job go after that time. A Mac's GPU sees that (after 0.13 s on an M4 Pro). The Surface's does not
// (27.3-0.9.1, 0.9.3 and 1.0.10): it seems to read the word from its own cache for as long as the job runs, so there it is a hang as well.
// On a Mac the system ends such a job, too. While it lasts the desktop may stand still: about five seconds on the Surface.
// Built with: clang -arch arm64 -fobjc-arc -O2 -framework Foundation -framework Metal diagnostics/gpuhang.m -o gpuhang
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdatomic.h>

// It counts, or a compiler would take the loop for one that does nothing, and leave it out.
static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;\n"
    "kernel void spin(device atomic_uint *go [[buffer(0)]]) {while (!atomic_load_explicit(go,memory_order_relaxed)) atomic_fetch_add_explicit(go+1,1,memory_order_relaxed);}\n"
    "kernel void add(device uint *v [[buffer(0)]],uint i [[thread_position_in_grid]]) {v[i]=i*3+1;}\n";

static id<MTLCommandBuffer> give(id<MTLCommandQueue> queue, id<MTLComputePipelineState> state, id<MTLBuffer> buffer, NSUInteger threads)
{
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
    [encoder setComputePipelineState:state];
    [encoder setBuffer:buffer offset:0 atIndex:0];
    [encoder dispatchThreads:MTLSizeMake(threads, 1, 1) threadsPerThreadgroup:MTLSizeMake(MIN(threads, 64), 1, 1)];
    [encoder endEncoding];
    [commands commit];
    return commands;
}
static NSString *said(id<MTLCommandBuffer> c) {return c.status == MTLCommandBufferStatusCompleted ? @"done" : c.error.localizedDescription ?: @"failed";}

int main(int argc, char **argv)
{
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        NSError *error = nil;
        id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
        id<MTLComputePipelineState> spin = [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"spin"] error:&error],
                                     add = [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"add"] error:&error];
        if (!spin || !add) {fprintf(stderr, "no program: %s\n", error.localizedDescription.UTF8String); return 2;}
        id<MTLCommandQueue> first = [device newCommandQueue], second = [device newCommandQueue];
        id<MTLBuffer> go = [device newBufferWithLength:8 options:MTLResourceStorageModeShared], values = [device newBufferWithLength:4096 * 4 options:MTLResourceStorageModeShared];
        BOOL (^right)(id<MTLCommandQueue>) = ^BOOL(id<MTLCommandQueue> queue) {
            memset(values.contents, 0, values.length);
            id<MTLCommandBuffer> c = give(queue, add, values, 4096);
            [c waitUntilCompleted];
            const uint32_t *v = values.contents;
            BOOL all = c.status == MTLCommandBufferStatusCompleted;
            for (uint32_t i = 0; i < 4096; ++i) all = all && v[i] == i * 3 + 1;
            return all;
        };
        printf("%s: before %s\n", device.name.UTF8String, right(first) && right(second) ? "right" : "WRONG");
        fflush(stdout);
        const double seconds = argc > 1 ? atof(argv[1]) : 0;
        CFAbsoluteTime began = CFAbsoluteTimeGetCurrent();
        id<MTLCommandBuffer> hangs = give(first, spin, go, 1), behind = give(first, add, values, 4096), beside = give(second, add, values, 4096);
        if (seconds > 0) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, seconds * NSEC_PER_SEC), dispatch_get_global_queue(0, 0), ^{atomic_store((_Atomic uint32_t *)go.contents, 1);});
        [beside waitUntilCompleted];
        printf("beside it: %s after %.2f s\n", said(beside).UTF8String, CFAbsoluteTimeGetCurrent() - began);
        [hangs waitUntilCompleted];
        printf("the job:   %s after %.2f s, %u times round\n", said(hangs).UTF8String, CFAbsoluteTimeGetCurrent() - began, ((const uint32_t *)go.contents)[1]);
        [behind waitUntilCompleted];
        printf("behind it: %s after %.2f s\n", said(behind).UTF8String, CFAbsoluteTimeGetCurrent() - began);
        const BOOL again = right(second), new = right([device newCommandQueue]);
        printf("afterwards: %s, on a new queue %s\n", again ? "right" : "WRONG", new ? "right" : "WRONG");
        return !(again && new && beside.status == MTLCommandBufferStatusCompleted);
    }
}
