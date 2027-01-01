// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Inside of Machine: what runs on the NPU. Its own part answers questions, makes and ends programs, and has wishes; a program loads its module by
// asking for the file piece by piece, and then calculates. All of it reads and writes memory only as the SMMU lets it, by all of a session's streams
// in turn, and only what it has been told of.

    static constexpr uint32_t module = 0x2000, registrar = 0x77;
    enum Function : unsigned { Turn = 1, Add = 2, Never = 3, Slowly = 4, Burn = 5, Handles = 6 };
    struct Piece { uint64_t at, bytes; };
    struct Message {
        std::vector<Piece> in, out;
        std::vector<Piece> handle;
        uint32_t method;
    };
    struct Wish { uint32_t handle, kinds; std::vector<uint8_t> in; };
    struct Program {
        unsigned session = 0;
        uint64_t memory = 0, memoryBytes = 0;
        bool listens = false, ended = false, opened = false;
        uint64_t question = 0;                  // the call for the next wish that is open, and its message
        X1ECdspMsg message{};
        std::vector<Wish> wishes;
        uint32_t serial = 0, waiting = 0;       // the last wish that was told, until its answer
        std::vector<uint8_t> file;              // the module as it comes in
        uint32_t fd = 0;
        bool newly = false;                     // asked by the newer function, whose answer must be that there is none
        X1ECdspMsg loading{};
        std::vector<X1ECdspMsg> hanging;        // calls that get no answer
    };
    std::map<uint32_t, Program> programs;       // by their numbers; 1 is its own part
    std::map<std::string, std::vector<uint8_t>> expected;       // files, as they should arrive
    std::vector<uint8_t> shell;
    std::string library = "libtest.so";
    std::function<bool(const X1ECdspMsg &, const Message &)> functions;     // of another module
    unsigned made = 0, endedCount = 0, wishesTold = 0, steps = 0, attached = 0, refusals = 0, peak = 0, busyNow = 0;
    std::set<uint64_t> marks;
    uint64_t handleBytes = 0;

    // N bytes at ADDRESS, page by page; WRITE from DATA, or read into it.
    void touch(uint64_t address, void *data, uint64_t n, bool write)
    {
        const unsigned s = unsigned(address >> 56);
        assert(s && !(address >> 34 & 0x3fffff));
        const unsigned streams[6] = {0x2400 | s, 0x2440 | s, 0x2000 | s, 0x2040 | s, 0x1960 | s, 0x19c0 | s};
        for (uint64_t done = 0; done < n;) {
            const uint64_t a = (address & 0xffffffffffffffULL) + done, part = std::min(n - done, 4096 - (a & 4095));
            uint64_t entry = 0;
            const uint64_t p = walk(streams[steps++ % 6], a, &entry);
            assert(p);
            assert(!write || !(entry & 0x80));
            uint8_t *m = physical(p);
            const bool cached = snoops && m >= dram && m < dram + poolSize;
            if (cached) sync(pool + (m - dram), part);
            if (write) memcpy(m, static_cast<uint8_t *>(data) + done, part); else memcpy(static_cast<uint8_t *>(data) + done, m, part);
            if (cached) sync(pool + (m - dram), part);
            done += part;
        }
    }
    Message open(const X1ECdspMsg &m)
    {
        Message r;
        const unsigned in = m.sc >> 16 & 255, out = m.sc >> 8 & 255, handles = (m.sc >> 4 & 15) + (m.sc & 15), n = in + out + handles;
        assert(m.size && !(m.size & 4095) && !(m.addr & 4095));
        r.method = m.sc >> 24 & 31;
        for (unsigned i = 0; i < n; ++i) {
            uint64_t arg[2], page[2];
            uint32_t list[2];
            touch(m.addr + 16 * i, arg, 16, false);
            touch(m.addr + 16 * n + 8 * i, list, 8, false);
            touch(m.addr + 24 * n + 16 * i, page, 16, false);
            if (i >= in + out) {
                uint32_t h[4];
                memcpy(h, arg, 16);
                assert(page[1] == handleBytes && !(page[0] & 4095) && h[1] + uint64_t(h[2]) <= page[1]);     // the whole buffer
                r.handle.push_back({page[0] + h[1], h[2]});
                continue;
            }
            // Where a piece lies is told by its first page and the last twelve bits of its address (fastrpc_get_args).
            assert(list[0] == (arg[1] ? 1 : 0) && list[1] == i);
            if (arg[1]) assert(!(page[0] & 4095) && page[1] && !(page[1] & 4095) && (arg[0] & 4095) + arg[1] <= page[1]);
            (i < in ? r.in : r.out).push_back({arg[1] ? page[0] + (arg[0] & 4095) : 0, arg[1]});
        }
        return r;
    }
    std::vector<uint8_t> bytes(const Piece &p) { std::vector<uint8_t> v(p.bytes); if (p.bytes) touch(p.at, v.data(), p.bytes, false); return v; }
    uint32_t number(const Piece &p, unsigned i) { uint32_t v; assert(4 * (i + 1) <= p.bytes); touch(p.at + 4 * i, &v, 4, false); return v; }
    void put(const Piece &p, const void *data, uint64_t n) { assert(n <= p.bytes); touch(p.at, const_cast<void *>(data), n, true); }

    // A wish: pieces one after another, each with its length in front, on eight bytes.
    static Wish wish(uint32_t handle, uint32_t method, unsigned out, const std::vector<std::vector<uint8_t>> &in)
    {
        std::vector<uint8_t> w(65536);
        X1EFrpcOutBuf b[8];
        for (size_t i = 0; i < in.size(); ++i) b[i] = {const_cast<uint8_t *>(in[i].data()), uint32_t(in[i].size())};
        w.resize(x1e_frpc_encode_outbufs(uint32_t(in.size()), b, w.data(), uint32_t(w.size())));
        return {handle, x1e_frpc_scalars(method, uint32_t(in.size()), out), w};
    }
    static std::vector<uint8_t> words(std::initializer_list<uint32_t> v) { std::vector<uint8_t> b(4 * v.size()); memcpy(b.data(), v.begin(), b.size()); return b; }
    static std::vector<uint8_t> text(const std::string &s) { return std::vector<uint8_t>(s.c_str(), s.c_str() + s.size() + 1); }
    static Wish wishFile(const std::string &name)
    {
        return wish(1, 19, 1, {words({20, 2, uint32_t(name.size() + 1), 2}), text("ADSP_LIBRARY_PATH"), text(";"), text(name), text("r")});
    }
    // As V81's programs ask first; a method from 31 on stands in the first word (apps_std.idl: fopen_with_env_fd, 36).
    static Wish wishFileNewly(const std::string &name)
    {
        return wish(1, 31, 1, {words({36, 20, 2, uint32_t(name.size() + 1), 2}), text("ADSP_LIBRARY_PATH"), text(";"), text(name), text("r")});
    }
    // Wishes go out as soon as somebody asks for the next one.
    void speak()
    {
        for (auto &[who, p] : programs) if (p.question && !p.waiting && !p.wishes.empty()) {
            const Wish w = p.wishes.front();
            p.wishes.erase(p.wishes.begin());
            const Message m = open(p.message);
            const uint32_t head[4] = {p.waiting = ++p.serial | 0x1000, w.handle, w.kinds, uint32_t(w.in.size())};
            put(m.out[0], head, 16);
            put(m.out[1], w.in.data(), w.in.size());
            answer(p.question, 0);
            p.question = 0;
            ++wishesTold;
        }
    }
    // The answer to the last wish comes with the question for the next one.
    void heard(Program &p, const Message &m)
    {
        if (!p.waiting) return;
        assert(number(m.in[0], 0) == p.waiting);
        const uint32_t result = number(m.in[0], 1), n = number(m.in[0], 2);
        p.waiting = 0;
        assert(n == m.in[1].bytes);
        const std::vector<uint8_t> v = bytes(m.in[1]);
        const auto w = [&](unsigned at) { uint32_t x; memcpy(&x, &v.at(at), 4); return x; };
        if (!p.loading.handle && !p.loading.ctx) { lastResult = result; lastAnswer = v; return; }
        if (p.newly) {                                          // only this number leads to the older function (measured: 5 does not)
            p.newly = false;
            if (result == 0x14) { p.wishes.push_back(wishFile(library)); return; }
            assert(result);
        }
        if (!p.fd) {                                            // the file is open, or is not there
            if (result) { const uint32_t bad[2] = {0, 0x80000402}; put(open(p.loading).out[0], bad, 8); answer(p.loading.ctx, 0); p.loading = {}; return; }
            assert(w(0) == 4);
            p.fd = w(8);
        } else {
            assert(!result);
            if (p.fd == ~0u) { finish(p); return; }
            const uint32_t got = w(8), end = w(12);
            p.file.insert(p.file.end(), v.begin() + 24, v.begin() + 24 + got);
            if (end) { p.wishes.push_back(wish(1, 3, 0, {words({p.fd})})); p.fd = ~0u; return; }
        }
        p.wishes.push_back(wish(1, 4, 2, {words({p.fd, 40000})}));
    }
    uint32_t lastResult = 0;
    std::vector<uint8_t> lastAnswer;
    void finish(Program &p)
    {
        assert(p.file == expected.at(library));
        const uint32_t good[2] = {module, 0};
        put(open(p.loading).out[0], good, 8);
        answer(p.loading.ctx, 0);
        p.loading = {};
        p.opened = true;
    }

    // For every thread that calls the NPU has one of its own: calls with the same number of a thread come one after the other, however long the one
    // before takes (fastrpc.c: msg->tid = current->pid). Up to 27.3-0.4.2 all calls had the number 1, and the question for the next wish, which is
    // open all the time, held up everything else (measured).
    using Thread = std::pair<int32_t, int32_t>;
    std::map<Thread, uint64_t> threads;
    std::map<Thread, std::vector<X1ECdspMsg>> later;
    std::vector<X1ECdspMsg> ready;
    void take(const uint8_t *data, uint32_t n)
    {
        X1ECdspMsg m;
        assert(n == sizeof(m));
        memcpy(&m, data, n);
        assert(m.tid > 0);
        const Thread t{m.client_id, m.tid};
        if (threads.count(t)) { later[t].push_back(m); return; }
        threads[t] = m.ctx;
        run(m);
    }
    void released(uint64_t mark)
    {
        for (auto i = threads.begin(); i != threads.end(); ++i) if (i->second == mark) {
            auto &l = later[i->first];
            if (l.empty()) { threads.erase(i); return; }
            i->second = l.front().ctx;
            ready.push_back(l.front());
            l.erase(l.begin());
            return;
        }
    }
    void run(const X1ECdspMsg &m)
    {
        // Whose function it is stands in the lowest four bits, nothing in the next four, and every call has a mark of its own.
        assert(!(m.ctx & 0xf0) && (m.ctx & 15) <= 1 && m.ctx >> 16 && (m.ctx >> 8 & 255) && m.ctx != 0xabcdabcd && marks.insert(m.ctx).second);
        if (broken == "stray") { answer(0xabcdabcd, 0); answer(m.ctx + (1u << 16), 7); }
        const Message x = open(m);
        if (m.handle == 2) {
            assert(!m.client_id && m.sc == 0x00010100 && !(m.ctx & 15));
            if (broken == "silent" || broken == "dies") return;
            if (broken == "refuse") { answer(m.ctx, int32_t(0x80000414)); return; }
            assert(number(x.in[0], 0) == 255 && x.out[0].bytes == 1020);
            uint32_t can[255] = {};
            can[0] = 1; can[2] = 4; can[3] = 4u << 20; can[4] = 2; can[5] = 0x81; can[6] = 1; can[7] = 1; can[254] = 0x12345678;
            put(x.out[0], can, sizeof can);
            ++answered;
            answer(m.ctx, 0);
            return;
        }
        if (m.handle == 1) { own(m, x); return; }
        auto &p = programs.at(uint32_t(m.client_id));
        assert(!p.ended && (m.ctx & 15) == (m.client_id == 1 ? 0u : 1u) && m.addr >> 56 == p.session);
        const bool ask = (m.handle == 3 && x.method == 4) || (m.handle == 7 && x.method == 6);
        if (ask) {
            assert(p.listens && !p.question);
            p.question = m.ctx;
            p.message = m;
            heard(p, x);
        } else if ((m.handle == 3 && x.method == 3) || (m.handle == 7 && x.method == 5)) {
            p.listens = broken != "deaf";
            answer(m.ctx, p.listens ? 0 : 0x80000405);
        } else if (m.handle == 0 && !x.method) {
            std::vector<uint8_t> name = bytes(x.in[1]);
            assert(number(x.in[0], 0) == name.size() && !name.back() && number(x.in[0], 1) == x.out[1].bytes);
            const std::string s(reinterpret_cast<char *>(name.data()));
            if (m.client_id == 1) { assert(s == "adsp_default_listener"); const uint32_t r[2] = {registrar, 0}; put(x.out[0], r, 8); answer(m.ctx, 0); return; }
            assert(p.listens && s.find("file:///" + library + "?") == 0);
            p.loading = m;
            p.fd = 0;
            p.file.clear();
            p.newly = true;
            p.wishes.push_back(wishFileNewly(library));
        } else if (m.handle == 0 && x.method == 1) { const uint32_t r = 0; put(x.out[0], &r, 4); answer(m.ctx, 0); }
        else if (m.handle == registrar && m.client_id == 1) { assert(!m.sc); answer(m.ctx, 0); }
        else if (m.handle == module && p.opened) work(p, m, x);
        else answer(m.ctx, 0x8000040d);
    }
    void own(const X1ECdspMsg &m, const Message &x)
    {
        assert(!m.client_id);
        if (x.method == 0) {
            assert(number(x.in[0], 0) == 1 && !(m.ctx & 15));
            if (attached++ < 2) { answer(m.ctx, 0x8000040d); return; }         // not at once
            programs[1].session = unsigned(m.addr >> 56);
            assert(programs[1].session == 1);
            answer(m.ctx, 0);
        } else if (x.method == 7) {
            const uint32_t who = number(x.in[0], 0), attributes = number(x.in[0], 4);
            assert((m.ctx & 15) == 1 && x.in.size() == 4 && who > 1 && !programs.count(who) && number(x.in[0], 3) == 1 && number(x.in[0], 5) == 0 && attributes == 8);
            const auto name = bytes(x.in[1]);
            assert(name.size() == number(x.in[0], 1) && name.size() > 1 && !name.back() && strlen(reinterpret_cast<const char *>(name.data())) + 1 == name.size());
            assert(x.in[2].bytes == number(x.in[0], 2) && bytes(x.in[2]) == shell);
            uint64_t page[2];
            touch(x.in[3].at, page, 16, false);
            assert(page[1] >= 4u << 20 && page[1] >= 4 * shell.size() && !(page[1] & 0xfffff) && page[0] >> 56 == m.addr >> 56);
            for (uint64_t o = 0; o < page[1]; o += 4096) { uint64_t v = 1; touch(page[0] + o, &v, 8, false); assert(!v); v = o; touch(page[0] + o, &v, 8, true); }
            if (broken == "no program") { answer(m.ctx, 0x80000403); return; }
            Program p;
            p.session = unsigned(m.addr >> 56);
            p.memory = page[0]; p.memoryBytes = page[1];
            for (const auto &[k, q] : programs) assert(q.ended || q.session != p.session);
            programs[who] = p;
            ++made;
            if (broken != "program silent") answer(m.ctx, 0);
        } else {
            assert(x.method == 1 && (m.ctx & 15) == 1);
            const auto p = programs.find(number(x.in[0], 0));
            if (p == programs.end() || p->second.ended) { ++refusals; answer(m.ctx, 0x8000040d); return; }
            assert(p->second.session == m.addr >> 56);
            // Up to its last moment the program uses its memory.
            for (uint64_t o = 0; o < p->second.memoryBytes; o += 4096) { uint64_t v = 0; touch(p->second.memory + o, &v, 8, false); assert(v == o); }
            for (const auto &h : p->second.hanging) for (const auto &o : open(h).out) { uint8_t v = 0xee; if (o.bytes) touch(o.at, &v, 1, true); }
            if (broken == "endless") return;
            p->second.ended = true;
            for (auto i = threads.begin(); i != threads.end();) i = i->first.first == int32_t(p->first) ? threads.erase(i) : std::next(i);
            for (auto &[t, l] : later) if (t.first == int32_t(p->first)) l.clear();
            ++endedCount;
            answer(0xabcdabcd, 0);
            answer(m.ctx, 0);
        }
    }
    void work(Program &p, const X1ECdspMsg &m, const Message &x)
    {
        // It uses its own memory meanwhile.
        for (uint64_t o = 0; o < p.memoryBytes; o += 65536) { uint64_t v = 0; touch(p.memory + o, &v, 8, false); assert(v == o); }
        if (functions) { answer(m.ctx, functions(m, x) ? 0 : 0x14); return; }
        if (x.method == Turn) {
            auto v = bytes(x.in[0]);
            for (auto &b : v) b ^= 0x5a;
            put(x.out[0], v.data(), std::min<uint64_t>(v.size(), x.out[0].bytes));
        } else if (x.method == Add) {
            // Two large pieces, and what is to be added.
            auto a = bytes(x.in[1]), c = bytes(x.in[2]);
            const uint8_t by = uint8_t(number(x.in[0], 0));
            assert(a.size() == c.size());
            for (size_t i = 0; i < a.size(); ++i) a[i] = uint8_t(a[i] + c[i] + by);
            put(x.out[0], a.data(), a.size());
        } else if (x.method == Handles) {
            uint64_t sum = 0;
            for (const auto &h : x.handle) for (const uint8_t b : bytes(h)) sum += b;
            put(x.out[0], &sum, 8);
        } else if (x.method == Never) { p.hanging.push_back(m); return; }
        else if (x.method == Slowly) {
            const uint32_t v = 0x600d;
            put(x.out[0], &v, 4);
            answer(m.ctx, 0, number(x.in[0], 0));
            return;
        } else if (x.method == Burn) { dying = true; return; }
        else { answer(m.ctx, 0x14); return; }
        answer(m.ctx, 0, steps % 40);
    }
    bool dying = false;
