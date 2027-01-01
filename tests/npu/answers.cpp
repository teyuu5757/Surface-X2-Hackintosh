// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The two answers of x1e-aned to a program (drivers/npu/user/patches/0006), read as ANEServices of macOS 27.3
// (26C60) reads them: FrameDone and syncFrameDone. Seen in the library's memory on the Surface; macOS 27.2 has other numbers.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include "answers.inc"

struct Request { uint64_t program, transaction; int status = -1, calls = 0, early = 0; };
struct Program {
    std::deque<Request *> waits;
    unsigned freed = 0, strange = 0, aborted = 0, well = 0;
    static constexpr int Aborted = int(0xe00002eb);
    void told(Request &r, int status) { r.status = status; ++r.calls; (status ? aborted : well)++; }
    void later(int status, const uint64_t *a, uint32_t n)
    {
        if (n != 13) { ++strange; return; }
        const uint64_t transaction = a[1] | a[2] << 32, program = a[4] | a[3] << 32;
        for (size_t i = 0; i < waits.size(); ++i) {
            Request *r = waits[i];
            if (r->transaction != transaction || r->program != program) continue;
            if (!a[0] && (a[7] & ~1ull) == 4) waits.erase(waits.begin() + long(i));
            if (a[0] == 1) ++r->early;
            told(*r, status);
            if (!a[0] && a[7] == 4) { ++freed; delete r; }
            return;
        }
        ++strange;
    }
    void atOnce(Request &r, const uint64_t *a)
    {
        strange += a[0] != r.transaction;
        strange += a[1] != r.program;
        if (a[4]) { ++r.early; told(r, 0); }
        told(r, a[5] == 4 ? 0 : Aborted);
    }
};
int main()
{
    Program p;
    for (unsigned round = 0; round < 3; ++round) for (const uint64_t program : {0x5831450000000019ull, 0x00000001ffffffffull}) for (const uint64_t transaction : {0ull, 7ull, 0x1234567800000000ull, ~0ull}) for (const bool ok : {true, false}) {
        // Three wait, and the one in the middle is ready.
        for (const uint64_t other : {transaction ^ 1, transaction, transaction ^ 1ull << 40}) p.waits.push_back(new Request{program, other});
        uint64_t later[16];
        memset(later, 0xee, sizeof later);
        const unsigned before = p.freed, well = p.well, aborted = p.aborted;
        p.later(ok ? 0 : Program::Aborted, later, answer_later(later, transaction, program));
        assert(p.freed == before + 1 && p.waits.size() == 2 && p.waits[0]->transaction != transaction && p.waits[1]->transaction != transaction && p.well == well + ok && p.aborted == aborted + !ok);
        assert(later[13] == 0xeeeeeeeeeeeeeeeeull);
        for (Request *r : p.waits) { assert(!r->calls); delete r; }
        p.waits.clear();
        Request r{program, transaction};
        uint64_t now[8];
        memset(now, 0xee, sizeof now);
        answer_at_once(now, transaction, program, ok);
        p.atOnce(r, now);
        assert(r.calls == 1 && !r.early && r.status == (ok ? 0 : Program::Aborted) && !now[2] && !now[3] && !now[6] && !now[7]);
    }
    assert(!p.strange && p.freed == 48);
    puts("PASS the neural engine's answers: every request is found, told once and freed, at once and later, well and not");
}
