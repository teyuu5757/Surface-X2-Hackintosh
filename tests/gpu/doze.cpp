// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/gpu/turnip/Doze.h: programs that want the GPU while it is about to sleep, sleeps, comes back or ends, in EVERY order in which their steps can follow each other. The code is the driver's own. Around
// it, in a few lines, is what the driver and the shared core do with it: submit, drive, place and retired (GpuDevice.cpp, GpuScheduler.cpp), and the service's round with the way down and up (GpuTrial.h, nap;
// SurfaceTurnip.cpp, halt, revive and stop).
//
// Each thread has a stack of its own here and stops before every access to something that is shared. What is going on is then wholly in those stacks and in World; both are kept, and put back to try the
// other threads from there. A state that was there before is not followed again, so all orders are gone through although they are more than could be counted out. Orders of the steps as they are in the code:
// what a processor may change in it is not looked at, for which every access in Doze.h is sequentially consistent.
//
// No wait ends by itself here. In the driver every one does, after 20 or 100 ms, and would hide what is wrong.
//
// What has to hold. Nobody is at a GPU without power. None goes down with a job on it or somebody at it. At the end every job has run, or its program was told that the driver has ended, and nobody waits. And
// from every state there is a way to the end.
#undef NDEBUG
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>
#include DOZE
#ifndef __aarch64__
#error "the change of stacks is written for arm64"
#endif

// What a function may expect to find again is put on the stack, so that nothing of a thread is anywhere else.
extern "C" void change(void **from,void *to);
__asm__(".text\n.p2align 2\n.globl _change\n_change:\n"
    "sub sp,sp,#176\nstp x19,x20,[sp]\nstp x21,x22,[sp,#16]\nstp x23,x24,[sp,#32]\nstp x25,x26,[sp,#48]\nstp x27,x28,[sp,#64]\nstp x29,x30,[sp,#80]\n"
    "stp d8,d9,[sp,#96]\nstp d10,d11,[sp,#112]\nstp d12,d13,[sp,#128]\nstp d14,d15,[sp,#144]\nstp xzr,xzr,[sp,#160]\n"
    "mov x9,sp\nstr x9,[x0]\nmov sp,x1\n"
    "ldp x19,x20,[sp]\nldp x21,x22,[sp,#16]\nldp x23,x24,[sp,#32]\nldp x25,x26,[sp,#48]\nldp x27,x28,[sp,#64]\nldp x29,x30,[sp,#80]\n"
    "ldp d8,d9,[sp,#96]\nldp d10,d11,[sp,#112]\nldp d12,d13,[sp,#128]\nldp d14,d15,[sp,#144]\nadd sp,sp,#176\nret\n");

enum {Most=5,StackBytes=16384};
// What one waits for: he goes on only when it is there. To let him look again and again would be no other order.
enum Waits : uint32_t {Nothing,Woken,Called,Work,Quiet,Users};
struct Io {
    static constexpr uint32_t patience=2,belt=100;
    static void between();
    static bool stopped();
    static bool busy();
    static void pause();
    static void arm(const void *event,uint32_t ms);
    static void sleep();
    static void disarm();
    static void wake(const void *event);
};
struct World {
    Doze<Io> nap;
    uint32_t stopped,halted,power,line,running,worker,lit,ends;     // LINE: jobs that wait in the core; RUNNING: on a ring; WORKER: its thread is called; LIT: the nap is over; ENDS: and then the driver
    uint32_t given,done,looked,told;                                // jobs handed in, and run; looks at the GPU's tables, and who was told that there is none any more
    uint32_t spare,down,holders,working;                                  // between a begin() that was true and the power's return; who has the GPU by acquire(); programs that are not through
    uint32_t over[Most],waits[Most],armed[Most],woken[Most];        // ARMED: 1 for Doze::on, 2 for its wish
};
// Not static: change() is to be seen as something that may alter them.
World w;
alignas(16) char stacks[Most][StackBytes];
void *at[Most],*home;
unsigned many,running;
static std::function<void()> does[Most];
static const char *what="";
static void fail(const char *why) {printf("doze: %s: %s\n",what,why);exit(1);}
#define HOLDS(x) do {if (!(x)) fail(#x);} while (0)

static void stop(Waits waits=Nothing) {w.waits[running]=waits;change(&at[running],home);}
void Io::between() {stop();}
bool Io::stopped() {stop();return w.stopped;}
bool Io::busy() {stop();return w.running;}
void Io::pause() {stop();}
void Io::arm(const void *event,uint32_t) {stop();w.armed[running]=event==&w.nap.on ? 1:2;w.woken[running]=0;}
void Io::sleep() {stop(Woken);w.armed[running]=w.woken[running]=0;}
void Io::disarm() {w.armed[running]=w.woken[running]=0;}
void Io::wake(const void *event) {stop();for (unsigned i=0;i<many;i++) if (w.armed[i]==(event==&w.nap.on ? 1u:2u)) w.woken[i]=1;}

// The shared core. Its lock is held from one stop to the next.
static void drive()
{
    stop();
    if (!w.line) return;
    if (!w.nap.acquire()) return;
    ++w.holders;
    stop();
    HOLDS(w.power && !w.down);
    if (!w.halted) {w.running+=w.line;w.line=0;}
    stop();
    HOLDS(w.power && !w.down);
    --w.holders;
    w.nap.release();
}
static void submit()
{
    stop();
    ++w.line;++w.given;
    if (w.nap.awake()) drive();
    else {stop();w.worker=1;}
}
static void program(unsigned jobs) {while (jobs--) submit();--w.working;}
static void worker()
{
    for (;;) {
        stop(Called);
        if (!w.worker) return;
        w.worker=0;
        drive();
    }
}
// Memory without pages (GpuDevice::hollow).
static void looks()
{
    if (w.nap.acquire()) {
        ++w.holders;
        stop();
        HOLDS(w.power && !w.down);
        ++w.looked;--w.holders;
        w.nap.release();
    } else ++w.told;
    --w.working;
}
// The service's thread: a round, and a nap whenever it can, NAPS times.
static void service(unsigned naps)
{
    for (;;) {
        stop();
        w.done+=w.running;w.running=0;
        drive();
        if (naps && w.nap.begin()) {
            --naps;
            HOLDS(!w.running && !w.holders);
            w.down=1;
            stop();
            w.halted=1;
            stop();
            w.power=0;
            while (!w.lit && w.nap.quiet(20)) {}
            if (w.lit && w.ends) {
                stop();
                w.stopped=1;
                w.nap.rouse();
                return;
            }
            stop();
            w.power=1;w.down=0;
            w.nap.rouse();
            stop();
            w.halted=0;
            drive();
        } else if (naps) stop(Users);
        else {
            stop(Work);
            if (!w.line && !w.running && !w.working && !w.worker) return;
        }
    }
}
// The display is lit, or the machine goes down. SOON: at any moment; otherwise only when nobody wants anything any more, so that a call that got lost is not made good by it.
static void light(bool soon) {stop(soon ? Nothing:Quiet);w.lit=1;}

static bool ready(unsigned i)
{
    if (w.over[i]) return false;
    switch (w.waits[i]) {
    // The service looks at the display every 20 ms; that end of its rest is the only one that is let happen.
    case Woken: return w.woken[i] || (w.armed[i]==2 && w.lit);
    case Called: return w.worker || !w.working;
    case Work: return w.line || w.running || (!w.working && !w.worker);
    case Quiet: {
        // Everybody else is through or waits, and the GPU's work is done.
        return !w.working && !w.line && !w.running && !w.worker;
    }
    default: return true;
    }
}
struct Kept {World world;unsigned bytes[Most];std::vector<char> stack;std::vector<unsigned> next;bool end;};
static void enter() {does[running]();w.over[running]=1;change(&at[running],home);abort();}
static uint64_t mix(uint64_t h,const void *p,size_t n)
{
    const auto *b=static_cast<const char *>(p);
    for (;n>=8;n-=8,b+=8) {uint64_t v;memcpy(&v,b,8);h=(h^v)*0x9e3779b97f4a7c15u;h^=h>>29;}
    return h;
}
static unsigned long long all,steps;
static void orders(const char *name,const std::function<void()> &make,const std::function<void()> &good)
{
    what=name;
    memset(&w,0,sizeof w);memset(stacks,0,sizeof stacks);
    w.power=1;many=0;
    make();
    for (unsigned i=0;i<many;i++) {
        auto *const sp=reinterpret_cast<uint64_t *>(stacks[i]+StackBytes-176);
        sp[11]=reinterpret_cast<uint64_t>(&enter);      // x30
        at[i]=sp;
    }
    static_assert(sizeof(World)%8==0);
    std::vector<Kept> states;
    std::unordered_map<uint64_t,std::vector<unsigned>> known;
    const auto keep=[&]() -> std::pair<unsigned,bool> {
        Kept k{};
        k.world=w;
        uint64_t h=mix(1,&w,sizeof w);
        for (unsigned i=0;i<many;i++) {
            const char *const from=static_cast<char *>(at[i]),*const to=stacks[i]+StackBytes;
            k.bytes[i]=w.over[i] ? 0:unsigned(to-from);
            k.stack.insert(k.stack.end(),to-k.bytes[i],to);
            h=mix(h,&k.bytes[i],0)+k.bytes[i];
        }
        h=mix(h,k.stack.data(),k.stack.size());
        for (const unsigned n:known[h]) if (!memcmp(&states[n].world,&k.world,sizeof(World)) && !memcmp(states[n].bytes,k.bytes,sizeof k.bytes) && states[n].stack==k.stack) return {n,false};
        known[h].push_back(unsigned(states.size()));
        states.push_back(std::move(k));
        if (states.size()>6000000) fail("more states than expected");
        return {unsigned(states.size()-1),true};
    };
    const auto back=[&](unsigned n) {
        const Kept &k=states[n];
        w=k.world;
        const char *p=k.stack.data();
        for (unsigned i=0;i<many;i++) {at[i]=stacks[i]+StackBytes-k.bytes[i];memcpy(at[i],p,k.bytes[i]);p+=k.bytes[i];}
    };
    std::vector<unsigned> todo{keep().first};
    while (!todo.empty()) {
        const unsigned from=todo.back();
        todo.pop_back();
        back(from);
        unsigned can[Most],n=0,left=0;
        for (unsigned i=0;i<many;i++) {left+=!w.over[i];if (ready(i)) can[n++]=i;}
        if (!left) {
            HOLDS(!w.nap.users && !w.nap.waiting && !w.holders && !w.running);
            good();
            states[from].end=true;
            continue;
        }
        if (!n) fail("they wait for each other");
        for (unsigned i=0;i<n;i++) {
            if (i) back(from);
            running=can[i];
            w.waits[running]=Nothing;
            change(&home,at[running]);
            ++steps;
            const auto [to,fresh]=keep();
            states[from].next.push_back(to);
            if (fresh) todo.push_back(to);
        }
    }
    // Whether the end can be reached from everywhere, backwards from the ends.
    std::vector<std::vector<unsigned>> before(states.size());
    std::vector<bool> ends(states.size());
    for (unsigned i=0;i<states.size();i++) {for (const unsigned to:states[i].next) before[to].push_back(i);if (states[i].end) {ends[i]=true;todo.push_back(i);}}
    HOLDS(!todo.empty());
    while (!todo.empty()) {const unsigned i=todo.back();todo.pop_back();for (const unsigned b:before[i]) if (!ends[b]) {ends[b]=true;todo.push_back(b);}}
    for (unsigned i=0;i<states.size();i++) if (!ends[i]) fail("there is no way to the end any more");
    all+=states.size();
    if (getenv("DOZE_SHOW")) printf("%-40s %zu states\n",name,states.size());
}
static void add(std::function<void()> thread) {does[many++]=std::move(thread);}

int main()
{
    const auto ran=[] {HOLDS(w.done==w.given && !w.line && !w.told);};
    orders("a program and its worker, three naps",[] {w.working=1;add([] {service(3);});add([] {program(2);});add(worker);add([] {light(false);});},[&] {ran();HOLDS(w.done==2);});
    orders("two programs",[] {w.working=2;add([] {service(1);});add([] {program(1);});add([] {program(1);});add(worker);add([] {light(false);});},[&] {ran();HOLDS(w.done==2);});
    orders("somebody at the tables",[] {w.working=2;add([] {service(2);});add([] {program(1);});add(looks);add(worker);add([] {light(false);});},[&] {ran();HOLDS(w.done==1 && w.looked==1);});
    orders("the display is lit at any moment",[] {w.working=1;add([] {service(2);});add([] {program(2);});add(worker);add([] {light(true);});},[&] {ran();HOLDS(w.done==2);});
    orders("somebody calls for the clock",[] {w.working=1;add([] {service(2);});add([] {program(1);});add(worker);add([] {w.nap.call();});add([] {light(false);});},[&] {ran();HOLDS(w.done==1);});
    orders("the end at any moment",[] {w.working=2;w.ends=1;add([] {service(1);});add([] {program(1);});add(looks);add(worker);add([] {light(true);});},
        [] {HOLDS(w.looked+w.told==1 && (w.stopped || w.done==w.given) && w.done+w.line==w.given);});
    printf("doze: every order of six cases, %llu states, %llu steps: ok\n",all,steps);
}
