// SPDX-License-Identifier: BSD-2-Clause-Patent
// The processor that knows what is plugged into the USB-C ports. On this chip it is the SOCCP (processor 19 of the shared memory), on Guoguang's X1E it
// is the audio one; the messages are the same: GLINK, channel PMIC_RTR_SOCCP_APPS (Linux's pmic_glink.c, glymur), and on it
//   0x800b  UCSI: how many connectors there are, whether something is in them, and which modes it offers. Questions only
//   0x800c  "PAN": tells by itself what a plug is used for: which way round, USB 3, DisplayPort or a tunnel (USB4, Thunderbolt), and which cable
// GLINK and the order of UCSI's questions are Guoguang's (QcomGlink, X1EUcsi.h, eaa3489; BSD-2-Clause-Patent), unchanged. Linux's drivers were read as
// specifications.
//
// The SOCCP runs since before macOS, and the firmware (UEFI) has used the same queues. As in Linux, our two indices begin at 0 again and a new
// VERSION is sent; before() has all four as they were.
//
// Measured on the Surface (2026-12-31): the four indices are 0 at our start, the link and the channel come up at the first try, and UCSI is version 2.1.
// From 2.0 on a message has room for 256 bytes each way instead of 16 (Linux's ucsi_glink.c). The questions are the same, and so is the beginning
// of every answer; squeeze() gives upstream's session, which is for 1.2, what it knows.
//
// Asking for PAN's messages changes what the ports do: with them the SOCCP may go into USB4 with a dock that worked by USB 3 until then. So that
// has a word of its own (pan()), and nothing here is done by a start of the machine.
//
// One thread. BOARD: set(Ipcc, ..), pause(us), say(..), now().
#pragma once
#include <stddef.h>
#include <stdint.h>
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomGlink.h"
}
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EUcsi.h"

namespace surface_usb4 {

template<class Board> struct PlugLink {
    static constexpr unsigned processor = 19, doorbell = 46, dataSignal = 0;       // glymur-ipcc.h of Linux: IPCC_MPROC_SOCCP
    static constexpr uint16_t itemQueues = 478, itemSend = 479, itemReceive = 480;
    static constexpr const char *channelName = "PMIC_RTR_SOCCP_APPS";
    static constexpr unsigned connectors = 3, intents = 4, intentBytes = 2048;
    enum : uint32_t { Ucsi = 0x800b, Pan = 0x800c, Request = 1, UcsiRead = 0x11, UcsiWrite = 0x12, UcsiNotify = 0x13, PanCommand = 0x15, PanNotify = 0x16,
                      PanEnable = 0x10, PanTaken = 0x11 };
    // WANTSPAN: 0 no messages, 1 with them, and with USB4 and Thunderbolt. The newer form of the messages, and "an installed system" (1), which is what
    // Windows says too (omarchy-pkgs 2413). The firmware takes this word only once after a start and says of every later one that it "already completed"
    // [measured, 27.3-0.9.51]: it cannot be told to keep a device at USB 3 afterwards.
    static constexpr uint32_t panVersion = 1;
    enum : unsigned { Allowed = 1 };
    static constexpr uint32_t narrow = 48, wide = 528;                             // UCSI's own memory, before and from version 2.0 on
    static constexpr uint64_t patience = 5000000;                                  // microseconds for an answer
    enum Why : int { Fine = 0, NoQueues = -901, NoChannel = -902, Broken = -903 };
    struct Plug { uint8_t known, turned, use, flags; uint16_t vendor, mode; uint32_t events; };
    struct Header { uint32_t owner, type, opcode; };

    Board &b;
    explicit PlugLink(Board &board) : b(board) {}
    QcomGlink glink{};
    QcomGlinkChannel *channel = nullptr;
    uint8_t storage[intents * intentBytes]{};
    x1e_batt::UcsiSession ucsi{};
    uint32_t version = 0, state[connectors][4]{};       // the real one, and what UCSI says of each connector as it came
    uint32_t question[(12 + wide + 4) / 4]{};
    Plug plug[connectors]{};
    uint32_t was[4]{}, messages = 0, strange = 0, answers = 0;
    uint32_t taken = 0;                                 // PAN's messages that nobody has confirmed yet, a bit for each connector
    uint64_t waits = 0;                                 // for the answer to a PAN command
    unsigned wantsPan = 0, panOn = 0;
    uint64_t renewal = 0;                               // the command that somebody wants to be given, and how many were
    uint32_t renews = 0, replyCci = 0, replyBytes = 0;
    uint8_t reply[256]{};
    unsigned panArgument = 0;                           // if not 0, this and nothing else is what PAN is asked with (for looking into it)
    uint8_t *logStore = nullptr;
    char *logText = nullptr;
    uint32_t logSize = 0, logAt = 0, logAnswers = 0, logCode = 0, tuned = 0, tuneLevel = 0;
    uint64_t logNext = 0, tuneTo = 0;
    QcomGlinkChannel *logs = nullptr;
    bool renewing = false;
    uint64_t renewBy = 0;

    // WORDS: the four indices of both queues; SEND, RECEIVE: the queues. All of them are in the shared memory already.
    int open(volatile uint32_t *words, volatile uint8_t *send, uint32_t sendBytes, volatile uint8_t *receive, uint32_t receiveBytes)
    {
        if (!words || !send || !receive || !sendBytes || !receiveBytes || sendBytes % 8 || receiveBytes % 8) return NoQueues;
        for (unsigned i = 0; i < 4; ++i) was[i] = words[i];
        b.say("usb4 plug queues %x %x, %x %x of %u/%u\n", was[0], was[1], was[2], was[3], sendBytes, receiveBytes);
        qcom_glink_init(&glink, {words + 1, words, send, sendBytes}, {words + 3, words + 2, receive, receiveBytes},
                        [](void *self) { static_cast<PlugLink *>(self)->b.set(Board::Ipcc, 0xc, doorbell << 16 | dataSignal); }, this);
        const QcomGlinkClient client{[](void *, QcomGlinkChannel *, int) {},
                                     [](void *self, QcomGlinkChannel *, const uint8_t *data, uint32_t n) { static_cast<PlugLink *>(self)->hear(data, n); }};
        channel = qcom_glink_channel(&glink, channelName, intentBytes, intents, storage, &client, this, 1);
        if (!channel) return NoChannel;
        for (unsigned i = 0; i < 3000 && !channel->up; ++i) {
            if (qcom_glink_poll(&glink) < 0) return Broken;
            b.pause(1000);
        }
        b.say("usb4 plug link agreed=%u up=%u messages=%u/%u others=\"%s\"\n", glink.version_agreed, channel->up, glink.rx_messages, glink.tx_messages,
              glink.unknown_names);
        return channel->up ? Fine : NoChannel;
    }
    // What has come and what is to be asked next. False: the link is broken, and nobody looks at it again.
    bool poll()
    {
        if (!channel || qcom_glink_poll(&glink) < 0) return false;
        if (channel->up) { ask(); pan(); }
        diary();
        return true;
    }
    // Asks for both connectors once more. The first answers after our start say that nothing is there, whatever is plugged in, and only what changes
    // afterwards is told [measured, 27.3-0.9.42 and 0.9.44].
    bool again()
    {
        using S = x1e_batt::UcsiSession;
        if (ucsi.step != S::Idle || ucsi.reading || ucsi.writing || ucsi.notified || !ucsi.numConn) return false;
        ucsi.index = 0;
        ucsi.cci = S::kAck;
        ucsi.step = S::StatusAck;
        return true;
    }
    // As if the plug in connector I had been pulled and put in again: it is agreed anew what it is used for. The whole reset, with the power for the device
    // (UCSI 2.0, CONNECTOR_RESET without its bit 23).
    bool renew(unsigned i) { return i < connectors && question1(0x03 | (i + 1) << 16); }
    // One question of somebody else's, by another thread than POLL's; one at a time. When RENEWAL is 0 again, REPLY has the answer if there was one
    // (REPLYCCI has bit 31 then). Only what asks, and what agrees anew: never the firmware's update, nor who gives power to whom.
    static constexpr bool may(uint64_t control)
    {
        switch (control & 255) {
        case 0x03: case 0x06: case 0x07: case 0x0c: case 0x0d: case 0x0e: case 0x0f: case 0x10: case 0x11: case 0x12: case 0x13: case 0x15: case 0x21: return true;
        default: return false;
        }
    }
    bool question1(uint64_t control)
    {
        uint64_t none = 0;
        return may(control) && __atomic_compare_exchange_n(&renewal, &none, control, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
    }
    // The firmware's own diary, as text: what it says to the other end and what it hears. Linux's pmic_pdcharger_ulog.c was read as a specification. ROOM:
    // LOGROOM bytes for its messages, TEXT: where the last SIZE bytes of it are kept, both for good. Its categories and how much of each: tune().
    static constexpr uint32_t logBytes = 8192, logRoom = 2 * (logBytes + 256), logOwner = 0x800a;
    void listen(uint8_t *room, char *text, uint32_t size)
    {
        logText = text;
        logSize = size;
        __atomic_store_n(&logStore, room, __ATOMIC_RELEASE);
    }
    void tune(uint64_t categories, uint32_t level) { tuneTo = categories; tuneLevel = level; __atomic_store_n(&tuned, 1u, __ATOMIC_RELEASE); }
    // In the middle of a question, or told that there is something to ask: then it is worth looking again soon.
    bool busy() const { return ucsi.reading || ucsi.writing || ucsi.notified || !settled(); }
    // As UCSI said it last: whether something is in the connector, and whether its plug is turned over (bits 19 and 86 of the connector's status;
    // the second one is new in UCSI 2, and was right for both ways round on the Surface).
    bool there(unsigned i) const { return i < connectors && state[i][0] >> 19 & 1; }
    bool turned(unsigned i) const { return i < connectors && state[i][2] >> 22 & 1; }
    // The plug is used for a tunnel: USB4 or Thunderbolt 3. Known only once the processor tells by itself (wantsPan).
    static constexpr uint8_t tunnel = 4;
    // A display, and it has said that it is there (HPD). USE: 2 display alone, 3 with USB 3 beside it.
    bool shows(unsigned i) const { return i < connectors && (plug[i].use == 2 || plug[i].use == 3) && plug[i].mode == 0xff01 && plug[i].flags >> 6 & 1; }
    bool tunnels(unsigned i) const { return i < connectors && __atomic_load_n(&plug[i].use, __ATOMIC_ACQUIRE) == tunnel; }
    // Every question about the connectors has its answer, or there will be none.
    bool settled() const { return ucsi.step == x1e_batt::UcsiSession::Idle || ucsi.step == x1e_batt::UcsiSession::Failed; }
    void tell()
    {
        b.say("usb4 plug ucsi version=%x step=%u cci=%x connectors=%u features=%x changes=%u notes=%u\n", version, ucsi.step, ucsi.cci, ucsi.numConn, ucsi.capAttr,
              ucsi.changes, ucsi.notifies);
        for (unsigned i = 0; i < ucsi.numConn && i < connectors; ++i) {
            const auto &c = ucsi.conn[i];
            // SHORT: the device was given less current than it asked for. Some then say that they know no Thunderbolt (docs/<lang>/usb4.md).
            b.say("usb4 plug connector=%u there=%u flags=%x type=%u modes %04x %04x short=%u as said %x %x %x %x\n", i, unsigned(c.connected), c.partnerFlags, c.partnerType,
                  c.altSvid[0], c.altSvid[1], state[i][1] >> 26 & 1, state[i][0], state[i][1], state[i][2], state[i][3]);
        }
        for (unsigned i = 0; i < connectors; ++i) {
            const Plug &p = plug[i];
            if (p.known) b.say("usb4 plug pan=%u turned=%u use=%u mode=%04x flags=%02x vendor=%04x events=%u\n", i, p.turned, p.use, p.mode, p.flags, p.vendor, p.events);
        }
        b.say("usb4 plug pan on=%u answers=%u messages=%u strange=%u\n", panOn, answers, messages, strange);
    }

private:
    static uint32_t word(const uint8_t *p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
    static uint16_t half(const uint8_t *p) { return uint16_t(p[0] | p[1] << 8); }
    void hear(const uint8_t *data, uint32_t n)
    {
        ++messages;
        if (n < sizeof(Header)) { ++strange; return; }
        const uint32_t owner = word(data), code = word(data + 8) & 255;
        const uint8_t *more = data + sizeof(Header);
        const uint32_t rest = n - uint32_t(sizeof(Header));
        if (owner == Ucsi && code == UcsiNotify) { ++ucsi.notifies; ucsi.notified = true; }
        else if (owner == Ucsi && code == UcsiWrite && ucsi.writing) {
            ucsi.writing = false;
            if (rest != 4 || word(more)) ucsi.step = x1e_batt::UcsiSession::Failed;
        } else if (owner == Ucsi && code == UcsiRead) {
            uint8_t small[narrow + 4];
            if (squeeze(more, rest, small)) ucsi.received(small, sizeof(small));
            else ucsi.step = x1e_batt::UcsiSession::Failed;
        } else if (owner == Pan && code == PanCommand) { waits = 0; ++answers; }
        else if (owner == Pan && code == PanNotify && rest >= 12 && more[0] < connectors) {
            Plug &p = plug[more[0]];
            // The upper three bits of both bytes are the form's number and a wish for a reset (2412).
            p = {1, uint8_t(more[1] & 3), uint8_t(more[2] & 15), more[8], half(more + 4), half(more + 6), p.events + 1};
            taken |= 1u << more[0];
            b.say("usb4 plug port=%u turned=%u use=%u vendor=%04x mode=%04x flags=%02x form=%u reset=%u\n", more[0], p.turned, p.use, p.vendor, p.mode, p.flags, more[1] >> 5, more[2] >> 5);
        } else ++strange;
    }
    bool squeeze(const uint8_t *from, uint32_t n, uint8_t (&to)[narrow + 4])
    {
        using S = x1e_batt::UcsiSession;
        const uint32_t room = n - 4;
        if (n < 4 || (room != narrow && room != wide)) { b.say("usb4 plug an answer of %u bytes\n", n); return false; }
        for (unsigned i = 0; i < 32; ++i) to[i] = from[i];                         // version, state, control, and 16 bytes of the answer
        for (unsigned i = 32; i < narrow; ++i) to[i] = 0;
        for (unsigned i = 0; i < 4; ++i) to[narrow + i] = from[room + i];
        version = half(from);
        if (version >= 0x200 && version < 0x400) { to[0] = 0x20; to[1] = 1; }      // the session asks for exactly 1.2
        if (to[5] > 16) to[5] = 16;                                                // and the answer may be longer than what is kept of it
        if (renewing && word(from + 4) & S::kDone) {
            replyCci = word(from + 4);
            replyBytes = from[5] < room - 16 ? from[5] : room - 16;
            for (unsigned i = 0; i < sizeof(reply); ++i) reply[i] = i < replyBytes ? from[16 + i] : 0;
        }
        if ((ucsi.step == S::Status || ucsi.step == S::Change) && ucsi.index < connectors && word(from + 4) & S::kDone)
            for (unsigned i = 0; i < 4; ++i) state[ucsi.index][i] = word(from + 16 + 4 * i);
        return true;
    }
    bool send(const void *data, uint32_t n) { return qcom_glink_send(&glink, channel, data, n) == QcomGlinkOk; }
    void ask()
    {
        using S = x1e_batt::UcsiSession;
        if (ucsi.step == S::Failed) return;
        if (ucsi.timedOut(true, b.now())) { ucsi.step = S::Failed; return; }
        if (ucsi.reading || ucsi.writing) return;
        S::Stage target = S::Idle;
        uint64_t control = 0;
        // Between the session's own questions, which it does not know of: the reset, and that we have seen its end. Nothing else is asked meanwhile.
        const uint64_t which = __atomic_load_n(&renewal, __ATOMIC_ACQUIRE);
        const bool told = panOn == wanted() && !waits;      // what the plugs may be used for comes first
        const bool mine = renewing || (which && told && ucsi.step == S::Idle && !ucsi.notified && !ucsi.indicated());
        if (mine) control = !renewing ? which : ucsi.cci & S::kDone ? uint64_t(S::kCommandAck) : 0;
        else control = ucsi.next(true, target);
        // Its end is looked for like that of any other question, whether it is announced or not.
        if (mine && renewing && (control || b.now() > renewBy)) {
            renewing = false;
            renews += control != 0;
            __atomic_store_n(&renewal, uint64_t(0), __ATOMIC_RELEASE);
        } else if (mine && control) { renewing = true; replyCci = replyBytes = 0; renewBy = b.now() + patience; }
        if (control) {
            question[0] = Ucsi;
            question[1] = Request;
            question[2] = UcsiWrite;
            question[5] = uint32_t(control);
            question[6] = uint32_t(control >> 32);
            if (send(question, 12 + (version >= 0x200 ? wide : narrow) + 4)) { ucsi.sent(target); ucsi.deadline = b.now() + patience; }
        } else if (ucsi.step != S::Idle || ucsi.notified || renewing) {
            const Header q{Ucsi, Request, UcsiRead};
            if (!send(&q, sizeof(q))) return;
            if (ucsi.step == S::Start || ucsi.step == S::Idle) ucsi.deadline = b.now() + patience;
            if (ucsi.step == S::Start) ucsi.step = S::Version;
            ucsi.notified = false;
            ucsi.reading = true;
        }
    }
    bool command(uint32_t what, uint32_t value)
    {
        const struct { Header head; uint32_t what, value, reserved; } q{{Pan, Request, PanCommand}, what, value, 0};
        static_assert(sizeof(q) == 24, "the message");
        if (!send(&q, sizeof(q))) return false;
        waits = b.now() + patience;
        return true;
    }
    unsigned wanted() const
    {
        const unsigned plain = __atomic_load_n(&wantsPan, __ATOMIC_ACQUIRE), own = __atomic_load_n(&panArgument, __ATOMIC_ACQUIRE);
        return own ? own : plain ? panVersion | plain << 3 : 0;
    }
    void diary()
    {
        uint8_t *room = __atomic_load_n(&logStore, __ATOMIC_ACQUIRE);
        if (!room) return;
        if (!logs) {
            const QcomGlinkClient client{[](void *, QcomGlinkChannel *, int) {}, [](void *self, QcomGlinkChannel *, const uint8_t *data, uint32_t n) { static_cast<PlugLink *>(self)->note(data, n); }};
            logs = qcom_glink_channel(&glink, "PMIC_LOGS_SOCCP_APPS", logRoom / 2, 2, room, &client, this, 0);
            if (!logs) logStore = nullptr;
            return;
        }
        if (!logs->up || b.now() < logNext) return;
        logNext = b.now() + 300000;
        if (__atomic_load_n(&tuned, __ATOMIC_ACQUIRE)) {
            const struct { Header head; uint32_t low, high, level; } q{{logOwner, Request, 0x19}, uint32_t(tuneTo), uint32_t(tuneTo >> 32), tuneLevel};
            static_assert(sizeof(q) == 24, "the message");
            if (qcom_glink_send(&glink, logs, &q, sizeof(q)) == QcomGlinkOk) __atomic_store_n(&tuned, 0u, __ATOMIC_RELEASE);
            return;
        }
        const struct { Header head; uint32_t bytes; } q{{logOwner, Request, 0x18}, logBytes};
        (void)qcom_glink_send(&glink, logs, &q, sizeof(q));
    }
    // Text up to its first zero. The oldest goes when there is no room.
    void note(const uint8_t *data, uint32_t n)
    {
        ++logAnswers;
        if (n < sizeof(Header) || word(data) != logOwner || !logText || !logSize) return;
        logCode = word(data + 8);
        if (logCode != 0x18) return;
        for (uint32_t i = sizeof(Header); i < n && data[i]; ++i) { logText[logAt % logSize] = data[i] == '\r' ? '\n' : char(data[i]); ++logAt; }
    }
    // One command at a time, for their answers do not say to which they belong.
    void pan()
    {
        if (waits && b.now() < waits) return;
        waits = 0;
        if (const unsigned want = wanted(); want && want != panOn) { if (command(PanEnable, want)) panOn = want; return; }
        for (unsigned i = 0; i < connectors; ++i)
            if (taken >> i & 1) { if (command(PanTaken, i)) taken &= ~(1u << i); return; }
    }
};
} // namespace surface_usb4
