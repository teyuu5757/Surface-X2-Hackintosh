// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Whether two Metal drivers get each other's shaders from Metal's cache on the disk, or from a binary archive (drivers/gpu/turnip/patches/0014).
// To be run with a new driver beside the one in use, before the kernel asks for the new one: a driver that is handed the code of another compiler
// cannot draw.
//
//   clang++ -std=c++20 -O2 -fobjc-arc gpucache.mm -framework Metal -framework Foundation -framework IOKit -o gpucache
//   gpucache BUNDLE BUNDLE            "-" is the system's own driver
//
// Each round has kernels that were never compiled before: one driver makes and runs them, then the other, then the first again, each in a process
// of its own. The first one leaves an archive of them, which the later ones are given to look in. "in the archive" says how many of the three
// pipelines, two of a kernel and one that draws, a driver finds there: all for the one that wrote it, none for one with another compiler, which
// then has to compile them.
#import <IOKit/IOKitLib.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <limits.h>
#include <spawn.h>
#include <sys/wait.h>

extern char **environ;
extern "C" void MTLAddDevice(id<MTLDevice>);
@interface NSObject (Driver)
- (id)initWithAcceleratorPort:(io_service_t)port;
@end

static const char *fileOf(id<MTLDevice> device) { return class_getImageName([device class]) ?: "nowhere"; }      // where its driver was really loaded from

static id<MTLDevice> deviceOf(const char *path) {
    NSArray<id<MTLDevice>> *all = MTLCopyAllDevices();       // Metal is set up before a device is added to it
    if (!strcmp(path, "-")) return MTLCreateSystemDefaultDevice() ?: all.firstObject;
    // From the bundle's own image: the system's driver, which Metal has loaded by now, has a class of the same name, and NSBundle gives that one.
    CFBundleRef bundle = CFBundleCreate(nullptr, (__bridge CFURLRef)[NSURL fileURLWithPath:@(path) isDirectory:YES]);
    NSString *name = bundle && CFBundleLoadExecutable(bundle) ? (__bridge id)CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("NSPrincipalClass")) : nil;
    NSString *symbol = [@"OBJC_CLASS_$_" stringByAppendingString:name ?: @""];
    Class driver = name ? (__bridge Class)CFBundleGetDataPointerForName(bundle, (__bridge CFStringRef)symbol) : nil;
    const io_service_t port = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOAccelerator"));
    id<MTLDevice> made = driver && port ? [[driver alloc] initWithAcceleratorPort:port] : nil;
    if (port) IOObjectRelease(port);
    char asked[PATH_MAX], loaded[PATH_MAX];
    if (made && (!realpath(path, asked) || !realpath(fileOf(made), loaded) || strncmp(asked, loaded, strlen(asked)))) {
        printf("asked for %s, but this is the driver of %s\n", path, fileOf(made));
        return nil;
    }
    if (made) MTLAddDevice(made);
    return made;
}

// Two kernels and a triangle that the number tells from all others. The second kernel reads a buffer that it does not write.
static int compute(const char *path, uint32_t number, NSURL *file) {
    id<MTLDevice> device = deviceOf(path);
    if (!device) return puts("  no device"), 1;
    printf("  %s\n", fileOf(device));
    const uint32_t factor = number * 2 + 1;
    NSString *source = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "kernel void counts(device uint *out [[buffer(0)]], uint id [[thread_position_in_grid]]) { out[id] = id * %uu + %uu; }\n"
        "kernel void reads(device uint *out [[buffer(0)]], device const uint *in [[buffer(1)]], uint id [[thread_position_in_grid]]) {\n"
        "    out[id] = in[id] * %uu + %uu;\n}\n"
        "struct Corner { float4 at [[position]]; uint number [[flat]]; };\n"
        "vertex Corner corner(uint id [[vertex_id]]) { return {float4(float2(id & 1, id >> 1) * 4 - 1, 0, 1), %uu}; }\n"
        "fragment uint color(Corner in [[stage_in]]) { return in.number ^ %uu; }",
        factor, number, factor, number, factor, number];
    NSError *error;
    id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
    if (!library) return printf("  %s\n", error.localizedDescription.UTF8String), 1;
    const bool read = [NSFileManager.defaultManager fileExistsAtPath:file.path];
    MTLBinaryArchiveDescriptor *stored = [MTLBinaryArchiveDescriptor new];
    if (read) stored.url = file;
    id<MTLBinaryArchive> archive = [device newBinaryArchiveWithDescriptor:stored error:&error];
    if (!archive) printf("  no archive: %s\n", error.localizedDescription.UTF8String);
    int failed = 0, found = 0;
    for (NSString *name in @[@"counts", @"reads"]) {
        MTLComputePipelineDescriptor *descriptor = [MTLComputePipelineDescriptor new];
        descriptor.computeFunction = [library newFunctionWithName:name];
        if (read && archive) {
            descriptor.binaryArchives = @[archive];
            if ([device newComputePipelineStateWithDescriptor:descriptor options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:nil]) found++;
        } else if (archive && ![archive addComputePipelineFunctionsWithDescriptor:descriptor error:&error]) {
            printf("  %s: not taken into the archive: %s\n", name.UTF8String, error.localizedDescription.UTF8String), failed = 1;
        }
        id<MTLComputePipelineState> pipeline = [device newComputePipelineStateWithDescriptor:descriptor options:0 reflection:nil error:&error];
        if (!pipeline) {
            printf("  %s: %s\n", name.UTF8String, error.localizedDescription.UTF8String), failed = 1;
            continue;
        }
        id<MTLBuffer> out = [device newBufferWithLength:4096 options:0], in = [device newBufferWithLength:4096 options:0];
        for (uint32_t i = 0; i < 1024; i++) static_cast<uint32_t *>(in.contents)[i] = i;
        id<MTLCommandBuffer> commands = [[device newCommandQueue] commandBuffer];
        id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
        [encoder setComputePipelineState:pipeline];
        [encoder setBuffer:out offset:0 atIndex:0];
        [encoder setBuffer:in offset:0 atIndex:1];
        [encoder dispatchThreads:MTLSizeMake(1024, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        [encoder endEncoding];
        [commands commit];
        [commands waitUntilCompleted];
        bool right = !commands.error;
        for (uint32_t i = 0; i < 1024; i++) right &= static_cast<uint32_t *>(out.contents)[i] == i * factor + number;
        if (!right) printf("  %s: wrong numbers\n", name.UTF8String), failed = 1;
    }
    MTLRenderPipelineDescriptor *descriptor = [MTLRenderPipelineDescriptor new];
    descriptor.vertexFunction = [library newFunctionWithName:@"corner"];
    descriptor.fragmentFunction = [library newFunctionWithName:@"color"];
    descriptor.colorAttachments[0].pixelFormat = MTLPixelFormatR32Uint;
    if (read && archive) {
        descriptor.binaryArchives = @[archive];
        if ([device newRenderPipelineStateWithDescriptor:descriptor options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:nil]) found++;
    } else if (archive && ![archive addRenderPipelineFunctionsWithDescriptor:descriptor error:&error]) {
        printf("  draws: not taken into the archive: %s\n", error.localizedDescription.UTF8String), failed = 1;
    }
    if (id<MTLRenderPipelineState> pipeline = [device newRenderPipelineStateWithDescriptor:descriptor error:&error]) {
        MTLTextureDescriptor *shape = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint width:16 height:16 mipmapped:NO];
        shape.usage = MTLTextureUsageRenderTarget;
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor new];
        pass.colorAttachments[0].texture = [device newTextureWithDescriptor:shape];
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLBuffer> out = [device newBufferWithLength:1024 options:0];
        id<MTLCommandBuffer> commands = [[device newCommandQueue] commandBuffer];
        id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
        [encoder setRenderPipelineState:pipeline];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [encoder endEncoding];
        id<MTLBlitCommandEncoder> copy = [commands blitCommandEncoder];
        [copy copyFromTexture:pass.colorAttachments[0].texture sourceSlice:0 sourceLevel:0 sourceOrigin:{} sourceSize:{16, 16, 1}
                     toBuffer:out destinationOffset:0 destinationBytesPerRow:64 destinationBytesPerImage:1024];
        [copy endEncoding];
        [commands commit];
        [commands waitUntilCompleted];
        bool right = !commands.error;
        for (uint32_t i = 0; i < 256; i++) right &= static_cast<uint32_t *>(out.contents)[i] == (factor ^ number);
        if (!right) printf("  draws: wrong colors\n"), failed = 1;
    } else {
        printf("  draws: %s\n", error.localizedDescription.UTF8String), failed = 1;
    }
    if (read) printf("  %d in the archive\n", found);
    else if (archive && ![archive serializeToURL:file error:&error])
        printf("  the archive cannot be written: %s\n", error.localizedDescription.UTF8String), failed = 1;
    return failed;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        NSURL *(^archiveOf)(const char *) = ^(const char *number) {
            return [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingFormat:@"gpucache-%s.archive", number]];
        };
        if (argc == 4 && !strcmp(argv[1], "--one")) return compute(argv[2], uint32_t(strtoul(argv[3], nullptr, 10)), archiveOf(argv[3]));
        if (argc != 3) return puts("gpucache BUNDLE BUNDLE"), 2;
        int failed = 0;
        for (int round = 0; round < 4; round++) {
            char number[16];
            snprintf(number, sizeof number, "%u", arc4random() >> 1);
            for (int step = 0; step < 3; step++) {
                char *driver = argv[1 + ((round + step) & 1)], *arguments[] = {argv[0], const_cast<char *>("--one"), driver, number, nullptr};
                printf("round %d, %s %s\n", round + 1, step == 0 ? "first" : step == 1 ? "behind it" : "again", driver);
                fflush(stdout);
                const char *self = NSBundle.mainBundle.executablePath.fileSystemRepresentation;
                pid_t child;
                int status = -1;
                if (posix_spawn(&child, self, nullptr, nullptr, arguments, environ) || waitpid(child, &status, 0) < 0 || status) failed++;
            }
            [NSFileManager.defaultManager removeItemAtURL:archiveOf(number) error:nil];
        }
        printf("%d of 12 failed\n", failed);
        return failed != 0;
    }
}
