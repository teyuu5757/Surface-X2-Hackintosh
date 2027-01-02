/* SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 * 27.3-0.3.1. The engine of the video unit: sessions that encode and decode, and the messages between them and the unit's firmware.
 *
 * This is Guoguang's X1EVpu33Engine.h (Snapdragon Hackintosh, eaa3489, clean-room, BSD-2-Clause-Patent) for the Snapdragon X2. Unchanged are the
 * mailboxes, the sessions of the encoder and its self-tests; the decoder is included as it is. Everything that knows the chip is the X2's own and
 * in other files: VideoPower.h (rails, clocks, switches) and VideoStart.h (what the unit may reach, its firmware, its start). Gone with that are the
 * steps by hand (sysctl), the path of the firmware, and the X1's registers.
 *
 * Who includes this has defined surface9::VideoBoard and surface9::videoBoard() (SurfaceVideo.cpp, tests/video/engine.cpp).
 */
#pragma once

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/clock.h>
#include <stdint.h>
#include <string.h>

#include "DecodePace.h"
#include "DeepEncoder.h"
#include "VideoPower.h"
#include "VideoRoom.h"
#include "VideoStart.h"
#include "VideoTalk.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-video/X1EVpu33Hfi.h"

namespace x1e_vpu33 {

using Board = surface9::VideoBoard;
using Power = surface9::VideoPower<Board>;
using Start = surface9::VideoStart<Board>;

// Where the encoder's buffers lie for the unit, as upstream has it. The films to decode share what is left, each by its size (VideoRoom.h).
static constexpr uint32_t kMaxSessions    = 4u;
static constexpr uint32_t kMaxDecSessions = surface9::FilmRooms::most;
static constexpr uint32_t kNonPixSlotBase = 0x81000000u; /* [0x80000000..0x80400000) UC region */
static constexpr uint32_t kNonPixSlotSpan = 0x06000000u; /* 96 MiB x 4 = 384 MiB (covers 4K AVC 84 MiB & HEVC 70 MiB) */
static constexpr uint32_t kPixSlotBase    = 0x99000000u; /* [0x99000000..0xAD000000) of the pictures: 4x80 MiB, with VPSS, which is one of them */
static constexpr uint32_t kPixSlotSpan    = 0x05000000u;
static_assert(X1E_VPU33_IOVA_WIN_BASE == 0x40000000u && X1E_VPU33_IOVA_WIN_END == 0xE0000000u);
static_assert(surface9::FilmRooms::others[0].from == Start::Table::first && surface9::FilmRooms::others[0].to <= X1E_VPU33_UC_IOVA_BASE);
static_assert(surface9::FilmRooms::pictureRooms[0].from == Start::Table::first && surface9::FilmRooms::pictureRooms[0].to <= kPixSlotBase);
static_assert(X1E_VPU33_UC_IOVA_BASE + X1E_HFI_UC_REGION_BYTES <= kNonPixSlotBase);
static_assert(kNonPixSlotBase + kMaxSessions * kNonPixSlotSpan <= surface9::FilmRooms::others[1].from);
static_assert(kPixSlotBase + kMaxSessions * kPixSlotSpan <= surface9::FilmRooms::pictureRooms[1].from);
static_assert(surface9::FilmRooms::others[1].to <= X1E_VPU33_IOVA_WIN_END && surface9::FilmRooms::pictureRooms[1].to <= X1E_VPU33_IOVA_WIN_END);

/* The unit's registers under the names that the parts below use. */
struct Unit {
    uint32_t rd32(uint32_t off) const { return surface9::videoBoard().get(Board::Video, off); }
    void wr32(uint32_t off, uint32_t v) const { surface9::videoBoard().set(Board::Video, off, v); }
};

/* Who uses a buffer. The kernel of this machine has little room for addresses: with all buffers in its heap no film was opened any more after about
 * 690 MB, however much memory was free (27.3-0.3.5, measured). So what only the unit reads and writes has no address here at all, and what the processor
 * copies to or from is mapped in the 1.5 GB that the kernel keeps for that. */
enum class Used { ByUnit, ByBoth, ByAll };     /* ByAll: the queues, which stay for good, in the kernel's heap */

/* Memory that the unit does not know, or not any more. To make it and to give it back takes the longest of all when a film begins or ends, 1 to 2 GB a
 * second (27.3-0.4.1, by the time to a film's first picture), and is nobody else's business: that is done without the unit's lock. */
struct DmaMemory {
    IOBufferMemoryDescriptor *desc = nullptr;
    uint8_t                  *va   = nullptr;
    uint32_t                  bytes = 0;

    void drop() {
        if (desc) { desc->complete(kIODirectionInOut); desc->release(); }
        *this = DmaMemory();
    }
};

struct DmaBuf {
    IOBufferMemoryDescriptor *desc  = nullptr;
    uint8_t                  *va    = nullptr;
    uint32_t                  iova  = 0;
    uint32_t                  bytes = 0;
    Start::Table             *table = nullptr;      /* where the unit finds it; from the first page on that was entered */

    /* First the unit may no longer find it, and only then somebody else gets the memory. Upstream leaves the entries until another buffer needs them. But
     * until then whatever the unit still does there would go into memory of the system. An SMMU that does not answer keeps the pages from being used. */
    void release() { leave().drop(); }
    /* The first half of it, for which the unit's lock is needed. The memory is the caller's then. */
    DmaMemory leave() {
        DmaMemory m;
        if (table) {
            for (uint32_t off = 0; off < bytes; off += 4096u) (void)table->put(iova + off, 0, false);
            if (!table->forget()) { desc = nullptr; IOLog("[video] %u KiB at %#x are lost\n", bytes >> 10, iova); }
            table = nullptr;
        }
        if (desc) { m.desc = desc; m.va = va; m.bytes = bytes; }
        desc = nullptr;
        va = nullptr;
        iova = 0;
        bytes = 0;
        return m;
    }
};

struct EncSession {
    bool     active    = false;
    bool     quarantined = false;
    bool     inFlight = false;
    bool     bwVoted  = false;
    uint32_t sessionId = 0; /* non-zero HFI session_id */
    uint32_t width     = 0;
    uint32_t height    = 0;
    uint32_t fps       = 60;
    uint32_t bitrate   = 8000000;
    uint32_t qpInit    = 28;
    uint32_t qpMin     = 18;
    uint32_t qpMax     = 44;
    uint32_t gopFrames = 120;
    bool     isHevc    = true;
    bool     deep      = false;     /* 10 bits (DeepEncoder.h) */
    bool     lent      = false;     /* its room for pictures belongs to the session before it */
    EncSession *second = nullptr;   /* whose room this one has as well */
    uint32_t framesOut = 0;
    X1EHfiEncBufSizes sz{};

    static constexpr uint32_t kNumBitstreams = 4u;

    /* Non-Pixel DMA buffers */
    DmaBuf arp{};
    DmaBuf vpss{};
    DmaBuf bin{};
    DmaBuf comv{};
    DmaBuf nonComv{};
    DmaBuf line{};
    DmaBuf bitstream[kNumBitstreams]{};

    /* Pixel DMA buffers */
    DmaBuf dpb[2]{};
    DmaBuf raw{};

    void freeBuffers() {
        if (second) { second->lent = false; second = nullptr; }
        arp.release();
        vpss.release();
        bin.release();
        comv.release();
        nonComv.release();
        line.release();
        for (uint32_t i = 0; i < kNumBitstreams; ++i)
            bitstream[i].release();
        dpb[0].release();
        dpb[1].release();
        raw.release();
    }
};

struct EngineState {
    IOLock *lock = nullptr;
    volatile int32_t  stage      = 0;   /* 0=idle, 10=fw_ready, 20=sys_init_ok, <0=err */
    volatile int32_t  lastErr    = 0;
    volatile uint32_t mvs0Mhz    = 0u;
    volatile uint32_t ctrlStatus = 0u;
    volatile uint64_t encFrames  = 0u;
    volatile uint64_t encTotalUs = 0u;
    volatile uint32_t lastEncUs  = 0u;
    volatile uint32_t lastEncSz  = 0u;
    volatile uint32_t lastPicTyp = 0u;
    volatile uint32_t selfTestOk = 0u;
    volatile uint64_t decFrames  = 0u;
    volatile uint32_t decSelfTestOk = 0u;
    volatile uint32_t sysErrCode = 0u;
    uint32_t          resetCount = 0u;
    uint32_t          consecResetFail = 0u;
    /* For the journal, since its last line: how long one had the lock at most, how often a film's memory was made, and how long that took. */
    uint64_t          heldFrom = 0u;
    uint32_t          heldMost = 0u;
    char              heldBy = '-', heldMostBy = '-';   /* o: opens a film, f: enters its memory, m: gets its pictures' memory, s: hands in, p: asks for a picture, */
                                                        /* c: copies one, d: finishes, e: ends, w: any of them again after it has waited */
    uint32_t          madeCount = 0u, madeMost = 0u;
    uint8_t           sampleHdr[24] = {};
    char              fwVersion[96] = {};
    char              detail[192]   = {};

    surface9::VideoTalk talk{};     /* for a failure */

    bool     ucMapped  = false;
    bool     sysReady  = false;
    bool     encoderGood = false;   /* until its self-test says so nobody encodes with it */
    /* A bit for each of the two built-in films whose picture was right without the processor's caches being emptied first: 3 = the unit keeps them right by
     * itself, as Linux says of this chip, and nothing is lost on it for each picture shown. */
    unsigned coherent = 0;
    uint32_t hdrId     = 1u;
    uint32_t pktId     = 1u;
    uint32_t nextSid   = 0x100u;
    uint8_t *msgScratch = nullptr; /* heap-allocated 4 KiB HFI RX buffer (keep off XNU kernel stack) */

    Unit  vpu{};
    Power power{surface9::videoBoard()};
    Start start{surface9::videoBoard()};

    /* Queue + SFR buffers */
    DmaBuf queueBuf{};
    DmaBuf sfrBuf{};
    X1EHfiQueueCtx qctx{};

    uint64_t usedUs = 0;        /* when a film last began (apiRest) */
    /* Active sessions */
    EncSession sess[kMaxSessions]{};

    /* Per-session HFI RX mailboxes (prevents dropping packets across concurrent enc/dec) */
    static constexpr uint32_t kMaxMailboxes = 1u + kMaxSessions + kMaxDecSessions;
    static constexpr uint32_t kMboxCap      = 24u;
    struct HfiMailbox {
        bool     inUse = false;
        uint32_t sid   = 0u;
        uint16_t head  = 0u;
        uint16_t tail  = 0u;
        uint16_t count = 0u;
        uint16_t lens[kMboxCap]{};
        uint8_t *ring  = nullptr;
    };
    HfiMailbox mboxes[kMaxMailboxes]{};
};

static EngineState *gVpuPtr = nullptr;

static inline EngineState *vpuState()
{
    EngineState *p = __atomic_load_n(&gVpuPtr, __ATOMIC_ACQUIRE);
    if (__builtin_expect(p != nullptr, 1)) return p;
    EngineState *n = new EngineState();
    if (n) n->lock = IOLockAlloc();
    EngineState *expected = nullptr;
    if (!__atomic_compare_exchange_n(&gVpuPtr, &expected, n, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        if (n) {
            if (n->lock) IOLockFree(n->lock);
            delete n;
        }
        return expected;
    }
    return n;
}

#define gVpu (*x1e_vpu33::vpuState())
/* Upstream raises the memory's speed for as long as somebody uses the unit. Here MM1 stays at all it can give (VideoPower::vote). */
static inline void vpuSyncBwFloor(bool &flag, bool want) { flag = want; }

static inline int32_t currentStage()
{
    EngineState *p = __atomic_load_n(&gVpuPtr, __ATOMIC_ACQUIRE);
    return p ? p->stage : 0;
}

static inline uint64_t nowUs()
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000ULL;
}

static inline void cacheCleanRange(const void *va, size_t bytes)
{
    if (!va || bytes == 0u) return;
    uintptr_t p = reinterpret_cast<uintptr_t>(va) & ~63ULL;
    uintptr_t e = reinterpret_cast<uintptr_t>(va) + bytes;
    for (; p < e; p += 64u)
        __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void cacheInvRange(const void *va, size_t bytes)
{
    uintptr_t p = reinterpret_cast<uintptr_t>(va) & ~63ULL;
    uintptr_t e = reinterpret_cast<uintptr_t>(va) + bytes;
    for (; p < e; p += 64u)
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}
static void setFail(int32_t st, int32_t err, const char *msg)
{
    gVpu.stage = -st;
    gVpu.lastErr = err;
    strlcpy(gVpu.detail, msg ? msg : "", sizeof(gVpu.detail));
    IOLog("[video] FAIL stage=%d err=%d (%s)\n", st, err, gVpu.detail);
}

/* =========================================================================
 * 1. The unit's memory
 * ========================================================================= */
/* By which streams the unit reaches it: pictures have their own (VideoRoom.h). */
enum class Side { Others, Pictures };

/* Without the lock. False: there is none. */
static bool dmaMake(DmaMemory &m, uint32_t bytes, Used used)
{
    m.drop();
    bytes = (bytes + 4095u) & ~4095u;
    bool fresh = used != Used::ByAll;
    /* Any pages will do, since the unit's table names each of them. Upstream wants up to 4 MiB in one piece. When memory is in small pieces, the kernel then
     * goes through all of it and moves pages that programs use, half a second for each buffer (27.3-0.3.4, measured: eight films stood still for good). */
    m.desc = IOBufferMemoryDescriptor::inTaskWithOptions(
        used == Used::ByUnit ? nullptr : kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) | (fresh ? static_cast<IOOptionBits>(kIOMemoryPageable) : 0u), bytes, 4096u);
    if (!m.desc && used == Used::ByBoth) { /* others have filled the 1.5 GB */
        fresh = false;
        m.desc = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, static_cast<IOOptionBits>(kIODirectionInOut), bytes, 4096u);
    }
    if (!m.desc) return false;
    if (m.desc->prepare(kIODirectionInOut) != kIOReturnSuccess) {
        m.desc->release();
        m.desc = nullptr;
        return false;
    }
    m.bytes = bytes;
    if (used != Used::ByUnit) {
        m.va = static_cast<uint8_t *>(m.desc->getBytesNoCopy());
        if (!m.va) { m.drop(); return false; }
        /* Pages that come one by one are zeros already, and the unit sees them if it sees the processor's caches (EngineState::coherent). */
        if (!fresh || gVpu.coherent != 3u) {
            memset(m.va, 0, bytes);
            cacheInvRange(m.va, bytes);
        }
    }
    /* What the unit alone uses comes from the kernel as zeros, and the unit sees the processor's caches (glymur.dtsi: dma-coherent). */
    return true;
}

/* With the lock: the unit finds M at IOVABASE from now on. What did not become the buffer's is still the caller's. */
static bool dmaEnter(DmaBuf &buf, DmaMemory &m, uint32_t iovaBase, Side side)
{
    buf.release();
    Start::Table *const table = side == Side::Pictures ? gVpu.start.pictures : gVpu.start.table;
    if (!table || !m.desc) return false;
    const uint32_t bytes = m.bytes;
    buf.desc  = m.desc;
    buf.va    = m.va;
    buf.iova  = iovaBase;
    buf.bytes = bytes;
    buf.table = table;
    m = DmaMemory();
    uint32_t off = 0;
    while (off < bytes) {
        IOByteCount segLen = 0;
        const uint64_t pa = static_cast<uint64_t>(
            buf.desc->getPhysicalSegment(off, &segLen, kIOMemoryMapperNone));
        if (!pa || segLen < 4096u) {
            buf.release();
            return false;
        }
        uint32_t mapped = 0;
        while (mapped < segLen && off < bytes) {
            if (!table->put(iovaBase + off, pa + mapped)) {
                buf.release();
                return false;
            }
            mapped += 4096u;
            off += 4096u;
        }
    }

    if (!table->forget()) { buf.release(); return false; }
    return true;
}

static bool allocAndMapDma(DmaBuf &buf, uint32_t iovaBase, uint32_t bytes, Used used, Side side)
{
    DmaMemory m;
    buf.release();
    const bool good = dmaMake(m, bytes, used) && dmaEnter(buf, m, iovaBase, side);
    m.drop();
    return good;
}

/* Does PIECES of WORK, in any order, and returns when all are done. The driver has threads for it (SurfaceVideo.cpp): a film's first picture waits for its
 * memory, up to some hundred MB in forty pieces. */
using Pieces = void (*)(void (*work)(void *context, unsigned piece), void *context, unsigned pieces);
static void oneByOne(void (*work)(void *, unsigned), void *context, unsigned pieces) { for (unsigned i = 0; i < pieces; ++i) work(context, i); }
static Pieces gPieces = oneByOne;

/* =========================================================================
 * 2. The firmware's start and the messages
 * ========================================================================= */
static int allocAndInitUcRegionLocked()
{
    if (gVpu.ucMapped) return 0;
    if (!gVpu.msgScratch) {
        gVpu.msgScratch = static_cast<uint8_t *>(IOMalloc(X1E_HFI_MAX_PKT_BYTES));
        if (!gVpu.msgScratch) { setFail(20, -12, "msgScratch alloc failed"); return -12; }
    }

    /* Map the entire 4 MiB UC Region contiguously in IOVA [0x80000000 .. 0x80400000) with zero holes */
    if (!allocAndMapDma(gVpu.queueBuf, X1E_VPU33_UC_IOVA_BASE, X1E_HFI_UC_REGION_BYTES, Used::ByAll, Side::Others)) {
        setFail(20, -12, "HFI UC region 4MiB DMA map failed");
        return -12;
    }

    const uint32_t sfrOff = X1E_HFI_TOTAL_QUEUE_BYTES;
    gVpu.qctx.base_va   = gVpu.queueBuf.va;
    gVpu.qctx.base_iova = gVpu.queueBuf.iova;
    gVpu.qctx.sfr_va    = reinterpret_cast<volatile uint32_t *>(gVpu.queueBuf.va + sfrOff);
    gVpu.qctx.sfr_iova  = gVpu.queueBuf.iova + sfrOff;
    x1e_hfi_queues_init(&gVpu.qctx);
    cacheCleanRange(gVpu.queueBuf.va, X1E_HFI_UC_REGION_BYTES);

    gVpu.ucMapped = true;
    snprintf(gVpu.detail, sizeof(gVpu.detail),
             "UC mapped 4MiB qIova=%#x sfrIova=%#x", gVpu.qctx.base_iova, gVpu.qctx.sfr_iova);
    return 0;
}

static inline void ringDoorbell()
{
    gVpu.vpu.wr32(X1E_VPU_CPU_IC_SOFTINT, X1E_VPU_SOFTINT_H2A_BIT);
}

/* Each packet of a message, for VideoTalk.h. */
static void talkLocked(const uint8_t *msg, uint32_t bytes, bool ours)
{
    X1EHfiMsgHeader hdr;
    if (bytes < sizeof(hdr)) return;
    memcpy(&hdr, msg, sizeof(hdr));
    uint32_t off = sizeof(hdr);
    for (uint32_t i = 0; i < hdr.num_packets && off + sizeof(X1EHfiPacket) <= bytes; ++i) {
        X1EHfiPacket pkt;
        memcpy(&pkt, msg + off, sizeof(pkt));
        if (pkt.size < sizeof(pkt) || pkt.size > bytes - off) break;
        gVpu.talk.said(nowUs(), hdr.session_id, pkt.type, pkt.port, ours);
        off += pkt.size;
    }
}

static int sendHfiMsgLocked(const uint8_t *msg, uint32_t bytes)
{
    if (!bytes) return -22;
    int rc = x1e_hfi_queue_push_cmd(&gVpu.qctx, msg, bytes);
    if (rc != 0) return rc;
    talkLocked(msg, bytes, true);
    ringDoorbell();
    return 0;
}

static EngineState::HfiMailbox *mboxFindOrAllocLocked(uint32_t sid, bool create)
{
    for (uint32_t i = 0; i < EngineState::kMaxMailboxes; ++i) {
        if (gVpu.mboxes[i].inUse && gVpu.mboxes[i].sid == sid)
            return &gVpu.mboxes[i];
    }
    if (!create) return nullptr;
    for (uint32_t i = 0; i < EngineState::kMaxMailboxes; ++i) {
        auto &mb = gVpu.mboxes[i];
        if (mb.inUse) continue;
        if (!mb.ring) {
            mb.ring = static_cast<uint8_t *>(
                IOMalloc(static_cast<size_t>(EngineState::kMboxCap) * X1E_HFI_MAX_PKT_BYTES));
            if (!mb.ring) return nullptr;
        }
        mb.inUse = true;
        mb.sid   = sid;
        mb.head  = 0u;
        mb.tail  = 0u;
        mb.count = 0u;
        return &mb;
    }
    return nullptr;
}

static void mboxRegisterLocked(uint32_t sid)
{
    (void)mboxFindOrAllocLocked(sid, true);
}

static void mboxUnregisterLocked(uint32_t sid)
{
    if (sid == 0u) return;
    if (auto *mb = mboxFindOrAllocLocked(sid, false)) {
        mb->inUse = false;
        mb->sid   = 0u;
        mb->head  = mb->tail = mb->count = 0u;
    }
}

static void mboxPushLocked(EngineState::HfiMailbox &mb, const uint8_t *raw, uint32_t len)
{
    if (!mb.ring || len == 0u || len > X1E_HFI_MAX_PKT_BYTES) return;
    if (mb.count >= EngineState::kMboxCap) {
        IOLog("[video] mbox overflow sid=%#x (dropping oldest)\n", mb.sid);
        mb.head = static_cast<uint16_t>((mb.head + 1u) % EngineState::kMboxCap);
        mb.count--;
    }
    memcpy(mb.ring + static_cast<size_t>(mb.tail) * X1E_HFI_MAX_PKT_BYTES, raw, len);
    mb.lens[mb.tail] = static_cast<uint16_t>(len);
    mb.tail = static_cast<uint16_t>((mb.tail + 1u) % EngineState::kMboxCap);
    mb.count++;
}

static void drainDebugQueueLocked(uint8_t *scratch)
{
    for (int iter = 0; iter < 8; ++iter) {
        const int dr = x1e_hfi_queue_pop(&gVpu.qctx, X1E_HFI_Q_DBG, scratch, X1E_HFI_MAX_PKT_BYTES);
        if (dr <= 0) break;
        static uint32_t dbgLogged = 0u;
        if (dbgLogged < 96u) {
            char dbgTxt[192];
            uint32_t j = 0u;
            const uint32_t startOff = (dr > static_cast<int>(sizeof(X1EHfiMsgHeader) + sizeof(X1EHfiPacket)))
                ? static_cast<uint32_t>(sizeof(X1EHfiMsgHeader) + sizeof(X1EHfiPacket)) : 0u;
            for (uint32_t k = startOff; k < static_cast<uint32_t>(dr) && j + 1u < sizeof(dbgTxt); ++k) {
                const uint8_t ch = scratch[k];
                if (ch >= 32u && ch < 127u) dbgTxt[j++] = static_cast<char>(ch);
                else if (j > 0u && dbgTxt[j - 1u] != ' ') dbgTxt[j++] = ' ';
            }
            dbgTxt[j] = '\0';
            if (j > 0u) {
                ++dbgLogged;
                IOLog("[video] FW_DBG(%d): %s\n", dr, dbgTxt);
            }
        }
    }
}

/* What the firmware has written about its failure (Linux, iris_hfi_queue.h: "Subsystem Failure Reason"). The next start wipes it. */
static void failureTextLocked(char *text, uint32_t room)
{
    uint32_t n = 0u;
    if (gVpu.qctx.sfr_va) {
        cacheInvRange(reinterpret_cast<void *>(const_cast<uint32_t *>(gVpu.qctx.sfr_va)), X1E_HFI_SFR_BYTES);
        const volatile uint8_t *from = reinterpret_cast<const volatile uint8_t *>(gVpu.qctx.sfr_va + 1);
        for (uint32_t k = 0u; k < 256u && n + 1u < room && from[k]; ++k)
            if (from[k] >= 32u && from[k] < 127u) text[n++] = static_cast<char>(from[k]);
    }
    text[n] = '\0';
}

/* Once for each failure, as long as it can still be read: the firmware's own words, its last messages, and whether it reached for memory that it has not. */
static void sayFailureLocked(uint32_t code)
{
    char text[240];
    if (gVpu.sysErrCode == 0u) {
        gVpu.sysErrCode = code;
        failureTextLocked(text, sizeof(text));
        IOLog("[video] failure %#x: '%s'\n", code, text[0] ? text : "-");
        drainDebugQueueLocked(gVpu.msgScratch);
        if (!gVpu.start.faults()) IOLog("[video] failure: all memory was its own\n");
        const uint64_t now = nowUs();
        for (unsigned n = 0; gVpu.talk.tell(now, n, text); ++n) IOLog("[video] before: %s\n", text);
    }
}

/* 从硬件 MSG 队列读取最多 1 条消息，按 header.session_id 路由到各 session 邮箱。
 * 返回：1=读到并路由了1条，0=队列空，-110=看门狗，<0=队列错误。 */
static int dispatchHfiOnceLocked()
{
    uint8_t *raw = gVpu.msgScratch;
    if (!raw) return -12;

    const uint32_t intr = gVpu.vpu.rd32(X1E_VPU_INTR_STATUS);
    if (intr & X1E_VPU_INTR_A2HWD) {
        gVpu.vpu.wr32(X1E_VPU_CPU_A2HSOFTINTCLR, 1u);
        IOLog("[video] WATCHDOG interrupt! intr=%#x\n", intr);
        sayFailureLocked(0xDEAD0001u);
        return -110;
    }
    if (intr & (X1E_VPU_INTR_A2H | X1E_VPU_CTRL_IDLE_MSG)) {
        gVpu.vpu.wr32(X1E_VPU_CPU_A2HSOFTINTCLR, 1u);
    }

    const int r = x1e_hfi_queue_pop(&gVpu.qctx, X1E_HFI_Q_MSG, raw, X1E_HFI_MAX_PKT_BYTES);
    if (r < 0) return r;
    if (r == 0) {
        drainDebugQueueLocked(raw);
        return 0;
    }

    const uint32_t len = static_cast<uint32_t>(r);
    talkLocked(raw, len, false);
    if (len >= sizeof(X1EHfiMsgHeader)) {
        X1EHfiMsgHeader hdr;
        memcpy(&hdr, raw, sizeof(hdr));
        /* 检查是否有系统级错误包，记录全局错误状态 */
        uint32_t off = sizeof(hdr), failure = 0u;
        for (uint32_t i = 0; i < hdr.num_packets && off + sizeof(X1EHfiPacket) <= hdr.size && hdr.size <= len; ++i) {
            X1EHfiPacket pkt;
            memcpy(&pkt, raw + off, sizeof(pkt));
            if (pkt.size < sizeof(X1EHfiPacket) || pkt.size > hdr.size - off) break;
            if ((pkt.flags & X1E_HFI_FW_FLAG_SYSTEM_ERR) ||
                (pkt.type >= X1E_HFI_SYSTEM_ERR_BEGIN && pkt.type <= X1E_HFI_SYSTEM_ERR_END)) {
                failure = pkt.type ? pkt.type : X1E_HFI_SYSTEM_ERR_BEGIN;
                IOLog("[video] SYSTEM_ERR type=%#x sid=%#x\n", pkt.type, hdr.session_id);
            }
            off += pkt.size;
        }

        if (auto *mb = mboxFindOrAllocLocked(hdr.session_id, hdr.session_id == 0u)) {
            mboxPushLocked(*mb, raw, len);
        } else {
            IOLog("[video] orphan HFI msg sid=%#x len=%u\n", hdr.session_id, len);
        }
        if (failure) sayFailureLocked(failure);         /* last: it needs RAW for itself */
    }
    return 1;
}

/* 尽量把队列里排在前面的硬件消息全部分发到各自邮箱，不阻塞。 */
static int drainHfiMsgToMailboxesLocked()
{
    for (int i = 0; i < 64; ++i) {
        int r = dispatchHfiOnceLocked();
        if (r <= 0) return r;
    }
    return 1;
}

/* 针对 targetSid 取出一条原始消息（先读该 sid 邮箱，空时拉取并路由硬件队列）。
 * 返回：>0 表示消息长度，0 表示超时无消息，<0 表示错误。 */
static int mboxPopRawLocked(uint32_t targetSid, uint8_t *outRaw, uint32_t cap, uint32_t timeoutMs)
{
    if (!outRaw || cap < X1E_HFI_MAX_PKT_BYTES) return -22;
    mboxRegisterLocked(targetSid);
    const uint64_t deadline = nowUs() + static_cast<uint64_t>(timeoutMs) * 1000ULL;
    for (;;) {
        auto *mb = mboxFindOrAllocLocked(targetSid, false);
        if (mb && mb->count > 0u) {
            const uint32_t len = mb->lens[mb->head];
            memcpy(outRaw, mb->ring + static_cast<size_t>(mb->head) * X1E_HFI_MAX_PKT_BYTES, len);
            mb->head = static_cast<uint16_t>((mb->head + 1u) % EngineState::kMboxCap);
            mb->count--;
            return static_cast<int>(len);
        }
        if (gVpu.sysErrCode != 0u) return -5;

        const int dr = dispatchHfiOnceLocked();
        if (dr < 0) return dr;
        if (dr > 0) continue;

        if (timeoutMs == 0u || nowUs() >= deadline) return 0;
        IODelay(25);
    }
}

static int pollMsgQueueLocked(X1EHfiParsedMsg &out, uint32_t targetSid, uint32_t timeoutMs)
{
    uint8_t *raw = gVpu.msgScratch;
    if (!raw) return -12;
    const uint64_t deadline = nowUs() + static_cast<uint64_t>(timeoutMs) * 1000ULL;
    for (;;) {
        const uint64_t now = nowUs();
        const uint32_t remMs = (now < deadline) ? static_cast<uint32_t>((deadline - now + 999ULL) / 1000ULL) : 0u;
        const int r = mboxPopRawLocked(targetSid, raw, X1E_HFI_MAX_PKT_BYTES, remMs);
        if (r <= 0) {
            if (gVpu.sysErrCode != 0u) {
                memset(&out, 0, sizeof(out));
                out.has_sys_err = true;
                out.sys_err_type = gVpu.sysErrCode;
                return 1;
            }
            return r;
        }
        if (x1e_hfi_parse_msg(raw, static_cast<uint32_t>(r), &out))
            return 1;
        if (nowUs() >= deadline) return 0;
    }
}

static int sendSysInitLocked()
{
    if (gVpu.sysReady) return 0;
    mboxRegisterLocked(0u);
    uint8_t pkt[512];
    uint32_t n = x1e_hfi_build_sys_init(pkt, sizeof(pkt), &gVpu.hdrId, &gVpu.pktId);
    if (sendHfiMsgLocked(pkt, n) != 0) {
        setFail(23, -5, "send SYS_INIT failed");
        return -5;
    }

    bool initDone = false;
    const uint64_t deadline = nowUs() + 1500000ULL;
    while (nowUs() < deadline) {
        X1EHfiParsedMsg pm{};
        int r = pollMsgQueueLocked(pm, 0u, 200u);
        if (r < 0) { setFail(24, r, "SYS_INIT poll err"); return r; }
        if (r == 0) continue;
        if (pm.has_sys_err) { setFail(25, static_cast<int32_t>(pm.sys_err_type), "SYS_INIT sys err"); return -5; }
        if (pm.has_sys_init) {
            if (!pm.sys_init_ok) { setFail(26, -5, "SYS_INIT fw rejected"); return -5; }
            initDone = true;
            break;
        }
    }
    if (!initDone) {
        setFail(27, -110, "SYS_INIT timeout");
        return -110;
    }

    /* Request firmware image version string */
    n = x1e_hfi_build_image_version(pkt, sizeof(pkt), &gVpu.hdrId, &gVpu.pktId);
    if (sendHfiMsgLocked(pkt, n) == 0) {
        const uint64_t vDeadline = nowUs() + 300000ULL;
        while (nowUs() < vDeadline) {
            X1EHfiParsedMsg pm{};
            if (pollMsgQueueLocked(pm, 0u, 50u) <= 0) break;
            if (pm.fw_version[0]) {
                strlcpy(gVpu.fwVersion, pm.fw_version, sizeof(gVpu.fwVersion));
                break;
            }
        }
    }

    gVpu.sysReady = true;
    gVpu.stage = 20;
    gVpu.lastErr = 0;
    strlcpy(gVpu.detail, "READY", sizeof(gVpu.detail));
    IOLog("[video] SYS_INIT OK! fw='%s' core=%uMHz\n",
          gVpu.fwVersion[0] ? gVpu.fwVersion : "(none)", gVpu.mvs0Mhz);
    return 0;
}
/* Everything up to the firmware's first answers. After a failure nothing is left on, and the next call begins again. The codec's switch stays with us
 * (no HW_CONTROL), as upstream has it. */
static int ensureReadyLocked()
{
    // Every film begins here: the supplies first, for the unit's clock is not lowered while it rests.
    gVpu.usedUs = nowUs();
    if (gVpu.power.voted && !gVpu.power.high && !gVpu.power.vote()) return -5;
    if (gVpu.sysReady) return 0;
    if (gVpu.consecResetFail >= 3u) return -5;
    Power &power = gVpu.power;
    Start &start = gVpu.start;
    if (!power.voted && !power.vote()) { setFail(4, -5, "votes for power"); return -5; }
    unsigned why = 1;
    for (const unsigned mhz : Power::rates) if (!(why = power.start(mhz))) break;
    if (why) { setFail(5, static_cast<int32_t>(why), "power and clocks"); return -5; }
    gVpu.mvs0Mhz = power.mhz;
    int rc = 0;
    if ((why = start.reach())) { setFail(8, static_cast<int32_t>(why), "SMMU"); rc = -12; }
    if (!rc) rc = allocAndInitUcRegionLocked();
    if (!rc && ((why = start.load()) || (why = start.go()))) { setFail(10, static_cast<int32_t>(why), "firmware"); rc = -5; }
    if (!rc && (why = start.boot(gVpu.qctx.base_iova, X1E_HFI_UC_REGION_BYTES, gVpu.qctx.sfr_iova + X1E_VPU_ARCH_LX))) {
        setFail(22, static_cast<int32_t>(why), "firmware does not start");
        rc = -110;
    }
    gVpu.ctrlStatus = start.status;
    if (!rc) { gVpu.stage = 10; rc = sendSysInitLocked(); }
    if (rc) {
        (void)start.faults();
        start.stop();
        (void)power.stop();
        if (gVpu.ucMapped) { x1e_hfi_queues_init(&gVpu.qctx); cacheCleanRange(gVpu.queueBuf.va, X1E_HFI_UC_REGION_BYTES); }
    }
    return rc;
}

/* =========================================================================
 * 3. Hardware HEVC/AVC Encoder Session Lifecycle & Frame Encode
 * ========================================================================= */
static int sendPropU32(uint32_t sid, uint32_t prop, uint32_t port, uint32_t pinfo, uint32_t val)
{
    uint8_t pkt[256];
    uint32_t n = x1e_hfi_build_session_prop_u32(pkt, sizeof(pkt), sid, prop, port, pinfo,
                                                val, &gVpu.hdrId, &gVpu.pktId);
    return sendHfiMsgLocked(pkt, n);
}

static int sendPropU32x2(uint32_t sid, uint32_t prop, uint32_t port, uint32_t pinfo,
                         uint32_t v0, uint32_t v1)
{
    uint8_t pkt[256];
    uint32_t n = x1e_hfi_build_session_prop_u32x2(pkt, sizeof(pkt), sid, prop, port, pinfo,
                                                  v0, v1, &gVpu.hdrId, &gVpu.pktId);
    return sendHfiMsgLocked(pkt, n);
}

static int queueInternalBufLocked(uint32_t sid, uint32_t bufType, uint32_t port,
                                  const DmaBuf &d, uint32_t index)
{
    if (bufType == X1E_HFI_BUF_COMV) {
        const int result = sendPropU32(sid, X1E_HFI_PROP_COMV_BUFFER_COUNT, X1E_HFI_PORT_BITSTREAM,
                                       X1E_HFI_PAYLOAD_U32, 4u);
        if (result) return result;
    }
    X1EHfiBuffer hb{};
    hb.type         = bufType;
    hb.index        = index;
    hb.base_address = static_cast<uint64_t>(d.iova);
    hb.buffer_size  = d.bytes;
    uint8_t pkt[256];
    uint32_t n = x1e_hfi_build_queue_buf(pkt, sizeof(pkt), sid, port, &hb, false,
                                         &gVpu.hdrId, &gVpu.pktId);
    return sendHfiMsgLocked(pkt, n);
}

static void retireSessionLocked(EncSession &session)
{
    session.active = false;
    session.quarantined = true;
    vpuSyncBwFloor(session.bwVoted, false);
    uint8_t packet[256];
    uint32_t bytes = x1e_hfi_build_session_cmd_none(packet, sizeof(packet), session.sessionId,
        X1E_HFI_CMD_CLOSE, X1E_HFI_PORT_NONE, &gVpu.hdrId, &gVpu.pktId);
    if (!sendHfiMsgLocked(packet, bytes)) {
        const uint64_t deadline = nowUs() + 300000ULL;
        while (nowUs() < deadline) {
            X1EHfiParsedMsg reply{};
            const int result = pollMsgQueueLocked(reply, session.sessionId, 20u);
            if (result < 0 || reply.has_sys_err) break;
            if (!result || reply.session_id != session.sessionId) continue;
            if (reply.has_close_done && !reply.has_session_err) {
                session.quarantined = false;
                session.inFlight = false;
                mboxUnregisterLocked(session.sessionId);
                session.freeBuffers();
                return;
            }
        }
    }
    mboxUnregisterLocked(session.sessionId);
    IOLog("[video] no CLOSE confirmation sid=%#x, keeping DMA pinned\n", session.sessionId);
}

static void dumpHfiDiagLocked(const char *tag)
{
    const volatile X1EHfiQueueTable *tbl = reinterpret_cast<const volatile X1EHfiQueueTable *>(gVpu.qctx.base_va);
    char sfrTxt[128];
    failureTextLocked(sfrTxt, sizeof(sfrTxt));
    IOLog("[video] DIAG(%s) cmd=%u/%u msg=%u/%u dbg=%u/%u ctrl=%#x pwr=%#x ist=%#x idle=%#x/%#x/%#x/%#x tzCpu=%#x cpuLpi=%#x sfr='%s'\n",
          tag,
          tbl ? tbl->q_hdr[0].read_idx : 0u, tbl ? tbl->q_hdr[0].write_idx : 0u,
          tbl ? tbl->q_hdr[1].read_idx : 0u, tbl ? tbl->q_hdr[1].write_idx : 0u,
          tbl ? tbl->q_hdr[2].read_idx : 0u, tbl ? tbl->q_hdr[2].write_idx : 0u,
          gVpu.vpu.rd32(X1E_VPU_CTRL_STATUS), gVpu.vpu.rd32(X1E_VPU_CORE_PWR_STATUS),
          gVpu.vpu.rd32(X1E_VPU_INTR_STATUS),
          gVpu.vpu.rd32(X1E_VPU_VCODEC_SS_IDLE0 + 0u), gVpu.vpu.rd32(X1E_VPU_VCODEC_SS_IDLE0 + 4u),
          gVpu.vpu.rd32(X1E_VPU_VCODEC_SS_IDLE0 + 8u), gVpu.vpu.rd32(X1E_VPU_VCODEC_SS_IDLE0 + 12u),
          gVpu.vpu.rd32(X1E_VPU_TZ_CPU_STATUS), gVpu.vpu.rd32(X1E_VPU_CPU_NOC_LPI_ST),
          sfrTxt[0] ? sfrTxt : "-");
    (void)gVpu.start.faults();
}

static int resetVpuHardwareLocked(bool force);

__attribute__((noinline)) static int openSessionLocked(uint32_t width, uint32_t height, uint32_t fps,
                             uint32_t bitrate, uint32_t qpInit, uint32_t qpMin,
                             uint32_t qpMax, uint32_t gopFrames, bool isHevc,
                             uint32_t &outSlot, uint32_t how_ = 0u)
{
    const surface9::DeepEncoder how{how_};
    if (width < 128u || width > 4096u || height < 128u || height > 2176u ||
        ((width | height) & 1u) || !how.known() || (how.deep() && !isHevc)) return -22;
    int rc = ensureReadyLocked();
    if (rc != 0) return rc;
    if (gVpu.sysErrCode != 0u) {
        if (gVpu.consecResetFail >= 3u || resetVpuHardwareLocked(false) != 0)
            return -5;
    }

    X1EHfiEncBufSizes sizes{};
    x1e_hfi_calc_enc_buf_sizes(width, height, isHevc, X1E_VPU33_NUM_VPP_PIPE, &sizes);
    if (how.deep()) surface9::DeepEncoder::sizes(width, height, X1E_VPU33_NUM_VPP_PIPE, sizes);
    /* 4K with 10 bits has 92 MB of pictures: two rooms, one behind the other. */
    const uint64_t pictures = static_cast<uint64_t>(sizes.dpb_bytes) + sizes.raw_bytes + sizes.vpss_bytes;
    const uint32_t rooms = pictures > kPixSlotSpan ? 2u : 1u;
    const auto unused = [](const EncSession &e) { return !e.active && !e.quarantined && !e.lent; };
    uint32_t slot = kMaxSessions;
    for (uint32_t i = 0; i + rooms <= kMaxSessions; ++i) {
        if (unused(gVpu.sess[i]) && unused(gVpu.sess[i + rooms - 1u])) { slot = i; break; }
    }
    if (slot >= kMaxSessions) return -28;

    EncSession &s = gVpu.sess[slot];
    s.freeBuffers();
    s.width     = width;
    s.height    = height;
    s.fps       = (fps >= 1u && fps <= 120u) ? fps : 60u;
    s.bitrate   = (bitrate >= 256000u) ? bitrate : 8000000u;
    s.qpInit    = (qpInit >= 10u && qpInit <= 51u) ? qpInit : 28u;
    s.qpMin     = (qpMin >= 1u && qpMin <= 51u) ? qpMin : 16u;
    s.qpMax     = (qpMax >= s.qpMin && qpMax <= 51u) ? qpMax : 46u;
    s.gopFrames = (gopFrames >= 1u) ? gopFrames : 120u;
    s.isHevc    = isHevc;
    s.deep      = how.deep();
    s.framesOut = 0u;
    s.sessionId = gVpu.nextSid++;
    if (gVpu.nextSid == 0u) gVpu.nextSid = 0x100u;

    s.sz = sizes;
    if (static_cast<uint64_t>(s.sz.arp_bytes) + s.sz.bin_bytes + s.sz.comv_bytes +
        s.sz.non_comv_bytes + s.sz.line_bytes +
        static_cast<uint64_t>(EncSession::kNumBitstreams) * s.sz.bitstream_bytes > kNonPixSlotSpan ||
        pictures > static_cast<uint64_t>(rooms) * kPixSlotSpan) return -28;
    if (rooms == 2u) { s.second = &gVpu.sess[slot + 1u]; s.second->lent = true; }

    /* Allocate & map Non-Pixel buffers within this slot's 112 MiB Non-Pixel window */
    uint32_t npCur = kNonPixSlotBase + slot * kNonPixSlotSpan;
    auto mapNp = [&](DmaBuf &b, uint32_t sz, Used used = Used::ByUnit) -> bool {
        if (!allocAndMapDma(b, npCur, sz, used, Side::Others)) return false;
        npCur += (sz + 4095u) & ~4095u;
        return true;
    };
    if (!mapNp(s.arp,       s.sz.arp_bytes) ||
        !mapNp(s.bin,       s.sz.bin_bytes) ||
        !mapNp(s.comv,      s.sz.comv_bytes) ||
        !mapNp(s.nonComv,   s.sz.non_comv_bytes) ||
        !mapNp(s.line,      s.sz.line_bytes)) {
        s.freeBuffers();
        return -12;
    }
    for (uint32_t i = 0; i < EncSession::kNumBitstreams; ++i) {
        if (!mapNp(s.bitstream[i], s.sz.bitstream_bytes, Used::ByBoth)) {
            s.freeBuffers();
            return -12;
        }
    }

    uint32_t pxCur = kPixSlotBase + slot * kPixSlotSpan;
    auto mapPx = [&](DmaBuf &b, uint32_t sz, Used used) -> bool {
        if (!allocAndMapDma(b, pxCur, sz, used, Side::Pictures)) return false;
        pxCur += (sz + 4095u) & ~4095u;
        return true;
    };
    if (!mapPx(s.dpb[0], s.sz.dpb_bytes, Used::ByUnit) ||
        (s.sz.vpss_bytes > 0u && !mapPx(s.vpss, s.sz.vpss_bytes, Used::ByUnit)) ||
        !mapPx(s.raw,    s.sz.raw_bytes, Used::ByBoth)) {
        s.freeBuffers();
        return -12;
    }

    /* 1. HFI_CMD_OPEN */
    mboxRegisterLocked(s.sessionId);
    uint8_t pkt[256];
    uint32_t n = x1e_hfi_build_session_open(pkt, sizeof(pkt), s.sessionId,
                                            isHevc ? X1E_HFI_CODEC_ENC_HEVC : X1E_HFI_CODEC_ENC_AVC,
                                            &gVpu.hdrId, &gVpu.pktId);
    if (sendHfiMsgLocked(pkt, n) != 0) { mboxUnregisterLocked(s.sessionId); s.freeBuffers(); return -5; }

    bool opened = false;
    const uint64_t openDl = nowUs() + 500000ULL;
    while (nowUs() < openDl) {
        X1EHfiParsedMsg pm{};
        int r = pollMsgQueueLocked(pm, s.sessionId, 100u);
        if (r < 0 || pm.has_sys_err) break;
        if (r == 0) continue;
        if (pm.session_id == s.sessionId && pm.has_session_err) break;
        if (pm.session_id == s.sessionId && pm.has_open_done) {
            opened = pm.open_ok;
            break;
        }
    }
    if (!opened) {
        IOLog("[video] HFI_CMD_OPEN failed sid=%#x\n", s.sessionId);
        mboxUnregisterLocked(s.sessionId);
        s.freeBuffers();
        return -5;
    }

    /* 2. Set CODEC & helper lambdas matching VPU33 iris_venc streamon order */
    const uint32_t lcu = isHevc ? 32u : 16u;
    const uint32_t codedW = (width + lcu - 1u) & ~(lcu - 1u);
    const uint32_t codedH = (height + lcu - 1u) & ~(lcu - 1u);
    const uint32_t rawRes = (width << 16) | height;
    const uint32_t bsRes  = (codedW << 16) | codedH;
    const uint32_t strideY = s.sz.stride_y / (s.deep ? 2u : 1u);       /* in samples */
    const uint32_t scanY   = s.sz.scanline_y;

    auto property = [&](uint32_t key, uint32_t port, uint32_t type, uint32_t value) {
        if (!rc) rc = sendPropU32(s.sessionId, key, port, type, value);
    };
    auto pair = [&](uint32_t key, uint32_t port, uint32_t type, uint32_t first, uint32_t second) {
        if (!rc) rc = sendPropU32x2(s.sessionId, key, port, type, first, second);
    };
    auto queue = [&](uint32_t type, uint32_t port, const DmaBuf &buffer, uint32_t index) {
        if (!rc) rc = queueInternalBufLocked(s.sessionId, type, port, buffer, index);
    };
    auto sendCapabilities = [&]() {
        const bool isUhd = (width > 1920u || height > 1088u);
        property(X1E_HFI_PROP_PROFILE, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_U32_ENUM, isHevc ? (s.deep ? 2u : 0u) : 4u); /* HEVC Main=0, Main 10=2, H264 High=4 */
        property(X1E_HFI_PROP_LEVEL, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_U32_ENUM, isHevc ? (isUhd ? 10u : 8u) : (isUhd ? 15u : 14u)); /* HEVC L6.0=10 / L5.1=8; H264 L5.1=15 / L5.0=14 */
        property(X1E_HFI_PROP_BUFFER_HOST_MAX_COUNT, X1E_HFI_PORT_RAW,
                 X1E_HFI_PAYLOAD_U32, 64u);
        property(X1E_HFI_PROP_BUFFER_HOST_MAX_COUNT, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_U32, 64u);
        property(X1E_HFI_PROP_STAGE, X1E_HFI_PORT_NONE,
                 X1E_HFI_PAYLOAD_U32, 1u); /* STAGE_1 (CBR_CFR, zero lookahead) */
        property(X1E_HFI_PROP_SEQ_HEADER_MODE, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_U32_ENUM, X1E_HFI_SEQ_HDR_JOINED_1ST);
        property(X1E_HFI_PROP_TOTAL_BITRATE, X1E_HFI_PORT_RAW,
                 X1E_HFI_PAYLOAD_U32, s.bitrate);
        property(X1E_HFI_PROP_RATE_CONTROL, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_U32_ENUM, X1E_HFI_RC_CBR_CFR);
        property(X1E_HFI_PROP_TOTAL_PEAK_BITRATE, X1E_HFI_PORT_RAW,
                 X1E_HFI_PAYLOAD_U32, s.bitrate + (s.bitrate / 2u));
        property(X1E_HFI_PROP_MAX_GOP_FRAMES, X1E_HFI_PORT_RAW,
                 X1E_HFI_PAYLOAD_U32, s.gopFrames);
        if (!isHevc) {
            property(X1E_HFI_PROP_CABAC_SESSION, X1E_HFI_PORT_BITSTREAM,
                     X1E_HFI_PAYLOAD_U32, 1u);
        }
        property(X1E_HFI_PROP_DEBLOCKING_MODE, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_32_PACKED, 0x00060600u);
        property(X1E_HFI_PROP_FLIP, X1E_HFI_PORT_RAW,
                 X1E_HFI_PAYLOAD_U32_ENUM, 0u);
        property(X1E_HFI_PROP_IR_RANDOM_PERIOD, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_U32, 0u);
        property(X1E_HFI_PROP_MAX_B_FRAMES, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_U32, 0u);
        property(X1E_HFI_PROP_REQUEST_SYNC_FRAME, X1E_HFI_PORT_RAW,
                 X1E_HFI_PAYLOAD_U32_ENUM, X1E_HFI_SYNC_REQ_WITHOUT_SEQ_HDR);
        property(X1E_HFI_PROP_TIME_DELTA_BASED_RC, X1E_HFI_PORT_BITSTREAM,
                 X1E_HFI_PAYLOAD_U32, 0u);
    };
    auto waitStartPort = [&](uint32_t port, const char *label) -> bool {
        bool started = false, sessErr = false;
        uint32_t errCode = 0;
        const uint64_t dl = nowUs() + 500000ULL;
        while (nowUs() < dl && !started) {
            X1EHfiParsedMsg pm{};
            int r = pollMsgQueueLocked(pm, s.sessionId, 100u);
            if (r < 0 || pm.has_sys_err) break;
            if (r == 0) continue;
            if (pm.session_id != s.sessionId) continue;
            if (pm.has_session_err) { sessErr = true; errCode = pm.session_err_type; break; }
            if (pm.started_ports & port) started = true;
        }
        if (sessErr || !started) {
            IOLog("[video] START(%s) failed sid=%#x started=%u err=%#x\n",
                  label, s.sessionId, started ? 1u : 0u, errCode);
            return false;
        }
        return true;
    };

    property(X1E_HFI_PROP_CODEC, X1E_HFI_PORT_NONE,
             X1E_HFI_PAYLOAD_U32_ENUM, isHevc ? X1E_HFI_CODEC_ENC_HEVC : X1E_HFI_CODEC_ENC_AVC);

    /* Phase 1: RAW port config -> capabilities -> ARP (+ optional VPSS) -> START(RAW) */
    property(X1E_HFI_PROP_COLOR_FORMAT, X1E_HFI_PORT_RAW,
             X1E_HFI_PAYLOAD_U32_ENUM, s.deep ? X1E_HFI_COLOR_FMT_P010 : X1E_HFI_COLOR_FMT_NV12);
    property(X1E_HFI_PROP_RAW_RESOLUTION, X1E_HFI_PORT_RAW,
             X1E_HFI_PAYLOAD_32_PACKED, rawRes);
    pair(X1E_HFI_PROP_CROP_OFFSETS, X1E_HFI_PORT_RAW,
         X1E_HFI_PAYLOAD_64_PACKED, 0u, 0u);
    pair(X1E_HFI_PROP_LINEAR_STRIDE_SCANLINE, X1E_HFI_PORT_RAW,
         X1E_HFI_PAYLOAD_64_PACKED,
         (strideY << 16) | scanY, (strideY << 16) | (scanY / 2u));
    property(X1E_HFI_PROP_SIGNAL_COLOR_INFO, X1E_HFI_PORT_RAW,
             X1E_HFI_PAYLOAD_32_PACKED, s.deep ? x1e_hfi_pack_color_info(how.matrix(), how.transfer(), how.primaries(), how.full())
                                               : 0x34000003u); /* limited-range unspecified */
    sendCapabilities();

    queue(X1E_HFI_BUF_ARP, X1E_HFI_PORT_NONE, s.arp, 0u);
    if (s.sz.vpss_bytes > 0u) {
        queue(X1E_HFI_BUF_VPSS, X1E_HFI_PORT_RAW, s.vpss, 0u);
    }
    n = x1e_hfi_build_session_cmd_none(pkt, sizeof(pkt), s.sessionId, X1E_HFI_CMD_START,
                                       X1E_HFI_PORT_RAW, &gVpu.hdrId, &gVpu.pktId);
    if (!rc) rc = sendHfiMsgLocked(pkt, n);
    if (rc || !waitStartPort(X1E_HFI_PORT_RAW, "RAW")) {
        retireSessionLocked(s);
        return rc ? rc : -5;
    }

    /* Phase 2: BITSTREAM port config -> capabilities -> internal buffers -> START(BITSTREAM) */
    property(X1E_HFI_PROP_BITSTREAM_RESOLUTION, X1E_HFI_PORT_BITSTREAM,
             X1E_HFI_PAYLOAD_32_PACKED, bsRes);
    pair(X1E_HFI_PROP_CROP_OFFSETS, X1E_HFI_PORT_BITSTREAM,
         X1E_HFI_PAYLOAD_64_PACKED, 0u,
         ((codedW - width) << 16) | (codedH - height));
    property(X1E_HFI_PROP_FRAME_RATE, X1E_HFI_PORT_BITSTREAM,
             X1E_HFI_PAYLOAD_Q16, s.fps << 16);
    sendCapabilities();

    queue(X1E_HFI_BUF_BIN,      X1E_HFI_PORT_BITSTREAM, s.bin,     0u);
    queue(X1E_HFI_BUF_COMV,     X1E_HFI_PORT_BITSTREAM, s.comv,    0u);
    queue(X1E_HFI_BUF_NON_COMV, X1E_HFI_PORT_BITSTREAM, s.nonComv, 0u);
    queue(X1E_HFI_BUF_LINE,     X1E_HFI_PORT_BITSTREAM, s.line,    0u);
    queue(X1E_HFI_BUF_DPB,      X1E_HFI_PORT_BITSTREAM, s.dpb[0],  0u);

    n = x1e_hfi_build_session_cmd_none(pkt, sizeof(pkt), s.sessionId, X1E_HFI_CMD_START,
                                       X1E_HFI_PORT_BITSTREAM, &gVpu.hdrId, &gVpu.pktId);
    if (!rc) rc = sendHfiMsgLocked(pkt, n);
    if (rc || !waitStartPort(X1E_HFI_PORT_BITSTREAM, "BS")) {
        retireSessionLocked(s);
        return rc ? rc : -5;
    }

    /* Pre-queue 4 BITSTREAM output buffers after START(BITSTREAM) to satisfy FW output credits */
    for (uint32_t i = 0; i < EncSession::kNumBitstreams; ++i) {
        X1EHfiBuffer bsBuf{};
        bsBuf.type         = X1E_HFI_BUF_BITSTREAM;
        bsBuf.index        = i;
        bsBuf.base_address = static_cast<uint64_t>(s.bitstream[i].iova);
        bsBuf.buffer_size  = s.bitstream[i].bytes;
        n = x1e_hfi_build_queue_buf(pkt, sizeof(pkt), s.sessionId, X1E_HFI_PORT_BITSTREAM,
                                    &bsBuf, false, &gVpu.hdrId, &gVpu.pktId);
        if (sendHfiMsgLocked(pkt, n) != 0) {
            retireSessionLocked(s);
            return -5;
        }
    }

    s.active = true;
    vpuSyncBwFloor(s.bwVoted, true);
    outSlot = slot;
    IOLog("[video] Session opened slot=%u sid=%#x %ux%u %s %ufps br=%u qp=%u[%u..%u]\n",
          slot, s.sessionId, width, height, isHevc ? "HEVC" : "AVC",
          s.fps, s.bitrate, s.qpInit, s.qpMin, s.qpMax);
    return 0;
}

static void closeSessionLocked(uint32_t slot)
{
    if (slot >= kMaxSessions || !gVpu.sess[slot].active) return;
    EncSession &s = gVpu.sess[slot];
    auto waitStopPort = [&](uint32_t port, const char *label) {
        uint8_t pkt[256];
        uint32_t n = x1e_hfi_build_session_cmd_none(pkt, sizeof(pkt), s.sessionId, X1E_HFI_CMD_STOP,
                                                    port, &gVpu.hdrId, &gVpu.pktId);
        if (sendHfiMsgLocked(pkt, n) != 0) return;
        const uint64_t dl = nowUs() + 300000ULL;
        while (nowUs() < dl) {
            X1EHfiParsedMsg pm{};
            int r = pollMsgQueueLocked(pm, s.sessionId, 20u);
            if (r < 0 || pm.has_sys_err) break;
            if (r == 0 || pm.session_id != s.sessionId) continue;
            if (pm.has_stop_done && pm.stop_port == port) return;
        }
        IOLog("[video] no STOP(%s) ACK sid=%#x\n", label, s.sessionId);
    };
    waitStopPort(X1E_HFI_PORT_BITSTREAM, "BS");
    waitStopPort(X1E_HFI_PORT_RAW, "RAW");
    retireSessionLocked(s);
    if (s.quarantined) return;
    IOLog("[video] Session closed slot=%u sid=%#x frames=%u\n", slot, s.sessionId, s.framesOut);
}

/* Encode one NV12 frame already copied (or copied here) into slot's RAW buffer.
 * If ySrc != nullptr, copies Y + UV into slot.raw with 128B stride / 32-line alignment.
 */
static int encodeFrameLocked(uint32_t slot, const uint8_t *ySrc, uint32_t yStride,
                             const uint8_t *uvSrc, uint32_t uvStride,
                             uint64_t ptsNs, bool forceIdr,
                             uint8_t *outBuf, uint32_t outCap,
                             uint32_t &outBytes, uint32_t &outPicType, uint32_t &outUs)
{
    outBytes = 0;
    outPicType = 0;
    outUs = 0;
    if (slot >= kMaxSessions || !gVpu.sess[slot].active || !gVpu.sysReady)
        return -22;

    EncSession &s = gVpu.sess[slot];
    const uint64_t t0 = nowUs();
    if (s.inFlight) return -16;
    const uint32_t rowBytes = s.width * (s.deep ? 2u : 1u);
    if (!!ySrc != !!uvSrc || (ySrc && (yStride < rowBytes || uvStride < rowBytes))) return -22;

    if (ySrc && uvSrc) {
        const uint32_t dstStride = s.sz.stride_y;
        const uint32_t dstScan   = s.sz.scanline_y;
        uint8_t *dstY  = s.raw.va;
        uint8_t *dstUv = s.raw.va + static_cast<size_t>(dstStride) * dstScan;
        if (yStride == dstStride) {
            memcpy(dstY, ySrc, static_cast<size_t>(dstStride) * s.height);
        } else {
            for (uint32_t row = 0; row < s.height; ++row)
                memcpy(dstY + static_cast<size_t>(row) * dstStride,
                       ySrc + static_cast<size_t>(row) * yStride, rowBytes);
        }
        const uint32_t uvH = s.height / 2u;
        if (uvStride == dstStride) {
            memcpy(dstUv, uvSrc, static_cast<size_t>(dstStride) * uvH);
        } else {
            for (uint32_t row = 0; row < uvH; ++row)
                memcpy(dstUv + static_cast<size_t>(row) * dstStride,
                       uvSrc + static_cast<size_t>(row) * uvStride, rowBytes);
        }
    }

    if (forceIdr && s.framesOut > 0u) {
        const int result = sendPropU32(s.sessionId, X1E_HFI_PROP_REQUEST_SYNC_FRAME,
                          X1E_HFI_PORT_RAW, X1E_HFI_PAYLOAD_U32_ENUM,
                          X1E_HFI_SYNC_REQ_WITHOUT_SEQ_HDR);
        if (result) return result;
    }

    /* Queue RAW input buffer (4 BITSTREAM buffers remain pre-queued) */
    uint8_t pkt[256];
    uint32_t n = 0;

    s.inFlight = true;
    cacheCleanRange(s.raw.va, s.raw.bytes);
    X1EHfiBuffer rawBuf{};
    rawBuf.type         = X1E_HFI_BUF_RAW;
    rawBuf.index        = 0u;
    rawBuf.base_address = static_cast<uint64_t>(s.raw.iova);
    rawBuf.buffer_size  = s.raw.bytes;
    rawBuf.data_size    = s.sz.raw_bytes;
    rawBuf.timestamp    = ptsNs;
    n = x1e_hfi_build_queue_buf(pkt, sizeof(pkt), s.sessionId, X1E_HFI_PORT_RAW,
                                &rawBuf, false, &gVpu.hdrId, &gVpu.pktId);
    if (sendHfiMsgLocked(pkt, n) != 0) return -5;

    /* Wait for both RAW done and BITSTREAM done (max 1000 ms safety timeout) */
    bool rawDone = false, bsDone = false;
    uint32_t bsIdx = 0, dataOff = 0, dataSz = 0, picType = 0;
    const uint64_t dl = nowUs() + 1000000ULL;
    while (nowUs() < dl && !(rawDone && bsDone)) {
        X1EHfiParsedMsg pm{};
        int r = pollMsgQueueLocked(pm, s.sessionId, 50u);
        if (r < 0) return r;
        if (r == 0) continue;
        if (pm.has_sys_err) {
            IOLog("[video] SYS ERR %#x during encode\n", pm.sys_err_type);
            return -5;
        }
        if (pm.session_id != s.sessionId) continue;
        if (pm.has_session_err) {
            IOLog("[video] SESSION ERR %#x sid=%#x during encode\n", pm.session_err_type, s.sessionId);
            return -5;
        }
        if (pm.picture_type) picType = pm.picture_type;
        if (pm.has_raw_done && pm.raw.index == 0u && pm.raw.base_address == s.raw.iova)
            rawDone = true;
        if (pm.has_buf_done && pm.buf.index < EncSession::kNumBitstreams &&
            pm.buf.base_address == s.bitstream[pm.buf.index].iova) {
            bsDone  = true;
            bsIdx   = pm.buf.index;
            dataOff = pm.buf.data_offset;
            dataSz  = pm.buf.data_size;
        }
    }

    const uint64_t elapsedUs = nowUs() - t0;
    outUs = static_cast<uint32_t>(elapsedUs);
    if (!rawDone || !bsDone || !dataSz ||
        dataOff > s.bitstream[bsIdx].bytes || dataSz > s.bitstream[bsIdx].bytes - dataOff) {
        IOLog("[video] Encode timeout/invalid sid=%#x rawDone=%u bsDone=%u idx=%u sz=%u off=%u us=%u\n",
              s.sessionId, rawDone ? 1u : 0u, bsDone ? 1u : 0u, bsIdx, dataSz, dataOff, outUs);
        dumpHfiDiagLocked("encode-timeout");
        return -110;
    }

    s.inFlight = false;
    cacheInvRange(s.bitstream[bsIdx].va + dataOff, dataSz);
    if (outBuf && outCap >= dataSz) {
        memcpy(outBuf, s.bitstream[bsIdx].va + dataOff, dataSz);
    } else if (outBuf) {
        return -28; /* output buffer too small */
    }

    outBytes   = dataSz;
    outPicType = picType;
    s.framesOut++;
    __atomic_add_fetch(&gVpu.encFrames, 1ULL, __ATOMIC_RELAXED);
    __atomic_add_fetch(&gVpu.encTotalUs, elapsedUs, __ATOMIC_RELAXED);
    gVpu.lastEncUs  = outUs;
    gVpu.lastEncSz  = dataSz;
    gVpu.lastPicTyp = picType;
    if (s.framesOut == 1u) {
        const uint32_t cpy = dataSz < sizeof(gVpu.sampleHdr) ? dataSz : static_cast<uint32_t>(sizeof(gVpu.sampleHdr));
        memcpy(gVpu.sampleHdr, s.bitstream[bsIdx].va + dataOff, cpy);
    }

    /* Immediately replenish completed BITSTREAM buffer credit back to PORT_BITSTREAM */
    X1EHfiBuffer bsBuf{};
    bsBuf.type         = X1E_HFI_BUF_BITSTREAM;
    bsBuf.index        = bsIdx;
    bsBuf.base_address = static_cast<uint64_t>(s.bitstream[bsIdx].iova);
    bsBuf.buffer_size  = s.bitstream[bsIdx].bytes;
    n = x1e_hfi_build_queue_buf(pkt, sizeof(pkt), s.sessionId, X1E_HFI_PORT_BITSTREAM,
                                &bsBuf, false, &gVpu.hdrId, &gVpu.pktId);
    if (sendHfiMsgLocked(pkt, n) != 0) return -5;
    return 0;
}

static int runSelfTest3840x544Locked()
{
    uint32_t slot = 0;
    int rc = openSessionLocked(3840u, 544u, 60u, 8000000u, 28u, 18u, 44u, 60u, true, slot);
    if (rc != 0) {
        setFail(30, rc, "selftest openSession failed");
        return rc;
    }

    EncSession &s = gVpu.sess[slot];
    const uint32_t stride = s.sz.stride_y;
    const uint32_t scan   = s.sz.scanline_y;
    uint64_t sumUs = 0, minUs = ~0ULL, maxUs = 0;
    uint32_t okCnt = 0, idrSz = 0, pSzSum = 0, pCnt = 0;

    for (uint32_t f = 0; f < 20u; ++f) {
        /* Synthesize a fast moving pattern directly in s.raw.va */
        uint8_t *yDst  = s.raw.va;
        uint8_t *uvDst = s.raw.va + static_cast<size_t>(stride) * scan;
        const uint32_t band = (f * 24u) % 512u;
        memset(yDst, static_cast<int>(40u + (f * 3u) % 120u), static_cast<size_t>(stride) * 544u);
        memset(yDst + static_cast<size_t>(band) * stride, 220, static_cast<size_t>(stride) * 32u);
        memset(uvDst, static_cast<int>(100u + (f * 5u) % 80u), static_cast<size_t>(stride) * 272u);

        uint32_t outSz = 0, picTyp = 0, encUs = 0;
        rc = encodeFrameLocked(slot, nullptr, 0, nullptr, 0,
                               static_cast<uint64_t>(f) * 16666667ULL,
                               (f == 0u), nullptr, 0, outSz, picTyp, encUs);
        if (rc != 0) {
            IOLog("[video] selftest frame %u failed rc=%d\n", f, rc);
            break;
        }
        okCnt++;
        sumUs += encUs;
        if (encUs < minUs) minUs = encUs;
        if (encUs > maxUs) maxUs = encUs;
        if (f == 0u) idrSz = outSz;
        else { pSzSum += outSz; pCnt++; }
    }

    closeSessionLocked(slot);

    const uint32_t avgUs = okCnt ? static_cast<uint32_t>(sumUs / okCnt) : 0u;
    const uint32_t pAvg  = pCnt ? (pSzSum / pCnt) : 0u;
    gVpu.selfTestOk = (okCnt == 20u) ? 1u : 0u;
    snprintf(gVpu.detail, sizeof(gVpu.detail),
             "selftest %u/20 avg=%uus(%u.%02ums) min=%lluus max=%lluus idr=%uB pAvg=%uB hdr=%02x%02x%02x%02x%02x%02x",
             okCnt, avgUs, avgUs / 1000u, (avgUs % 1000u) / 10u,
             (unsigned long long)(okCnt ? minUs : 0ULL),
             (unsigned long long)maxUs, idrSz, pAvg,
             gVpu.sampleHdr[0], gVpu.sampleHdr[1], gVpu.sampleHdr[2],
             gVpu.sampleHdr[3], gVpu.sampleHdr[4], gVpu.sampleHdr[5]);
    IOLog("[video] %s\n", gVpu.detail);
    return (okCnt == 20u) ? 0 : -5;
}

static int runSelfTestAvc1080Locked()
{
    uint32_t slot = 0;
    int rc = openSessionLocked(1920u, 1080u, 60u, 8000000u, 28u, 18u, 44u, 60u, false, slot);
    if (rc != 0) {
        setFail(31, rc, "avc selftest openSession failed");
        return rc;
    }

    EncSession &s = gVpu.sess[slot];
    const uint32_t stride = s.sz.stride_y;
    const uint32_t scan   = s.sz.scanline_y;
    uint64_t sumUs = 0;
    uint32_t okCnt = 0, idrSz = 0;
    for (uint32_t f = 0; f < 10u; ++f) {
        uint8_t *yDst  = s.raw.va;
        uint8_t *uvDst = s.raw.va + static_cast<size_t>(stride) * scan;
        memset(yDst, static_cast<int>(48u + f * 8u), static_cast<size_t>(stride) * 1080u);
        memset(uvDst, 128, static_cast<size_t>(stride) * 540u);
        uint32_t outSz = 0, picTyp = 0, encUs = 0;
        rc = encodeFrameLocked(slot, nullptr, 0, nullptr, 0,
                               static_cast<uint64_t>(f) * 16666667ULL,
                               (f == 0u), nullptr, 0, outSz, picTyp, encUs);
        if (rc != 0) break;
        okCnt++;
        sumUs += encUs;
        if (f == 0u) idrSz = outSz;
    }
    closeSessionLocked(slot);
    const uint32_t avgUs = okCnt ? static_cast<uint32_t>(sumUs / okCnt) : 0u;
    snprintf(gVpu.detail, sizeof(gVpu.detail),
             "avc1080 %u/10 avg=%uus idr=%uB", okCnt, avgUs, idrSz);
    IOLog("[video] %s\n", gVpu.detail);
    return (okCnt == 10u) ? 0 : -5;
}

/* Whether the unit encodes 10 bits: tried once, when the first program asks. Ten small pictures; what comes out begins with the parameters of Main 10. */
__attribute__((noinline)) static bool deepGoodLocked()
{
    static uint32_t tried;                      /* 1 good, 2 not */
    if (tried) return tried == 1u;
    uint32_t slot = 0, good = 0;
    int rc = openSessionLocked(1280u, 720u, 30u, 4000000u, 28u, 18u, 44u, 30u, true, slot, 10u);
    if (!rc) {
        EncSession &s = gVpu.sess[slot];
        for (uint32_t f = 0; f < 10u && !rc; ++f) {
            auto *v = reinterpret_cast<uint16_t *>(s.raw.va);
            const size_t all = static_cast<size_t>(s.sz.raw_bytes) / 2u, luma = static_cast<size_t>(s.sz.stride_y) / 2u * s.sz.scanline_y;
            for (size_t i = 0; i < all; ++i) v[i] = static_cast<uint16_t>((i < luma ? 64u + ((i >> 3) + f * 16u) % 876u : 512u) << 6);
            uint32_t bytes = 0, type = 0, us = 0;
            rc = encodeFrameLocked(slot, nullptr, 0, nullptr, 0, static_cast<uint64_t>(f) * 33333333ULL, f == 0u, nullptr, 0, bytes, type, us);
            if (!rc && bytes > 8u) ++good;
        }
        closeSessionLocked(slot);
    }
    tried = good == 10u ? 1u : 2u;
    IOLog("[video] ten bits: %u of 10 pictures rc=%d hdr=%02x%02x%02x%02x%02x%02x\n", good, rc, gVpu.sampleHdr[0], gVpu.sampleHdr[1], gVpu.sampleHdr[2],
          gVpu.sampleHdr[3], gVpu.sampleHdr[4], gVpu.sampleHdr[5]);
    return tried == 1u;
}

static inline void initLock()
{
    if (!gVpu.lock) gVpu.lock = IOLockAlloc();
}
static uint32_t gWaiting;                       /* how many wait for the lock */
static inline void takeUnit(char who)
{
    initLock();
    __atomic_add_fetch(&gWaiting, 1u, __ATOMIC_RELAXED);
    IOLockLock(gVpu.lock);
    __atomic_sub_fetch(&gWaiting, 1u, __ATOMIC_RELAXED);
    gVpu.heldFrom = nowUs();
    gVpu.heldBy = who;
}
/* For somebody who takes the lock many times in a row: it is his again at once, for he runs, and those who wait have to be woken first. Without the lock. */
static inline void letOthers() { for (unsigned i = 0; i < 100u && __atomic_load_n(&gWaiting, __ATOMIC_RELAXED); ++i) IODelay(5u); }
static inline void giveUnit()
{
    const uint32_t us = static_cast<uint32_t>(nowUs() - gVpu.heldFrom);
    if (us > gVpu.heldMost) { gVpu.heldMost = us; gVpu.heldMostBy = gVpu.heldBy; }
    IOLockUnlock(gVpu.lock);
}

} /* namespace x1e_vpu33 */

#include "X1EVpu33Decoder.h"        // upstream's with patches/, from the folder of the build (kernel/collection.py, tests/video/test_video.py)

namespace x1e_vpu33 {

/* As Linux ends it: first the firmware, then the clocks and the power. No session is left. The next one has everything started again. */
static bool restLocked()
{
    gVpu.start.stop();
    IODelay(2000);
    const bool off = gVpu.power.stop() && !gVpu.start.loaded;
    gVpu.sysReady   = false;
    gVpu.sysErrCode = 0u;
    gVpu.ctrlStatus = 0u;
    if (gVpu.ucMapped) {
        x1e_hfi_queues_init(&gVpu.qctx);
        cacheCleanRange(gVpu.queueBuf.va, X1E_HFI_UC_REGION_BYTES);
    }
    return off;
}

static int resetVpuHardwareLocked(bool force)
{
    if (!force) {
        for (uint32_t i = 0; i < kMaxSessions; ++i) {
            if (gVpu.sess[i].active) return -16; /* EBUSY */
        }
        for (uint32_t i = 0; i < kMaxDecSessions; ++i) {
            if (gDecSess[i] && gDecSess[i]->active && gDecSess[i]->stage != DecStage::Faulted)
                return -16;
        }
    }

    /* Not as upstream, which gave the sessions' memory back first: the unit writes until it is off, and what it wrote then went into memory that already
     * belonged to somebody else. If it does not go off, it keeps the memory. */
    const bool off = restLocked();
    for (uint32_t i = 0; i < kMaxSessions; ++i) {
        EncSession &es = gVpu.sess[i];
        vpuSyncBwFloor(es.bwVoted, false);
        es.quarantined = !off && (es.active || es.quarantined);
        if (!es.quarantined) es.freeBuffers();
        es.active = false;
        es.inFlight = false;
    }
    for (uint32_t i = 0; i < kMaxDecSessions; ++i) {
        if (!gDecSess[i]) continue;
        DecSession &ds = *gDecSess[i];
        vpuSyncBwFloor(ds.bwVoted, false);
        ds.quarantined = !off && (ds.active || ds.quarantined);
        if (!ds.quarantined) ds.freeBuffers();
        ds.active = false;
        ds.stage = ds.quarantined ? DecStage::Faulted : DecStage::Closed;
    }
    for (uint32_t i = 0; i < EngineState::kMaxMailboxes; ++i) {
        gVpu.mboxes[i].inUse = false;
        gVpu.mboxes[i].sid   = 0u;
        gVpu.mboxes[i].head  = 0u;
        gVpu.mboxes[i].tail  = 0u;
        gVpu.mboxes[i].count = 0u;
    }

    if (!off) {
        gVpu.consecResetFail++;
        IOLog("[video] reset: the unit is not off\n");
        return -5;
    }
    IODelay(1000);

    int rc = ensureReadyLocked();
    if (rc == 0) {
        const uint32_t rcCnt = __atomic_add_fetch(&gVpu.resetCount, 1u, __ATOMIC_RELAXED);
        gVpu.consecResetFail = 0u;
        IOLog("[video] hot-reset recovered count=%u\n", rcCnt);
    } else {
        gVpu.consecResetFail++;
        IOLog("[video] hot-reset FAILED rc=%d consecFail=%u\n", rc, gVpu.consecResetFail);
    }
    return rc;
}

/* Upstream's switch for tests by hand; only what the bridge to VideoToolbox asks for is left: 0 ends all sessions, of a service that has gone. */
static inline int handleSysctlCtrl(int32_t cmd)
{
    if (cmd) return -22;
    initLock();
    IOLockLock(gVpu.lock);
    for (uint32_t i = 0; i < kMaxSessions; ++i) closeSessionLocked(i);
    for (uint32_t i = 0; i < kMaxDecSessions; ++i) decCloseLocked(i);
    IOLockUnlock(gVpu.lock);
    return 0;
}

/* Switches the unit off, whoever has a session: the system stops, or the unit does not work. Nobody starts it again. Between two films it stays on, as
 * upstream has it. From 27.3-0.3.1 to 0.3.7 it was switched off after 20 seconds without a film and started anew for the next one, which neither upstream
 * nor Linux does (Linux takes its power, but the firmware stays loaded), and at least twice the machine stood still in such a start and was reset. */
static inline void apiStop()
{
    initLock();
    IOLockLock(gVpu.lock);
    gVpu.consecResetFail = 3u;
    if (gVpu.sysReady) (void)restLocked();
    IOLockUnlock(gVpu.lock);
}
/* How far it has come: 20 and more with a firmware that answers. */
static inline int reached()
{
    EngineState *p = __atomic_load_n(&gVpuPtr, __ATOMIC_ACQUIRE);
    const int s = p ? p->stage : 0;
    return s < 0 ? -s : s;
}
/* Now and then: without a film for five seconds the supplies go down to what the rest of the chip needs. True: they are down. */
static inline bool apiRest()
{
    if (!__atomic_load_n(&gVpuPtr, __ATOMIC_ACQUIRE)) return false;
    IOLockLock(gVpu.lock);
    bool films = !gVpu.sysReady || nowUs() - gVpu.usedUs < 5000000ULL;
    for (uint32_t i = 0; i < kMaxSessions; ++i) films |= gVpu.sess[i].active;
    for (uint32_t i = 0; i < kMaxDecSessions; ++i) films |= gDecSess[i] != nullptr;
    if (!films && gVpu.power.high) (void)gVpu.power.vote(false);
    const bool down = !gVpu.power.high;
    IOLockUnlock(gVpu.lock);
    return down;
}
static inline uint64_t framesDone()
{
    EngineState *p = __atomic_load_n(&gVpuPtr, __ATOMIC_ACQUIRE);
    return p ? p->decFrames + p->encFrames : 0u;
}

static inline void formatStatus(char *buf, size_t cap)
{
    EngineState *p = __atomic_load_n(&gVpuPtr, __ATOMIC_ACQUIRE);
    if (!p) {
        snprintf(buf, cap,
                 "st=0 err=0 mvs0=0MHz ctrl=0 sysErr=0 rst=0 fw='-' enc=0 avgUs=0 lastUs=0 lastSz=0 stOk=0 dec=0 decOk=0 [idle]");
        return;
    }
    const uint64_t f = p->encFrames;
    const uint32_t avgUs = f ? static_cast<uint32_t>(p->encTotalUs / f) : 0u;
    snprintf(buf, cap,
             "st=%d err=%d mvs0=%uMHz ctrl=%#x sysErr=%#x rst=%u fw='%s' enc=%llu avgUs=%u lastUs=%u lastSz=%u stOk=%u dec=%llu decOk=%u encOk=%u coherent=%u held=%u,%c made=%u,%u [%s]",
             p->stage, p->lastErr, p->mvs0Mhz, p->ctrlStatus, p->sysErrCode,
             __atomic_load_n(&p->resetCount, __ATOMIC_RELAXED),
             p->fwVersion[0] ? p->fwVersion : "-",
             (unsigned long long)f, avgUs, p->lastEncUs, p->lastEncSz,
             p->selfTestOk, (unsigned long long)p->decFrames, p->decSelfTestOk, p->encoderGood ? 1u : 0u, p->coherent == 3u,
             __atomic_exchange_n(&p->heldMost, 0u, __ATOMIC_RELAXED), p->heldMostBy, __atomic_exchange_n(&p->madeCount, 0u, __ATOMIC_RELAXED),
             __atomic_exchange_n(&p->madeMost, 0u, __ATOMIC_RELAXED), p->detail);
}

/* For the driver's first use after a start: the two built-in films, each picture compared (X1EVpu33DecFixture.h), and then two short films to encode.
 * Without the first there is no unit for anybody; without the second it only decodes, and the CPU encodes as before. */
static inline int apiSelfTest()
{
    initLock();
    IOLockLock(gVpu.lock);
    int rc = ensureReadyLocked();
    if (!rc) rc = runDecSelfTestLocked(false);
    if (!rc) rc = runDecSelfTestLocked(true);
    if (!rc) {
        gVpu.encoderGood = true;
        gVpu.encoderGood = !runSelfTestAvc1080Locked() && !runSelfTest3840x544Locked();
        if (!gVpu.encoderGood || gVpu.sysErrCode) rc = resetVpuHardwareLocked(true);
    }
    IOLockUnlock(gVpu.lock);
    return rc;
}

static inline bool isReady()
{
    EngineState *p = __atomic_load_n(&gVpuPtr, __ATOMIC_ACQUIRE);
    return p && p->sysReady;
}

static inline int apiOpenSession(uint32_t width, uint32_t height, uint32_t fps,
                                 uint32_t bitrate, uint32_t qpInit, uint32_t qpMin,
                                 uint32_t qpMax, uint32_t gopFrames, bool isHevc,
                                 uint32_t &outSlot, uint32_t how = 0u)
{
    initLock();
    IOLockLock(gVpu.lock);
    int rc = !gVpu.encoderGood ? -5 : surface9::DeepEncoder{how}.deep() && !deepGoodLocked() ? -5 :
             openSessionLocked(width, height, fps, bitrate, qpInit, qpMin, qpMax, gopFrames, isHevc, outSlot, how);
    IOLockUnlock(gVpu.lock);
    return rc;
}

static inline void apiCloseSession(uint32_t slot)
{
    initLock();
    IOLockLock(gVpu.lock);
    closeSessionLocked(slot);
    IOLockUnlock(gVpu.lock);
}

static inline int apiEncodeNv12(uint32_t slot, const uint8_t *ySrc, uint32_t yStride,
                                const uint8_t *uvSrc, uint32_t uvStride,
                                uint64_t ptsNs, bool forceIdr,
                                uint8_t *outBuf, uint32_t outCap,
                                uint32_t &outBytes, uint32_t &outPicType, uint32_t &outUs)
{
    initLock();
    IOLockLock(gVpu.lock);
    int rc = encodeFrameLocked(slot, ySrc, yStride, uvSrc, uvStride, ptsNs, forceIdr,
                               outBuf, outCap, outBytes, outPicType, outUs);
    IOLockUnlock(gVpu.lock);
    return rc;
}

static inline int apiEncodeNv12FromBuf(uint32_t slot, uint8_t *sharedBase, uint32_t sharedCap,
                                       uint32_t yOff, uint32_t yStride,
                                       uint32_t uvOff, uint32_t uvStride,
                                       uint32_t outOff, uint32_t outCap,
                                       uint64_t ptsNs, bool forceIdr,
                                       uint32_t &outBytes, uint32_t &outPicType, uint32_t &outUs)
{
    initLock();
    IOLockLock(gVpu.lock);
    int rc = -22;
    if (slot < kMaxSessions && gVpu.sess[slot].active && sharedBase &&
        yOff < sharedCap && uvOff < sharedCap &&
        outOff < sharedCap && outCap > 0u && outCap <= sharedCap - outOff) {
        const EncSession &s = gVpu.sess[slot];
        const uint32_t rowBytes = s.width * (s.deep ? 2u : 1u);
        const uint64_t yNeed  = static_cast<uint64_t>(yStride) * static_cast<uint64_t>(s.height);
        const uint64_t uvNeed = static_cast<uint64_t>(uvStride) * static_cast<uint64_t>(s.height / 2u);
        if (yStride >= rowBytes && uvStride >= rowBytes &&
            yNeed <= sharedCap - yOff && uvNeed <= sharedCap - uvOff) {
            rc = encodeFrameLocked(slot,
                                   sharedBase + yOff, yStride,
                                   sharedBase + uvOff, uvStride,
                                   ptsNs, forceIdr,
                                   sharedBase + outOff, outCap,
                                   outBytes, outPicType, outUs);
        }
    }
    IOLockUnlock(gVpu.lock);
    return rc;
}

#undef gVpu

} /* namespace x1e_vpu33 */
