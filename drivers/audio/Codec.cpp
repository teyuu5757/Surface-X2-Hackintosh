// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from Guoguang/sqlsec Snapdragon-Hackintosh eaa3489
// tools/stage1-kc/native-audio/X1EAudioEngine.h (UniXNU-sheng).
// Register facts only: Glymur SWR 3.1, Mahua Surface Pro 12th Edition,
// Omarchy #5179. No Linux/Windows implementation or vendor blobs.
// Unlike Yoga, UID 0/1 are left/right on ONE bus. No WSA2, clock guessing,
// 1S tuning, OTP writes, or GPIO toggles outside this board's leases.
#include "Codec.h"
#include "CodecRegisters.h"

namespace surface8 {
namespace {
using namespace codecmap;
constexpr uint32_t specialDone = 1u << 10;
constexpr uint32_t badInterrupt = 0x80000u | 0x1800u | 0x3f8u;
constexpr uint8_t frameShape = 0x0f; // 50 rows, 16 columns
constexpr uint16_t paEnable = 0x3430, watchdog = 0x348b;
constexpr uint16_t path(unsigned i) { return uint16_t(0x400 + i * 0x80); }
constexpr uint16_t mux(unsigned i) { return uint16_t(0x100 + i * 8); }
constexpr uint32_t packCmd(uint8_t data, uint8_t dev, uint8_t id, uint16_t reg) {
    return uint32_t(reg) | (uint32_t(id) << 16) | (uint32_t(dev) << 20) | (uint32_t(data) << 24);
}
} // namespace

int Codec::fail(Error error, uint64_t address) {
    if (!diag.firstError) {
        diag.firstError = error;
        diag.failingAddress = address;
    }
    if (error == Timeout) ++diag.timeouts;
    ++diag.faults;
    return error;
}

int Codec::bind(const CodecPlatform &ops) {
    if (common.owned || output.owned || input.owned) return Busy;
    io = {};
    diag = {};
    if (!ops.surface2076 || !ops.lease || !ops.vote || !ops.delayUs ||
        !ops.read32 || !ops.write32) return fail(Invalid);
    io = ops;
    return 0;
}

bool Codec::read(Page page, uint16_t offset, uint32_t &v) {
    unsigned i = unsigned(page);
    if (i >= 4 || (offset & 3) || offset >= limits[i]) return reject(Invalid);
    uint64_t addr = bases[i] + offset;
    return io.read32(io.context, addr, &v) || reject(BusIO, addr);
}
bool Codec::write(Page page, uint16_t offset, uint32_t v) {
    unsigned i = unsigned(page);
    if (i >= 4 || (offset & 3) || offset >= limits[i]) return reject(Invalid);
    uint64_t addr = bases[i] + offset;
    return io.write32(io.context, addr, v) || reject(BusIO, addr);
}

// Only stable, readable controls enter the undo log. FIFO writes, W1C status
// and the write-only PA command never get replayed on the way out.
bool Codec::change(Path &p, Page page, uint16_t offset, uint32_t mask, uint32_t value) {
    if (!p.owned || !mask || (value & ~mask)) return reject(Invalid);
    Saved *s = &p == &output ? rx : &p == &input ? tx : frames;
    const unsigned n = (&p == &output ? sizeof rx : &p == &input ? sizeof tx : sizeof frames) / sizeof(Saved);
    uint32_t old;
    if (!read(page, offset, old)) return false;
    unsigned i = 0;
    while (i < p.count && (s[i].page != page || s[i].offset != offset)) ++i;
    if (i == p.count) {
        if (p.count == n) return reject(Exhausted);
        s[p.count++] = {page, offset, old, mask};
    } else {
        s[i].mask |= mask;
    }
    uint32_t result;
    if (!write(page, offset, (old & ~mask) | value) || !read(page, offset, result)) return false;
    // A frame-counter clear request may already have self-cleared on read.
    const uint32_t checkMask = (page == Page::VA && offset == 4 && (value & 2)) ? mask & ~2u : mask;
    if (!((result ^ value) & checkMask)) return true;
    diag.left = {bases[unsigned(page)] + offset, value, mask, result};
    return reject(Mismatch, bases[unsigned(page)] + offset);
}
bool Codec::restore(Path &p) {
    Saved *s = &p == &output ? rx : &p == &input ? tx : frames;
    while (p.count) {
        const Saved &v = s[p.count - 1];
        uint32_t cur;
        if (!read(v.page, v.offset, cur) ||
            !write(v.page, v.offset, (cur & ~v.mask) | (v.before & v.mask)) ||
            !read(v.page, v.offset, cur) || ((cur ^ v.before) & v.mask)) {
            diag.left = {bases[unsigned(v.page)] + v.offset, v.before, v.mask, cur};
            return false;
        }
        --p.count;
    }
    return true;
}
bool Codec::acquire(Path &p, CodecLease which) {
    if (p.owned || !io.lease(io.context, which, true)) return reject(NoLease);
    p.owned = true;
    return true;
}
bool Codec::relinquish(Path &p, CodecLease which) {
    if (!p.owned) return true;
    if (!restore(p) || !io.lease(io.context, which, false)) return false;
    p = {};
    return true;
}
bool Codec::startClock() {
    if (common.owned) return common.prepared || reject(Busy);
    if (!acquire(common, CodecLease::FrameClock)) return false;
    uint32_t fs;
    if (!read(Page::VA, 4, fs) || (fs & 3)) return reject(Busy);
    // MCLK, frame counter reset pulse, then broadcast to the WSA macro.
    common.prepared = change(common, Page::VA, 0, 1, 1) &&
                      change(common, Page::VA, 4, 3, 3) &&
                      change(common, Page::VA, 4, 3, 1) &&
                      change(common, Page::VA, 0x80, 2, 2);
    return common.prepared;
}

bool Codec::prepareMic() {
    uint32_t v;
    if (!read(Page::VA, 0x84, v) || (v & 1)) return reject(Busy);
    for (unsigned i = 0; i < 2; ++i)
        if (!read(Page::VA, path(i), v) || (v & 0x20)) return reject(Busy);
    if (!io.vote(io.context, CodecSupply::L1B_1800, true)) return reject(BadPower);
    micBias = true;
    auto va = [&](uint16_t off, uint32_t mask, uint32_t val) {
        return change(input, Page::VA, off, mask, val);
    };
    // DMIC0/1 share the same CLK/DATA pair. 9.6 MHz / 4 = 2.4 MHz.
    if (!change(input, Page::LPI, 0x6004, 2, 2) ||
        !change(input, Page::LPI, 0x7000, 0x3ff, 0x0c4) ||
        !change(input, Page::LPI, 0x6000, 0x3ff, 0x2c4) ||
        !va(0x94, 0x80, 0) || !va(0x84, 0xf, 5)) return false;
    for (unsigned i = 0; i < 2; ++i) {
        uint16_t a = path(i);
        if (!va(mux(i), 0xf0, (i + 1) << 4) ||
            !va(a + 4, 0xe0, 0xa0) || // digital source, 75 Hz HPF
            !va(a, 0x3f, 0x34) ||     // 48 kHz, clocked, muted
            // 16 dB more, as Guoguang and the Linux settings for these machines have it; with 0 a voice was hardly to be heard (27.3-0.1.12).
            !va(a + 0xc, 0xff, 16) || !va(a + 0x18, 3, 0)) return false;
        wait(2000);
        if (!va(a + 0x18, 3, 2)) return false;
        wait(2000);
        if (!va(a + 0x18, 3, 1)) return false;
    }
    wait(6000);
    return true;
}

bool Codec::validProfile() const {
    if (!io.confirmedPair2S4Ohm || !io.reset204) return false;
    // Compare the whole board-provided curve, not just its endpoints.
    // Expected 2S/4-ohm Class-H codes independently converted from the
    // voltage thresholds documented by Omarchy #5179 (hardware spec).
    // The approved input, never this check vector, is sent to the chips.
    constexpr uint8_t profile[] = {84,88,95,99,105,108,115,123,132,141,149,168,187,209,236};
    for (unsigned i = 0; i < sizeof(profile); ++i)
        if (io.pbr[i] != profile[i]) return false;
    return true;
}

bool Codec::allowed(bool capture) const {
    return io.surface2076 && (capture ? io.confirmedMicRoute : validProfile());
}

bool Codec::preparePair() {
    uint32_t v;
    if (!read(Page::WSA, 8, v) || (v & 3)) return reject(Busy);
    for (unsigned i = 0; i < 2; ++i)
        if (!read(Page::WSA, path(i), v) || (v & 0x20)) return reject(Busy);
    if (!io.vote(io.context, CodecSupply::L15B_1800, true)) return reject(BadPower);
    vote15 = true;
    if (!io.vote(io.context, CodecSupply::L18B_1200, true)) return reject(BadPower);
    vote18 = true;
    resetOwned = true;
    if (!io.reset204(io.context, true)) return reject(BadPower);
    wait(10000);
    // Glymur LPI stores slew per pin, not in Yoga's second MMIO window.
    if (!change(output, Page::LPI, 0xa000, 0x1bff, 0x808) ||
        !change(output, Page::LPI, 0xb000, 0x1bff, 0x80a)) return false;
    auto wsa = [&](uint16_t off, uint32_t mask, uint32_t val) {
        return change(output, Page::WSA, off, mask, val);
    };
    if (!wsa(0x88, 1, 1) || !wsa(0, 1, 1) || !wsa(4, 1, 1) || !wsa(8, 3, 2)) return false;
    wait(20);
    if (!wsa(8, 3, 3)) return false;
    wait(20);
    if (!wsa(8, 3, 1)) return false;
    for (unsigned i = 0; i < 2; ++i) {
        const uint16_t a = path(i), boost = 0x500 + 0x40 * i;
        if (!wsa(mux(i), 0xf, i + 1) ||
            !wsa(a + 4, 2, 0) || !wsa(a + 8, 9, 9) ||
            !wsa(a + 16, 3, 3) || !wsa(a + 0x4c, 1, 1) ||
            !wsa(a, 0x3f, 0x34) || !wsa(a + 0x14, 0xff, uint8_t(io.volume < -84 ? -84 : io.volume > 0 ? 0 : io.volume)) ||
            !wsa(boost, 0x10, 0x10) || !wsa(boost + 4, 0x7c, 0x44)) return false;
    }
    corrects = false;
    if (second) (void)correct(true);
    if (!io.reset204(io.context, false)) return reject(BadPower);
    wait(15000);
    if (!startBus() || !enumerate()) return false;
    busReady = true;
    // Check both devices before programming either amplifier.
    for (unsigned i = 0; i < 2; ++i) {
        if (!readByte(dev[i], 0x3880, diag.otp[i]) ||
            !readByte(dev[i], 0x3501, diag.supply[i])) return false;
        if ((diag.otp[i] & 15) != 5 || diag.supply[i] != 2) return reject(Unverified);
    }
    for (uint8_t d : dev) if (!configureAmp(d)) return false;
    return healthy(false);
}

bool Codec::startBus() {
    uint32_t cfg, params, status;
    auto master = [&](uint16_t off, uint32_t mask, uint32_t val) {
        return change(output, Page::SWR, off, mask, val);
    };
    if (!read(Page::SWR, 0, diag.revision) || !read(Page::SWR, 4, cfg) ||
        !read(Page::SWR, 0x100, params)) return false;
    if (diag.revision != 0x03010000u || (params & 31) < 7 ||
        !((params >> 10) & 0xff) || !((params >> 18) & 63)) return reject(WrongBus);
    if ((cfg & 1) || !read(Page::SWR, 0x5004, status) || status) return reject(Busy);
    // It still knows the amplifiers of the last time, which have been off since; so it begins anew, as Linux has it for this version.
    if (!write(Page::SWR, 8, 1)) return false;
    wait(200);
    if (!master(0x101c, 0xff, frameShape) || !master(0x500, 1, 1) ||
        !master(0x1048, 31u << 17, 31u << 17) || !master(0x18, 3, 1) ||
        // The start of the bus clock is a command: it stays 1 and cannot be put back (measured). The block's own clock ends it.
        !write(Page::SWR, 0x5060, 1) || !master(0x314, 0x80000007u, 7) ||
        !write(Page::SWR, 0x5008, specialDone | badInterrupt) ||
        !master(4, 3, 3)) return false;
    for (unsigned i = 0; i < 100; ++i) {
        if (!read(Page::SWR, 0x5064, status)) return false;
        if (status & 1) return true;
        wait(1000);
    }
    return reject(Timeout);
}

bool Codec::enumerate() {
    // Match stable manufacturer/part/class and UID, never enumeration order.
    // First ID register contains bytes 0..3, second contains bytes 4..5.
    for (unsigned attempt = 0; attempt < 150; ++attempt) {
        if (!read(Page::SWR, 0x1090, diag.slaveStatus)) return false;
        uint8_t found[2]{};
        bool unstable = false;
        for (uint8_t d = 1; d <= 11; ++d) {
            unsigned state = (diag.slaveStatus >> (2 * d)) & 3;
            if (!state) continue;
            if (state != 1) { unstable = true; break; }
            uint32_t a, b;
            if (!read(Page::SWR, 0x530 + d * 8, a) || !read(Page::SWR, 0x534 + d * 8, b)) return false;
            if (!a && !b) { unstable = true; break; }
            const uint64_t id = (uint64_t(__builtin_bswap32(a)) << 16) | __builtin_bswap16(uint16_t(b));
            const unsigned side = unsigned((id >> 40) & 15);
            if ((id & 0xf0ffffffffffULL) != 0x200217020400ULL || side > 1 || found[side])
                return reject(WrongPair);
            found[side] = d;
            diag.id[side] = id;
        }
        if (!unstable && found[0] && found[1]) {
            wait(5000);
            dev[0] = found[0];
            dev[1] = found[1];
            return verifyBus();
        }
        wait(2000);
    }
    return reject(Timeout);
}

bool Codec::verifyBus() {
    uint32_t status, link, irq;
    if (!read(Page::SWR, 0x1090, status) || !read(Page::SWR, 0x5064, link) ||
        !read(Page::SWR, 0x5000, irq)) return false;
    diag.busFaults |= irq & badInterrupt;
    if (irq & badInterrupt) return reject(Fifo);
    if (!(link & 1) || status != diag.slaveStatus) return reject(LinkLost);
    return true;
}

bool Codec::idleFifo() {
    for (unsigned i = 0; i < 100; ++i) {
        uint32_t q;
        if (!read(Page::SWR, 0x5050, q)) return false;
        if (q & 0x1f0000u) return reject(Fifo);
        if (!(q & 0x1f00u)) return verifyBus();
        wait(25);
    }
    return reject(Timeout);
}

bool Codec::readByte(uint8_t d, uint16_t reg, uint8_t &value) {
    if (!idleFifo()) return false;
    uint8_t id = nextId();
    if (!write(Page::SWR, 0x5024, packCmd(1, d, id, reg))) return false;
    for (unsigned i = 0; i < 100; ++i) {
        uint32_t q, v;
        if (!read(Page::SWR, 0x5050, q)) return false;
        if ((q >> 16) & 31) {
            if (!read(Page::SWR, 0x5040, v)) return false;
            if (((v >> 8) & 15) != id) return reject(Fifo, reg);
            value = uint8_t(v);
            return idleFifo();
        }
        wait(25);
    }
    return reject(Timeout, reg);
}
bool Codec::writeByte(uint8_t d, uint16_t reg, uint8_t value) {
    return idleFifo() && write(Page::SWR, 0x5020, packCmd(value, d, nextId(), reg)) && idleFifo();
}
bool Codec::setByte(uint8_t d, uint16_t reg, uint8_t mask, uint8_t value) {
    uint8_t old = 0, sample = 0;
    if (mask != 0xff && !readByte(d, reg, old)) return false;
    if (!writeByte(d, reg, (old & ~mask) | (value & mask)) || !readByte(d, reg, sample)) return false;
    return !((sample ^ value) & mask) || reject(Mismatch, reg);
}

// Common WSA8845 digital-filter and watchdog defaults from the BSD driver
// (X1EAudioEngine.h::initWsa884xChip). Deliberately omit trim/OTP writes,
// Yoga class-H and analogue settings. Source the curve from the board.
bool Codec::configureAmp(uint8_t d) {
    if (!setByte(d, paEnable, 1, 0) || !setByte(d, watchdog, 1, 0)) return false;
    static constexpr struct { uint16_t reg; uint8_t val; } setup[] = {
        {0x3004,0x66}, {0x300b,0xd1}, {0x3090,0x6a}, {0x30a0,0xf8},
        {0x30aa,0xe3}, {0x30ba,0x13}, {0x3432,0xe6}, {0x3458,0x79},
        {0x3459,0x05}, {0x3461,0x11}, {0x3473,0x0a}, {0x3474,0x08},
        {0x3475,0xf3}, {0x3476,0x07}, {0x3477,0x79}, {0x3479,0x0b},
        {0x347b,0x8a}, {0x347c,0x9b}, {0x347d,0x68}, {0x347f,0xf0},
        {0x3480,0x20}, {0x3481,0x83}, {0x3482,0x7f}, {0x3483,0x9d},
        {0x3484,0x82}, {0x3485,0x8b}, {0x3486,0x9b}, {0x3487,0x3f},
        {0x34d0,0x67}
    };
    for (auto r : setup) if (!setByte(d, r.reg, 0xff, r.val)) return false;

    // Confirmed 2S/4-ohm supplies only. Keep PBR in control of current.
    if (!setByte(d, 0x304c, 0xff, 0xf6) || !setByte(d, 0x3040, 1, 0) ||
        !setByte(d, 0x3091, 0xfc, 0x44) || !setByte(d, 0x3005, 0xff, 0x77) ||
        !setByte(d, 0x3006, 0xff, 0x40) || !setByte(d, 0x3460, 0xff, 0x1d) ||
        !setByte(d, 0x3433, 0xff, 0xc0)) return false;
    for (unsigned i = 0; i < 15; ++i)
        if (!setByte(d, 0x34e1 + i, 0xff, io.pbr[i])) return false;
    if (!setByte(d, 0x34d1, 0xf0, 0x20) || !setByte(d, 0x34d2, 31, 19)) return false;
    constexpr uint8_t bias[] = {6, 20, 25, 27, 28};
    for (unsigned i = 0; i < 5; ++i)
        if (!setByte(d, 0x3045 + i, 0xff, bias[i])) return false;
    if (!setByte(d, 0x306a, 2, 2) ||
        !setByte(d, 0x3021, 0xe0, 0) || !setByte(d, 0x3020, 0xe0, 0x60) ||
        !setByte(d, 0x34b9, 31, 14) || !setByte(d, 0x34b0, 0xf7, 0x70) ||
        !setByte(d, 0x341a, 2, 0) ||
        // THE HIGHER THIS NUMBER, THE LOWER THE GAIN (1.5 dB a step). 25 is what Linux calls PA volume 6 (31 - 6), its limit for this
        // model as long as nothing watches the speakers' heat and travel (omacom/omarchy-pkgs, 3068), and as low as the amplifier goes.
        !setByte(d, 0x34b1, 0x3f, (25 << 1) | 1)) return false;
    // Linux and Guoguang also write 0 to 0x38a6, the boost's own adjustment: these chips do not take it and keep 0x08 (measured).
    // Write once per reset: 2S strap, auxiliary gain 0 dB, DAC clamp.
    return writeByte(d, 0x3504, 0xdd);
}

bool Codec::correct(bool on) {
    second = on;
    if (!output.owned) return true;
    const auto kept = diag;
    const auto turn = [&](bool to) {
        bool ok = true;
        for (unsigned i = 0; i < 2; ++i) {
            const uint16_t a = path(i);
            ok &= to ? change(output, Page::WSA, a + 0x30, 0x3f, 0x11) && change(output, Page::WSA, a + 4, 4, 4)
                     : change(output, Page::WSA, a + 4, 4, 0) && change(output, Page::WSA, a + 0x30, 0x3f, 0);
        }
        return ok;
    };
    const bool ok = turn(on);
    bool off = !on && ok;
    // Both sides or none. What cannot be taken back is said to be there still, and the sound's thread tries again.
    for (unsigned i = 0; i < 3 && !off && !(on && ok); ++i) off = turn(false);
    corrects = !off;
    diag = kept;            // not taking it is no fault of the sound
    return ok;
}

bool Codec::peek(unsigned side, uint16_t at, uint8_t &value) {
    return side < 2 && busReady && readByte(dev[side], at, value);
}

bool Codec::healthy(bool enabled) {
    if (!busReady || !verifyBus()) return reject(LinkLost);
    for (unsigned i = 0; i < 2; ++i) {
        uint8_t pa = 0, wd = 0;
        if (!readByte(dev[i], 0x3436, diag.paError[i]) ||
            !readByte(dev[i], paEnable, pa) || !readByte(dev[i], watchdog, wd)) return false;
        if (diag.paError[i] & 0x1f) return reject(Fault, 0x3436);
        if (bool(pa & 1) != enabled || bool(wd & 1) != enabled) return reject(Fault, paEnable);
    }
    return true;
}

bool Codec::switchBank(unsigned bank) {
    if (!change(output, Page::SWR, 0x101c + bank * 64, 0xff, frameShape) ||
        !idleFifo() || !write(Page::SWR, 0x5008, specialDone) ||
        !write(Page::SWR, 0x5020, packCmd(frameShape, 15, 15, bank ? 0x70 : 0x60))) return false;
    for (unsigned i = 0; i < 200; ++i) {
        uint32_t v;
        if (!read(Page::SWR, 0x104c, v)) return false;
        if ((v & 1) == bank) {
            if (!idleFifo() || !write(Page::SWR, 0x5008, specialDone)) return false;
            ++diag.switches;
            return true;
        }
        wait(50);
    }
    return reject(Timeout);
}

bool Codec::route(bool enablePorts) {
    uint32_t state;
    if (!read(Page::SWR, 0x104c, state)) return false;
    const unsigned bank = (state ^ 1) & 1;
    // SWR v3 relocates DOUT1 from 0x1124 to 0x1224. One pair shares
    // PBR port 7. VISENSE and CPS have no stream in this route.
    static constexpr uint8_t mask[] = {1, 15, 3, 1};
    static constexpr uint8_t interval[] = {7, 31, 63, 200};
    static constexpr uint8_t shift[] = {1, 3, 5, 2, 4, 21, 0};
    static constexpr uint8_t second[] = {0, 7, 31, 0};
    for (unsigned port = 0; port < 7; ++port) {
        const unsigned lane = port == 6 ? 3 : port % 3;
        const uint16_t base = 0x1224 + port * 0x100;
        const uint16_t ctrl = base + 64 * bank;
        const uint8_t channels = enablePorts ? mask[lane] : 0;
        const uint32_t packed = (uint32_t(channels) << 24) | (uint32_t(second[lane]) << 16) |
                          (uint32_t(shift[port]) << 8) | interval[lane];
        auto swr = [&](uint16_t off, uint32_t bits, uint32_t val) {
            return change(output, Page::SWR, off, bits, val);
        };
        if (!swr(base + 8, 0xff, lane == 3 ? 8 : 0) ||
            // Only the ports from the seventh on have this register: the others read 0 whatever is written (measured on this machine).
            (lane == 3 && !swr(ctrl + 0x10, 0xff, 0x88)) ||
            !swr(ctrl + 0x14, 1, lane == 1 || lane == 2) ||
            !swr(ctrl, 0xffffffffu, packed)) return false;

        for (unsigned side = 0; side < 2; ++side) {
            if (lane != 3 && side != port / 3) continue;
            const uint16_t dp = uint16_t((lane + 1) * 0x100);
            const uint16_t shadow = uint16_t(dp + 0x20 + bank * 0x10);
            const uint8_t d = dev[side];
            if (!setByte(d, dp + 2, 15, 0) ||
                !setByte(d, shadow + 2, 0xff, interval[lane]) ||
                !setByte(d, shadow + 4, 0xff, shift[port]) ||
                !setByte(d, shadow, mask[lane], channels)) return false;
        }
    }
    if (!switchBank(bank)) return false;
    ports = enablePorts;
    return true;
}

bool Codec::setMute(bool capture, bool muted) {
    Path &p = capture ? input : output;
    bool ok = true;
    for (unsigned i = 0; i < 2; ++i) {
        if (!change(p, capture ? Page::VA : Page::WSA, path(i), 16, muted ? 16 : 0)) {
            ok = false;
            if (!muted) break;
        }
    }
    return ok;
}

// GPIO 204 is common to the two amps. A missing ACK from either chip
// immediately silences the whole pair. There is no automatic PA restart.
bool Codec::powerDown() {
    bool ok = setMute(false, true);
    if (busReady && ok) {
        for (uint8_t d : dev)
            if (!setByte(d, paEnable, 1, 0)) ok = false;
        if (ok) {
            for (uint8_t d : dev)
                if (!setByte(d, watchdog, 1, 0)) ok = false;
        }
        if (ok && ports) {
            wait(2000);
            ok = route(false);
        }
    }
    if (!ok) {
        output.failed = true;
        if (resetOwned && io.reset204(io.context, true)) {
            busReady = false;
            ports = false;
        } else {
            diag.cleanupError = Rollback;
        }
    }
    return ok;
}

bool Codec::held(bool capture) const {
    return (capture ? input : output).owned ||
           (common.owned && !input.owned && !output.owned);
}

int Codec::prepare(bool capture) {
    if (!io.surface2076) return Invalid;
    Path &p = capture ? input : output;
    if (p.owned || input.failed || output.failed || (common.owned && !common.prepared))
        return Busy;
    diag.firstError = 0;
    diag.failingAddress = 0;
    diag.cleanupError = 0;
    if (!allowed(capture)) return fail(Unverified);
    if (!startClock() ||
        !acquire(p, capture ? CodecLease::Microphone : CodecLease::Speaker) ||
        !(capture ? prepareMic() : preparePair())) {
        const int err = diag.firstError ? diag.firstError : fail(BusIO);
        release(capture);
        return err;
    }
    p.prepared = true;
    return 0;
}

int Codec::enable(bool capture) {
    Path &p = capture ? input : output;
    if (!p.prepared || p.failed || p.running) return Invalid;
    // Set before touching hardware so the failure path also mutes a partially
    // enabled channel. Keep both digital paths muted until PA readback.
    p.running = true;
    bool ok = true;
    if (!capture) {
        ok = healthy(false) && route(true);
        if (ok) {
            wait(5000);
            for (uint8_t d : dev) {
                if (!setByte(d, watchdog, 1, 1) || !setByte(d, paEnable, 1, 1)) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                wait(5000);
                ok = healthy(true);
            }
        }
    }
    if (ok && setMute(capture, false)) return 0;
    p.failed = true;
    if (capture) mute(true);
    else emergencyMute();
    return diag.firstError ? diag.firstError : fail(Fault);
}

int Codec::silence(bool capture) {
    Path &p = capture ? input : output;
    if (!p.running) return 0;
    if (setMute(capture, true)) return 0;
    p.failed = true;
    return diag.firstError ? diag.firstError : fail(Fault);
}

int Codec::mute(bool capture) {
    Path &p = capture ? input : output;
    if (!p.running) return 0;
    bool ok = capture ? setMute(true, true) : powerDown();
    if (ok || (!capture && !busReady)) p.running = false;
    if (!ok) {
        p.failed = true;
        return fail(Fault);
    }
    return 0;
}

int Codec::emergencyMute() {
    // The DSP may have stopped driving the audio clocks. Assert the physical
    // shutdown line before attempting any clock-dependent transactions.
    bool ok = true;
    if (output.owned) {
        output.failed = true;
        if (resetOwned) {
            if (io.reset204(io.context, true)) {
                busReady = ports = output.running = false;
            } else {
                // The platform must interlock register access against lost
                // power. Try the digital path if reset failed and it is live.
                if (output.running) (void)mute(false);
                ok = false;
            }
        }
    }
    if (input.owned) {
        input.failed = true;
        if (mute(true)) ok = false;
    }
    if (ok) return 0;
    diag.cleanupError = Rollback;
    return fail(Rollback);
}

int Codec::release(bool capture) {
    Path &p = capture ? input : output;
    auto retain = [&]() {
        diag.cleanupError = Rollback;
        if (p.owned) p.failed = true;
        return fail(Rollback);
    };
    if (p.owned) {
        // A hard reset also bounds teardown when FIFO shutdown failed. For
        // capture, restoring the DEC clocks disconnects a stuck mute path.
        if (p.running) (void)mute(capture);
        p.prepared = false;
        if (!capture && resetOwned) {
            if (!io.reset204(io.context, true)) return retain();
            busReady = ports = resetOwned = false;
            dev[0] = dev[1] = cmdId = 0;
        }
        p.running = false;
        if (!restore(p)) return retain();
        auto unvote = [&](CodecSupply supply, bool &heldVote) {
            if (!heldVote) return true;
            if (!io.vote(io.context, supply, false)) return false;
            heldVote = false;
            return true;
        };
        if (capture) {
            if (!unvote(CodecSupply::L1B_1800, micBias)) return retain();
        } else {
            if (!unvote(CodecSupply::L18B_1200, vote18) ||
                !unvote(CodecSupply::L15B_1800, vote15)) return retain();
        }
        if (!relinquish(p, capture ? CodecLease::Microphone : CodecLease::Speaker)) return retain();
        if (!capture) corrects = false;
    }
    if (!input.owned && !output.owned && common.owned) {
        common.prepared = false;
        if (!relinquish(common, CodecLease::FrameClock)) return retain();
    }
    return 0;
}

int Codec::check() {
    if (output.failed || input.failed) return Fault;
    if (input.running) {
        uint32_t clock;
        if (!read(Page::VA, 0x84, clock) || (clock & 15) != 5) {
            emergencyMute();
            return fail(Fault);
        }
    }
    if (output.running && !healthy(true)) {
        emergencyMute();
        return fail(Fault);
    }
    return 0;
}
} // namespace surface8
