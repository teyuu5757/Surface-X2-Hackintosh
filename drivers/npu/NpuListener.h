// SPDX-License-Identifier: BSD-2-Clause-Patent
// The NPU's processor has wishes of its own, above all files. Somebody has to ask it for the next one and bring what it wants. For its own part, the
// "root" one, that is this listener; a program's own thread does it for the program (upstream's libcdsprpc.c).
//
// Upstream's rootPdListenerThread (Guoguang, eb4b443, X1ECdspService.cpp, and X1EFastRpcCore for the wishes; BSD-2-Clause-Patent). Only files of
// the owner's folder on the Data volume are found (platform/DataFile.h), by their name alone, and nothing can be written. Not as there: what
// kind of chip this is, is not answered, for the X2's number is not known to us; the first file that was not found is told to the journal.
#pragma once
#include "NpuSession.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EFastRpcCore.h"
}

namespace surface12 {
// FILES: open(name) a number from 0 on or -1, size(number), read(number, offset, to, bytes) 0 when it is fine, close(number); up to COUNT at a time.
template<class Board, class Files> struct NpuListener {
    using Calls = NpuCalls<Board>;
    static constexpr uint32_t client = 1, wishBytes = 16384, answerBytes = 65536, memoryBytes = 128 * 1024;
    enum Step : unsigned { Nothing, Attached, Registered, Begun, Listening, Ended };

    Calls &calls;
    Board &b;
    Files &files;
    NpuSlot slot{};
    struct File { bool open; uint64_t at; } file[Files::count + 1]{};      // from 1 on, as the NPU sees them
    uint8_t wish[wishBytes], answer[answerBytes];
    char missed[64]{};
    unsigned step = Nothing, wishes = 0, opened = 0, misses = 0;
    int why = 0;
    int32_t result = 0;
    NpuListener(Calls &c, Files &f) : calls(c), b(c.b), files(f) {}

    // Until the NPU has stopped or the calls are cut. MEMORY: of session 1, at AT. READY is told once when it listens.
    void run(uint8_t *memory, uint64_t at, void (*ready)(void *), void *context)
    {
        slot.data = memory;
        slot.at = at;
        slot.bytes = memoryBytes;
        why = begin();
        if (!why && !result) { step = Listening; ready(context); why = listen(); }
        step = Ended;
        for (unsigned i = 1; i <= Files::count; ++i) if (file[i].open) { files.close(int(i) - 1); file[i].open = false; }
    }

private:
    template<class... A> int call(uint32_t who, uint32_t handle, uint32_t method, unsigned in, unsigned out, unsigned limit, bool patient, A... a)
    {
        const X1ECdspPackArg given[] = {a..., {}};
        slot.busy = true;
        for (unsigned i = 0; i < sizeof...(a); ++i) slot.args[i] = given[i];
        result = 0;
        return calls.make(slot, {who, handle, x1e_cdsp_scalars(0, method, in, out, 0, 0), Calls::Own, client}, limit, patient, true, result);
    }
    static X1ECdspPackArg piece(void *p, uint64_t n) { return {p, n, 0, 0, 0, 0, 0}; }
    int begin()
    {
        int32_t who = client;
        int rc = 0;
        // It answers from the first moment, but its own part is not always there yet.
        for (unsigned i = 0; i < 15; ++i) {
            if (!(rc = call(0, X1E_CDSP_HANDLE_INIT, X1E_CDSP_RMID_INIT_ATTACH, 1, 0, 3000, false, piece(&who, sizeof(who)))) && !result) break;
            if (rc) return rc;          // not a second one into the same memory
            b.pause(150000);
        }
        if (rc || result) return rc;
        step = Attached;
        char name[] = "adsp_default_listener", error[128]{};
        uint32_t open[2] = {sizeof(name), sizeof(error)}, opened_[2]{};
        rc = call(client, X1E_CDSP_HANDLE_REMOTECTL, 0, 2, 2, 3000, false, piece(open, sizeof(open)), piece(name, sizeof(name)), piece(opened_, sizeof(opened_)), piece(error, sizeof(error)));
        if (rc) return rc;
        if (!result && !opened_[1]) {
            uint32_t close[2] = {opened_[0], sizeof(error)}, closed[1]{};
            if ((rc = call(client, opened_[0], 0, 0, 0, 3000, false))) return rc;
            rc = call(client, X1E_CDSP_HANDLE_REMOTECTL, 1, 1, 2, 3000, false, piece(close, sizeof(close)), piece(closed, sizeof(closed)), piece(error, sizeof(error)));
            if (rc) return rc;
        }
        step = Registered;
        if ((rc = call(client, X1E_CDSP_HANDLE_LISTENER, X1E_FRPC_LISTENER_INIT2, 0, 0, 3000, false)) || result) return rc;
        step = Begun;
        return Fine;
    }
    int listen()
    {
        X1EAppsStdOps ops{};
        ops.ctx = this;
        ops.open_file = [](void *s, const char *path, const char *mode) { return self(s).openFile(path, mode); };
        ops.close_file = [](void *s, int fd) {
            auto &l = self(s);
            if (!l.good(fd)) return -1;
            l.files.close(fd - 1);
            l.file[fd].open = false;
            return 0;
        };
        ops.read_file = [](void *s, int fd, uint8_t *to, uint32_t most, uint32_t *n, int *end) {
            auto &l = self(s);
            if (!l.good(fd)) return -1;
            const uint64_t all = l.files.size(fd - 1), left = l.file[fd].at < all ? all - l.file[fd].at : 0;
            *n = left < most ? uint32_t(left) : most;
            if (*n && l.files.read(fd - 1, l.file[fd].at, to, *n)) return -1;
            l.file[fd].at += *n;
            *end = l.file[fd].at >= all;
            return 0;
        };
        ops.seek_file = [](void *s, int fd, int32_t by, uint32_t from) {
            auto &l = self(s);
            if (!l.good(fd) || from > 2) return -1;
            const int64_t to = (from == 0 ? 0 : from == 1 ? int64_t(l.file[fd].at) : int64_t(l.files.size(fd - 1))) + by;
            l.file[fd].at = to < 0 ? 0 : uint64_t(to);
            return 0;
        };
        ops.tell_file = [](void *s, int fd, int32_t *at) { auto &l = self(s); if (!l.good(fd)) return -1; *at = int32_t(l.file[fd].at); return 0; };
        ops.len_file = [](void *s, int fd, uint64_t *n) { auto &l = self(s); if (!l.good(fd)) return -1; *n = l.files.size(fd - 1); return 0; };
        ops.eof_file = [](void *s, int fd, int *end) { auto &l = self(s); if (!l.good(fd)) return -1; *end = l.file[fd].at >= l.files.size(fd - 1); return 0; };
        ops.stat_path = [](void *s, const char *path, X1EFrpcStat *to) {
            auto &l = self(s);
            const int f = l.find(path);
            if (f < 0) return -1;
            *to = {l.files.size(f), 0100444, 50};
            l.files.close(f);
            return 0;
        };
        ops.log_call = [](void *, uint32_t, uint32_t, uint32_t, const char *, uint32_t) {};

        uint32_t which = 0, said = ~0u, bytes = 0;
        for (;;) {
            uint32_t last[4] = {which, said, bytes, wishBytes}, now[4]{};
            const int rc = call(client, X1E_CDSP_HANDLE_LISTENER, X1E_FRPC_LISTENER_NEXT2, 2, 2, 0, true, piece(last, sizeof(last)), piece(answer, bytes), piece(now, sizeof(now)), piece(wish, wishBytes));
            if (rc || result) return rc;
            ++wishes;
            which = now[0];
            bytes = 0;
            said = now[3] <= wishBytes ? x1e_frpc_dispatch_reverse(&ops, now[1], now[2], wish, now[3], answer, answerBytes, &bytes) : X1E_FRPC_AEE_ENOMEMORY;
        }
    }
    static NpuListener &self(void *s) { return *static_cast<NpuListener *>(s); }
    bool good(int fd) const { return fd > 0 && unsigned(fd) <= Files::count && file[fd].open; }
    // The last part of PATH, up to a semicolon: letters, digits and - _ . + only, and not a dot at the beginning.
    int find(const char *path)
    {
        const char *from = path;
        char name[64];
        unsigned n = 0;
        bool fine = true;
        for (const char *p = path; *p && *p != ';'; ++p) if (*p == '/') from = p + 1;
        for (; from[n] && from[n] != ';' && n < sizeof(name) - 1; ++n) {
            const char c = name[n] = from[n];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '+' || (c == '.' && n))) fine = false;
        }
        name[n] = 0;
        const int f = fine && n && n < sizeof(name) - 1 ? files.open(name) : -1;
        if (f < 0 && !misses++) for (unsigned i = 0; i < sizeof(missed) - 1 && (missed[i] = path[i] >= 32 && path[i] < 127 ? path[i] : 0); ++i) {}
        return f;
    }
    int openFile(const char *path, const char *mode)
    {
        for (const char *m = mode; *m; ++m) if (*m == 'w' || *m == 'a' || *m == '+') return -1;
        const int f = find(path);
        if (f < 0) return -1;
        file[f + 1] = {true, 0};
        ++opened;
        return f + 1;
    }
};
} // namespace surface12
