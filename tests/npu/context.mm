// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What one Espresso network leaves to another (drivers/npu/user/patches/0012). First with Espresso played, which counts its contexts and keeps others out after some networks, as the real
// one does; then, with two arguments, with two of the system's own networks.
#undef NDEBUG
#import <Foundation/Foundation.h>
#include "ane_bridge/X1EAneCore.hpp"
#include "ane_bridge/X1EAneEspressoCpu.hpp"
#include <cassert>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <map>
#include <thread>
using namespace x1e_ane;

struct Context { bool left = false, gone = false; int plans = 0; };
struct Plan { Context *in; bool loaded = false; float data[64] = {}; };
static std::atomic<int> alive, plans, made, inside; static std::mutex all; static std::map<Context *, bool> contexts;
struct Alone { Alone() { assert(inside++ == 0); } ~Alone() { --inside; } };      // the service lets one at a time load or unload
static void *create(int engine, int) { Alone a; assert(!engine); ++alive; ++made; auto *c = new Context; std::lock_guard<std::mutex> l(all); contexts[c] = true; return c; }
static int destroy(void *p) { Alone a; std::lock_guard<std::mutex> l(all); auto *c = (Context *)p; assert(contexts.erase(c) && !c->plans); delete c; --alive; return 0; }
static Context *good(void *p) { auto *c = (Context *)p; std::lock_guard<std::mutex> l(all); assert(contexts.count(c)); return c; }
static void *plan(void *c, int) { Alone a; auto *p = new Plan{good(c)}; ++p->in->plans; ++plans; return p; }
static int unplan(void *v) { Alone a; auto *p = (Plan *)v; good(p->in); --p->in->plans; --plans; delete p; return 0; }
static int add(void *v, const char *path, int storage, EspressoNetHandle *n)
{
    Alone a; auto *p = (Plan *)v; auto *c = good(p->in); const std::string s = path; assert(storage == 65568); *n = {};
    if (s.find("broken") != s.npos) return -2;
    if (s.find("hit") != s.npos && c->left) return -5;
    if (s.find("leaves") != s.npos) c->left = true;
    p->loaded = true; return 0;
}
static int build(void *v) { Alone a; auto *p = (Plan *)v; good(p->in); return p->loaded ? 0 : -1; }
static int run(void *v) { auto *p = (Plan *)v; good(p->in); assert(p->loaded); return 0; }         // without the lock: another one may be loading
static const char *in(EspressoNetHandle, uint64_t i) { return i ? nullptr : "x"; }
static const char *out(EspressoNetHandle, uint64_t i) { return i ? nullptr : "y"; }
static int declare(EspressoNetHandle, const char *) { return 0; }
static int bind(EspressoNetHandle, const char *, EspressoBuffer *b, int, int, int) { static float data[64]; *b = {}; b->data = data; b->width = b->height = 2; b->channels = b->batch_number = 1; return 0; }
static std::unique_ptr<EspressoCpuPlan> load(const char *name) { auto p = std::make_unique<EspressoCpuPlan>(); p->net_path = name; (void)p->rebuild(nullptr); return p; }

static void played()
{
    auto &api = g_espresso_cpu_api();
    api.loaded = api.ok_syms = true; api.create_context = create; api.context_destroy = decltype(api.context_destroy)(destroy); api.create_plan = plan; api.plan_destroy = decltype(api.plan_destroy)(unplan);
    api.plan_add_network = add; api.plan_build = build; api.plan_execute_sync = run; api.get_input_blob_name = in; api.get_output_blob_name = out; api.declare_input = declare; api.declare_output = declare; api.bind_buffer = decltype(api.bind_buffer)(bind);
    { // One that leaves something behind, then one that is hit by it, in both orders; each works on whatever the other does, and its context goes with it.
        auto a = load("good"), b = load("leaves"), c = load("hit"), d = load("leaves"), e = load("hit"); assert(a->ready && b->ready && c->ready && d->ready && e->ready && plans == 5 && alive == 5);
        b.reset(); d.reset(); assert(alive == 3); for (auto *p : {a.get(), c.get(), e.get()}) assert(!run(p->plan)); c->evict_idle_plans(); assert(alive == 2 && plans == 2);
        assert(c->rebuild(nullptr) && !run(c->plan) && alive == 3); }
    assert(!alive && !plans);
    { // What cannot be loaded at all: nothing of a hundred tries stays, neither alone nor beside a good one.
        auto a = load("good"); for (int i = 0; i < 100; ++i) { auto p = load("broken"); assert(!p->ready && p->fail_reason == "espresso_plan_add_network failed" && alive == 1 && plans == 1); } assert(!run(a->plan)); }
    assert(!alive && !plans);
    { // Many programs at once.
        std::vector<std::thread> t; static const char *const names[] = {"good", "leaves", "hit", "broken"};
        for (unsigned k = 0; k < 8; ++k) t.emplace_back([k] { std::unique_ptr<EspressoCpuPlan> mine[3]; unsigned r = k * 977 + 1;
            for (int i = 0; i < 2000; ++i) { r = r * 1103515245 + 12345; const unsigned n = (r >> 16) % 4; auto &p = mine[(r >> 20) % 3]; p = load(names[n]); assert(p->ready == (n != 3)); for (auto &q : mine) if (q && q->ready) assert(!run(q->plan)); } });
        for (auto &x : t) x.join(); }
    assert(!alive && !plans && made > 16000); puts("PASS a context for every plan: nobody hits another, nothing stays");
}

static double inUse() { malloc_statistics_t t; malloc_zone_statistics(nullptr, &t); return t.size_in_use / 1048576.; }
static std::shared_ptr<EspressoCpuPlan> open(const char *path) { auto p = compile_espresso_cpu_from_url([NSURL fileURLWithPath:@(path)]); assert(p); return p; }
static std::vector<float> answer(EspressoCpuPlan &p)
{
    auto *s = p.shape_cache.back().get(); for (auto &b : s->inputs) for (size_t i = 0; i < b.elms(); ++i) static_cast<float *>(b.bound->data)[i] = float(i % 7) / 8;
    assert(!g_espresso_cpu_api().plan_execute_sync(s->plan)); const auto &o = s->outputs[0]; const float *d = static_cast<const float *>(o.bound->data); return {d, d + o.elms()};
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc < 3) { played(); return 0; }
        std::vector<float> alone; { auto h = open(argv[2]); assert(h->ready); alone = answer(*h); }
        auto before = open(argv[2]); auto l = open(argv[1]); auto h = open(argv[2]); assert(before->ready && l->ready);
        if (!h->ready) { fprintf(stderr, "%s: %s\n", argv[2], h->fail_reason.c_str()); return 1; }
        assert(answer(*h) == alone && answer(*before) == alone); l.reset(); assert(answer(*h) == alone); h.reset(); before.reset();
        const double first = inUse(); for (int i = 0; i < 20; ++i) @autoreleasepool { auto a = open(argv[1]), b = open(argv[2]); assert(a->ready && b->ready); } const double last = inUse();
        printf("in use after the first %.2f, after 20 more %.2f MiB\n", first, last); assert(last < first + 1); puts("PASS the system's own networks");
    }
}
