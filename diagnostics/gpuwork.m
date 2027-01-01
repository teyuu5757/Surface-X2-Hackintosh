// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// gpuwork SECONDS: work for the GPU without a window, for a look at the power it takes. Short jobs of arithmetic, two under way at a time, so that the GPU is never idle and every
// job is over in some milliseconds. Says how many there were.
//   clang -O2 -fobjc-arc -arch arm64 -mmacosx-version-min=26.0 -framework Foundation -framework Metal diagnostics/gpuwork.m -o gpuwork
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
int main(int argc, char **argv)
{
    @autoreleasepool {
        const double seconds = argc > 1 ? atof(argv[1]) : 0;
        if (!(seconds > 0 && seconds <= 120)) { puts("gpuwork SECONDS, at most 120"); return 2; }
        id<MTLDevice> gpu = MTLCreateSystemDefaultDevice();
        NSError *error = nil;
        id<MTLLibrary> made = [gpu newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
            "kernel void work(device float4 *out [[buffer(0)]], uint at [[thread_position_in_grid]]) {\n"
            "  float4 v = float4(at & 1023, at >> 10, 1, 2) * 1e-3f;\n"
            "  for (int i = 0; i < 6000; ++i) v = fma(v, v.yzwx, float4(0.1f, 0.2f, 0.3f, 0.4f)) * 0.5f;\n"
            "  out[at] = v; }" options:nil error:&error];
        id<MTLComputePipelineState> work = made ? [gpu newComputePipelineStateWithFunction:[made newFunctionWithName:@"work"] error:&error] : nil;
        id<MTLCommandQueue> queue = [gpu newCommandQueue];
        const NSUInteger points = 1 << 18;
        id<MTLBuffer> out = [gpu newBufferWithLength:points * 16 options:MTLResourceStorageModePrivate];
        if (!work || !queue || !out) { printf("no GPU for it: %s\n", error.localizedDescription.UTF8String ?: "-"); return 1; }
        dispatch_semaphore_t room = dispatch_semaphore_create(2);
        __block _Atomic unsigned done = 0, failed = 0;
        NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];
        while (end.timeIntervalSinceNow > 0 && !failed) @autoreleasepool {
            if (dispatch_semaphore_wait(room, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC))) { puts("a job has not come back for 5 s"); return 1; }
            id<MTLCommandBuffer> job = [queue commandBuffer];
            id<MTLComputeCommandEncoder> to = [job computeCommandEncoder];
            [to setComputePipelineState:work];
            [to setBuffer:out offset:0 atIndex:0];
            [to dispatchThreads:MTLSizeMake(points, 1, 1) threadsPerThreadgroup:MTLSizeMake(work.threadExecutionWidth, 1, 1)];
            [to endEncoding];
            [job addCompletedHandler:^(id<MTLCommandBuffer> j) { if (j.status == MTLCommandBufferStatusCompleted) ++done; else ++failed; dispatch_semaphore_signal(room); }];
            [job commit];
        }
        for (int i = 0; i < 2; ++i) dispatch_semaphore_wait(room, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
        for (int i = 0; i < 2; ++i) dispatch_semaphore_signal(room);         // it must not end with less than it began with
        printf("gpuwork: %u jobs in %.0f s, %.2f ms each, %u failed\n", (unsigned)done, seconds, done ? seconds * 1000 / done : 0, (unsigned)failed);
        return failed ? 1 : 0;
    }
}
