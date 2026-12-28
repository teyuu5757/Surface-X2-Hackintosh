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
    // Also in the high byte of First, for early, barrier, dependency and
    // other. Zero means an older plug-in or no known detail. Guoguang's
    // eaa3489 likewise reports a full access list apart from other reasons.
    enum Detail : unsigned { QueueEncoders=1, QueueOps, Unended, Converted, Compute, Event,
        OpaqueBlit, LegacyPass, WriteTable, WriteTarget, ShaderWrite, ExtraOutput, NoCommand, UploadBudget,
        // Only for Other: the transfer itself failed, or a draw check
        // (RouteStat, from Refused on) rejected the first pass.
        Submission, Refused=32,
        // Reasons of a traced shader, for the fragment and the vertex stage.
        Traced=64, TracedVertex=128 };
    // SnapMetal 8fe64cb bounds a command by its encoded size and 4096
    // encoders. Bound retained closures and inline bytes (4 KiB each), and
    // the linear searches in the access tables. None is a hardware limit.
    enum Bound : unsigned { MaxEncoders=256, MaxOps=4096, MaxAccesses=512 };
    enum Block : unsigned { Layout=1, Shadow=2, Prefix=4, Busy=8, Overlap=16,
                            Writer=32, Lock=64, Changed=128, Limit=256,
                            SameTarget=512, Geometry=1024, NeedsBlend=2048,
                            InputAlias=4096, InputLayout=8192,
                            PatchQueued=16384, PatchLoad=32768 };
    // Which kinds of input buffer had to be separated from a pending prefix.
    // Shares the top four bits of Replayed, at most MaxEncoders otherwise.
    enum Input : unsigned { Shadowed=1, Pages=2, ManagedCopy=4, Unidentified=8 };
    // Why an input could not be separated from the prefix: it writes this very
    // buffer, or its pages, or an image over them. The last bit is added when
    // the prefix's shader could not be read, so that it only might write.
    // Shares the top four bits of Shared, whose count stops below them.
    enum Alias : unsigned { SameBuffer=1, SharedPages=2, WrittenTexture=4, UnknownAccess=8 };
    unsigned fields[20];
    // First loss of ordering or tracking, even behind an earlier cause such
    // as an unsupported shader. It shares Split: one command has at most
    // MaxEncoders attempts, and older plug-ins never set the top four bits.
    unsigned detail() const {return fields[Split]>>12;}
    void lost(Detail d) {if (!detail()) fields[Split]|=d<<12;}
    void input(Input kind) {fields[Replayed]|=kind<<12;}
    void alias(unsigned kinds) {fields[Shared]|=(kinds&15)<<12;}
    uint64_t opened,started,sent;
    static uint64_t now() {return clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000;}
    void add(Field f,uint64_t n) {
        if (f==Shared) {
            fields[f]=(fields[f]&0xf000)|unsigned(std::min<uint64_t>((fields[f]&4095)+n,4095));
            return;
        }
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
