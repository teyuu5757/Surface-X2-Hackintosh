// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 yzddMr6 and contributors. All rights reserved.
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What macOS's powerd says to an AppleSMC when somebody has set a charge limit, and what it gets for an answer. From onepluspad-2pro-macos, drivers/soc/power/SmcChargeLimit.h
// (58fbb28), with its names and its order; changed here: which limits are taken (ChargeLimit.h), and a limit that cannot be had is told from one that makes no sense.
//
// powerd opens a client of type 1 and sends 80 bytes by selector 2: key CHLS, two bytes, the limit in percent and some flags. Both are 0 when there is none. libSMC's callers (type 0,
// PerfPowerServices) send 168 bytes and ask for all keys by number first; the answer 0xb8 to the first one ends that.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "ChargeLimit.h"

namespace charge {
constexpr uint32_t keyChls = 0x43484c53;                                                         // "CHLS"
constexpr unsigned keyBytes = 0x50, keyBytesLong = 0xa8;
constexpr unsigned clientLibrary = 0, clientPowerd = 1;
enum SmcCommand : uint8_t { SmcRead = 5, SmcWrite = 6, SmcKeyFromIndex = 8, SmcKeyInfo = 9 };
enum SmcAnswer : uint8_t { SmcOk = 0, SmcNoKey = 0x84, SmcNoIndex = 0xb8 };

struct SmcKeyData {
    uint32_t key;              // 0x00: the four letters as a number
    uint8_t vers[6];           // 0x04
    uint8_t reserved0[2];      // 0x0a
    uint8_t pLimit[16];        // 0x0c
    uint32_t dataSize;         // 0x1c
    uint32_t dataType;         // 0x20
    uint8_t dataAttributes;    // 0x24
    uint8_t reserved1[3];      // 0x25
    uint8_t result;            // 0x28
    uint8_t status;            // 0x29
    uint8_t data8;             // 0x2a
    uint8_t reserved2;         // 0x2b
    uint32_t data32;           // 0x2c
    uint8_t bytes[32];         // 0x30
};
static_assert(sizeof(SmcKeyData) == keyBytes && offsetof(SmcKeyData, dataSize) == 0x1c && offsetof(SmcKeyData, result) == 0x28 && offsetof(SmcKeyData, data8) == 0x2a &&
              offsetof(SmcKeyData, bytes) == 0x30, "AppleSMC's words");

enum class SmcSays : uint8_t { Ok, BadArgument, Unsupported };
struct SmcResult {
    SmcSays status = SmcSays::Ok;
    bool apply = false;        // a limit, or the end of one: PERCENT and FLAGS
    uint8_t percent = 0, flags = 0;
    unsigned size = 0;         // of the answer
    uint32_t missing = 0;      // the key that is not there
};
struct SmcArgs {
    unsigned selector;
    const void *input;
    unsigned inputSize;
    void *output;
    unsigned outputSize;
    bool plain;                // nothing but these two: no numbers, no memory of its own
};

// WISH: the limit and the flags for who reads the key.
inline SmcResult smcCall(const SmcArgs &a, Wish wish)
{
    SmcResult r;
    if (!a.plain) { r.status = SmcSays::BadArgument; return r; }
    if (a.selector < 2) {                                       // open and close
        if (a.inputSize || a.outputSize) r.status = SmcSays::BadArgument;
        return r;
    }
    if (a.selector != 2) { r.status = SmcSays::Unsupported; return r; }
    if (!a.input || !a.output || a.inputSize != a.outputSize || (a.inputSize != keyBytes && a.inputSize != keyBytesLong)) { r.status = SmcSays::BadArgument; return r; }
    SmcKeyData in, out{};
    memcpy(&in, a.input, sizeof(in));
    out.data8 = in.data8;
    if (in.data8 == SmcKeyFromIndex) out.result = SmcNoIndex;
    else {
        out.key = in.key;
        out.dataSize = in.key == keyChls ? 2 : in.dataSize;
        if (in.key != keyChls) { out.result = SmcNoKey; r.missing = in.key; }
        else if (in.data8 == SmcRead) {
            out.bytes[0] = uint8_t(wish.percent);
            out.bytes[1] = uint8_t(wish.flags);
        } else if (in.data8 == SmcWrite) {
            if (in.dataSize != 2 || in.bytes[0] > 100) { r.status = SmcSays::BadArgument; return r; }
            if (!Limit::takes(in.bytes[0])) { r.status = SmcSays::Unsupported; return r; }
            r.apply = true;
            r.percent = in.bytes[0];
            r.flags = in.bytes[1];
        } else if (in.data8 != SmcKeyInfo) { r.status = SmcSays::Unsupported; return r; }
    }
    memset(a.output, 0, a.outputSize);
    memcpy(a.output, &out, sizeof(out));
    r.size = a.outputSize;
    return r;
}
// Only for programs of the system that have both of the rights which powerd has.
constexpr bool smcOpens(unsigned type, bool limit, bool user, bool system) { return (type == clientLibrary || type == clientPowerd) && limit && user && system; }
} // namespace charge
