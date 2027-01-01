// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Whether kernels find in buffers what is there: random ones (kernels.py), and every way in which a buffer is written before it is read. For changes of
// the GPU's compiler or driver, above all of how they read buffers (drivers/gpu/turnip/patches/0013).
//
//   python3 kernels.py 700 23 FOLDER
//   clang++ -std=c++20 -O2 -fobjc-arc gpubuffers.mm -framework Metal -framework Foundation -framework IOKit -o gpubuffers
//   gpubuffers [--driver BUNDLE] FOLDER SUMS [huge]
//
// What the processor can work out is compared at once. Of each random kernel the sum of its results goes to SUMS: the files of a Mac and of the Surface, and
// there with TURNIPMETAL_BUFFER_VIEWS=0 in the environment, have to be the same but for the lines that begin with "past". "huge" needs 2.25 GiB of memory.
// With --driver it is that bundle's driver, in this program only: a new one can be tried before the kernel asks for it.
#import <IOKit/IOKitLib.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <limits.h>
#include <random>
#include <string>
#include <vector>

extern "C" void MTLAddDevice(id<MTLDevice>);
@interface NSObject (Driver)
- (id)initWithAcceleratorPort:(io_service_t)port;
@end

namespace {

struct Pair { uint32_t words[2]; };
struct Parameters { uint32_t mask[2]; int32_t back[2]; uint32_t salt, steps; };      // P in kernels.metal

id<MTLDevice> device;
id<MTLCommandQueue> queue;
id<MTLLibrary> library;
FILE *sums;
unsigned right, wrong;
std::mt19937 dice(5);

void judge(bool ok, NSString *what) {
    ok ? right++ : wrong++;
    if (!ok) printf("WRONG %s\n", what.UTF8String);
}
uint64_t sumOf(id<MTLBuffer> buffer, NSUInteger bytes, uint64_t sum = 1469598103934665603ull) {
    for (NSUInteger i = 0; i < bytes; i++) sum = (sum ^ static_cast<uint8_t *>(buffer.contents)[i]) * 1099511628211ull;
    return sum;
}
id<MTLBuffer> memory(NSUInteger bytes, MTLResourceOptions options = 0) {
    id<MTLBuffer> buffer = [device newBufferWithLength:bytes options:options];
    if (!buffer) exit((puts("no buffer"), 1));
    return buffer;
}
uint32_t *words(id<MTLBuffer> buffer) { return static_cast<uint32_t *>(buffer.contents); }
id<MTLComputePipelineState> pipeline(NSString *name) {
    NSError *error;
    id<MTLComputePipelineState> made = [device newComputePipelineStateWithFunction:[library newFunctionWithName:name] error:&error];
    if (!made) exit((printf("%s: %s\n", name.UTF8String, error.localizedDescription.UTF8String), 1));
    return made;
}
void finish(id<MTLCommandBuffer> commands, NSString *what) {
    [commands commit];
    [commands waitUntilCompleted];
    if (commands.status != MTLCommandBufferStatusCompleted) judge(false, [NSString stringWithFormat:@"%@: %@", what, commands.error.localizedDescription]);
}
void copy(id<MTLBuffer> from, NSUInteger offset, id<MTLBuffer> to, NSUInteger place, NSUInteger bytes) {
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromBuffer:from sourceOffset:offset toBuffer:to destinationOffset:place size:bytes];
    [blit endEncoding];
    finish(commands, @"a copy");
}

// ---- random kernels

void randomKernels(NSString *list) {
    constexpr NSUInteger room = 1 << 20;
    constexpr NSUInteger sizes[] = {4096, 1000, 64, 777, 8192};
    id<MTLBuffer> inputs[] = {memory(room), memory(room)}, counters = memory(64);
    for (id<MTLBuffer> input : inputs)
        for (NSUInteger i = 0; i < room / 4; i++) words(input)[i] = dice();
    for (NSString *line in [list componentsSeparatedByString:@"\n"]) @autoreleasepool {
        if (!line.length) continue;
        NSArray<NSString *> *fields = [line componentsSeparatedByString:@" "];
        const NSUInteger bytes[] = {NSUInteger(fields[1].intValue), NSUInteger(fields[3].intValue)}, alignment[] = {NSUInteger(fields[2].intValue), NSUInteger(fields[4].intValue)};
        const bool local = fields[5].intValue;
        id<MTLComputePipelineState> state = pipeline(fields[0]);
        for (int turn = 0; turn < 5; turn++) {
            Parameters parameters = {};
            NSUInteger offsets[2], threads = sizes[turn];
            if (local) threads &= ~NSUInteger(63);     // or a thread would read what its threadgroup never wrote
            for (int n = 0; n < 2; n++) {
                const uint32_t back = turn ? dice() % 16 : 0;
                offsets[n] = back * bytes[n];
                parameters.back[n] = int32_t(back);
                if (turn == 3) offsets[n] += alignment[n] * (dice() % 8);
                uint32_t count = 1;
                while ((count * 2 + 40) * bytes[n] < (turn == 2 ? 2048 : room)) count *= 2;
                parameters.mask[n] = count - 1;
            }
            parameters.salt = dice();
            parameters.steps = dice() % 13;
            id<MTLBuffer> output = memory(threads * 4);
            memset(counters.contents, 0, 64);
            id<MTLCommandBuffer> commands = [queue commandBuffer];
            id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
            [encoder setComputePipelineState:state];
            for (int n = 0; n < 2; n++) [encoder setBuffer:inputs[n] offset:offsets[n] atIndex:NSUInteger(n)];
            [encoder setBuffer:output offset:0 atIndex:2];
            [encoder setBytes:&parameters length:sizeof parameters atIndex:3];
            [encoder setBuffer:counters offset:0 atIndex:4];
            if (local) [encoder setThreadgroupMemoryLength:256 atIndex:0];
            [encoder dispatchThreads:MTLSizeMake(threads, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
            [encoder endEncoding];
            finish(commands, fields[0]);
            fprintf(sums, "%s %d %016llx\n", fields[0].UTF8String, turn, sumOf(counters, 64, sumOf(output, threads * 4)));
        }
    }
}

// ---- written, then read

enum Way { SerialEncoder, BufferBarrier, ResourceBarrier, Encoders, CommandBuffers, Processor, UntrackedFences, HeapFences, Heap, Queues, Blit, Private, OneBuffer, Ways };
constexpr const char *wayNames[Ways] = {"a serial encoder", "a barrier for buffers", "a barrier for the resources", "an encoder each", "a command buffer each", "the processor writes in between",
                                        "untracked, with fences", "in a heap, with fences", "in a heap", "two queues and an event", "a blit in between", "private memory", "two parts of one buffer"};
constexpr uint32_t count = 1 << 16, steps = 48;

void writtenThenRead(Way way, int round) {
    NSString *what = [NSString stringWithFormat:@"%s, round %d", wayNames[way], round];
    constexpr NSUInteger bytes = count * 4;
    id<MTLComputePipelineState> step = pipeline(@"step");
    id<MTLBuffer> two[2];
    NSUInteger at[2] = {};
    static id<MTLHeap> heap;
    if (way == Heap || way == HeapFences) {
        if (!heap) {
            MTLHeapDescriptor *descriptor = [MTLHeapDescriptor new];
            descriptor.size = 4 << 20;
            descriptor.storageMode = MTLStorageModeShared;
            heap = [device newHeapWithDescriptor:descriptor];
        }
        for (auto &one : two) one = [heap newBufferWithLength:bytes options:0];
    } else if (way == OneBuffer) {
        two[0] = two[1] = memory(3 * bytes);
        at[1] = bytes + 64;
    } else {
        for (auto &one : two) one = memory(bytes, way == UntrackedFences ? MTLResourceHazardTrackingModeUntracked : way == Private ? MTLResourceStorageModePrivate : 0);
    }
    std::vector<uint32_t> model(count);
    for (auto &word : model) word = dice();
    id<MTLBuffer> outside = memory(bytes);
    memcpy(outside.contents, model.data(), bytes);
    copy(outside, 0, two[0], at[0], bytes);

    const auto record = [&](id<MTLComputeCommandEncoder> encoder, uint32_t i) {
        const Pair k = {{i * 977 + 5, count - 1}};
        [encoder setComputePipelineState:step];
        [encoder setBuffer:two[i & 1] offset:at[i & 1] atIndex:0];
        [encoder setBuffer:two[~i & 1] offset:at[~i & 1] atIndex:1];
        [encoder setBytes:&k length:sizeof k atIndex:2];
        [encoder dispatchThreads:MTLSizeMake(count, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        std::vector<uint32_t> next(count);
        for (uint32_t j = 0; j < count; j++) next[j] = model[(j * 7 + k.words[0]) & (count - 1)] * 1664525u + model[j] + k.words[0];
        model = next;
    };
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    static id<MTLCommandQueue> second = [device newCommandQueue];
    id<MTLFence> fence = [device newFence];
    id<MTLEvent> event = [device newEvent];
    if (way <= ResourceBarrier || way == Heap || way == Private || way == OneBuffer) {
        const bool concurrent = way == BufferBarrier || way == ResourceBarrier;
        id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoderWithDispatchType:concurrent ? MTLDispatchTypeConcurrent : MTLDispatchTypeSerial];
        for (uint32_t i = 0; i < steps; i++) {
            record(encoder, i);
            if (way == BufferBarrier) [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
            id<MTLResource> resources[] = {two[0], two[1]};
            if (way == ResourceBarrier) [encoder memoryBarrierWithResources:resources count:2];
        }
        [encoder endEncoding];
        finish(commands, what);
    } else if (way == Encoders || way == UntrackedFences || way == HeapFences) {
        for (uint32_t i = 0; i < steps; i++) {
            id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
            if (way != Encoders) [encoder waitForFence:fence];
            record(encoder, i);
            if (way != Encoders) [encoder updateFence:fence];
            [encoder endEncoding];
        }
        finish(commands, what);
    } else {
        for (uint32_t i = 0; i < steps; i++) {
            commands = [way == Queues && i & 1 ? second : queue commandBuffer];
            if (way == Queues) [commands encodeWaitForEvent:event value:i];
            id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
            record(encoder, i);
            [encoder endEncoding];
            if (way == Blit) {
                id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
                [blit fillBuffer:two[~i & 1] range:NSMakeRange(i * 64, 4096) value:uint8_t(i)];
                [blit endEncoding];
                for (uint32_t j = 0; j < 1024; j++) model[i * 16 + j] = i * 0x01010101u;
            }
            if (way == Queues) [commands encodeSignalEvent:event value:i + 1];
            [commands commit];
            if (way == Processor || i == steps - 1) [commands waitUntilCompleted];
            if (way == Processor)
                for (int j = 0; j < 200; j++) {
                    const uint32_t place = dice() & (count - 1);
                    words(two[~i & 1])[place] = model[place] = dice();
                }
        }
    }
    copy(two[steps & 1], at[steps & 1], outside, 0, bytes);
    judge(!memcmp(outside.contents, model.data(), bytes), what);
}

// ---- what a descriptor cannot show, or only just

// BUFFERS at 0, 1 and 3, with their offsets, and K at 2. BYTES instead of the first, when there are any.
void run(NSString *name, NSArray<id<MTLBuffer>> *buffers, std::vector<NSUInteger> offsets, Pair k, MTLSize grid, NSData *bytes = nil, id<MTLTexture> texture = nil) {
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
    [encoder setComputePipelineState:pipeline(name)];
    for (NSUInteger i = 0; i < buffers.count; i++) {
        [encoder setBuffer:buffers[i] offset:offsets[i] atIndex:i == 2 ? 3 : i];
        [encoder useResource:buffers[i] usage:MTLResourceUsageRead | MTLResourceUsageWrite];
    }
    if (bytes) [encoder setBytes:bytes.bytes length:bytes.length atIndex:0];
    if (texture) [encoder setTexture:texture atIndex:0];
    [encoder setBytes:&k length:sizeof k atIndex:2];
    [encoder dispatchThreads:grid threadsPerThreadgroup:MTLSizeMake(grid.height > 1 ? 8 : 64, grid.height > 1 ? 8 : 1, 1)];
    [encoder endEncoding];
    finish(commands, name);
}
template <typename Expected> void expect(id<MTLBuffer> buffer, uint32_t number, NSString *what, Expected expected) {
    bool ok = true;
    for (uint32_t i = 0; i < number; i++) ok &= words(buffer)[i] == expected(i);
    judge(ok, what);
}

void edges(bool huge) {
    const MTLSize thousand = MTLSizeMake(1024, 1, 1);
    id<MTLBuffer> output = memory(4096), input = memory(1 << 18);
    for (uint32_t i = 0; i < 65536; i++) words(input)[i] = i * 31;

    run(@"own", @[input, input], {0, 0}, {{9, 0}}, MTLSizeMake(65536, 1, 1));
    expect(input, 65536, @"one buffer read and written", [](uint32_t i) { return i * 31 * 1664525u + 9; });

    for (uint32_t i = 0; i < 65536; i++) words(input)[i] = i ^ 77;
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint width:256 height:256 mipmapped:NO];
    descriptor.usage = MTLTextureUsageShaderWrite;
    descriptor.storageMode = MTLStorageModeShared;
    run(@"image", @[input], {0}, {{13, 0}}, MTLSizeMake(256, 256, 1), nil, [input newTextureWithDescriptor:descriptor offset:0 bytesPerRow:1024]);
    expect(input, 65536, @"written through a texture over it", [](uint32_t i) { return (i ^ 77) * 1664525u + 13; });

    for (uint32_t back : {0u, 1u, 5u, 200u}) {
        run(@"before", @[input, output], {back * 4, 0}, {{back, 0}}, thousand);
        expect(output, 1024, @"in front of the address", [&](uint32_t i) { return words(input)[i & 255] ^ i; });
    }
    std::vector<uint32_t> table(64);
    for (auto &word : table) word = dice();
    run(@"table", @[input, output], {0, 0}, {{3, 0}}, thousand, [NSData dataWithBytes:table.data() length:256]);
    expect(output, 1024, @"bytes that were set", [&](uint32_t i) { return table[(i * 5 + 3) & 63] + i; });

    id<MTLBuffer> holder = memory(16), held = memory(4096);
    for (uint32_t i = 0; i < 1024; i++) words(held)[i] = i;
    *static_cast<uint64_t *>(holder.contents) = held.gpuAddress;
    run(@"through", @[held, output, holder], {0, 0, 0}, {{5, 0}}, thousand);
    expect(output, 1024, @"written through a pointer in a buffer", [](uint32_t i) { return 2 * i + 5; });

    for (NSUInteger length : {4097, 5001, 40000, 102}) {
        id<MTLBuffer> one = memory(length);
        for (NSUInteger i = 0; i < length; i++) static_cast<uint8_t *>(one.contents)[i] = uint8_t(dice());
        run(@"past", @[one, output], {0, 0}, {{uint32_t(length / 4 - 20), 0}}, MTLSizeMake(64, 1, 1));
        fprintf(sums, "past %lu %016llx\n", length, sumOf(output, 256));
    }
    if (!huge) return;
    const NSUInteger bytes = NSUInteger(9) << 28;
    const uint32_t far = uint32_t(bytes / 4 - 1024);
    id<MTLBuffer> large = memory(bytes);
    for (uint32_t i = 0; i < 1024; i++) words(large)[i] = i, words(large)[far + i] = i * 3;
    run(@"huge", @[large, output], {0, 0}, {{far, 0}}, thousand);
    expect(output, 1024, @"a buffer of 2.25 GiB", [](uint32_t i) { return i & 1 ? i * 3 : i; });
}

const char *fileOf(id<MTLDevice> device) { return class_getImageName([device class]) ?: "nowhere"; }      // where its driver was really loaded from

id<MTLDevice> deviceOf(NSString *path) {
    (void)MTLCopyAllDevices();      // Metal is set up before a device is added to it
    // From the bundle's own image: the system's driver, which Metal has loaded by now, has a class of the same name, and NSBundle gives that one.
    CFBundleRef bundle = CFBundleCreate(nullptr, (__bridge CFURLRef)[NSURL fileURLWithPath:path isDirectory:YES]);
    NSString *name = bundle && CFBundleLoadExecutable(bundle) ? (__bridge id)CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("NSPrincipalClass")) : nil;
    NSString *symbol = [@"OBJC_CLASS_$_" stringByAppendingString:name ?: @""];
    Class driver = name ? (__bridge Class)CFBundleGetDataPointerForName(bundle, (__bridge CFStringRef)symbol) : nil;
    const io_service_t port = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOAccelerator"));
    id<MTLDevice> made = driver && port ? [[driver alloc] initWithAcceleratorPort:port] : nil;
    if (port) IOObjectRelease(port);
    char asked[PATH_MAX], loaded[PATH_MAX];
    if (made && (!realpath(path.fileSystemRepresentation, asked) || !realpath(fileOf(made), loaded) || strncmp(asked, loaded, strlen(asked)))) {
        printf("asked for %s, but this is the driver of %s\n", path.fileSystemRepresentation, fileOf(made));
        return nil;
    }
    if (made) MTLAddDevice(made);
    return made;
}

}  // namespace

int main(int argc, char **argv) {
    @autoreleasepool {
        NSString *driver = argc > 2 && !strcmp(argv[1], "--driver") ? @(argv[2]) : nil;
        if (driver) argc -= 2, argv += 2;
        if (argc < 3 || !(sums = fopen(argv[2], "w"))) return puts("gpubuffers [--driver BUNDLE] FOLDER SUMS [huge]"), 2;
        NSURL *folder = [NSURL fileURLWithPath:@(argv[1]) isDirectory:YES];
        NSError *error;
        device = driver ? deviceOf(driver) : MTLCreateSystemDefaultDevice() ?: MTLCopyAllDevices().firstObject;
        if (!device) return puts("no device"), 1;
        queue = [device newCommandQueue];
        NSString *source = [NSString stringWithContentsOfURL:[folder URLByAppendingPathComponent:@"kernels.metal"] encoding:NSUTF8StringEncoding error:&error];
        NSString *list = [NSString stringWithContentsOfURL:[folder URLByAppendingPathComponent:@"list.txt"] encoding:NSUTF8StringEncoding error:&error];
        library = source && list ? [device newLibraryWithSource:source options:nil error:&error] : nil;
        if (!library) return printf("%s\n", error.localizedDescription.UTF8String), 1;
        printf("%s, %s\n", device.name.UTF8String, fileOf(device));
        randomKernels(list);
        for (int way = 0; way < Ways; way++)
            for (int round = 0; round < 6; round++) @autoreleasepool { writtenThenRead(Way(way), round); }
        edges(argc > 3);
        fclose(sums);
        printf("%u right, %u wrong\n", right, wrong);
        return wrong != 0;
    }
}
