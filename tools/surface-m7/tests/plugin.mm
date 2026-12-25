// SPDX-License-Identifier: MIT
// Instantiate our own device directly. Port zero means no kernel access.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
@protocol SurfaceDeviceFactory
- (id)initWithAcceleratorPort:(unsigned)service;
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        assert(argc==2);
        NSBundle *b=[NSBundle bundleWithPath:@(argv[1])];
        NSError *error=nil;
        if (![b loadAndReturnError:&error]) {
            fprintf(stderr,"load: %s\n",error.localizedDescription.UTF8String);
            return 1;
        }
        Class cls=[b classNamed:@"SurfaceMetalR20Device"];
        assert(cls && cls==[b principalClass] && [cls isSubclassOfClass:NSClassFromString(@"_MTLDevice")]);
        id<MTLDevice> device=(id<MTLDevice>)[(id<SurfaceDeviceFactory>)[cls alloc] initWithAcceleratorPort:0];
        assert(device && [device conformsToProtocol:@protocol(MTLDevice)]);
        id<MTLCommandQueue> queue=[device newCommandQueue];
        assert(queue);
        for (size_t n : { 16383, 16384, 32768, 524288, 4194304, 4194308 }) {
            std::vector<unsigned char> bytes(n);
            for (size_t j=0;j<n;j++) bytes[j]=(unsigned char)(j^((j*7)>>3));
            id<MTLBuffer> src=[device newBufferWithBytes:bytes.data() length:n options:MTLResourceStorageModeShared];
            assert(src && src.contents && src.length==n && !memcmp(src.contents,bytes.data(),n));
            if (n%4) continue;
            id<MTLBuffer> dst=[device newBufferWithLength:n options:MTLResourceStorageModeShared];
            assert(dst && dst.contents);
            id<MTLCommandBuffer> cb=[queue commandBuffer];
            id<MTLBlitCommandEncoder> enc=[cb blitCommandEncoder];
            [enc copyFromBuffer:src sourceOffset:0 toBuffer:dst destinationOffset:0 size:n];
            [enc endEncoding];[cb commit];[cb waitUntilCompleted];
            assert(cb.status==MTLCommandBufferStatusCompleted && !memcmp(dst.contents,bytes.data(),n));
        }
        // No resource changes at encode time. Exercise read-after-write,
        // write-after-read, offsets and a mixed-size compatibility suffix.
        for (unsigned mixed=0;mixed<=1;++mixed) {
            id<MTLBuffer> a=[device newBufferWithLength:65536 options:MTLResourceStorageModeShared];
            id<MTLBuffer> b=[device newBufferWithLength:65536 options:MTLResourceStorageModeShared];
            assert(a && b);
            memset(a.contents,0xaa,65536);memset(b.contents,0x55,65536);
            id<MTLCommandBuffer> cb=[queue commandBuffer];
            id<MTLBlitCommandEncoder> enc=[cb blitCommandEncoder];
            [enc fillBuffer:a range:NSMakeRange(4096,20480) value:0xd6];
            [enc copyFromBuffer:a sourceOffset:4096 toBuffer:b destinationOffset:16 size:20480];
            if (mixed) [enc fillBuffer:b range:NSMakeRange(0,16) value:0xfe];
            [enc endEncoding];
            auto *x=(uint8_t *)a.contents,*y=(uint8_t *)b.contents;
            for (unsigned j=0;j<65536;j++) assert(x[j]==0xaa && y[j]==0x55);
            [cb commit];[cb waitUntilCompleted];
            assert(cb.status==MTLCommandBufferStatusCompleted);
            for (unsigned j=0;j<65536;j++) {
                assert(x[j]==(4096<=j && j<24576 ? 0xd6:0xaa));
                assert(y[j]==(16<=j && j<20496 ? 0xd6:mixed && j<16 ? 0xfe:0x55));
            }
        }
        for (unsigned mixed=0;mixed<3;mixed++) {
            auto *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                         width:64 height:64 mipmapped:NO];
            desc.storageMode=MTLStorageModeShared;
            desc.usage=MTLTextureUsageRenderTarget;
            id<MTLTexture> dst=[device newTextureWithDescriptor:desc];
            assert(dst);
            std::vector<uint32_t> pixels(4096,0xfbeabd61);
            MTLRegion all=MTLRegionMake2D(0,0,64,64);
            [dst replaceRegion:all mipmapLevel:0 withBytes:pixels.data() bytesPerRow:256];
            auto *pass=[MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture=dst;
            pass.colorAttachments[0].loadAction=MTLLoadActionClear;
            pass.colorAttachments[0].storeAction=MTLStoreActionStore;
            pass.colorAttachments[0].clearColor=MTLClearColorMake(.25,.5,.75,1);
            id<MTLCommandBuffer> cb=[queue commandBuffer];
            id<MTLRenderCommandEncoder> enc=[cb renderCommandEncoderWithDescriptor:pass];
            assert(enc);
            if (mixed==1) [enc setViewport:(MTLViewport){0,0,64,64,0,1}];
            [enc endEncoding];
            if (mixed==2) {
                pass.colorAttachments[0].clearColor=MTLClearColorMake(1,0,0,1);
                [[cb renderCommandEncoderWithDescriptor:pass] endEncoding];
            }
            [dst getBytes:pixels.data() bytesPerRow:256 fromRegion:all mipmapLevel:0];
            for (auto v:pixels) assert(v==0xfbeabd61);
            [cb commit];[cb waitUntilCompleted];
            assert(cb.status==MTLCommandBufferStatusCompleted);
            [dst getBytes:pixels.data() bytesPerRow:256 fromRegion:all mipmapLevel:0];
            for (auto v:pixels) assert(v==(mixed==2 ? 0xffff0000:0xff4080bf));
        }
        // A padded mask and a full desktop both exercise attachment clears
        // outside the 64x64 shader probe. Inspect every row, including the
        // last, shorter stripe. Abandoned commands must leave pixels alone.
        for (size_t width : {37u,2880u}) {
            bool mask=width==37;
            size_t height=mask ? 17:1920;
            auto fmt=mask ? MTLPixelFormatR8Unorm:MTLPixelFormatBGRA8Unorm;
            size_t pitch=width*(mask ? 1:4);
            auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:width
                                                                       height:height mipmapped:NO];
            td.storageMode=MTLStorageModeShared;
            td.usage=MTLTextureUsageRenderTarget;
            id<MTLTexture> tex=[device newTextureWithDescriptor:td];
            assert(tex);
            auto region=MTLRegionMake2D(0,0,width,height);
            std::vector<uint8_t> image(pitch*height,0x2a);
            [tex replaceRegion:region mipmapLevel:0 withBytes:image.data() bytesPerRow:pitch];
            for (unsigned commit=0;commit<2;commit++) {
                auto *pass=[MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture=tex;
                pass.colorAttachments[0].loadAction=MTLLoadActionClear;
                pass.colorAttachments[0].storeAction=MTLStoreActionStore;
                pass.colorAttachments[0].clearColor=MTLClearColorMake(1,0,0,1);
                id<MTLCommandBuffer> cb=[queue commandBuffer];
                id<MTLRenderCommandEncoder> enc=[cb renderCommandEncoderWithDescriptor:pass];
                assert(enc);
                [enc setViewport:(MTLViewport){0,0,double(width),double(height),0,1}];
                [enc endEncoding];
                if (commit) {
                    [cb commit];[cb waitUntilCompleted];
                    assert(cb.status==MTLCommandBufferStatusCompleted);
                }
                [tex getBytes:image.data() bytesPerRow:pitch fromRegion:region mipmapLevel:0];
                for (size_t j=0;j<image.size();j++)
                    assert(image[j]==(!commit ? 0x2a:mask || (j&2) ? 255:0));
            }
        }
        puts("PASS padded R8 and 2880x1920 BGRA load, last stripe and abandoned buffer");
        puts("PASS render texture clear, mixed pass, deferred commit and readback");
        puts("PASS local Metal plug-in, six uploads, five copies, deferred fill, dependency and mixed blits");
    }
}
