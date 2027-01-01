// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.8. macOS's own OpenGL renderer over the plug-in's device, on the host.
//
// CGL loads AppleMetalOpenGLRenderer.bundle for an accelerator that names it
// (IOGLBundleName, X1ECpuMetal.cpp), and that renderer ends the process, with
// "Unknown GPU!!", when the device is in no Apple family it knows. Safari was
// ended so on the Surface, about two seconds after its start. Here MTLCopyAllDevices
// answers with the plug-in's device alone, so the renderer takes that one.
// Drawing with OpenGL is another matter: it needs newFunctionWithGLCoreIR:, which neither xnulinux nor this plug-in has.
//     gl_check <bundle> <device class>       (with this file's library inserted)
#define GL_SILENCE_DEPRECATION
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl3.h>
#include <cstdio>
#include <dlfcn.h>
#include <objc/runtime.h>

@protocol DeviceFactory
- (instancetype)initWithAcceleratorPort:(unsigned)port;
@end

#ifdef GL_CHECK_LIBRARY
extern "C" __attribute__((visibility("default"))) id<MTLDevice> gl_check_device;
id<MTLDevice> gl_check_device=nil;
static NSArray<id<MTLDevice>> *onlyOurs() NS_RETURNS_RETAINED;
static NSArray<id<MTLDevice>> *onlyOurs() {
    return gl_check_device ? [[NSArray alloc] initWithObjects:gl_check_device,nil]:MTLCopyAllDevices();
}
__attribute__((used,section("__DATA,__interpose"))) static struct {const void *with,*what;} swap[]={
    {reinterpret_cast<const void *>(&onlyOurs),reinterpret_cast<const void *>(&MTLCopyAllDevices)}};
#else
int main(int argc,char **argv) {
    @autoreleasepool {
        if (argc!=3) return 2;
        auto *ours=static_cast<__strong id<MTLDevice> *>(dlsym(RTLD_DEFAULT,"gl_check_device"));
        NSBundle *bundle=[NSBundle bundleWithPath:@(argv[1])];
        Class kind=[bundle load] ? [bundle classNamed:@(argv[2])]:Nil;
        id<MTLDevice> device=kind ? (id<MTLDevice>)[(id<DeviceFactory>)[kind alloc] initWithAcceleratorPort:0]:nil;
        if (!ours || !device) {fprintf(stderr,"FAIL no device\n");return 1;}
        // The renderer looks for the accelerator of the display by its number in the registry: this Mac's.
        const uint64_t number=MTLCreateSystemDefaultDevice().registryID;
        class_replaceMethod(object_getClass(device),@selector(registryID),imp_implementationWithBlock(^uint64_t(id) {return number;}),"Q@:");
        *ours=device;
        // Only for the renderer: everybody else hears what the device itself says.
        const bool other=[device supportsFamily:MTLGPUFamilyApple7] || [device supportsFamily:MTLGPUFamilyApple5];
        const CGLPixelFormatAttribute want[]={kCGLPFAOpenGLProfile,CGLPixelFormatAttribute(kCGLOGLPVersion_3_2_Core),kCGLPFAAccelerated,
                                              kCGLPFAColorSize,CGLPixelFormatAttribute(24),CGLPixelFormatAttribute(0)};
        CGLPixelFormatObj format=nullptr;GLint n=0;CGLContextObj context=nullptr;
        const CGLError chosen=CGLChoosePixelFormat(want,&format,&n);
        const CGLError made=format ? CGLCreateContext(format,nullptr,&context):kCGLBadPixelFormat;
        printf("pixel format %d (%d), context %d\n",chosen,n,made);
        if (chosen || made || CGLSetCurrentContext(context)) {printf("FAIL no context\n");return 1;}
        printf("renderer: %s, %s\n",glGetString(GL_RENDERER),glGetString(GL_VERSION));
        const bool named=strstr(reinterpret_cast<const char *>(glGetString(GL_RENDERER)),device.name.UTF8String)!=nullptr;
        CGLSetCurrentContext(nullptr);CGLDestroyContext(context);CGLDestroyPixelFormat(format);
        const bool good=!other && named;
        printf("%s OpenGL's renderer takes the plug-in's device, family to others %d\n",good ? "PASS":"FAIL",other);
        return !good;
    }
}
#endif
