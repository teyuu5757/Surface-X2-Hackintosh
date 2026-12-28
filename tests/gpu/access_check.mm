// SPDX-License-Identifier: GPL-2.0-or-later
// Mac only. Compares SurfaceAccess.h with Metal's own reflection, for every
// vertex and fragment function of the given libraries. A slot that Metal
// calls writable must never be reported as read only.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <CommonCrypto/CommonDigest.h>
#include <dlfcn.h>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "../../drivers/gpu/metal-plugin/SurfaceLibrary.h"
#include "../../drivers/gpu/metal-plugin/SurfaceAccess.h"
using namespace surface29;
int main(int argc,char **argv) {
    @autoreleasepool {
        assert(argc>=3);
        void *lvp=dlopen(argv[1],RTLD_LOCAL|RTLD_LAZY);
        if (!lvp) {fprintf(stderr,"%s\n",dlerror());return 2;}
        air::Reader reader(lvp);assert(reader.ready);
        auto dev=MTLCreateSystemDefaultDevice();
        unsigned bad=0;
        for (int i=2;i<argc;i++) @autoreleasepool {
            NSError *error=nil;
            NSData *data=[NSData dataWithContentsOfFile:@(argv[i])];
            auto lib=[dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[i])] error:&error];
            if (!lib || !data) {NSLog(@"%@",error);return 2;}
            unsigned total=0,known=0,writable=0,checked=0,wide=0,wrong=0;
            double most=0,sum=0;
            for (NSString *name in lib.functionNames) @autoreleasepool {
                for (unsigned stage:{0u,1u}) {
                    library::Span bc{};library::Status container;
                    if (library::extract({(const uint8_t *)data.bytes,data.length},name.UTF8String,stage,bc,container)>library::Wrapped) continue;
                    ++total;
                    unsigned mask=0;
                    const auto before=std::chrono::steady_clock::now();
                    const bool ok=access::slots(reader,bc.p,bc.n,name.UTF8String,mask);
                    const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-before).count();
                    most=std::max(most,ms);sum+=ms;
                    if (!ok) {if (getenv("ACCESS_VERBOSE")) printf("  unknown %s\n",name.UTF8String);continue;}
                    ++known;writable+=mask!=0;
                    auto info=[lib reflectionForFunctionWithName:name];
                    if (!info) continue;
                    ++checked;
                    unsigned metal=0;
                    for (id<MTLBinding> b in info.bindings)
                        if (b.type==MTLBindingTypeBuffer && b.access!=MTLBindingAccessReadOnly && b.index<31) metal|=1u<<b.index;
                    if (metal&~mask) {++wrong;printf("  WRONG %s ours %08x metal %08x\n",name.UTF8String,mask,metal);}
                    wide+=(mask&~metal)!=0;
                }
            }
            printf("%s: functions=%u known=%u writable=%u reflected=%u stricter=%u wrong=%u mean=%.2fms max=%.2fms\n",
                   [[@(argv[i]) lastPathComponent] UTF8String],total,known,writable,checked,wide,wrong,total ? sum/total:0,most);
            bad+=wrong;
        }
        return bad!=0;
    }
}
