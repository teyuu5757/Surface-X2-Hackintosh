// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.5. The note of something that is being tried (DataNote.h): its word is on the disk before the step, and a start that finds it there knows that the machine ended in it. Until now a
// restart in order looked the same as a crash, if it came before the trial was over: 27.3-1.1.4 was restarted less than a minute after its first start, and from then on the processors' second
// group was left alone for good (measured: cpuruns second=0 nofast=1 in the three starts after that).
//
// So once the checks have been passed and the thing runs, the driver says what the note shall become if the system goes down in order (EXPECT). It is written when XNU says
// kIOMessageSystemPagingOff: that comes once, from reboot_kernel(), before the last processes are ended, before the disks are synchronised and before a volume is unmounted (bsd/kern/kern_shutdown.c;
// on our kernel the first volume goes 35 to 75 ms after it), and XNU waits for whoever hears it. A crash, a watchdog and a long press of the power button never get there, so the word stays.
// Nothing is expected while the checks are still going on: who is stuck in them and restarts in order is to find the word, too.
//
// NOTE: surface6::DataNote, or the tests' own. Zero is right for all of it. It has to stay where it is for as long as the system runs.
#pragma once

namespace surface6 {
template<class Note> struct TrialNoteOf {
    const char *file;
    IOLock *lock;
    const char *orderly;        // what the note becomes, or null: it stays as it is
    bool ended, listens;

    // Without a lock or a root domain it is a note as before.
    void begin(const char *name)
    {
        file = name;
        orderly = nullptr;
        ended = false;
        if (!lock) lock = IOLockAlloc();
        if (lock && !listens && IOService::getPMRootDomain()) listens = registerPrioritySleepWakeInterest(heard, this, nullptr) != nullptr;
    }
    // The word is on the disk when this returns 0; then nothing is expected until somebody says so again.
    int put(const char *word)
    {
        if (!lock) return Note::write(file, word);
        IOLockLock(lock);
        // The system is going down, and the note has its last word.
        const int err = ended ? ESHUTDOWN : Note::write(file, word);
        if (!err) orderly = nullptr;
        IOLockUnlock(lock);
        return err;
    }
    // WORD: text that stays, or null.
    void expect(const char *word)
    {
        if (!lock) return;
        IOLockLock(lock);
        orderly = word;
        IOLockUnlock(lock);
    }
    static IOReturn heard(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
    {
        if (message != kIOMessageSystemPagingOff) return kIOReturnSuccess;
        auto &t = *static_cast<TrialNoteOf *>(self);
        IOLockLock(t.lock);
        if (!t.ended && t.orderly) (void)Note::write(t.file, t.orderly);
        t.ended = true;
        IOLockUnlock(t.lock);
        return kIOReturnSuccess;
    }
};
} // namespace surface6
