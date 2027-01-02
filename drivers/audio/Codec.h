// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface Pro 13", 12th Edition (2076), Snapdragon X2.
// New platform contract for a single serialized, sleepable audio worker.
#pragma once
#include <stdint.h>

namespace surface8 {

// A lease includes exclusion against other users and validation of these exact
// register windows against X2 firmware. The board owns mappings and RPMh. SWR
// is managed by polling; deny access if anyone else owns the controller/IRQ.
enum class CodecLease : uint8_t {
    FrameClock,     // VA common clock and FS only
    Speaker,        // WSA macro, SWR0, LPI 10/11 and active-low TLMM GPIO 204
    Microphone      // VA DEC0/1, DMIC pair 0, LPI 6/7
};
enum class CodecSupply : uint8_t { L15B_1800, L18B_1200, L1B_1800 };

struct CodecPlatform {
    void *context = nullptr;
    // All operations are bounded. False from acquire/vote means no change of
    // ownership. Dropping a vote MUST NOT disable shared always-on rails.
    bool (*lease)(void *, CodecLease, bool acquire) = nullptr;
    bool (*vote)(void *, CodecSupply, bool acquire) = nullptr;
    bool (*reset204)(void *, bool asserted) = nullptr;
    // Check ownership and clock availability on every call, including teardown.
    // Reject inactive windows without touching them. Use ordered device IO.
    bool (*read32)(void *, uint64_t physical, uint32_t *value) = nullptr;
    bool (*write32)(void *, uint64_t physical, uint32_t value) = nullptr;
    void (*delayUs)(void *, uint32_t usec) = nullptr;

    // Supplied by the board after identity/resource checks. No generic fallback.
    bool surface2076 = false;
    bool confirmedMicRoute = false;
    bool confirmedPair2S4Ohm = false;
    // Read from the locally approved Surface 2S / 4-ohm gain profile (raw
    // Class-H VTH1..15 codes). Never substitute the Yoga 1S table.
    uint8_t pbr[15]{};
    // Of the speaker block, in dB. Linux lets it have 0 on this model together with a limiter in front of it, -3 without (Codec.cpp, PA gain).
    int8_t volume = -24;
};

struct CodecDiagnostics {
    int firstError = 0;
    int cleanupError = 0;
    uint32_t revision = 0;
    uint32_t slaveStatus = 0;
    uint32_t busFaults = 0;
    uint32_t timeouts = 0;
    uint32_t switches = 0;
    uint32_t faults = 0;
    uint64_t failingAddress = 0;  // hardware register, never user memory
    uint64_t id[2]{};
    uint8_t otp[2]{};
    uint8_t supply[2]{};
    uint8_t paError[2]{};
    struct { uint64_t at; uint32_t before, mask, now; } left{};       // what did not take its value, or could not be put back
};

class Codec {
public:
    Codec() = default;
    Codec(const Codec &) = delete;
    Codec &operator=(const Codec &) = delete;
    int bind(const CodecPlatform &);
    // Caller owns PRM votes: MACRO, DCODEC, TX_CORE_MCLK plus
    // WSA_CORE_TX_MCLK for playback. Keep them until release succeeds.
    int prepare(bool capture);
    int enable(bool capture);   // playback requires valid frames at the sink
    int silence(bool capture);  // stop audible data, leave clocking alive for drain
    int mute(bool capture);     // after drain, before stopping the graph
    int release(bool capture);  // after DMA has quiesced, safe to retry
    int check();
    bool allowed(bool capture) const;
    int emergencyMute();   // fatal path, assert PA reset before LPASS MMIO
    const CodecDiagnostics &diagnostics() const { return diag; }
    bool held(bool capture) const;
    int rehearse() { return output.prepared && !output.running && route(true) && route(false) ? 0 : diag.firstError ? diag.firstError : int(Invalid); }  // the channels, the output off
    // The speaker block (not the amplifiers) corrects second harmonics, as Linux has it whenever it plays (lpass-wsa-macro.c, hd2_control). Linux writes two registers for each side: SEC3 (0x430, 0x4b0),
    // bits 5..2 how much, 4, and bits 1..0 the scale, 1; then bit 2 of CFG0 (0x404, 0x484), on. Back is the same the other way round: the bit off, then 0 and 0, which is what they have after a reset
    // and what this driver has left them at until now. At any time between prepare() and release(); before that it counts from prepare() on. False: a register did not take it; sound is not stopped for it.
    bool correct(bool on);
    bool second = false, corrects = false;      // wanted; and so it is, on both sides
    bool torn = false;                          // it should be off and is not, at least on one side: correct(false) again
    bool peek(unsigned side, uint16_t at, uint8_t &value);     // a register of the left (0) or right amplifier, between prepare and release

private:
    enum Error : int {
        Invalid = -8301, Busy = -8302, NoLease = -8303, Unverified = -8304,
        BusIO = -8305, Timeout = -8306, WrongBus = -8307, WrongPair = -8308,
        Fifo = -8309, BadPower = -8310, Fault = -8311, Rollback = -8312,
        Mismatch = -8313, Exhausted = -8314, LinkLost = -8315
    };
    enum class Page : uint8_t { VA, WSA, SWR, LPI };
    struct Saved {
        Page page;
        uint16_t offset;
        uint32_t before, mask;
    };
    struct Path {
        bool owned = false, prepared = false, running = false, failed = false;
        unsigned count = 0;
    };
    CodecPlatform io{};
    CodecDiagnostics diag{};
    Path common{}, output{}, input{};
    Saved frames[3]{}, rx[112]{}, tx[20]{};
    bool vote15 = false, vote18 = false, micBias = false;
    bool resetOwned = false, busReady = false, ports = false;
    uint8_t dev[2]{}, cmdId = 0;

    int fail(Error error, uint64_t address = 0);
    bool read(Page, uint16_t offset, uint32_t &);
    bool write(Page, uint16_t offset, uint32_t);
    bool change(Path &, Page, uint16_t offset, uint32_t mask, uint32_t value);
    bool restore(Path &);
    bool acquire(Path &, CodecLease);
    bool relinquish(Path &, CodecLease);
    bool startClock();
    bool prepareMic();
    bool preparePair();
    bool setMute(bool capture, bool muted);
    bool powerDown();
    bool validProfile() const;
    bool startBus();
    bool enumerate();
    bool verifyBus();
    bool idleFifo();
    bool readByte(uint8_t addr, uint16_t reg, uint8_t &value);
    bool writeByte(uint8_t addr, uint16_t reg, uint8_t value);
    bool setByte(uint8_t addr, uint16_t reg, uint8_t mask, uint8_t value);
    bool configureAmp(uint8_t addr);
    bool healthy(bool enabled);
    bool route(bool enable);
    bool switchBank(unsigned bank);
    uint8_t nextId() { cmdId = cmdId < 14 ? uint8_t(cmdId + 1) : 0; return cmdId; }
    void wait(uint32_t us) { io.delayUs(io.context, us); }
    bool reject(Error e, uint64_t address = 0) { fail(e, address); return false; }
};
} // namespace surface8
