// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The neural engine that programs see (AneDoor.h, AneQueue.h): programs ask, a service in x1e-aned's place answers, and the NPU reaches the pictures.
#include "Run.h"
#include "Kernel.h"
#include <atomic>
#include "../../drivers/npu/AneDoor.h"
#include "../../drivers/npu/NpuDoor.h"
surface12::NpuHost surface12::npuHost;
surface12::AneHost surface12::aneHost;
using Pictures = AneSurfaces;
using Args = IOExternalMethodArguments;

static ANEDriver engine;
static X1EAneTunnel tunnel;
static IOUserClient *open(IOService &s, task_t task, unsigned type)
{
    IOUserClient *c = nullptr;
    return s.newUserClient(task, nullptr, type, nullptr, &c) ? nullptr : c;
}
static void close(IOUserClient *&c) { (void)c->clientClose(); c->release(); c = nullptr; }

// A request to calculate, as Apple's framework makes it on 26C60.
struct Request {
    std::vector<uint8_t> b = std::vector<uint8_t>(3152);
    void put(size_t at, uint64_t v, unsigned n) { memcpy(&b[at], &v, n); }
    Request(uint64_t program, std::vector<uint32_t> in, std::vector<uint32_t> out)
    {
        put(0, program, 8); put(8, 0x1122334455667788, 8); put(0x20, in.size(), 4); put(0x81c, out.size(), 4);
        in.insert(in.end(), out.begin(), out.end());
        for (size_t i = 0; i < in.size() && 0x24 + 4 * i < 0x420; ++i) put(0x24 + 4 * i, in[i], 4);
    }
};
struct Said { int rc; std::vector<uint8_t> out; std::vector<uint64_t> scalars; };
static Said call(IOUserClient *c, task_t task, uint32_t selector, const std::vector<uint8_t> &in, uint32_t room = 64, bool later = false, bool large = false)
{
    nowTask = task;
    Said s{0, std::vector<uint8_t>(room, 0xee), {7, 7}};
    const uint64_t one[2] = {0, 5};
    uint64_t back[2] = {7, 7};
    io_user_reference_t name[8] = {1, 2, 3, 4};
    IOMemoryDescriptor from{in}, to{s.out};
    Args a{large ? nullptr : in.data(), uint32_t(in.size()), large ? nullptr : s.out.data(), room};
    if (large) { a.structureInputDescriptor = &from; a.structureOutputDescriptor = &to; }
    a.scalarInput = one; a.scalarInputCount = 2; a.scalarOutput = back; a.scalarOutputCount = 2;
    if (later) { a.asyncWakePort = 99; a.asyncReference = name; }
    s.rc = c->externalMethod(selector, &a, nullptr, nullptr, nullptr);
    if (large) s.out = to.data;
    if (!s.rc) s.out.resize(a.structureOutputSize);
    s.scalars.assign(back, back + a.scalarOutputCount);
    return s;
}
// The service: it adds one to every byte of the first picture and puts the result into the last.
struct Service {
    IOUserClient *c = open(tunnel, 1, 0);
    std::atomic<bool> stop{false}, mute{false};
    std::atomic<unsigned> seen{0}, failed{0};
    std::vector<uint64_t> kept;
    std::vector<std::thread> threads;
    int next(X1ECdspAneReq &r, unsigned ms = 50)
    {
        const X1ECdspAneDequeueIn in{ms, 0};
        Args a{&in, sizeof in, &r, sizeof r};
        return c->externalMethod(X1ECdspMethodAneDequeue, &a, nullptr, nullptr, nullptr);
    }
    int done(const X1ECdspAneResp &r) { Args a{&r, sizeof r, nullptr, 0}; return c->externalMethod(X1ECdspMethodAneComplete, &a, nullptr, nullptr, nullptr); }
    int picture(uint32_t number, bool write, std::vector<uint8_t> &data, uint64_t offset = 0)
    {
        X1ECdspSurfaceRWIn in{number, write, offset, data.size(), data.empty() ? 0 : reinterpret_cast<uint64_t>(data.data())};
        X1ECdspSurfaceRWOut out{};
        Args a{&in, sizeof in, &out, sizeof out};
        const int rc = c->externalMethod(X1ECdspMethodSurfaceRW, &a, nullptr, nullptr, nullptr);
        if (!rc && data.empty()) data.resize(out.surfaceCap);
        if (!rc && in.len) assert(out.bytesDone == in.len);
        return rc;
    }
    void answer(const X1ECdspAneReq &r)
    {
        X1ECdspAneResp a{};
        a.reqId = r.reqId;
        if (r.selector == 2) {
            uint32_t in, out, first, last;
            memcpy(&in, r.structIn + 0x20, 4); memcpy(&out, r.structIn + 0x81c, 4);
            memcpy(&first, r.structIn + 0x24, 4); memcpy(&last, r.structIn + 0x24 + 4 * (in + out - 1), 4);
            std::vector<uint8_t> data;
            if (picture(first, false, data) || picture(first, false, data)) ++failed;
            for (auto &b : data) ++b;
            if (picture(last, true, data)) ++failed;
            a.structOutSz = r.structOutCap < 64 ? r.structOutCap : 64;
            memcpy(a.structOut, r.structIn, 16);
            if (r.isAsync) { a.sendAsync = 1; a.asyncRefCnt = 13; for (unsigned i = 0; i < 13; ++i) a.asyncRefs[i] = i * 3; }
        } else {
            a.structOutSz = r.structInSz < r.structOutCap ? r.structInSz : r.structOutCap;
            memcpy(a.structOut, r.structIn, a.structOutSz);
            a.scalarOutCnt = 1; a.scalarOut[0] = r.scalarIn[1] + 100;
        }
        ++seen;
        if (done(a)) ++failed;
    }
    void run(unsigned n) { for (unsigned i = 0; i < n; ++i) threads.emplace_back([this] { X1ECdspAneReq r; while (!stop) if (!next(r) && !mute) answer(r); }); }
    void end() { stop = true; for (auto &t : threads) t.join(); threads.clear(); if (c) close(c); }
};

int main()
{
    static Machine m(npu);
    Machine::Gate::machine = &m;
    auto &h = surface12::aneHost;
    static Ane queue(m);
    h.queue = &queue;
    assert(engine.start(nullptr) && engine.engine->at("ANEDeviceCount") == 1 && engine.engine->at("ANECoreCount") == 16);
    std::set<uint64_t> none;
    const auto clean = [&] {
        for (const auto &s : queue.slot) assert(s.state == Ane::Free && !s.count);
        std::lock_guard<std::mutex> l(Pictures::table);
        for (const auto &[n, p] : Pictures::all) assert(p->held == 1);
    };
    auto *const a = Pictures::make(11, 5, 65536), *const b = Pictures::make(12, 5, 65536), *const other = Pictures::make(13, 6, 65536), *const open_ = Pictures::make(14, 0, 65536);
    for (unsigned i = 0; i < 65536; ++i) a->data[i] = uint8_t(i * 13 + (i >> 8));
    const std::vector<uint8_t> small(40, 0x21);
    auto *p = open(engine, 5, 1);
    assert(dynamic_cast<H11ANEInDirectPathClient *>(p));
    // Nobody is there to answer; and only root may be the one.
    assert(call(p, 5, 0, small).rc == kIOReturnUnsupported);
    IOUserClient::root = false;
    assert(!open(tunnel, 5, 0));
    IOUserClient::root = true;
    {
        Service s;
        X1ECdspAneReq r;
        assert(s.next(r, 1) == kIOReturnTimeout && queue.served == 1);
        s.run(3);
        // To open: it comes back as it went, and says where later answers go.
        std::vector<uint8_t> first(40);
        for (unsigned i = 0; i < 40; ++i) first[i] = uint8_t(i + 1);
        auto said = call(p, 5, 0, first);
        assert(!said.rc && said.out == first && said.scalars == std::vector<uint64_t>{105});
        assert(!call(p, 5, 3, small, 8).rc && call(p, 5, 3, std::vector<uint8_t>(X1E_ANE_MAX_STRUCT + 1)).rc == kIOReturnBadArgument);
        // To calculate, at once and later, also when the system hands over descriptors instead of memory.
        std::vector<IOUserClient::Told> told;
        p->told = &told;
        for (unsigned way = 0; way < 4; ++way) {
            memset(b->data, 0, 65536);
            said = call(p, 5, 2, Request(77, {11}, {12}).b, 64, way & 1, way & 2);
            assert(!said.rc && said.out.size() == 64 && said.out[0] == 77);
            for (unsigned i = 0; i < 65536; ++i) assert(b->data[i] == uint8_t(a->data[i] + 1));
            assert(told.size() == (way + 1) / 2);
        }
        uint64_t f, c;
        memcpy(&f, &first[8], 8); memcpy(&c, &first[16], 8);
        assert(told[0].function == f && told[0].context == c && told[0].values.size() == 13 && told[0].values[12] == 36);
        clean();
        // Another program's picture is not there for this one, one that is everybody's is.
        assert(call(p, 5, 2, Request(77, {13}, {12}).b).rc == kIOReturnNotFound && h.strange == 1 && call(p, 5, 2, Request(77, {11, 13}, {12}).b).rc == kIOReturnNotFound);
        assert(call(p, 5, 2, Request(77, {99}, {12}).b).rc == kIOReturnNotFound && !call(p, 5, 2, Request(77, {14, 0}, {12}).b).rc);
        clean();
        // Numbers that cannot be.
        Request bad(77, {11}, {12});
        for (const auto &[in, out] : std::vector<std::pair<uint32_t, uint32_t>>{{256, 0}, {~0u, 1}, {1, ~0u}, {200, 56}}) { bad.put(0x20, in, 4); bad.put(0x81c, out, 4); assert(call(p, 5, 2, bad.b).rc == kIOReturnBadArgument); }
        // Events: they are set only after an answer that is good, and belong to the one who asks.
        Request with(77, {11}, {12});
        with.put(0xc30, 4096, 8);
        assert(!call(p, 5, 2, with.b).rc && AneEvents::given == 1 && call(p, 6, 2, with.b).rc == kIOReturnNotPrivileged);
        AneEvents::refuse = kIOReturnTimeout;
        assert(call(p, 5, 2, with.b).rc == kIOReturnTimeout);
        AneEvents::refuse = 0;
        clean();
        // The service gets at the pictures of a request only while there is one.
        std::vector<uint8_t> data(16);
        assert(s.picture(11, false, data) == kIOReturnNotFound && s.picture(13, false, data) == kIOReturnNotFound);
        assert(!s.failed);
        // Many programs with several threads each.
        std::vector<std::thread> many;
        for (unsigned t = 0; t < 40; ++t) many.emplace_back([t] {
            auto *q = open(engine, 100 + t, t & 1);
            auto *in = Pictures::make(1000 + 2 * t, 100 + t, 16384), *out = Pictures::make(1001 + 2 * t, 100 + t, 16384);
            for (unsigned k = 0; k < 40; ++k) {
                memset(in->data, int(t + k), 16384);
                int rc;
                while ((rc = call(q, 100 + t, 2, Request(t, {1000 + 2 * t}, {1001 + 2 * t}).b).rc) == kIOReturnNoResources) std::this_thread::yield();
                assert(!rc && out->data[0] == uint8_t(t + k + 1) && !memcmp(out->data, out->data + 1, 16383));
            }
            close(q);
            Pictures::give(in);
            Pictures::give(out);
        });
        for (auto &t : many) t.join();
        assert(!s.failed);
        clean();
        s.end();
        assert(!queue.served && call(p, 5, 0, small).rc == kIOReturnUnsupported);
    }
    // One that takes requests and says nothing: the program gets its thread back, the picture stays until the answer comes after all.
    {
        Service s;
        X1ECdspAneReq r;
        (void)s.next(r, 1);
        std::thread t([&] { assert(call(p, 5, 2, Request(77, {11}, {12}).b).rc == kIOReturnTimeout); });
        while (s.next(r)) {}
        t.join();
        assert(a->held == 2 && queue.late == 1);
        std::vector<uint8_t> data(16);
        assert(!s.picture(11, false, data) && s.picture(11, false, data, 65530) == kIOReturnBadArgument && s.picture(14, false, data) == kIOReturnNotFound);
        s.answer(r);
        clean();
        X1ECdspAneResp twice{};
        twice.reqId = r.reqId;
        assert(s.done(twice) == kIOReturnNotFound);
        // The program is ended while it waits.
        std::thread u([&] { Machine::ending = true; assert(call(p, 5, 2, Request(77, {11}, {12}).b).rc == kIOReturnAborted); });
        u.join();
        clean();
        // The service ends with one request in its hands, one that nobody has taken, and one whose program has gone.
        s.next(r, 1);
        std::vector<std::thread> three;
        std::atomic<unsigned> ended{0};
        for (unsigned i = 0; i < 2; ++i) three.emplace_back([&] { auto *q = open(engine, 5, 0); assert(call(q, 5, 2, Request(77, {11}, {12}).b).rc == kIOReturnAborted); ++ended; close(q); });
        while (s.next(r)) {}
        while (queue.asked - queue.answered - queue.lost < 2) std::this_thread::yield();
        assert(!ended);
        s.end();
        for (auto &x : three) x.join();
        clean();
    }
    // Two services: one ends, the other goes on. And no more than four.
    {
        Service one, two;
        X1ECdspAneReq r;
        (void)one.next(r, 1);
        two.run(1);
        while (queue.served != 2) std::this_thread::yield();
        one.end();
        assert(!call(p, 5, 0, small).rc);
        Service more[4];
        unsigned full = 0;
        for (auto &x : more) full += x.next(r, 1) == kIOReturnNoResources;
        assert(full == 1);
        for (auto &x : more) x.end();
        two.end();
        clean();
    }
    close(p);
    for (auto *x : {a, b, other, open_}) Pictures::give(x);
    assert(Pictures::all.empty() && !queue.served);
    printf("PASS: %llu requests\n", (unsigned long long)queue.asked);
    return 0;
}
