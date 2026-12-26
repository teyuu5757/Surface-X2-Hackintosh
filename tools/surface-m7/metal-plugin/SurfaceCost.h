// SPDX-License-Identifier: GPL-2.0-or-later
// Separate xnulinux overlay. SnapMetal 8fe64cb separates commit, waits and
// copying. Keep the times on the command that owns the final store, so a
// slow layer is not charged to the next WindowServer timer tick.
#pragma once
namespace surface29 {
struct Cost {
    // Selector 19 extension. Field order is shared with drag_report.py.
    enum Field : unsigned { Version,Encode,Total,Drain,Replay,Commit,Wait,Read,Gpu,Upload,Flush,
                            Originals,Compat,Split,Shared,Denied,First,Replayed,KiB,Pipeline };
    enum Cause : unsigned { Unsupported=1, MixedSlots, Barrier, Early, Dependency, Other, Attachment };
    // The high byte of First was zero through r30b. Keep the old low byte
    // and the wire size. These are descriptor checks, not hardware errors.
    enum AttachmentCheck : unsigned { NoTarget=1, Size, Format, LayoutRejected, Resolve,
        StoreAction, LoadAction, Visibility, Area, Tiling, Depth, Extra, Aliased, Sampling };
    enum Block : unsigned { Layout=1, Shadow=2, Prefix=4, Busy=8, Overlap=16,
                            Writer=32, Lock=64, Changed=128, Limit=256,
                            SameTarget=512, Geometry=1024, NeedsBlend=2048,
                            InputAlias=4096, InputLayout=8192,
                            PatchQueued=16384, PatchLoad=32768 };
    unsigned fields[20];
    uint64_t opened,started,sent;
    static uint64_t now() {return clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000;}
    void add(Field f,uint64_t n) {
        fields[f]=unsigned(std::min<uint64_t>(fields[f]+n,f<=Flush ? 60000000:65535));
    }
    void first(Cause c,unsigned pipeline=0,unsigned check=0) {
        if (fields[First]) return;
        fields[First]=c | (check<<8);
        fields[Pipeline]=pipeline;
    }
    void begin() {
        started=now();
        if (opened && started>=opened) add(Encode,started-opened);
        fields[Version]=1;
    }
    void finish() {
        uint64_t end=now();
        if (started && end>=started) add(Total,end-started);
        auto at=__atomic_load_n(&sent,__ATOMIC_ACQUIRE);
        if (at && end>=at) add(Wait,end-at);
    }
};
struct Timed {
    Cost &cost;
    Cost::Field field;
    uint64_t start=Cost::now();
    ~Timed() {cost.add(field,Cost::now()-start);}
};
} // namespace surface29
