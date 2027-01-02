// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface Serial Hub, one request in flight. See docs/en/surface-m6.md.
// Deliberately no general command API. What is written is the fan's part alone (Fan, at the end), with values from a short list, and since
// 27.3-0.9.0 what the keyboard cover needs (Link::ask, Cover.h): it is the only one that has the SAM speak unasked. 27.3-0.1.7: apart from the questions there are four notices, about the system itself. Linux sends the same ones on every Surface of this kind (drivers/platform/surface/aggregator/controller.c and
// core.c, read as a specification): the first two when it starts, the last two when it ends.
#pragma once
#include <stdint.h>
#include "../../drivers/battery/X1EBatteryPolicy.h"

namespace sam {

inline uint16_t le16(const uint8_t *p) { return p[0] | (p[1] << 8); }
inline uint32_t le32(const uint8_t *p) { return le16(p) | (uint32_t(le16(p + 2)) << 16); }
inline void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }

inline uint16_t crc(const uint8_t *p, unsigned n)
{
    uint16_t v = 0xffff;
    while (n--) {
        v ^= uint16_t(*p++) << 8;
        for (unsigned i = 0; i < 8; ++i)
            v = (v << 1) ^ ((v & 0x8000) ? 0x1021 : 0);
    }
    return v;
}

enum Query : uint8_t { Version, Presence, Info, Status, Adapter, ThermalMask, Temperature, Awake, ScreenOn, ScreenOff, Asleep, FanSpeed, ThermalProfile, UnixTime, SensorName };
struct Command { uint8_t category, instance, id, size; };
static constexpr Command commands[] = {
    {1, 0, 0x13, 4}, {2, 1, 1, 4}, {2, 1, 2, 119}, {2, 1, 3, 16}, {2, 1, 13, 4},
    {3, 0, 4, 2}, {3, 0, 1, 2},
    {1, 0, 0x34, 1}, {1, 0, 0x16, 1}, {1, 0, 0x15, 1}, {1, 0, 0x33, 1},
    {5, 1, 1, 2}, {3, 0, 2, 8}, {1, 0, 0x10, 4}, {3, 0, 0x0e, 21}
};
// Orders carry a value, and the SAM answers them with an acknowledgement alone (Linux: surface_platform_profile.c).
enum Order : uint8_t { SetThermalProfile, SetFanProfile };
static constexpr Command orders[] = {{3, 0, 3, 4}, {5, 1, 0x0e, 1}};

inline void seal(uint8_t *p, uint8_t type, uint8_t seq, unsigned size)
{
    p[0] = 0xaa; p[1] = 0x55; p[2] = type;
    put16(p + 3, size);
    p[5] = seq;
    put16(p + 6, crc(p + 2, 4));
    put16(p + 8 + size, crc(p + 8, size));
}

struct Counters {
    unsigned tx, rx, ack, nak, badHeader, badPayload, other, mismatch, timeout, retries, shortReply, events, again;
};
// What the SAM says unasked, once it has been told to. Its request number is the category it is about, 1 to 38 (Linux: ssh_rqid_is_event). TARGET is
// the part of the SAM it comes from. Valid until the listener returns; the listener must not ask the SAM anything.
struct Event { uint8_t category, target, instance, id; const uint8_t *data; unsigned size; };

struct Receiver {
    uint8_t frame[266];  // 256-byte payload limit, plus framing. Longest reply here is 137 bytes.
    unsigned length;
    enum Result { More, Complete, BadPayload };

    Result push(uint8_t b, Counters &counts)
    {
        ++counts.rx;
        if (!length && b != 0xaa) return More;
        if (length == 1 && b != 0x55) {
            length = b == 0xaa ? 1 : 0;
            return More;
        }
        frame[length++] = b;
        if (length < 8) return More;
        unsigned n = le16(frame + 3);
        if (length == 8 && (n > sizeof(frame) - 10 || le16(frame + 6) != crc(frame + 2, 4))) {
            ++counts.badHeader;
            // Retain a possible sync marker swallowed by a truncated header.
            unsigned i = 1;
            while (i < 8 && !(frame[i] == 0xaa && (i == 7 || frame[i + 1] == 0x55))) ++i;
            length = 8 - i;
            for (unsigned k = 0; k < length; ++k) frame[k] = frame[k + i];
            return More;
        }
        if (length != n + 10) return More;
        length = 0;
        if (le16(frame + n + 8) == crc(frame + 8, n)) return Complete;
        ++counts.badPayload;
        return BadPayload;
    }
};

// Only the numeric prefix is retained. Model, serial and OEM strings are never logged and never leave the frame they came in: all that is kept
// of them is one number (Link::mark), by which the system knows this battery from another one.
struct Reply { uint8_t bytes[33]; };
enum Error : unsigned {
    Ok, TxFailed, NoReply, Rejected, BadSize, BadVersion, Absent, BadInfo,
    BadAdapter, BadCapacity, BadState, Unstable, RxFailed
};

template<class Port>
struct Link {
    Port &port;
    Receiver receiver{};
    Counters counts{};
    unsigned lastQuery = 0, lastSize = 0;
    uint16_t request = 0x100;
    uint8_t sequence = 0;
    uint32_t mark = 0;
    void (*heard)(void *, const Event &) = nullptr;
    void *whom = nullptr;
    uint16_t recent[8] = {0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff};  // the events of late: one whose acknowledgement got lost comes again
    unsigned turn = 0;

    explicit Link(Port &p) : port(p) {}

    Error query(Query q, Reply &out, unsigned sensor = 0)
    {
        if (q > SensorName || (q == Temperature || q == SensorName ? (!sensor || sensor > 16) : sensor != 0))
            return Rejected;
        Command c = commands[q];
        if (sensor) c.instance = uint8_t(sensor);
        // Optional queries must never starve the power path.
        return exchange(c, nullptr, 0, q == ThermalMask || q == Temperature || q >= FanSpeed ? 1 : 3, &out, q == Info);
    }

    Error order(Order o, unsigned value)
    {
        if (o > SetFanProfile || !value || value > 4) return Rejected;
        const uint8_t bytes[4] = {uint8_t(value), 0, 0, 0};
        return exchange(orders[o], bytes, orders[o].size, 3, nullptr, false);
    }

    // For the cover alone: one of its orders and questions, to the SAM (target 1) or the cover's own controller (2), with SIZE bytes behind it. GOT: how
    // many bytes the answer has, of which ROOM are kept. Without OUT the acknowledgement is all that comes back.
    struct Ask { uint8_t category, target, instance, id; };
    Error ask(const Ask &a, const uint8_t *value, unsigned size, uint8_t *out, unsigned room, unsigned &got)
    {
        const bool known = (a.category == 0x0e && a.target == 1 && a.id == 0x2c) || (a.category == 1 && a.target == 1 && a.id == 0x0b) ||
                           (a.target == 2 && ((a.category == 0x21 && a.id == 1) || (a.category == 0x15 && a.id >= 1 && a.id <= 4)));
        got = 0;
        if (!known || size > most) return Rejected;
        const Command c = {a.category, a.instance, a.id, 0};
        return talk(c, a.target, value, size, 3, out != nullptr, [&](const uint8_t *data, unsigned n) {
            got = n;
            for (unsigned i = 0; i < n && i < room; ++i) out[i] = data[i];
            return n > room ? BadSize : Ok;
        });
    }

    // How the battery is charged, and how it is to be (drivers/battery/ChargeLimit.h): two commands of the battery's category, which have no other form here. An answer has ten bytes, or
    // more with a later firmware. PERCENT: 50 to 80, 0: no limit of ours.
    Error chargeWay(uint8_t *out, unsigned room, unsigned &got)
    {
        got = 0;
        return talk({2, 1, 0x09, 0}, 1, nullptr, 0, 1, true, [&](const uint8_t *data, unsigned n) {
            got = n;
            for (unsigned i = 0; i < n && i < room; ++i) out[i] = data[i];
            return n < 10 || n > 64 ? BadSize : Ok;
        });
    }
    Error setChargeWay(unsigned percent, unsigned &status)
    {
        status = 255;
        if (percent && (percent < 50 || percent > 80)) return Rejected;
        const uint8_t bytes[5] = {uint8_t(percent != 0), uint8_t(percent)};
        return talk({2, 1, 0x0a, 0}, 1, bytes, sizeof(bytes), 1, true, [&](const uint8_t *data, unsigned n) {
            if (n) status = data[0];
            return !n ? BadSize : data[0] ? Rejected : Ok;
        });
    }

    // Reads what has come by itself, and passes the events on. How many there were.
    unsigned listen()
    {
        const unsigned before = counts.events;
        for (unsigned i = 0, dry = 0; i < 4096 && dry < 40;) {
            uint8_t b;
            const int ready = port.read(b);
            if (ready < 0) { receiver.length = 0; break; }
            if (!ready) {
                if (!receiver.length) break;
                port.wait(0);                               // the rest of a frame is on its way
                ++dry;
                continue;
            }
            ++i;
            dry = 0;
            const auto got = receiver.push(b, counts);
            if (got == Receiver::More) continue;
            if (!answer(got)) break;
            if (got == Receiver::Complete && !event()) ++counts.other;
        }
        return counts.events - before;
    }

private:
    static constexpr unsigned most = 24;                    // bytes behind a command
    // Every frame with a command wants to be acknowledged, or asked for once more. FALSE: nothing can be sent.
    bool answer(typename Receiver::Result got)
    {
        const auto *f = receiver.frame;
        if (f[2] != 0x80) return true;
        uint8_t control[10];
        seal(control, got == Receiver::Complete ? 0x40 : 4, got == Receiver::Complete ? f[5] : 0, 0);
        return port.send(control, sizeof(control));
    }
    // Whether the frame is an event, or one that has come before.
    bool event()
    {
        const auto *f = receiver.frame;
        const unsigned n = le16(f + 3), number = n < 8 ? 0 : le16(f + 13);
        if (!heard || (f[2] != 0x80 && f[2] != 0) || !number || number > 38 || f[8] != 0x80 || f[10] != 0) return false;
        if (f[2] == 0x80) {
            for (const uint16_t seq : recent)
                if (seq == f[5]) { ++counts.again; return true; }
            recent[turn++ & 7] = f[5];
        }
        ++counts.events;
        heard(whom, {f[9], f[11], f[12], f[15], f + 16, n - 8});
        return true;
    }

    // One request, with BYTES of a value behind it. Without OUT the acknowledgement is all that comes back.
    __attribute__((noinline)) Error exchange(const Command &c, const uint8_t *value, unsigned bytes, unsigned attempts, Reply *out, bool wipe)
    {
        return talk(c, 1, value, bytes, attempts, out != nullptr, [&](const uint8_t *data, unsigned n) {
            lastSize = n;
            if (n != c.size) {
                ++counts.shortReply;
                return BadSize;
            }
            *out = {};
            for (unsigned j = 0; j < sizeof(out->bytes) && j < n; ++j) out->bytes[j] = data[j];
            if (wipe) {
                // FNV-1a over the pack's model and serial number, 21 and 11 characters behind the numbers.
                mark = 2166136261u;
                for (unsigned j = 61; j < 93 && j < n; ++j) mark = (mark ^ data[j]) * 16777619u;
                __builtin_memset(receiver.frame, 0, sizeof(receiver.frame));
            }
            return Ok;
        });
    }
    template<class Take>
    __attribute__((noinline)) Error talk(const Command &c, uint8_t target, const uint8_t *value, unsigned bytes, unsigned attempts, bool replies, Take take)
    {
        lastQuery = c.id;
        lastSize = 0;
        // What came by itself until now goes first; without a listener nothing does, and what is left over is noise.
        if (heard) (void)listen();
        if (++request < 0x100) request = 0x100;
        const uint8_t seq = sequence++;
        uint8_t packet[18 + most] = {0xaa, 0x55, 0, 0, 0, 0, 0, 0, 0x80, c.category, target, 0, c.instance};
        put16(packet + 13, request);
        packet[15] = c.id;
        for (unsigned i = 0; i < bytes; ++i) packet[16 + i] = value[i];
        seal(packet, 0x80, seq, 8 + bytes);
        Error result = NoReply;
        for (unsigned attempt = 0; attempt < attempts; ++attempt) {
            if (attempt) ++counts.retries;
            if (!heard) receiver.length = 0;
            if (!port.send(packet, 18 + bytes)) return TxFailed;
            ++counts.tx;
            const uint64_t start = port.us();
            result = NoReply;
            // Bound both elapsed time and work even on a wedged or noisy UART.
            for (unsigned i = 0; i < 12000 && port.us() - start < 75000; ++i) {
                uint8_t b;
                int ready = port.read(b);
                if (ready < 0) return RxFailed;
                if (!ready) {
                    port.wait(port.us() - start);
                    continue;
                }
                const auto got = receiver.push(b, counts);
                if (got == Receiver::More) continue;
                const auto *f = receiver.frame;
                const unsigned n = le16(f + 3);
                if (got == Receiver::BadPayload) {
                    if (!answer(got)) return TxFailed;
                    continue;
                }
                if (!n && f[2] == 4) { ++counts.nak; result = Rejected; break; }
                if (!n && f[2] == 0x40 && f[5] == seq) {
                    ++counts.ack;
                    if (!replies) return Ok;
                    continue;
                }
                if (f[2] == 0x80) {
                    if (!answer(got)) return TxFailed;
                } else if (f[2] != 0) {
                    ++counts.other;
                    continue;
                }
                if (event()) continue;
                if (!replies || n < 8 || f[8] != 0x80 || le16(f + 13) != request) {
                    ++counts.other;
                    continue;
                }
                if (f[9] != c.category || f[10] != 0 || f[11] != target ||
                    f[12] != c.instance || f[15] != c.id) {
                    ++counts.mismatch;
                    continue;
                }
                return take(f + 16, n - 8);
            }
            if (result == NoReply) ++counts.timeout;
        }
        return result;
    }
};

// Two notices, the second also when the first had no answer. Each is answered with a byte that is 0. The errors of both: 4 bits each.
template<class Transport> unsigned notify(Transport &link, Query one, Query two)
{
    unsigned errors = 0;
    for (unsigned i = 0; i < 2; ++i) {
        Reply r{};
        Error e = link.query(i ? two : one, r);
        if (!e && r.bytes[0]) e = Rejected;
        errors |= unsigned(e) << (4 * i);
    }
    return errors;
}

// Temperature is reported in tenths of kelvins. Channel numbers are SAM
// instances. No inference about the CPU, cell or skin is made from an index.
struct Thermal {
    unsigned mask = 0, cursor = 0, scans = 0, valid = 0, failed = 0;
    int deciC[16]{};
    unsigned errors = 0;

    template<class Transport, class Emit>
    __attribute__((noinline)) void poll(Transport &link, Emit emit)
    {
        Reply r{};
        if (!cursor) {
            ++scans;
            const Error e = link.query(ThermalMask, r);
            mask = e ? 0 : le16(r.bytes);
            valid = failed = 0;
            emit(0, mask, 0, e);
            if (!mask) { ++errors; return; }
            errors = 0;
        }
        // At most two channels per power poll, even on timeout.
        unsigned budget = 2;
        while (cursor < 16 && budget) {
            unsigned bit = 1u << cursor++;
            if (!(mask & bit)) continue;
            --budget;
            const Error e = link.query(Temperature, r, cursor);
            const unsigned raw = e ? 0 : le16(r.bytes);
            const bool good = !e && raw >= 2331 && raw <= 4231;
            if (good) {
                deciC[cursor - 1] = int(raw) - 2731;
                valid |= bit;
            } else failed |= bit;
            emit(cursor, raw, good ? deciC[cursor - 1] : 0, good ? 0u : (e ? unsigned(e) : 13u));
        }
        if (!(mask >> cursor)) cursor = 0;
    }
};

// What the SAM calls its sensors, once for each start and one question a round (Linux: surface_temp.c; three bytes nobody knows, then up to 18
// characters). A battery's temperature is only taken from a sensor that is named after it.
struct SensorNames {
    static constexpr unsigned length = 18;
    char name[length + 1]{};            // the last one
    unsigned asked = 0, battery = 0;    // a bit for each channel; the number of the battery's

    // The channel that was asked for, 0 when there was none left.
    template<class Transport> __attribute__((noinline)) unsigned next(Transport &link, unsigned mask, Error &error)
    {
        for (unsigned i = 1; i <= 16; ++i) {
            const unsigned bit = 1u << (i - 1);
            if (!(mask & bit) || (asked & bit)) continue;
            asked |= bit;
            Reply r{};
            error = link.query(SensorName, r, i);
            unsigned n = 0;
            for (; !error && n < length && r.bytes[3 + n] > 32 && r.bytes[3 + n] < 127; ++n) name[n] = char(r.bytes[3 + n]);
            for (unsigned k = n; k <= length; ++k) name[k] = 0;
            for (unsigned k = 0; !battery && k + 2 < n; ++k)
                if ((name[k] | 32) == 'b' && (name[k + 1] | 32) == 'a' && (name[k + 2] | 32) == 't') battery = i;
            return i;
        }
        return 0;
    }
};

// The functions that are not inlined keep their packets and replies out of the frame of the driver's thread (diagnostics/stack_check.py).
//
// The fan. The SAM turns it by itself, after its own temperatures and a curve that belongs to the performance profile (Surface's table: device
// FAN0, "SAM FAN", without a method of its own). The system says which profile, and Windows and Linux both do. Up to 27.3-0.1.14 nobody
// here did, nor asked how fast it turns. Every start gives "balanced", also when the SAM still has a profile from Windows (the user's choice, 2026-12-30;
// Linux gives it only to a SAM that has none).
// Some models take a profile and go on reporting none, so what was given is remembered. The SAM also takes a least speed; it is never given
// one, so that the fan may stand still while there is little to do.
struct Fan {
    enum Profile : unsigned { None, Quiet, Balanced, Better, Best };
    static constexpr unsigned unknown = 255, tries = 3;
    unsigned rpm = 0, error = 0, misses = 0, readings = 0;  // the last reading
    unsigned reported = unknown, given = None, failed = 0;  // FAILED: errors of the two orders, 4 bits each: thermal, fan
    bool begun = false;

    // True when the fan has begun to turn or stopped, or an answer has turned into an error or back.
    template<class Transport> __attribute__((noinline)) bool read(Transport &link)
    {
        if (misses >= tries) return false;                  // this SAM has no such question
        Reply r{};
        const unsigned oldError = error, old = rpm;
        error = link.query(FanSpeed, r);
        ++readings;
        if (error) { ++misses; return !oldError; }
        misses = 0;
        rpm = le16(r.bytes);
        return oldError || !old != !rpm;
    }
    template<class Transport> __attribute__((noinline)) void ask(Transport &link)
    {
        Reply r{};
        reported = link.query(ThermalProfile, r) ? unknown : le32(r.bytes) < unknown ? le32(r.bytes) : unknown - 1;
    }
    template<class Transport> __attribute__((noinline)) bool set(Transport &link, unsigned profile)
    {
        // The two parts of the SAM number the same profiles differently.
        static constexpr uint8_t thermal[] = {0, 2, 1, 3, 4};
        if (!profile || profile > Best) return false;
        const unsigned one = link.order(SetThermalProfile, thermal[profile]);
        const unsigned two = one ? unsigned(Ok) : unsigned(link.order(SetFanProfile, profile));
        failed = one | two << 4;
        if (one || two) return false;
        given = profile;
        return true;
    }
    // 27.3-1.0.21. What the mode of the machine wants (Shared::mode), asked at each round: the best performance, or balanced as at every start. Only a change orders something, so what somebody
    // has written to debug.surface_fan stays until then. True: something was ordered. An order that fails is tried twice more, and then the next change is waited for; it may have been
    // taken by one of the two parts, so balanced is ordered after it all the same.
    unsigned wanted = Balanced, followed = Balanced, attempts = 0;
    template<class Transport> bool follow(Transport &link, bool most)
    {
        const unsigned to = most ? Best : Balanced;
        if (to != wanted) { wanted = to; attempts = 0; }
        if (!begun || to == followed || attempts == tries || (reported == unknown && !given)) return false;     // the last: a SAM that has no fan for us
        ++attempts;
        followed = set(link, to) ? to : unsigned(None);
        return true;
    }
    // Once, as soon as the SAM answers.
    template<class Transport> __attribute__((noinline)) void begin(Transport &link)
    {
        begun = true;
        read(link);
        ask(link);
        if (reported != unknown) set(link, Balanced);
    }
};

// The time. This machine has no clock that the kernel knows: it begins every start at one fixed date (ArmDTPlatform-x1e-rtc-clock.patch) and has
// the right one only when the network gives it. The SAM keeps the time, as seconds since 1970 in UTC, also while the machine is off (Linux:
// rtc-surface.c; the Surface's table: SRTC, which depends on the SAM). It is only read here. Windows sets it.
struct Calendar {
    static constexpr uint32_t begin = 1796200000;               // the kernel's fixed date
    static constexpr uint32_t newest = begin + 20u * 31557600;  // anything later, or before BEGIN, is not a time but a fault
    enum State : unsigned { Unasked, Set, Kept, Unanswered, Implausible };
    unsigned state = Unasked, error = 0;
    uint32_t sam = 0;                                           // its last answer

    template<class Transport> __attribute__((noinline)) bool ask(Transport &link)
    {
        Reply r{};
        error = link.query(UnixTime, r);
        if (!error) sam = le32(r.bytes);
        return !error;
    }
    // Once. NOW: the system's calendar, UP: the time since the start, both in seconds. True: the calendar is to be set to SAM.
    // A calendar that somebody has set already stays as it is.
    template<class Transport> bool start(Transport &link, uint64_t now, uint64_t up)
    {
        const bool answered = ask(link);
        state = now < begin || now - begin > up + 2 ? Kept : !answered ? Unanswered : sam <= now || sam > newest ? Implausible : Set;
        return state == Set;
    }
};

struct Pack {
    uint32_t unit, design, full, nominalMv, cycles;
    bool valid;

    Error parse(const Reply &r)
    {
        const uint8_t *b = r.bytes;
        unit = le32(b + 1); design = le32(b + 5); full = le32(b + 9);
        nominalMv = le32(b + 17); cycles = le32(b + 29);
        valid = b[0] <= 1 && unit <= 1 && full && full != UINT32_MAX;
        return valid ? Ok : BadInfo;
    }
};

struct Sample {
    uint32_t state, rate, remaining, mv, percent, adapter;
    bool external, over;
    x1e_batt_policy::RateSample current;

    Error parse(const Pack &pack, const Reply &r, uint32_t ac)
    {
        state = le32(r.bytes); rate = le32(r.bytes + 4);
        remaining = le32(r.bytes + 8); mv = le32(r.bytes + 12);
        adapter = ac;
        // Any number but 0 is a yes, as in Linux.
        if (ac == UINT32_MAX) return BadAdapter;
        // A little more than full: the pack's own figure for "full" is about to change, and is asked for again.
        if (!pack.valid || remaining == UINT32_MAX || remaining > pack.full + uint64_t(pack.full) / 8) return BadCapacity;
        over = remaining > pack.full;
        if (over) remaining = pack.full;
        // Bit 3: the charge is limited on purpose (ACPI). What the others may mean is nobody's business here.
        if ((state & 3) == 3) return BadState;
        state &= 15;
        percent = (uint64_t(remaining) * 100 + pack.full / 2) / pack.full;
        external = ac != 0;
        current = rate <= INT32_MAX ? x1e_batt_policy::decodeRate(rate, pack.unit, mv, state & 1)
                                   : x1e_batt_policy::RateSample{};
        return Ok;
    }
};

// On external power or not, and nothing else.
template<class Transport>
__attribute__((noinline)) Error adapter(Transport &link, bool &on)
{
    Reply r{};
    const Error e = link.query(Adapter, r);
    if (e) return e;
    on = le32(r.bytes) != 0;
    return le32(r.bytes) == UINT32_MAX ? BadAdapter : Ok;
}

// Bracket each live read with _PSR. Never combine observations from opposite sides of a plug event.
template<class Transport>
__attribute__((noinline)) Error sample(Transport &link, Pack &pack, Sample &out, bool refresh)
{
    Reply r{}, live{};
    Error e;
    if (!pack.valid || refresh) {
        pack.valid = false;
        if ((e = link.query(Presence, r))) return e;
        if ((le32(r.bytes) & 0x1f) != 0x1f || le32(r.bytes) == UINT32_MAX) return Absent;
        if ((e = link.query(Info, r))) return e;
        if ((e = pack.parse(r))) return e;
    }
    for (unsigned i = 0; i < 2; ++i) {
        if ((e = link.query(Adapter, r))) return e;
        uint32_t before = le32(r.bytes);
        if ((e = link.query(Status, live))) return e;
        if ((e = link.query(Adapter, r))) return e;
        if (before != le32(r.bytes)) continue;
        e = out.parse(pack, live, before);
        if (!e && out.over) pack.valid = false;
        return e;
    }
    return Unstable;
}

// 27.3-1.1.21. As short as can be, for a machine that sleeps (drivers/battery/SleepLook.h): the adapter, and if there is none, or with WHOLE, how full the battery is. Two questions at the most, and the
// three tries of each take less than half a second together. Nothing of KNOWN is asked for again; a pack that holds a little more than its own "full" is full.
template<class Transport>
__attribute__((noinline)) Error glance(Transport &link, const Pack &known, bool whole, bool &external, unsigned &percent)
{
    Reply r{};
    if (const Error e = link.query(Adapter, r)) return e;
    const uint32_t ac = le32(r.bytes);
    if (ac == UINT32_MAX) return BadAdapter;
    external = ac != 0;
    if (external && !whole) return Ok;
    if (const Error e = link.query(Status, r)) return e;
    Pack pack = known;
    pack.valid = pack.full != 0;
    Sample v{};
    const Error e = v.parse(pack, r, ac);
    if (!e) percent = v.percent;
    return e;
}

} // namespace sam
