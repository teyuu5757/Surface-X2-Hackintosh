// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The copy that the neural engine's service keeps of a network in a temporary place (drivers/npu/user/patches/0009): persist.inc is that function as the service has it.
#undef NDEBUG
#import <Foundation/Foundation.h>
#include <cassert>
#include <cstdio>
#include <string>
static std::string kCacheDirPath;
static std::string sanitize_cache_id(const std::string &raw) { return raw; }
#include "persist.inc"

static NSFileManager *fm;
static std::string make(const std::string &path, std::initializer_list<const char *> files)
{
    assert([fm createDirectoryAtPath:@(path.c_str()) withIntermediateDirectories:YES attributes:nil error:nil]);
    for (const char *f : files) assert([@(f) writeToFile:@((path + "/" + f).c_str()) atomically:NO encoding:NSUTF8StringEncoding error:nil]);
    return path;
}
static NSUInteger count(const std::string &path) { NSArray *a = [fm contentsOfDirectoryAtPath:@(path.c_str()) error:nil]; return a ? a.count : NSNotFound; }

int main(int, char **argv)
{
    @autoreleasepool {
        fm = NSFileManager.defaultManager;
        const std::string base = argv[1]; kCacheDirPath = make(base + "/cache", {});
        const std::string network = make(base + "/A.tmp.1_2.bundle", {"model.mil", "weights1.bin", "other.txt"}), espresso = make(base + "/B.tmp.3_4.bundle", {"model.espresso.net", "model.espresso.weights"});
        const std::string weights = make(base + "/C.tmp.5_6.bundle", {"weights.bin"}), lasting = make(base + "/D.bundle", {"model.mil"});
        // Nothing to copy, no folder: an Espresso network, weights alone, a place that is gone, a lasting one, none at all. The answer is where it is now, as before.
        for (const std::string &s : {espresso, weights, base + "/E.tmp.7_8.bundle", lasting, std::string()}) assert(persist_tmp_mil_dir("none", s) == s && !count(kCacheDirPath));
        // A network: the two kinds of files and no other, and again over what is there.
        for (int i = 0; i < 2; ++i) { assert(persist_tmp_mil_dir("x1e_1", network) == kCacheDirPath + "/x1e_1.mil" && count(kCacheDirPath) == 1 && count(kCacheDirPath + "/x1e_1.mil") == 2); }
        assert([[NSString stringWithContentsOfFile:@((kCacheDirPath + "/x1e_1.mil/weights1.bin").c_str()) encoding:NSUTF8StringEncoding error:nil] isEqual:@"weights1.bin"]);
        puts("PASS the copy of a temporary network: a folder only if there is something to put into it");
    }
}
