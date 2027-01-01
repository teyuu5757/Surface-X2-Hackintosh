// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What WindowServer does when a frame comes late (SurfaceWatch.h): a thread that
// commits a frame every 8 ms, then works, waits, and has nothing to do.
#undef NDEBUG
#include <cassert>
#include <string>
#include "../../drivers/gpu/native/SurfaceWatch.h"
using namespace surface_watch;

extern "C" __attribute__((noinline)) unsigned deep_work(unsigned ms) {
    const uint64_t end=now()+ms*1000ull;
    volatile unsigned n=0;
    while (now()<end) n=n+1;
    return n;
}
extern "C" __attribute__((noinline)) unsigned glass_corner(unsigned ms) {return deep_work(ms)+1;}
static std::string said() {
    fflush(stderr);
    std::string all;char part[4096];
    FILE *f=fopen("watch.out","r");assert(f);
    for (size_t n;(n=fread(part,1,sizeof(part),f));) all.append(part,n);
    fclose(f);
    return all;
}
static unsigned beats,beatCommits;
static void beat(uint64_t at,unsigned commits) {assert(at);++beats;beatCommits=commits;}
static unsigned count(const std::string &all,const char *text) {
    unsigned n=0;
    for (size_t at=0;(at=all.find(text,at))!=std::string::npos;++at) ++n;
    return n;
}
int main() {
    assert(freopen("watch.out","w",stderr));setvbuf(stderr,nullptr,_IOLBF,0);
    // Not switched on: a call is only a call.
    assert(timed("off",[] {return glass_corner(8);}) && said().empty());
    watch().beatUs=100000;
    start(true,beat);start(true,nullptr);
    const auto frames=[](unsigned n) {for (unsigned i=0;i<n;i++) {usleep(7000);committed();}};
    frames(120);
    const std::string calm=said();
    assert(!count(calm,"slow:"));
    // Whoever asked is called at the first commit and then each tenth of a second here, with the commits so far: more than a
    // few times, and not at every commit. (How long 120 frames take depends on what else this Mac is doing.)
    assert(beats>=5 && beats<=60 && beatCommits>=1 && beatCommits<=120);
    // Work of its own, in no call of the renderer: seen by where the thread is.
    glass_corner(45);committed();
    frames(20);
    std::string all=said();
    assert(count(all,"pause:")>=1 && count(all,"deep_work")>=4 && count(all,"glass_corner")>=4 && count(all,"running=1")>=4);
    const size_t at=all.find("deep_work");
    assert(all.find("glass_corner",at)<all.find('\n',at));       // the caller is in the same line, after it
    // A slow call of the renderer has its name and its time.
    const int seven=timed("xm2v_render_pipeline_new",[] {glass_corner(20);return 7;});committed();
    assert(seven==7);
    // A wait counts on the thread that commits, and not on another.
    waited("wait_here",[] {usleep(15000);});
    std::thread([] {waited("wait_elsewhere",[] {usleep(15000);});}).join();
    committed();frames(20);
    all=said();
    assert(count(all,"op=xm2v_render_pipeline_new")==1 && count(all,"op=wait_here")==1 && !count(all,"wait_elsewhere"));
    // Nothing to draw for half a second and more is no pause.
    const unsigned before=count(all,"pause:");
    usleep(700000);committed();usleep(20000);
    assert(count(said(),"pause:")==before);
    // A limit to all of it, and one of their own to the stacks: these cannot use up the lines of the slow calls.
    watch().stacks=Watch::mostStacks;
    const unsigned stacksBefore=count(said(),"stack:");
    glass_corner(45);committed();frames(20);
    assert(count(said(),"stack:")==stacksBefore && count(said(),"pause:")==before);
    timed("still",[] {return glass_corner(8);});
    assert(count(said(),"op=still")==1);
    watch().lines=Watch::most-1;
    for (unsigned i=0;i<5;i++) slow("many",0,1);
    assert(count(said(),"op=many")==1);
    puts("PASS slow calls by name, a busy thread by its stack, no line for an idle one or after the limit");
}
