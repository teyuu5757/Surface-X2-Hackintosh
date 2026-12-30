// SPDX-License-Identifier: MIT
// drivers/video/VideoEngine.h with the machine of Machine.h and a firmware that speaks as the real one does: it finds the queues by the unit's own
// table, takes what is in them, and answers. Its first words, sessions that open and close, a unit that reports an error or falls silent, and
// the reset after it. What it cannot do is decode: that is upstream's part and is compared picture by picture on the Surface (apiSelfTest).
#include "Machine.h"
#include <new>
namespace surface9 { using VideoBoard = Machine; static Machine *machine; inline VideoBoard &videoBoard() { return *machine; } }
#include "../../drivers/video/VideoEngine.h"
using namespace x1e_vpu33;
#include "Setup.h"

unsigned outstanding;
uint64_t clockNs = 1000;
void (*logged)(const char *);
void (*passing)(unsigned);
uint64_t (*placeOf)(const void *);
uint8_t *(*takeBytes)(size_t);
void (*giveBytes)(uint8_t *, size_t);
static std::string journal;

// Memory of the kernel's: its own part of the machine's, handed out page by page from the front and kept apart by size when it comes back.
static uint8_t *heapNow;
static size_t taken;
static std::multimap<size_t, uint8_t *> back;
static bool noMemory;

struct Firmware {
    Machine &m;
    unsigned opened = 0, closed = 0, inits = 0, strange = 0, buffers = 0;
    std::string mood;                               // "": as it should be; "refuses", "fails", "silent"
    uint32_t doorbells = 0;
    std::vector<uint32_t> sessions;

    uint32_t base() { return m.reg[Machine::Video][0xa0064]; }
    uint8_t *at(uint32_t address) { const uint64_t a = m.walk(0x1940, address); assert(a); return m.physical(a); }
    X1EHfiQueueHeader *queue(unsigned q) { return &reinterpret_cast<X1EHfiQueueTable *>(at(base()))->q_hdr[q]; }
    void copy(uint32_t from, void *to, uint32_t n, bool out = false) { for (uint32_t i = 0; i < n; ++i) { uint8_t *p = at(from + i); if (out) *p = static_cast<uint8_t *>(to)[i]; else static_cast<uint8_t *>(to)[i] = *p; } }
    void answer(uint32_t session, const std::vector<std::array<uint32_t, 4>> &packets, const char *text = nullptr)
    {
        std::vector<uint32_t> w(8);
        for (const auto &p : packets) {             // type, flags, port, how the payload is meant
            const uint32_t extra = text ? uint32_t(strlen(text) + 4) / 4 : 0;
            const size_t from = w.size();
            w.resize(from + 8 + extra);
            w[from] = 32 + 4 * extra; w[from + 1] = p[0]; w[from + 2] = p[1]; w[from + 3] = p[3]; w[from + 4] = p[2];
            if (text) memcpy(&w[from + 8], text, strlen(text));
        }
        w[0] = uint32_t(4 * w.size()); w[1] = session; w[7] = uint32_t(packets.size());
        auto *q = queue(X1E_HFI_Q_MSG);
        const uint32_t whole = q->q_size;
        for (size_t i = 0; i < w.size(); ++i) copy(q->start_addr + 4 * uint32_t((q->write_idx + i) % whole), &w[i], 4, true);
        q->write_idx = uint32_t((q->write_idx + w.size()) % whole);
        m.reg[Machine::Video][0xb000c] |= X1E_VPU_INTR_A2H;
    }
    void look()
    {
        if (!m.booted || mood == "silent") return;
        for (auto *q = queue(X1E_HFI_Q_CMD); q->read_idx != q->write_idx;) {
            uint32_t n = 0;
            copy(q->start_addr + 4 * q->read_idx, &n, 4);
            assert(n >= 32 && n <= 4096 && !(n & 3));
            std::vector<uint8_t> b(n);
            for (uint32_t i = 0; i < n; i += 4) copy(q->start_addr + 4 * ((q->read_idx + i / 4) % q->q_size), &b[i], 4);
            q->read_idx = (q->read_idx + n / 4) % q->q_size;
            X1EHfiMsgHeader h;
            memcpy(&h, &b[0], 32);
            uint32_t at = 32;
            for (uint32_t i = 0; i < h.num_packets; ++i) {
                X1EHfiPacket p;
                memcpy(&p, &b[at], 32);
                assert(p.size >= 32 && at + p.size <= n);
                take(h.session_id, p, &b[at + 32], p.size - 32);
                at += p.size;
            }
        }
    }
    void take(uint32_t s, const X1EHfiPacket &p, const uint8_t *load, uint32_t n)
    {
        const uint32_t good = X1E_HFI_FW_FLAG_SUCCESS;
        if (mood == "fails" && p.type == X1E_HFI_CMD_OPEN) { answer(0, {{X1E_HFI_SYSTEM_ERR_BEGIN, X1E_HFI_FW_FLAG_SYSTEM_ERR, 0, 0}}); mood = "failed"; return; }
        if (mood == "failed") return;
        if (p.type == X1E_HFI_CMD_INIT) { ++inits; assert(!s && n == 4); answer(0, {{p.type, mood == "refuses" ? 0 : good, 0, 0}}); }
        else if (p.type == X1E_HFI_PROP_IMAGE_VERSION) answer(0, {{p.type, good, 0, 0}}, "vfw-3.6:model");
        else if (p.type == X1E_HFI_CMD_OPEN) {              // for the unit as a whole, with the new session's number inside
            uint32_t fresh = 0;
            assert(!s && n == 4);
            memcpy(&fresh, load, 4);
            ++opened; sessions.push_back(fresh); answer(fresh, {{p.type, good, 0, 0}});
        }
        else if (p.type == X1E_HFI_CMD_CLOSE) { ++closed; answer(s, {{p.type, good, 0, 0}}); }
        else if (p.type == X1E_HFI_CMD_START || p.type == X1E_HFI_CMD_STOP) answer(s, {{p.type, good, p.port, 0}});
        else if (p.type == X1E_HFI_CMD_BUFFER) {
            X1EHfiBuffer x;
            assert(n >= sizeof x);
            memcpy(&x, load, sizeof x);
            ++buffers;
            // Whatever the unit is given it can reach, to the last byte.
            for (uint32_t o = 0; o < x.buffer_size; o += 4096) (void)this->at(uint32_t(x.base_address) + o);
            if (x.buffer_size) (void)this->at(uint32_t(x.base_address) + x.buffer_size - 1);
            // And it is this session's: what was given back to the system before has 0xdd in it.
            uint32_t first = 0;
            copy(uint32_t(x.base_address), &first, 4);
            assert(first != 0xdddddddd);
        } else if (s && std::find(sessions.begin(), sessions.end(), s) == sessions.end()) ++strange;
    }
};

int main()
{
    static Machine m;
    fresh(m);
    surface9::machine = &m;
    static Firmware f{m};
    // The kernel's memory follows the driver's own in the machine's; every piece begins on a page.
    static std::vector<uint8_t> heap((900u << 20) + 4096);
    heapNow = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(heap.data()) + 4095) & ~uintptr_t(4095));
    static uint8_t *const first = heapNow;
    m.heap = first; m.heapBytes = 900u << 20;
    placeOf = [](const void *p) { return Machine::heapAt + uint64_t(static_cast<const uint8_t *>(p) - first); };
    takeBytes = [](size_t n) -> uint8_t * {
        n = (n + 4095) & ~size_t(4095);
        if (noMemory) return nullptr;
        taken += n;
        if (auto i = back.find(n); i != back.end()) { uint8_t *p = i->second; back.erase(i); return p; }
        uint8_t *p = heapNow; heapNow += n;
        assert(heapNow <= first + (900u << 20));
        return p;
    };
    giveBytes = [](uint8_t *p, size_t n) { n = (n + 4095) & ~size_t(4095); taken -= n; memset(p, 0xdd, n < 65536 ? n : 65536); back.emplace(n, p); };
    logged = [](const char *t) { journal += t; };
    passing = [](unsigned us) { clockNs += 1000ull * us; m.now += us; f.look(); };
    m.wrote = [](uint32_t o, uint32_t v) {
        if (o == X1E_VPU_CPU_IC_SOFTINT) { assert(v == 1); ++f.doorbells; f.look(); }
        if (o == X1E_VPU_CPU_A2HSOFTINTCLR) m.reg[Machine::Video][0xb000c] = 0;
    };
    const auto say = [] { printf("%s%s", m.said.c_str(), journal.c_str()); };

    // A firmware that refuses, one that says nothing, no memory: nothing is left on, and the next try goes well.
    DecOpenCfg film{};
    film.codec = X1E_HFI_CODEC_DEC_AVC; film.activeW = 1920; film.activeH = 1080; film.codedW = 1920; film.codedH = 1088; film.bitDepth = 8;
    uint32_t slot = 99;
    f.mood = "refuses";
    assert(apiDecOpen(film, slot) && !isReady() && dark(m) && !m.initialized);
    f.mood = "silent";
    assert(apiDecOpen(film, slot) == -110 && !isReady() && dark(m));
    f.mood = "";
    m.broken = "header";
    assert(apiDecOpen(film, slot) && dark(m));
    m.broken = "";

    // Open, close; two at once; a third finds no room; other sizes and kinds take the same places after them.
    int rc = apiDecOpen(film, slot);
    if (rc) say();
    assert(!rc && isReady() && slot == 0 && m.booted && f.opened == 1);
    char line[600];
    formatStatus(line, sizeof line);
    assert(strstr(line, "vfw-3.6:model") && strstr(line, "mvs0=533MHz"));
    uint32_t second = 99, third = 99;
    film.codec = X1E_HFI_CODEC_DEC_HEVC; film.bitDepth = 10; film.activeW = film.codedW = 3840; film.activeH = film.codedH = 2160;
    assert(!apiDecOpen(film, second) && second == 1 && apiDecOpen(film, third) == -28);
    const size_t both = taken;
    apiDecClose(slot); apiDecClose(second);
    assert(f.closed == 2 && taken < both);
    const size_t idle = taken;
    for (const uint32_t codec : {X1E_HFI_CODEC_DEC_AVC, X1E_HFI_CODEC_DEC_HEVC, X1E_HFI_CODEC_DEC_VP9, X1E_HFI_CODEC_DEC_AV1})
        for (const uint32_t w : {64u, 640u, 1280u, 1920u, 3840u}) {
            DecOpenCfg c{};
            c.codec = codec; c.activeW = c.codedW = w; c.activeH = c.codedH = (w * 9 / 16 + 63) & ~63u; c.bitDepth = 8;
            if ((rc = apiDecOpen(c, slot))) { say(); printf("codec %u width %u: %d\n", codec, w, rc); }
            assert(!rc);
            apiDecClose(slot);
        }
    if (taken != idle || f.opened != f.closed || f.strange) { say(); printf("%zu bytes, %zu before; %u opened, %u closed, %u strange\n", taken, idle, f.opened, f.closed, f.strange); }
    assert(taken == idle && f.opened == f.closed && !f.strange);
    // The encoder's sessions, up to four.
    uint32_t e[4];
    assert(apiOpenSession(1280, 720, 30, 4000000, 28, 18, 44, 60, true, e[0]) == -5);     // its self-test has not run
    gVpuPtr->encoderGood = true;
    for (unsigned i = 0; i < 4; ++i) { rc = apiOpenSession(1280, 720, 30, 4000000, 28, 18, 44, 60, i & 1, e[i]); if (rc) say(); assert(!rc); }
    for (const uint32_t i : e) apiCloseSession(i);
    assert(taken == idle && f.opened == f.closed);
    assert(!handleSysctlCtrl(0));

    // The unit reports that it is in trouble: the session ends, and the next one resets it first. Queues, tables and tries begin again.
    film.codec = X1E_HFI_CODEC_DEC_AVC; film.bitDepth = 8; film.activeW = film.codedW = 1280; film.activeH = 720; film.codedH = 736;
    const unsigned inits = f.inits;
    f.mood = "fails";
    assert(apiDecOpen(film, slot));
    f.mood = "";
    rc = apiDecOpen(film, slot);
    if (rc) say();
    assert(!rc && f.inits == inits + 1 && gVpuPtr->resetCount == 1 && !gVpuPtr->sysErrCode);
    apiDecClose(slot);
    // By force, and with a secure world that does not let go: then it is off, or it says so.
    IOLockLock(gVpuPtr->lock);
    assert(!resetVpuHardwareLocked(true) && gVpuPtr->resetCount == 2);
    IOLockUnlock(gVpuPtr->lock);
    // Nobody has watched for a while: off, and on again for the next film. While somebody does, it stays.
    apiRest(false, 20);
    clockNs += 19000000000ull; apiRest(false, 20);
    assert(isReady());
    clockNs += 2000000000ull; apiRest(false, 20);
    assert(!isReady() && dark(m) && !m.initialized);
    assert(!apiDecOpen(film, slot) && isReady());
    clockNs += 60000000000ull; apiRest(false, 20); clockNs += 60000000000ull; apiRest(false, 20);
    assert(isReady());
    apiDecClose(slot);
    noMemory = true;
    assert(apiDecOpen(film, slot) && isReady());
    noMemory = false;
    assert(!apiDecOpen(film, slot));
    apiDecClose(slot);
    assert(taken == idle);
    // The system ends, with a film running: off, and nobody brings it back.
    assert(!apiDecOpen(film, slot));
    apiRest(true);
    assert(!isReady() && dark(m) && !m.walk(0x1940, 0x80000000) && apiDecOpen(film, slot));
    printf("PASS the engine: %u sessions, %u buffers that the unit can reach, %u starts of the firmware, errors and resets\n", f.opened, f.buffers, f.inits);
}
