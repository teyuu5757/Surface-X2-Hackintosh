// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/video/VideoEngine.h with the machine of Machine.h and a firmware that speaks as the real one does: it finds the queues by the unit's own
// table, takes what is in them, and answers. Its first words, sessions that open and close, a unit that reports an error or falls silent, and
// the reset after it. What it cannot do is decode: that is upstream's part and is compared picture by picture on the Surface (apiSelfTest).
#include "Machine.h"
#include <deque>
#include <atomic>
#include <functional>
#include <new>
#include <set>
#include <thread>
#include <sys/mman.h>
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
static bool writing;                         // the unit is in trouble, and may still write into what its films have
static bool alone;                           // whoever waits now must not keep the others from the unit

struct Firmware {
    Machine &m;
    unsigned opened = 0, closed = 0, inits = 0, strange = 0, buffers = 0;
    std::string mood;                               // "": as it should be; "refuses", "fails", "silent"
    uint32_t doorbells = 0;
    std::vector<uint32_t> sessions;

    // What it finds in the films that it gets, and what it holds: no two buffers of all the films may share a byte.
    struct Film { uint32_t size = 0, depth = 8, keeps = 4, hidden = 0; };       // HIDDEN: pictures for later that come with each part
    struct State { Film film; uint32_t guessed = 0, guessedKeeps = 0; bool said = false, runs = false; std::deque<X1EHfiBuffer> waiting, empty; };
    Film next;
    std::map<uint32_t, State> films;
    std::map<uint32_t, std::pair<uint32_t, std::array<uint32_t, 3>>> held, heldPictures;     // by address: the end, and whose it is
    unsigned shown = 0;
    std::map<std::pair<bool, uint32_t>, uint32_t> told;     // every place that it ever heard of: a picture's or not, and from where to where

    uint32_t base() { return m.reg[Machine::Video][0xa0064]; }
    // Pictures are looked for by their own stream, and by no other (iris_get_cb_dev).
    static bool picture(uint32_t type) { return type == X1E_HFI_BUF_RAW || type == X1E_HFI_BUF_DPB || type == X1E_HFI_BUF_PARTIAL || type == X1E_HFI_BUF_VPSS; }
    uint8_t *at(uint32_t address, bool shown = false) { const uint64_t a = m.walk(shown ? 0x1943 : 0x1940, address); assert(a); return m.physical(a); }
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
    // A film that is shown, not one that is recorded.
    static bool decodes(uint32_t s) { for (const auto *d : gDecSess) if (d && d->active && d->sid == s) return true; return false; }
    struct Word { uint32_t type, flags, port; std::vector<uint32_t> load; };
    void tell(uint32_t session, const std::vector<Word> &words)
    {
        std::vector<uint32_t> w(8);
        for (const auto &p : words) {
            const size_t from = w.size();
            w.resize(from + 8);
            w[from] = uint32_t(32 + 4 * p.load.size()); w[from + 1] = p.type; w[from + 2] = p.flags; w[from + 4] = p.port;
            w.insert(w.end(), p.load.begin(), p.load.end());
        }
        w[0] = uint32_t(4 * w.size()); w[1] = session; w[7] = uint32_t(words.size());
        auto *q = queue(X1E_HFI_Q_MSG);
        for (size_t i = 0; i < w.size(); ++i) copy(q->start_addr + 4 * uint32_t((q->write_idx + i) % q->q_size), &w[i], 4, true);
        q->write_idx = uint32_t((q->write_idx + w.size()) % q->q_size);
        m.reg[Machine::Video][0xb000c] |= X1E_VPU_INTR_A2H;
    }
    void tell(uint32_t session, uint32_t port, const X1EHfiBuffer &x)
    {
        std::vector<uint32_t> load(sizeof x / 4);
        memcpy(load.data(), &x, sizeof x);
        tell(session, {{X1E_HFI_CMD_BUFFER, X1E_HFI_FW_FLAG_SUCCESS, port, load}});
    }
    // The first bytes of a film's part come out again in its picture, with the session's number behind them.
    void decode(uint32_t s)
    {
        State &f = films[s];
        while (f.runs && !f.waiting.empty() && f.empty.size() > f.film.hidden) {
            for (uint32_t i = 0; i < f.film.hidden; ++i) {
                X1EHfiBuffer x = f.empty.front();
                f.empty.pop_front();
                x.data_size = x.buffer_size; x.timestamp = f.waiting.front().timestamp;
                std::vector<uint32_t> load(sizeof x / 4);
                memcpy(load.data(), &x, sizeof x);
                tell(s, {{X1E_HFI_PROP_PICTURE_TYPE, 0, X1E_HFI_PORT_RAW, {X1E_HFI_PIC_NOSHOW}}, {X1E_HFI_CMD_BUFFER, X1E_HFI_FW_FLAG_SUCCESS, X1E_HFI_PORT_RAW, load}});
            }
            X1EHfiBuffer in = f.waiting.front(), out = f.empty.front();
            f.waiting.pop_front(); f.empty.pop_front();
            uint32_t mark[2] = {0, s};
            copy(uint32_t(in.base_address), &mark[0], 4);
            if (damaged.count(mark[0]) || silent.count(mark[0])) {      // it says that something is damaged, or nothing, and there is no picture
                f.empty.push_front(out);
                in.data_size = 0;
                if (damaged.count(mark[0])) tell(s, {{X1E_HFI_INFO_DATA_CORRUPT, 0, X1E_HFI_PORT_RAW, {}}});
                tell(s, X1E_HFI_PORT_BITSTREAM, in);
                continue;
            }
            for (unsigned i = 0; i < 2; ++i) memcpy(this->at(uint32_t(out.base_address) + 4 * i, true), &mark[i], 4);
            memcpy(this->at(uint32_t(out.base_address) + out.buffer_size - 4, true), mark, 4);
            out.data_size = out.buffer_size; out.timestamp = in.timestamp; in.data_size = 0;
            tell(s, X1E_HFI_PORT_BITSTREAM, in);
            tell(s, X1E_HFI_PORT_RAW, out);
            ++shown;
        }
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
            if (deaf && about(b) == deaf) late.push_back(b); else read(b);
        }
    }
    // It takes its time with this session.
    uint32_t deaf = 0;
    std::vector<std::vector<uint8_t>> late;
    std::multiset<uint32_t> damaged, silent;
    std::map<uint32_t, unsigned> stops;         // how often each session was told to stop, for both of its ports together
    void hear() { deaf = 0; const auto l = late; late.clear(); for (const auto &b : l) read(b); }
    static uint32_t about(const std::vector<uint8_t> &b)
    {
        X1EHfiMsgHeader h;
        X1EHfiPacket p;
        memcpy(&h, &b[0], 32); memcpy(&p, &b[32], 32);
        if (!h.session_id && p.type == X1E_HFI_CMD_OPEN) memcpy(&h.session_id, &b[64], 4);
        return h.session_id;
    }
    void read(const std::vector<uint8_t> &b)
    {
        X1EHfiMsgHeader h;
        memcpy(&h, &b[0], 32);
        uint32_t at = 32;
        for (uint32_t i = 0; i < h.num_packets; ++i) {
            X1EHfiPacket p;
            memcpy(&p, &b[at], 32);
            assert(p.size >= 32 && at + p.size <= b.size());
            take(h.session_id, p, &b[at + 32], p.size - 32);
            at += p.size;
        }
    }
    void take(uint32_t s, const X1EHfiPacket &p, const uint8_t *load, uint32_t n)
    {
        const uint32_t good = X1E_HFI_FW_FLAG_SUCCESS;
        if (mood == "fails" && p.type == X1E_HFI_CMD_OPEN) {
            const char why[] = "SFR: made up\n for the test";
            memcpy(const_cast<uint32_t *>(gVpuPtr->qctx.sfr_va) + 1, why, sizeof why);
            answer(0, {{X1E_HFI_SYSTEM_ERR_BEGIN, X1E_HFI_FW_FLAG_SYSTEM_ERR, 0, 0}}); mood = "failed"; return;
        }
        if (mood == "failed") return;
        if (p.type == X1E_HFI_CMD_INIT) { held.clear(); heldPictures.clear(); films.clear(); ++inits; assert(!s && n == 4); answer(0, {{p.type, mood == "refuses" ? 0 : good, 0, 0}}); }
        else if (p.type == X1E_HFI_PROP_IMAGE_VERSION) answer(0, {{p.type, good, 0, 0}}, "vfw-3.6:model");
        else if (p.type == X1E_HFI_CMD_OPEN) {              // for the unit as a whole, with the new session's number inside
            uint32_t fresh = 0;
            assert(!s && n == 4);
            memcpy(&fresh, load, 4);
            ++opened; sessions.push_back(fresh); answer(fresh, {{p.type, good, 0, 0}});
        }
        else if (p.type == X1E_HFI_CMD_CLOSE) { for (auto *h : {&held, &heldPictures}) for (auto i = h->begin(); i != h->end();) i = i->second.second[0] == s ? h->erase(i) : std::next(i); films.erase(s); ++closed; answer(s, {{p.type, good, 0, 0}}); }
        else if (p.type == X1E_HFI_CMD_START || p.type == X1E_HFI_CMD_STOP) {
            answer(s, {{p.type, good, p.port, 0}});
            if (p.type == X1E_HFI_CMD_STOP) ++stops[s];
            if (p.type == X1E_HFI_CMD_START && p.port == X1E_HFI_PORT_RAW) { films[s].runs = true; decode(s); }
        }
        else if (p.type == X1E_HFI_CMD_DRAIN) tell(s, {{X1E_HFI_INFO_DRAIN_LAST, 0, X1E_HFI_PORT_RAW, {}}, {p.type, good, X1E_HFI_PORT_BITSTREAM, {}}});
        else if (p.type == X1E_HFI_CMD_BUFFER) {
            X1EHfiBuffer x;
            assert(n >= sizeof x);
            memcpy(&x, load, sizeof x);
            ++buffers;
            // Whatever the unit is given it can reach, to the last byte.
            const bool shown = picture(x.type);
            auto &held = shown ? heldPictures : this->held;
            for (uint32_t o = 0; o < x.buffer_size; o += 4096) (void)this->at(uint32_t(x.base_address) + o, shown);
            if (x.buffer_size) (void)this->at(uint32_t(x.base_address) + x.buffer_size - 1, shown);
            // And it is this session's: what was given back to the system before has 0xdd in it.
            uint32_t first = 0;
            memcpy(&first, this->at(uint32_t(x.base_address), shown), 4);
            assert(first != 0xdddddddd);
            const uint32_t from = uint32_t(x.base_address), to = from + x.buffer_size;
            if (uint32_t &end = told[{shown, from}]; end < to) end = to;
            const std::array<uint32_t, 3> whose{s, x.type, uint32_t(x.index)};
            if (x.flags & X1E_HFI_BUF_FLAG_RELEASE) { assert(held.count(from) && held[from].second == whose); held.erase(from); x.flags = X1E_HFI_BUF_FW_FLAG_RELEASE_DONE; tell(s, p.port, x); return; }
            auto after = held.lower_bound(from);
            if (after != held.end() && after->first == from) assert(after->second.first == to && after->second.second == whose);
            else {
                assert(after == held.end() || after->first >= to);
                assert(after == held.begin() || std::prev(after)->second.first <= from);
                held[from] = {to, whose};
            }
            State &f = films[s];
            // The memory that it works in has a number: 0 before the first picture, 1 after it.
            if (x.type == X1E_HFI_BUF_BIN || x.type == X1E_HFI_BUF_COMV || x.type == X1E_HFI_BUF_NON_COMV || x.type == X1E_HFI_BUF_LINE) assert(x.index == uint32_t(f.said) || !decodes(s));
            if (x.type == X1E_HFI_BUF_RAW) { f.empty.push_back(x); decode(s); }
            if (x.type == X1E_HFI_BUF_BITSTREAM && x.data_size) {
                f.waiting.push_back(x);
                if (!f.said) {
                    f.said = true; f.film = next;
                    // It speaks only of what is different from what it was told at the beginning.
                    if (f.film.size == f.guessed && f.film.keeps == f.guessedKeeps) return;
                    tell(s, {{X1E_HFI_PROP_BITSTREAM_RESOLUTION, 0, 1, {f.film.size}}, {X1E_HFI_PROP_BIT_DEPTH, 0, 1, {f.film.depth << 16 | f.film.depth}},
                             {X1E_HFI_PROP_BUFFER_FW_MIN_OUTPUT_COUNT, 0, 1, {f.film.keeps}}, {X1E_HFI_CMD_SETTINGS_CHANGE, good, 1, {}}});
                }
                decode(s);
            }
        } else if (p.type == X1E_HFI_PROP_BITSTREAM_RESOLUTION && p.port == X1E_HFI_PORT_BITSTREAM && !films[s].said) memcpy(&films[s].guessed, load, 4);
        else if (p.type == X1E_HFI_PROP_BUFFER_FW_MIN_OUTPUT_COUNT && p.port == X1E_HFI_PORT_BITSTREAM && !films[s].said) memcpy(&films[s].guessedKeeps, load, 4);
        else if (s && std::find(sessions.begin(), sessions.end(), s) == sessions.end()) ++strange;
    }
};

int main()
{
    static Machine m;
    fresh(m);
    surface9::machine = &m;
    static Firmware f{m};
    // The kernel's memory follows the driver's own in the machine's; every piece begins on a page.
    // Only what is written takes memory of the test's, and it goes back with the piece.
    constexpr size_t heapBytes = size_t(8) << 30;
    static uint8_t *const first = static_cast<uint8_t *>(mmap(nullptr, heapBytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_NORESERVE, -1, 0));
    assert(first != MAP_FAILED);
    heapNow = first; m.heap = first; m.heapBytes = heapBytes;
    placeOf = [](const void *p) { return Machine::heapAt + (uint64_t(static_cast<const uint8_t *>(p) - first) ^ 4096); };
    takeBytes = [](size_t n) -> uint8_t * {
        n = (n + 4095) & ~size_t(4095);
        if (noMemory) return nullptr;
        taken += n;
        if (auto i = back.find(n); i != back.end()) { uint8_t *p = i->second; back.erase(i); return p; }
        uint8_t *p = heapNow; heapNow += n;
        assert(heapNow <= first + heapBytes);
        return p;
    };
    giveBytes = [](uint8_t *p, size_t n) { if (writing) assert(dark(m)); n = (n + 4095) & ~size_t(4095);
        // Wherever it may still write to, this is no more behind it. (By the table itself: the codec keeps addresses while it has no power.)
        for (const auto &t : f.told) for (const uint32_t at : {t.first.second, (t.first.second + t.second) / 2 & ~4095u, (t.second - 1) & ~4095u}) {
            auto *table = t.first.first ? gVpuPtr->start.pictures : gVpuPtr->start.table;
            uint64_t e = table->tables[at >> 30];
            for (const unsigned shift : {21u, 12u}) if (e) e = table->tables[((e & 0xfffffff000ULL) - table->at) / 8 + (at >> shift & 511)];
            if (!e) continue;
            const uint8_t *behind = m.physical(e & 0xfffffff000ULL);
            assert(behind < p || behind >= p + n);
        }
        taken -= n; if (n > 65536) (void)madvise(p, n, MADV_FREE); memset(p, 0xdd, n < 65536 ? n : 65536); back.emplace(n, p); };
    logged = [](const char *t) { journal += t; };
    passing = [](unsigned us) { assert(!alone || !gVpuPtr->lock->held); clockNs += 1000ull * us; m.now += us; f.look(); };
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

    // Open, close; two at once; other sizes and kinds take the same places after them.
    int rc = apiDecOpen(film, slot);
    if (rc) say();
    assert(!rc && isReady() && slot == 0 && m.booted && f.opened == 1);
    char line[600];
    formatStatus(line, sizeof line);
    assert(strstr(line, "vfw-3.6:model") && strstr(line, "mvs0=655MHz") && strstr(line, "coherent=0"));
    uint32_t second = 99;
    film.codec = X1E_HFI_CODEC_DEC_HEVC; film.bitDepth = 10; film.activeW = film.codedW = 3840; film.activeH = film.codedH = 2160;
    assert(!apiDecOpen(film, second) && second == 1);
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
    // Sixteen at once, each with its own pictures from the first to the last; a seventeenth has to wait until one has gone. Whatever the firmware asks
    // for a film, there is room for it, and afterwards nothing is held that is not used.
    {
        const auto small = [](unsigned i) {
            DecOpenCfg c{};
            c.codec = i & 1 ? X1E_HFI_CODEC_DEC_HEVC : X1E_HFI_CODEC_DEC_AVC;
            c.activeW = c.codedW = 208 + 16 * i; c.activeH = c.codedH = 144; c.bitDepth = 8;
            return c;
        };
        uint32_t s[16], extra = 99;
        for (unsigned i = 0; i < 16; ++i) { if ((rc = apiDecOpen(small(i), s[i]))) say(); assert(!rc && s[i] == i); }
        assert(apiDecOpen(small(3), extra) == -28);
        const auto give = [&](unsigned i, uint32_t mark, uint64_t token) { uint32_t au[64] = {mark}; return apiDecSubmitAu(s[i], reinterpret_cast<uint8_t *>(au), sizeof au, token); };
        const auto see = [&](unsigned i, uint32_t mark, uint64_t token) {
            DecFrameEvent e{};
            int got = apiDecPoll(s[i], e, 5);
            if (got != 1) { say(); printf("film %u: %d\n", i, got); }
            assert(got == 1 && e.token == token && !e.dropped && e.width == small(i).activeW);
            uint32_t seen = 0;
            assert(!apiDecConsumeRaw(s[i], e.rawIdx, [&](const uint8_t *p, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { memcpy(&seen, p, 4); return 0; }));
            assert(seen == mark);
        };
        for (unsigned round = 0; round < 40; ++round) {
            for (unsigned i = 0; i < 16; ++i) {
                f.next = {small(i).codedW << 16 | small(i).codedH, 8, i % 18 + 1};
                assert(!give(i, 1000 * round + i, 77 + 100 * round + i));
            }
            for (unsigned i = 16; i--;) see(i, 1000 * round + i, 77 + 100 * round + i);
            if (round == 20) {                      // one goes, and another film takes its place among the fifteen that run
                apiDecClose(s[5]);
                assert(!apiDecOpen(small(5), s[5]) && s[5] == 5);
            }
        }
        // Of the kernel's addresses they take only what the processor reads or writes, and nothing from its heap but the queues.
        size_t pictures = 0;
        for (unsigned i = 0; i < 16; ++i) { pictures += 2 * gDecSess[i]->inputSlotBytes + gDecSess[i]->rawCount * size_t((gDecSess[i]->sz1.raw_bytes + 4095) & ~4095u); }
        assert(IOBufferMemoryDescriptor::mapped == pictures && IOBufferMemoryDescriptor::heap == X1E_HFI_UC_REGION_BYTES);
        uint32_t used = 0;
        for (unsigned i = 0; i < 16; ++i) { assert(gDecSess[i]->iovaEnd == gDecSess[i]->iovaCur && gDecSess[i]->picEnd == gDecSess[i]->picCur); used += gDecSess[i]->iovaEnd - gDecSess[i]->iovaBase + gDecSess[i]->picEnd - gDecSess[i]->picBase; }
        // A film without a picture yet asks nobody to wait for longer than it was told, and no lock is held meanwhile.
        DecFrameEvent none{};
        const uint64_t before = clockNs;
        alone = true;
        assert(!apiDecPoll(s[0], none, 0) && clockNs == before && !apiDecPoll(s[0], none, 1) && clockNs - before < 25000000);
        alone = false;
        assert(f.shown == 16 * 40);       // and none was made twice
        // Somebody still waits for a film's next picture when it ends and another one takes its place: he gets nothing of that one.
        static uint32_t place, fresh;
        static bool swapped;
        place = s[7];
        static DecOpenCfg other;
        other = small(7);
        f.next = {small(7).codedW << 16 | small(7).codedH, 8, 6};
        static auto old = passing;
        old = passing;
        passing = [](unsigned us) {
            old(us);
            if (swapped || gVpuPtr->lock->held) return;
            swapped = true;
            apiDecClose(place);
            assert(!apiDecOpen(other, fresh) && fresh == place);
            uint32_t au[64] = {815};
            assert(!apiDecSubmitAu(fresh, reinterpret_cast<uint8_t *>(au), sizeof au, 4242));
        };
        assert(apiDecPoll(s[7], none, 1) == -22 && swapped);
        passing = old;
        see(7, 815, 4242);
        for (uint32_t i : s) apiDecClose(i);
        if (taken != idle || !f.held.empty()) say();
        assert(taken == idle && f.held.empty() && f.heldPictures.empty() && used < 900u << 20 && !IOBufferMemoryDescriptor::mapped);
        // An AV1 film whose parts bring two hidden pictures each: every part is answered with the one that is to be seen, for longer than there are buffers.
        {
            DecOpenCfg hide{};
            hide.codec = X1E_HFI_CODEC_DEC_AV1; hide.activeW = hide.codedW = 640; hide.activeH = hide.codedH = 368; hide.bitDepth = 8; hide.level = 5;
            f.next = {640u << 16 | 368, 8, 11, 2};
            assert(!apiDecOpen(hide, s[0]));
            for (uint32_t i = 0; i < 50; ++i) {
                uint32_t au[64] = {5000 + i};
                assert(!apiDecSubmitAu(s[0], reinterpret_cast<uint8_t *>(au), sizeof au, 9000 + i));
                DecFrameEvent e{};
                assert(apiDecPoll(s[0], e, 5) == 1 && e.token == 9000 + i && !e.dropped);
                uint32_t seen = 0;
                assert(!apiDecConsumeRaw(s[0], e.rawIdx, [&](const uint8_t *p, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { memcpy(&seen, p, 4); return 0; }));
                assert(seen == 5000 + i && !apiDecPoll(s[0], e, 0));
            }
            apiDecClose(s[0]);
            assert(taken == idle);
            // Films of VP9 and AV1 whose size is the very one that they were opened with, and which keep as many pictures as expected.
            for (const uint32_t codec : {X1E_HFI_CODEC_DEC_VP9, X1E_HFI_CODEC_DEC_AV1}) for (const uint32_t h : {352u, 360u, 368u, 384u}) {
                const uint32_t whole = codec == X1E_HFI_CODEC_DEC_VP9 ? 32 : 16;
                hide.codec = codec; hide.activeH = h; hide.codedH = (h + whole - 1) & ~(whole - 1);
                f.next = {640u << 16 | h, 8, codec == X1E_HFI_CODEC_DEC_VP9 ? 9u : 11u};
                assert(!apiDecOpen(hide, s[0]));
                uint32_t au[64] = {77};
                DecFrameEvent e{};
                assert(!apiDecSubmitAu(s[0], reinterpret_cast<uint8_t *>(au), sizeof au, 5) && apiDecPoll(s[0], e, 5) == 1 && e.height == h);
                apiDecClose(s[0]);
            }
        }
        // One that is as wide as the banners on Apple's pages, with its pictures; what is too large for the addresses is refused and leaves nothing.
        DecOpenCfg wide{};
        wide.codec = X1E_HFI_CODEC_DEC_AVC; wide.activeW = wide.codedW = 6016; wide.activeH = 1384; wide.codedH = 1392; wide.bitDepth = 8; wide.level = 15;
        f.next = {6016u << 16 | 1392, 8, 7};
        assert(!apiDecOpen(wide, s[0]));
        uint32_t au[64] = {4711};
        assert(!apiDecSubmitAu(s[0], reinterpret_cast<uint8_t *>(au), sizeof au, 1));
        DecFrameEvent e{};
        assert(apiDecPoll(s[0], e, 5) == 1 && e.width == 6016);
        apiDecClose(s[0]);
        // One in 8K, with a part of 12 MB, and beside it a small one; not a second one in 8K, for which there is no memory.
        wide.codec = X1E_HFI_CODEC_DEC_HEVC; wide.activeW = wide.codedW = 7680; wide.activeH = wide.codedH = 4320; wide.level = 11;
        f.next = {7680u << 16 | 4320, 8, 8};
        if ((rc = apiDecOpen(wide, s[0]))) say();
        assert(!rc);
        std::vector<uint32_t> large(3 << 20, 4712);
        assert(apiDecSubmitAu(s[0], reinterpret_cast<uint8_t *>(large.data()), 13369345, 1) == -22 && !apiDecSubmitAu(s[0], reinterpret_cast<uint8_t *>(large.data()), 12 << 20, 1));
        assert(apiDecPoll(s[0], e, 5) == 1 && e.width == 7680 && e.height == 4320);
        assert(!apiDecOpen(small(3), s[1]) && apiDecOpen(wide, s[2]) == -28);
        apiDecClose(s[0]); apiDecClose(s[1]);
        wide.bitDepth = 10;
        assert(!apiDecOpen(wide, s[0]));
        apiDecClose(s[0]);
        wide.activeW = wide.codedW = 8192; wide.activeH = wide.codedH = 4352;
        assert(apiDecOpen(wide, s[0]) == -28);
        wide.bitDepth = 8;
        assert(!apiDecOpen(wide, s[0]));
        apiDecClose(s[0]);
        wide.codedW = 8208;
        assert(apiDecOpen(wide, s[0]) == -22 && taken == idle);
    }
    // How many fit when each keeps as many pictures as on the Surface, by the sizes alone.
    {
        const auto fit = [&](uint32_t codec, uint32_t w, uint32_t h, uint32_t depth, uint32_t level, uint32_t keeps) {
            static DecSession one[kMaxDecSessions];
            DecSession *real[kMaxDecSessions];
            memcpy(real, gDecSess, sizeof real);
            for (auto &p : gDecSess) p = nullptr;
            unsigned n = 0;
            for (; n < kMaxDecSessions; ++n) {
                DecSession &d = one[n];
                d.~DecSession(); new (&d) DecSession();
                d.cfg.codec = codec; d.cfg.codedW = w; d.cfg.codedH = h; d.cfg.bitDepth = depth; d.cfg.level = level;
                assert(x1e_hfi_calc_dec_buf_sizes(codec, w, h, depth, 4, &d.sz0));
                d.inputSlotBytes = w <= 1920 ? kDecAuMaxBytes : w > 4096 && h > 2304 ? 13369344u : d.sz0.bitstream_bytes;
                if (!decTakeRoomLocked(d)) break;
                uint32_t rest = 0, pictures = 0;
                assert(decRoomBytes(d, keeps, rest, pictures) && d.iovaBase + rest <= d.iovaEnd && d.picBase + pictures <= d.picEnd);
                d.iovaEnd = d.iovaBase + rest; d.picEnd = d.picBase + pictures;
                d.active = true; gDecSess[n] = &d;
            }
            memcpy(gDecSess, real, sizeof real);
            return n;
        };
        const unsigned uhd = fit(X1E_HFI_CODEC_DEC_AVC, 3840, 2160, 8, 16, 7), uhd10 = fit(X1E_HFI_CODEC_DEC_HEVC, 3840, 2160, 10, 9, 8);
        const unsigned banner = fit(X1E_HFI_CODEC_DEC_AVC, 6016, 1392, 8, 15, 7), page = fit(X1E_HFI_CODEC_DEC_AVC, 2080, 1264, 8, 14, 7), hd = fit(X1E_HFI_CODEC_DEC_AVC, 1920, 1088, 8, 13, 7);
        const unsigned huge = fit(X1E_HFI_CODEC_DEC_HEVC, 7680, 4320, 8, 11, 8), huge10 = fit(X1E_HFI_CODEC_DEC_HEVC, 7680, 4320, 10, 11, 8), hugeAv1 = fit(X1E_HFI_CODEC_DEC_AV1, 7680, 4320, 8, 17, 11);
        printf("at once: %u in 8K, %u in 8K with 10 bits, %u in 8K with AV1, %u in 4K, %u in 4K with 10 bits, %u banners, %u of 2072 x 1264, %u in 1080p\n", huge, huge10, hugeAv1, uhd, uhd10, banner, page, hd);
        assert(huge == 1 && huge10 == 1 && hugeAv1 == 1);
        assert(uhd >= 4 && uhd10 >= 3 && banner >= 4 && page >= 10 && hd >= 14);
    }
    // The encoder's sessions, up to four.
    uint32_t e[4];
    assert(apiOpenSession(1280, 720, 30, 4000000, 28, 18, 44, 60, true, e[0]) == -5);     // its self-test has not run
    gVpuPtr->encoderGood = true;
    for (unsigned i = 0; i < 4; ++i) { rc = apiOpenSession(1280, 720, 30, 4000000, 28, 18, 44, 60, i & 1, e[i]); if (rc) say(); assert(!rc); }
    for (const uint32_t i : e) apiCloseSession(i);
    assert(taken == idle && f.opened == f.closed);
    // 27.3-0.10.25: 10 bits. The sizes are those of Linux's iris_vpu_buffer.c with IS_TEN_BIT, compared with it for 4556 sizes of pictures.
    {
        using surface9::DeepEncoder;
        const auto sizes = [](uint32_t w, uint32_t h) { X1EHfiEncBufSizes z{}; x1e_hfi_calc_enc_buf_sizes(w, h, true, X1E_VPU33_NUM_VPP_PIPE, &z); DeepEncoder::sizes(w, h, X1E_VPU33_NUM_VPP_PIPE, z); return z; };
        const auto uhd = sizes(3840, 2160), fhd = sizes(1920, 1080), odd = sizes(1922, 1082);
        assert(uhd.stride_y == 7680 && uhd.scanline_y == 2176 && uhd.raw_bytes == 25067520 && uhd.line_bytes == 1449984 && uhd.dpb_bytes == 67407872 && !uhd.vpss_bytes);
        assert(fhd.stride_y == 3840 && fhd.raw_bytes == 6266880 && fhd.line_bytes == 999424 && fhd.dpb_bytes == 16879616 && !fhd.vpss_bytes && odd.vpss_bytes);
        const DeepEncoder hdr{10u | 9u << 8 | 16u << 16 | 9u << 24}, none{0}, full{10u | 1u << 31};
        assert(hdr.deep() && hdr.known() && hdr.primaries() == 9 && hdr.transfer() == 16 && hdr.matrix() == 9 && !hdr.full() && !none.deep() && none.known());
        assert(full.full() && full.matrix() == 2 && full.primaries() == 2 && !DeepEncoder{12}.known());
        IOLockLock(gVpuPtr->lock);
        const auto open = [&](uint32_t w, uint32_t h, uint32_t how, uint32_t &at, bool hevc = true) { return openSessionLocked(w, h, 30, 4000000, 28, 18, 44, 60, hevc, at, how); };
        uint32_t a = 9, b = 9, c = 9, d = 9;
        assert(open(1280, 720, 12, a) == -22 && open(1280, 720, 10, a, false) == -22);          // 12 bits, H.264 with 10
        // 4K with 10 bits has the room of two; the second one is nobody else's for as long.
        assert(!open(3840, 2160, hdr.how, a) && a == 0 && gVpuPtr->sess[1].lent && !gVpuPtr->sess[1].active && gVpuPtr->sess[0].deep);
        assert(!open(1920, 1080, 10, b) && b == 2 && !gVpuPtr->sess[3].lent);
        assert(open(3840, 2160, 10, c) == -28 && !open(1280, 720, 0, c) && c == 3 && !gVpuPtr->sess[3].deep && open(1280, 720, 0, d) == -28);
        closeSessionLocked(a);
        assert(!gVpuPtr->sess[1].lent && !open(1280, 720, 0, a) && a == 0 && !open(1280, 720, 0, d) && d == 1);
        for (const uint32_t i : {a, b, c, d}) closeSessionLocked(i);
        // No memory for it: the second room is free again.
        noMemory = true;
        assert(open(3840, 2160, 10, a) && !gVpuPtr->sess[1].lent);
        noMemory = false;
        assert(!open(3840, 2160, 10, a) && !open(3840, 2160, 10, b) && a == 0 && b == 2 && gVpuPtr->sess[1].lent && gVpuPtr->sess[3].lent);
        closeSessionLocked(a); closeSessionLocked(b);
        for (const auto &x : gVpuPtr->sess) assert(!x.active && !x.lent && !x.quarantined && !x.second);
        IOLockUnlock(gVpuPtr->lock);
        assert(taken == idle && f.opened == f.closed);
    }
    assert(!handleSysctlCtrl(0));

    // The unit reports that it is in trouble: the session ends, and the next one resets it first. Queues, tables and tries begin again.
    film.codec = X1E_HFI_CODEC_DEC_AVC; film.bitDepth = 8; film.activeW = film.codedW = 1280; film.activeH = 720; film.codedH = 736;
    const unsigned inits = f.inits;
    f.mood = "fails";
    journal.clear();
    assert(apiDecOpen(film, slot));
    // Why it failed is in the log, once, before the start that wipes it; and that it reached for nothing that is not its own.
    const auto count = [](const char *w) { unsigned n = 0; for (size_t at = journal.find(w); at != std::string::npos; at = journal.find(w, at + 1)) ++n; return n; };
    assert(count("failure 0x5000000: 'SFR: made up for the test'") == 1 && count("failure: all memory was its own") == 1);
    {
        // And what had been said before it: the film's opening, and the firmware's last word, with the film's number, in order and never more than there is room for.
        const size_t at = journal.find("[video] before: -");
        assert(at != std::string::npos && count("[video] before: ") >= 1 && count("[video] before: ") <= 4);
        const std::string said = journal.substr(at);
        char open[40]; snprintf(open, sizeof(open), ">%x.0", X1E_HFI_CMD_OPEN);
        assert(said.find(open) != std::string::npos && said.find("<") != std::string::npos);
        surface9::VideoTalk t{}; char text[240];
        assert(!t.tell(5, 0, text));
        for (unsigned i = 0; i < 100; ++i) t.said(4000000000u + i, 0x100 + i, 0x1000000 + i, i & 1, i % 3);
        unsigned lines = 0, words = 0;
        for (unsigned n = 0; t.tell(4000000100u, n, text); ++n) { ++lines; for (const char *c = text; *c; ++c) words += *c == '-'; assert(strlen(text) < 239); }
        assert(lines == 4 && words == 32 && t.tell(4000000100u, 3, text) && strstr(text, "-1:163>1000063.1") == nullptr && strstr(text, "-1:163<1000063.1"));
    }
    f.mood = "";
    rc = apiDecOpen(film, slot);
    if (rc) say();
    assert(!rc && f.inits == inits + 1 && gVpuPtr->resetCount == 1 && !gVpuPtr->sysErrCode);
    apiDecClose(slot);
    // Trouble while three films run: what they have stays theirs until the unit is off, and only then a new film can begin.
    {
        uint32_t s[3];
        for (uint32_t &i : s) assert(!apiDecOpen(film, i));
        const size_t before = taken;
        f.mood = "fails";
        uint32_t extra = 99;
        writing = true;
        assert(apiDecOpen(film, extra) == -5 && apiDecOpen(film, extra) == -16);        // the second time the others do not know of it yet
        assert(taken >= before);
        DecFrameEvent e{};
        for (uint32_t i : s) assert(apiDecPoll(i, e, 0) < 0);
        for (uint32_t i : s) apiDecClose(i);
        assert(taken >= before);
        f.mood = "";
        assert(!apiDecOpen(film, extra));
        writing = false;
        apiDecClose(extra);
        assert(taken == idle);
    }
    // By force, and with a secure world that does not let go: then it is off, or it says so.
    IOLockLock(gVpuPtr->lock);
    assert(!resetVpuHardwareLocked(true) && gVpuPtr->resetCount == 3);
    IOLockUnlock(gVpuPtr->lock);
    // Nobody has watched for hours: it is still on, and the next film needs no new start of the firmware.
    assert(!apiDecOpen(film, slot) && isReady());
    apiDecClose(slot);
    const unsigned starts = f.inits;
    clockNs += 7200000000000ull;
    assert(isReady() && !dark(m));
    assert(!apiDecOpen(film, slot) && isReady() && f.inits == starts);
    apiDecClose(slot);
    noMemory = true;
    assert(apiDecOpen(film, slot) && isReady());
    noMemory = false;
    assert(!apiDecOpen(film, slot));
    apiDecClose(slot);
    assert(taken == idle);
    // A film that begins or ends does not stop the others: no memory is made or given back while anybody has the lock, and at each piece of it something
    // else may happen.
    {
        static std::function<void(unsigned)> meanwhile;     // after so many pieces
        static uint8_t *(*take)(size_t);
        static void (*give)(uint8_t *, size_t);
        static std::mutex bench;
        static bool watched;
        static unsigned asked, refuse, pieces;
        take = takeBytes; give = giveBytes;
        refuse = ~0u; watched = true;
        takeBytes = [](size_t n) -> uint8_t * { std::lock_guard<std::mutex> l(bench); assert(!watched || !gVpuPtr->lock->held); return asked++ == refuse ? nullptr : take(n); };
        giveBytes = [](uint8_t *q, size_t n) {
            std::lock_guard<std::mutex> l(bench);
            assert(!watched || !gVpuPtr->lock->held);
            // Nor does the SMMU still remember the way there.
            for (const auto &k : m.known) if (k.second.first >= Machine::heapAt) { const uint8_t *behind = m.physical(k.second.first); assert(behind < q || behind >= q + n); }
            give(q, n);
        };
        const Pieces before = gPieces;
        const unsigned small = outstanding;                 // pieces of the kernel's small memory
        gPieces = [](void (*work)(void *, unsigned), void *context, unsigned n) {
            for (unsigned i = 0; i < n; ++i) { work(context, i); ++pieces; if (auto m = meanwhile) { m(i); } }
        };
        const auto cfg = [](uint32_t w, uint32_t h) { DecOpenCfg c{}; c.codec = X1E_HFI_CODEC_DEC_AVC; c.activeW = c.codedW = w; c.activeH = c.codedH = h; c.bitDepth = 8; c.level = 11; return c; };
        const auto hand = [](uint32_t place, uint32_t mark) { uint32_t au[64] = {mark}; return apiDecSubmitAu(place, reinterpret_cast<uint8_t *>(au), sizeof au, 100000 + mark); };
        const auto shows = [](uint32_t place, uint32_t mark, uint32_t w) {
            DecFrameEvent e{};
            const int got = apiDecPoll(place, e, 5);
            uint32_t seen = 0;
            if (got != 1) return got;
            assert(e.token == 100000 + mark && !e.dropped && e.width == w);
            assert(!apiDecConsumeRaw(place, e.rawIdx, [&](const uint8_t *q, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { memcpy(&seen, q, 4); return 0; }) && seen == mark);
            return 1;
        };
        const auto first = [&](uint32_t w, uint32_t h, uint32_t keeps) { f.next = {w << 16 | h, 8, keeps}; };
        static uint32_t runs, count;
        uint32_t opened = 99;
        first(1280, 736, 5);
        assert(!apiDecOpen(cfg(1280, 736), runs) && !hand(runs, 1) && shows(runs, 1, 1280) == 1);
        // A second film is opened, shows its first picture and is closed, and at each of its pieces the first one shows another picture.
        formatStatus(line, sizeof line);
        pieces = 0; count = 1;
        meanwhile = [&](unsigned) { const auto m = meanwhile; meanwhile = nullptr; ++count; assert(!hand(runs, count) && shows(runs, count, 1280) == 1); meanwhile = m; };
        assert(!apiDecOpen(cfg(1920, 1088), opened) && pieces == 7 && count == 8);
        first(1920, 1088, 7);
        assert(!hand(opened, 7) && pieces == 7);            // who hands in a part does not wait for memory
        const size_t most = taken;
        assert(shows(opened, 7, 1920) == 1 && pieces == 7 + 4 + 7 + 9 && count == 1 + pieces && taken > most);
        // What the firmware needed only for the beginning is given back with the next look.
        {
            const size_t all = taken;
            DecFrameEvent e{};
            assert(!apiDecPoll(opened, e, 1) && !gDecSess[opened]->doneCount && taken < all);
        }
        formatStatus(line, sizeof line);
        assert(strstr(line, " made=2,"));
        formatStatus(line, sizeof line);
        assert(strstr(line, " held=0,") && strstr(line, " made=0,0 "));
        apiDecClose(opened);
        // Another one is opened at the same moment and gets a place and addresses of its own (Firmware::take looks that no two share any).
        for (unsigned at : {0u, 3u, 6u}) {
            uint32_t inner = 99;
            meanwhile = [&](unsigned i) { if (i != at) return; const auto m = meanwhile; meanwhile = nullptr; assert(!apiDecOpen(cfg(640, 368), inner)); first(640, 368, 6); assert(!hand(inner, 21) && shows(inner, 21, 640) == 1); meanwhile = m; };
            assert(!apiDecOpen(cfg(1920, 1088), opened) && inner != opened && inner != runs);
            meanwhile = nullptr;
            first(1920, 1088, 4);
            assert(!hand(opened, 22) && shows(opened, 22, 1920) == 1 && !hand(inner, 23) && shows(inner, 23, 640) == 1);
            apiDecClose(inner); apiDecClose(opened);
        }
        // Something comes for the film itself while its memory is made: it does not begin to ask anew.
        first(1920, 1088, 7);
        assert(!apiDecOpen(cfg(1920, 1088), opened) && !hand(opened, 25));
        pieces = 0;
        meanwhile = [&](unsigned i) { if (i == 3) { f.tell(gDecSess[opened]->sid, {{X1E_HFI_PROP_PICTURE_TYPE, 0, X1E_HFI_PORT_BITSTREAM, {0}}}); assert(!hand(opened, 26)); } };
        assert(shows(opened, 25, 1920) == 1 && shows(opened, 26, 1920) == 1 && !shows(opened, 27, 1920) && pieces == 20);
        meanwhile = nullptr;
        apiDecClose(opened);
        // One that is finished before its first picture is there.
        first(1920, 1088, 7);
        pieces = 0;
        assert(!apiDecOpen(cfg(1920, 1088), opened) && !hand(opened, 31) && !apiDecDrain(opened, true) && pieces == 27 && shows(opened, 31, 1920) == 1);
        apiDecClose(opened);
        // There is no memory for one of the pieces: nothing stays, the others run, and the next film begins.
        for (const bool later : {false, true}) for (unsigned at = 0; at < (later ? 20u : 7u); ++at) {
            if (!later) { asked = 0; refuse = at; }
            const int opens = apiDecOpen(cfg(1920, 1088), opened);
            // What both use is asked for a second time, in the kernel's heap.
            assert(later ? !opens : opens == (at < 2 ? 0 : -12));
            if (!opens) {
                first(1920, 1088, 7);
                asked = 0; refuse = later ? at : ~0u;
                assert(!hand(opened, 41));
                const int shown = shows(opened, 41, 1920);
                assert(shown == (later && at < 11 ? -12 : 1));
                refuse = ~0u;
                apiDecClose(opened);
            }
            refuse = ~0u;
            ++count;
            assert(!hand(runs, count) && shows(runs, count, 1280) == 1);
        }
        apiDecClose(runs);
        if (taken != idle) say();
        assert(taken == idle && f.held.empty() && f.heldPictures.empty());
        // The film is closed, everything is ended, or the unit is reset, while its memory is made: it is told so, and all memory comes back.
        static void (*const ends[])(uint32_t) = {[](uint32_t) { assert(!handleSysctlCtrl(0)); }, [](uint32_t) { IOLockLock(gVpuPtr->lock); assert(!resetVpuHardwareLocked(true)); IOLockUnlock(gVpuPtr->lock); },
                                                 [](uint32_t place) { apiDecClose(place); }};
        for (unsigned how = 0; how < 3; ++how) for (const unsigned at : {0u, 2u, 6u, 19u}) for (const bool later : {false, true}) {
            if ((!later && at > 6) || (!later && how == 2)) continue;
            static bool over;
            over = false;
            watched = false;                    // these give memory back with the lock, for they end more than one film
            const auto end = [&](unsigned i) { if (i == at) { meanwhile = nullptr; ends[how](opened); over = true; } };
            if (!later) meanwhile = end;
            const int opens = apiDecOpen(cfg(1920, 1088), opened);
            if (later) {
                assert(!opens);
                first(1920, 1088, 7);
                assert(!hand(opened, 51));
                meanwhile = end;
                assert(shows(opened, 51, 1920) < 0);
                apiDecClose(opened);
            } else assert(opens == -22);
            assert(over && taken == idle);
            watched = true;
            // The same place, the same moment: another film has it by now.
            if (how == 2) {
                static uint32_t again;
                assert(!apiDecOpen(cfg(1920, 1088), opened));
                first(1920, 1088, 7);
                assert(!hand(opened, 52));
                meanwhile = [&](unsigned i) { if (i != at) return; meanwhile = nullptr; const uint32_t old = opened; apiDecClose(old); assert(!apiDecOpen(cfg(640, 368), again) && again == old); };
                assert(shows(opened, 52, 1920) == -22);
                // It has nothing of the first one's.
                for (const auto &b : gDecSess[again]->dpb) assert(!b.d.desc);
                for (const auto &b : gDecSess[again]->raw) assert(!b.d.desc);
                first(640, 368, 5);
                assert(!hand(again, 53) && shows(again, 53, 640) == 1);
                apiDecClose(again);
                assert(taken == idle);
            }
        }
        // Everything is ended while a film is opened, and another one has its place already: it stays.
        {
            static uint32_t again;
            const unsigned opens = f.opened, closes = f.closed;
            meanwhile = [&](unsigned i) { if (i != 4) return; meanwhile = nullptr; assert(!handleSysctlCtrl(0) && !apiDecOpen(cfg(640, 368), again)); };
            assert(apiDecOpen(cfg(1920, 1088), opened) == -22);
            first(640, 368, 5);
            assert(!hand(again, 54) && shows(again, 54, 640) == 1);
            apiDecClose(again);
            assert(taken == idle && f.opened == opens + 1 && f.closed == closes + 1);      // and the firmware was told of no film that it does not know
        }
        // The unit gets into trouble meanwhile: the film does not begin, and the next one resets it.
        {
            const unsigned resets = gVpuPtr->resetCount;
            watched = false;
            meanwhile = [&](unsigned) { meanwhile = nullptr; f.mood = "fails"; uint32_t x; assert(apiDecOpen(cfg(640, 368), x)); f.mood = ""; };
            assert(apiDecOpen(cfg(1920, 1088), opened) == -5);
            // What the other one had is the unit's until then.
            assert(!apiDecOpen(cfg(1920, 1088), opened) && gVpuPtr->resetCount == resets + 1);
            apiDecClose(opened);
            assert(taken == idle);
        }
        // With the lock from the beginning to the end, as in the self-test.
        IOLockLock(gVpuPtr->lock);
        first(1280, 736, 5);
        {
            uint32_t au[64] = {61};
            DecFrameEvent e{};
            assert(!decOpenLocked(cfg(1280, 736), opened) && !decSubmitAuLocked(opened, reinterpret_cast<uint8_t *>(au), sizeof au, 61) && decPollEventLocked(opened, e, 20) == 1 && e.token == 61);
            decCloseLocked(opened);
        }
        IOLockUnlock(gVpuPtr->lock);
        assert(taken == idle);
        watched = true;
        // The kernel's large map is full: the heap has no zeros of its own, and what the unit gets are zeros all the same.
        gVpuPtr->coherent = 3;
        for (const size_t full : {size_t(0), size_t(1536) << 20}) {
            IOBufferMemoryDescriptor::mapped = full;
            assert(!apiDecOpen(cfg(208, 144), opened));
            const auto &bs = gDecSess[opened]->bs;
            for (const auto &b : bs) for (uint32_t i = 0; i < b.d.bytes; i += 512) assert(!b.d.va[i]);
            apiDecClose(opened);
        }
        IOBufferMemoryDescriptor::mapped = 0;
        gVpuPtr->coherent = 0;
        // Nobody waits for the firmware with the lock: it takes its time with a film that is opened, finished or closed, and another one goes on.
        {
            static std::function<bool()> between;       // whenever somebody waits and the lock is free; true: the next time again
            static void (*plain)(unsigned);
            static unsigned turns, first1, lets;
            static uint32_t again;
            plain = passing;
            passing = [](unsigned us) {
                plain(us);
                if (first1 && !--first1) gDecSess[again]->waiting = false;
                if (lets && !--lets) gWaiting = 0;
                if (gVpuPtr->lock->held || !between) return;
                const auto b = between;
                between = nullptr;
                if (b()) between = b;
            };
            const auto begin = [&](unsigned what) {     // to the moment from which on the firmware says nothing
                if (what) { first(1920, 1088, 7); assert(!apiDecOpen(cfg(1920, 1088), opened) && !hand(opened, 81) && shows(opened, 81, 1920) == 1); }
                f.deaf = what ? gDecSess[opened]->sid : gVpuPtr->nextSid;
            };
            const auto act = [&](unsigned what) { return !what ? apiDecOpen(cfg(1920, 1088), opened) : what == 1 ? apiDecDrain(opened, true) : (apiDecClose(opened), 0); };
            first(1280, 736, 5);
            assert(!apiDecOpen(cfg(1280, 736), runs) && !hand(runs, 1) && shows(runs, 1, 1280) == 1);
            count = 1;
            for (unsigned what = 0; what < 3; ++what) {
                begin(what);
                turns = 0;
                formatStatus(line, sizeof line);
                between = [&] {
                    DecFrameEvent e{};
                    ++count;
                    assert(!hand(runs, count) && shows(runs, count, 1280) == 1);
                    if (what == 1) assert(hand(opened, 82) == -11);
                    if (what == 2) assert(hand(opened, 82) == -22 && apiDecPoll(opened, e, 1) == -22);
                    if (++turns == 5) f.hear();
                    return turns < 5;
                };
                const unsigned closes = f.closed;
                assert(!act(what) && turns == 5 && f.closed == closes + (what == 2));
                formatStatus(line, sizeof line);
                unsigned most = 99999;
                if (sscanf(strstr(line, " held="), " held=%u", &most) != 1 || most >= 50) { printf("%u: %s\n", what, line); assert(!"the lock was held"); }
                if (what == 2) continue;
                if (!what) first(1920, 1088, 7);
                assert(!gDecSess[opened]->waiting && !hand(opened, 83) && shows(opened, 83, 1920) == 1);
                apiDecClose(opened);
            }
            // It never answers: the film is given up as before, and its memory stays the unit's until that has been reset.
            begin(2);
            { const uint64_t from = clockNs; apiDecClose(opened); assert(clockNs - from > 1000000000ull && clockNs - from < 1200000000ull); }
            assert(gDecSess[opened]->quarantined && !gDecSess[opened]->active && taken > idle);
            f.deaf = 0; f.late.clear();         // nor has it heard anything: it is asked once more
            apiDecClose(opened);
            assert(!gDecSess[opened]->quarantined);
            apiDecClose(runs);
            assert(taken == idle);
            // Everything is ended, or the unit is reset, while somebody waits, and another film may have the place by then: nobody touches it.
            for (unsigned what = 0; what < 3; ++what) for (unsigned how = 0; how < 2; ++how) for (const bool other : {false, true}) {
                watched = false;
                begin(what);
                turns = 0;
                const uint32_t sid = f.deaf;
                between = [&] {
                    if (++turns < 3) return true;
                    f.hear();
                    ends[how](0);
                    if (other) { assert(!apiDecOpen(cfg(640, 368), again)); for (const auto *d : gDecSess) assert(!d || !d->active || d->sid != sid); }
                    return false;
                };
                const unsigned closes = f.closed;
                assert(act(what) == (what == 2 ? 0 : -22) && turns == 3);
                assert(f.closed == closes + !how && (how || f.stops[sid] == (what ? 2 : 1)));     // it was asked once, by whomever
                if (other) {
                    first(640, 368, 5);
                    assert(gDecSess[again]->active && !gDecSess[again]->waiting && !gDecSess[again]->ending && !hand(again, 84) && shows(again, 84, 640) == 1);
                    apiDecClose(again);
                }
                assert(taken == idle);
                watched = true;
            }
            // The same in the middle of the opening, and when the first picture has come: there the firmware is asked for the stage, which this one never answers.
            for (const bool later : {false, true}) for (unsigned how = 0; how < 2; ++how) for (const bool other : {false, true}) for (const unsigned at : {1u, 40u}) {
                watched = false;
                turns = 0;
                const auto stop = [&] {
                    if (++turns < at) return true;
                    ends[how](0);
                    if (other) assert(!apiDecOpen(cfg(640, 368), again));
                    return false;
                };
                if (!later) between = stop;
                const int opens = apiDecOpen(cfg(1920, 1088), opened);
                assert(opens == (later ? 0 : -22));
                if (later) {
                    DecFrameEvent e{};
                    first(1920, 1088, 7);
                    assert(!hand(opened, 86));
                    between = stop;
                    assert(apiDecPoll(opened, e, 5) == -22);
                }
                assert(turns == at && !between);
                if (other) {
                    first(640, 368, 5);
                    assert(gDecSess[again]->active && !gDecSess[again]->waiting && gDecSess[again]->stage != DecStage::Faulted && !hand(again, 87) && shows(again, 87, 640) == 1);
                    apiDecClose(again);
                }
                assert(taken == idle);
                watched = true;
            }
            // Two at once for one film: the second one waits until the first one has its answer.
            for (const bool ends : {true, false}) {
                begin(1);
                turns = 0;
                again = opened;
                between = [&] {
                    f.hear();
                    first1 = 7;
                    if (ends) apiDecClose(opened); else assert(!apiDecDrain(opened, true));
                    assert(!first1);
                    ++turns;
                    return false;
                };
                assert(apiDecDrain(opened, true) == (ends ? -22 : 0) && turns == 1);
                if (!ends) apiDecClose(opened);
                assert(taken == idle);
            }
            // A film that is being closed gets no more memory.
            first(1920, 1088, 7);
            assert(!apiDecOpen(cfg(1920, 1088), opened) && !hand(opened, 85));
            meanwhile = [&](unsigned i) { if (i == 3) gDecSess[opened]->ending = true; };
            assert(shows(opened, 85, 1920) == -22);
            for (const auto &b : gDecSess[opened]->raw) assert(!b.d.desc);
            meanwhile = nullptr;
            assert(gDecSess[opened]->stage != DecStage::Faulted);
            apiDecClose(opened);
            assert(taken == idle);
            // Damaged parts that the unit gives no picture for, one or two in work: each has its answer, before the next picture and at the end.
            {
                const auto look = [&](std::vector<std::pair<uint32_t, bool>> want) {
                    for (const auto &w : want) {
                        DecFrameEvent e{};
                        assert(apiDecPoll(opened, e, 5) == 1 && e.token == 100000 + w.first && e.dropped == !w.second);
                        if (w.second) assert(!apiDecConsumeRaw(opened, e.rawIdx, [](const uint8_t *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return 0; }));
                    }
                    DecFrameEvent e{};
                    assert(!apiDecPoll(opened, e, 1));
                };
                first(1280, 736, 5);
                assert(!apiDecOpen(cfg(1280, 736), opened) && !hand(opened, 1));
                look({{1, true}});
                f.damaged = {2, 4, 5, 7, 8, 9};
                assert(!hand(opened, 2));                           // alone
                look({{2, false}});
                assert(!hand(opened, 3));
                look({{3, true}});
                // Two in work: the unit is deaf until both have been handed in.
                const auto both = [&](uint32_t a, uint32_t b) { f.deaf = gDecSess[opened]->sid; assert(!hand(opened, a) && !hand(opened, b)); f.hear(); };
                both(4, 6);
                look({{4, false}, {6, true}});
                both(5, 7);
                { DecFrameEvent e{}; while (apiDecPoll(opened, e, 1) == 1) assert(e.dropped); }
                assert(!apiDecDrain(opened, true));                 // what is left is answered at the end
                { DecFrameEvent e{}; while (apiDecPoll(opened, e, 1) == 1) assert(e.dropped); }
                assert(!gDecSess[opened]->inflightCount && !gDecSess[opened]->unanswered);
                both(10, 8);
                look({{10, true}, {8, false}});
                both(9, 11);
                look({{9, false}, {11, true}});
                f.damaged.clear();
                apiDecClose(opened);
                // One of which nothing is ever heard: with the next picture, or at the end.
                auto ordered = cfg(1280, 736);
                ordered.decodeOrder = true;
                f.silent = {12, 14};
                first(1280, 736, 5);
                assert(!apiDecOpen(ordered, opened) && !hand(opened, 11));
                look({{11, true}});
                both(12, 13);
                look({{12, false}, {13, true}});
                assert(!hand(opened, 14));
                look({});
                assert(!apiDecDrain(opened, true));
                look({{14, false}});
                f.silent.clear();
                apiDecClose(opened);
                assert(taken == idle);
            }
            // Who takes the lock many times in a row lets the others go first, but does not wait for ever.
            for (const unsigned n : {0u, 3u}) { gWaiting = n ? 1 : 0; lets = n; const uint64_t from = clockNs; letOthers(); assert(clockNs - from == 5000ull * n && !gWaiting); }
            { gWaiting = 1; const uint64_t from = clockNs; letOthers(); assert(clockNs - from == 500000); gWaiting = 0; }
            passing = plain;
        }
        // Several threads make the memory.
        gPieces = [](void (*work)(void *, unsigned), void *context, unsigned n) {
            std::atomic<unsigned> next{0};
            std::thread t[4];
            for (auto &x : t) x = std::thread([&] { for (unsigned i; (i = next++) < n;) work(context, i); });
            for (auto &x : t) x.join();
        };
        for (unsigned i = 0; i < 10; ++i) {
            first(1920, 1088, 7);
            assert(!apiDecOpen(cfg(1920, 1088), opened) && !hand(opened, 71 + i) && shows(opened, 71 + i, 1920) == 1);
            apiDecClose(opened);
        }
        assert(taken == idle && f.held.empty() && f.heldPictures.empty() && outstanding == small);
        gPieces = before; takeBytes = take; giveBytes = give;
    }
    // The system ends, with a film running and one that is just being opened: off, and nobody brings it back.
    assert(!apiDecOpen(film, slot));
    static bool stopped;
    gPieces = [](void (*work)(void *, unsigned), void *context, unsigned n) { for (unsigned i = 0; i < n; ++i) { work(context, i); if (i == 2) { apiStop(); stopped = true; } } };
    const size_t running = taken;
    uint32_t late = 99;
    assert(apiDecOpen(film, late) == -5 && stopped && taken == running);
    gPieces = oneByOne;
    assert(!isReady() && dark(m) && !m.walk(0x1940, 0x80000000) && apiDecOpen(film, slot));
    printf("PASS the engine: %u sessions, %u buffers that the unit can reach, %u starts of the firmware, errors and resets\n", f.opened, f.buffers, f.inits);
}
