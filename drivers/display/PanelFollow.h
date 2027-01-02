// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The panel's refresh follows what is shown: 120 Hz while there is a new picture at every step, fewer refreshes when the pictures come slower, 30 Hz when
// none comes. PanelStill.h has the means (the display engine waits with the next refresh up to a number of lines, or until it is told not to) and the proof
// that the panel takes it. Neither upstream nor Linux varies the refresh by content; this is our own.
//
// The system's beat does not change. It stays at 119.73 Hz, and a picture is on the panel at the very step at which it would be at a fixed 120 Hz. Only the
// refreshes that would show the same picture once more are left out:
//   - A picture is handed in between two steps. The refresh under way then has to end at the next one. In its first step it does so by itself when it is told
//     not to wait; at its longest it does so by itself, too; only between those it is ended by the clock (CUT).
//   - A refresh takes at least one step and at most four, 33.4 ms, the longest that the panel allows.
//   - Pictures that come evenly every five steps, as those of a film with 24 in a second, get two refreshes of two and a half steps each, and not a long and
//     a short one. That is the only case in which a refresh begins between two steps. If something else moves just then, its first picture may be half a
//     step late, and the one that was begun before the system's beat had moved along with it.
//   - 27.3-1.1.8, at 90 Hz: a step is 11.13 ms, and three of them are the longest. 60 pictures in a second come every one and every two steps by turns, and
//     would be seen for 11 and 22 ms. When they have done so for a while, every refresh is one and a half steps long: each picture stands for 16.7 ms, and
//     every second one comes half a step later. Once in a while there is a picture too many for that, and one refresh is a step long.
//
// All of it runs on the display's own thread, and knows nothing of registers: lines and microseconds in, what to do out.
#pragma once
#include <stdint.h>
namespace m7 {
struct PanelFollow {
    static constexpr unsigned longest = 4 * 1952;           // in lines: 30 Hz, the panel's lowest, and how PanelStill.h leaves the engine
    static constexpr unsigned calm = 30, pictures = 4;      // steps without a new picture at every one of them, and how many pictures at least, until it is slow
    static constexpr unsigned turns = 30;                   // pictures by turns one and two steps apart, until they are taken for 60 in a second
    static constexpr unsigned closeUs = 150;                // a refresh that began so near to a step began at it
    static constexpr unsigned leadMost = 120;               // from the word to the end of a long refresh [measured, 27.3-0.2.1: 21 to 47 us, with the look at it]
    enum Do : unsigned { Nothing, End, Cut };               // END: the refresh does not wait longer than its first step, or not any more

    unsigned step;      // lines of a step: a beat of the system, 1952 at 120 Hz and 2602 at 90
    unsigned steps;     // that many are the longest refresh
    bool on;            // the switch, after the proof
    bool pair;          // one and two steps by turns
    bool slow;          // refreshes may take longer than a step
    bool halfway;       // this one began between two steps
    bool moved;         // the steps are not where they were at the last beat
    bool seen;          // BEGAN and GRIDAT are of the refreshes that there are now
    unsigned periodNs;  // one step
    unsigned most;      // the longest refresh in force, in lines
    unsigned want;      // the longest that there should be
    unsigned began;     // when this refresh began, in microseconds
    unsigned gridAt;    // a step not long ago
    unsigned index;     // its number
    unsigned cutAt;     // when the refresh is to be ended, 0: not
    unsigned aim;       // the step that it is ended for
    unsigned lead;      // the word comes so much earlier, in eighths of a microsecond; learned, or every cut would move the steps a little
    unsigned expect;    // how long this refresh should be, in lines, 0: not known
    unsigned shown;     // the step of the last picture
    unsigned even;      // the steps between two pictures for which WANT was chosen
    unsigned byTurns;   // how often in a row the distance changed between one and two steps
    unsigned gap, same, other, run, span;       // steps between the last two pictures; how often in a row; how often another one; pictures and steps without a neighbour
    // For the journal. LENGTHS: refreshes of up to 1, 2, 2.5, 3 and 4 steps. ODD: one was not as long as it should. LATE: a picture came after its step; HALVES: half a step.
    // QUARTERS: in which quarter of its step a picture was handed in, of those that come two steps or more behind the one before, as a film's do. One that is there
    // in the first half could be shown half a step sooner, which would make 24 pictures in a second more even at 90 Hz.
    unsigned quarters[4];
    unsigned lengths[5], cuts, cutMost, rebased, odd, late, halves, changes, slowMs, slowFrom;
    unsigned riding;    // the longest refresh from the next one on, 0: as it is
    unsigned due;       // the step at which the picture under way should be on the panel, 0: none

    unsigned us(unsigned lines) const { return unsigned(uint64_t(lines) * periodNs / step / 1000); }
    unsigned lines(unsigned us) const { return periodNs ? unsigned(uint64_t(us) * 1000 * step / periodNs) : 0; }
    unsigned stepUs() const { return periodNs / 1000; }

    unsigned half() const { return step / 2; }
    unsigned top() const { return steps * step; }
    void begin(unsigned ns, unsigned stepLines, unsigned longestNow, unsigned frameNow)
    {
        lost();             // the counters for the journal go on
        periodNs = ns;
        step = stepLines;
        steps = longest / stepLines;
        most = longestNow;
        want = top();
        frame = frameNow;
        on = true;
    }
    // Something else has had the refreshes in hand.
    void lost() { seen = slow = halfway = moved = ready_ = pair = false; cutAt = aim = expect = due = 0; if (riding) most = riding; riding = 0; gap = same = other = run = span = byTurns = 0; }

    // Which refresh it is, and where it stands among the steps. AT: microseconds, in FRAME, at LINE.
    void look(unsigned at, unsigned frameNow, unsigned line)
    {
        const unsigned from = at - us(line), frames = frameNow - frame;
        frame = frameNow;
        if (frames && riding) { most = riding; riding = 0; ++changes; }
        if (!seen || from - gridAt + 1000 > 250000) {
            ++rebased;
            seen = true;
            index += calm;
            shown = index;
            anchor(from);
            began = from;
            expect = cutAt = aim = 0;
            return;
        }
        if (!frames) return;
        const unsigned took = lines(from - began);
        if (frames == 1) {
            ++lengths[took < step * 5 / 4 ? 0 : took < step * 9 / 4 ? 1 : took < step * 11 / 4 ? 2 : took < step * 13 / 4 ? 3 : 4];
            if (expect && (took + 60 < expect || took > expect + 60)) ++odd;
            const int miss = int(from - aim);
            if (aim && miss > -500 && miss < 500) {
                const int to = int(lead) + miss;
                lead = to < 0 ? 0 : unsigned(to) > 8 * leadMost ? 8 * leadMost : unsigned(to);
            }
        } else for (unsigned i = 0; i < frames && i < 8; ++i) ++lengths[0];
        began = from;
        expect = 0;
        cutAt = aim = 0;
        // The step nearest to it, in halves.
        const unsigned halfNs = periodNs / 2, sinceUs = from - gridAt + closeUs, n = unsigned(uint64_t(sinceUs) * 1000 / halfNs);
        const int off = int(sinceUs - unsigned(uint64_t(n) * halfNs / 1000)) - int(closeUs);
        if (off > int(closeUs) || ((n & 1) && !slow)) {         // somewhere else: the steps begin anew here, and the system's beat goes along
            index += (n + 1) / 2;
            ++rebased;
            moved = true;
            anchor(from);
        } else if (n & 1) {
            index += n / 2;
            gridAt += unsigned(uint64_t(n / 2) * periodNs / 1000);
            halfway = true;
        } else {
            index += n / 2;
            anchor(from);
        }
    }
    // Microseconds to the next step.
    unsigned toStep(unsigned at) const
    {
        if (!seen || !periodNs) return 0;
        const unsigned past = unsigned((uint64_t(at - gridAt) * 1000) % periodNs / 1000);
        return stepUs() - past;
    }
    // Microseconds to the system's next beat, asked at one. When the steps have moved, this one is longer and not shorter: with one beat too many the system
    // would draw a picture too many, and all that follow would wait behind it.
    unsigned beat(unsigned at)
    {
        const unsigned left = toStep(at), least = moved ? stepUs() * 3 / 4 : stepUs() / 4;
        moved = false;
        return left && left < least ? left + stepUs() : left;
    }
    unsigned number(unsigned at) const { return index + unsigned(uint64_t(at - gridAt) * 1000 / periodNs); }

    // A picture has just been handed to the engine. What is to be done for it to be on the panel at the next step.
    unsigned sent(unsigned at, unsigned frameNow, unsigned line)
    {
        look(at, frameNow, line);
        if (!pair && halfway && line + lines(toStep(at)) + 24 < step) {       // the next step is too near for this refresh
            ++halves;
            moved = true;
            anchor(began);
        }
        const unsigned left = toStep(at), target = number(at) + 1, end = line + lines(left);
        const bool was = slow;
        if (target - shown > 1 && target - shown < calm) ++quarters[left >= stepUs() ? 0 : 3 - 4 * left / stepUs()];
        note(target);
        due = target;
        if (!slow) { expect = cutAt = aim = 0; return was ? End : Nothing; }
        if (pair && most == want) {     // by itself after a step and a half, if that is not more than half a step late
            cutAt = aim = 0;
            if (expect != step && end + half() + 24 > most) { expect = most; return Nothing; }   // a pointer may already have ended it
            expect = step;
            return End;
        }
        if (end < step + 24) { expect = step; cutAt = aim = 0; return End; }
        // It must end there by itself even if the new length counts at once.
        if (end + 24 > most && (!riding || end + 24 > riding)) { expect = most; cutAt = aim = 0; return Nothing; }
        expect = end;
        aim = at + left;
        cutAt = aim - lead / 8;
        if (int(cutAt - at) <= 0) cutAt = at;
        if (!cutAt) cutAt = 1;
        return Cut;
    }
    // The long refresh has been ended at AT.
    void cut(unsigned at)
    {
        const unsigned late_ = at - cutAt;
        ++cuts;
        if (int(late_) > 0 && late_ > cutMost) cutMost = late_;
        cutAt = 0;
    }
    // The picture is on the panel, with the refresh that is under way now. True: this refresh may be a long one.
    bool taken(unsigned at, unsigned frameNow, unsigned line)
    {
        look(at, frameNow, line);
        if (due && int(index - due) > 0) ++late;
        due = 0;
        return longer(line);
    }
    // Once in a step. WAITS: the panel has still to take something. True: this refresh may be a long one.
    bool tick(unsigned at, unsigned frameNow, unsigned line, bool waits, unsigned nowMs)
    {
        look(at, frameNow, line);
        const unsigned here = number(at);
        if (int(here - shown) >= int(calm)) {       // SHOWN can still be one step ahead
            pair = false;
            if (!slow) go(true, top(), nowMs);
            else want = top();
        }
        if (slow) { slowMs += nowMs - slowFrom; slowFrom = nowMs; }
        if (ready_ && !slow) go(true, want, nowMs);
        return !waits && !cutAt && longer(line);
    }
    // The longest refresh has to be another one. Whole steps: the engine changes it at a step, in a refresh that is behind its first one, with nothing under
    // way, and the next refresh begins at once.
    bool relength(unsigned at, unsigned line) const
    { return slow && want != most && !(want % step) && line + 24 > step && line + 24 < want && stepUs() - toStep(at) < 2 * closeUs; }
    // One with half a step goes along with a picture and counts from there, or a picture could come half a step late. 0: not now. It is not known whether the
    // engine takes the new length at once or with the next refresh; so neither may matter to this one.
    unsigned rides(unsigned at, unsigned line) const
    {
        const unsigned end = line + lines(toStep(at));
        if (pair && number(at) + 1 - shown != 2) return 0;          // behind the longer one: the next picture is a step away then
        return seen && slow && want != most && want % step && line + 24 < want && end < want + 24 && !riding ? want : 0;
    }
    void rode(unsigned lines_) { riding = lines_; }
    void relengthed(unsigned lines_) { most = lines_; ++changes; expect = cutAt = aim = 0; }

    // How long each refresh is when a picture comes every N steps.
    unsigned length(unsigned n) const { return length(n, step, steps); }
    static constexpr unsigned length(unsigned n, unsigned step, unsigned steps)
    {
        if (steps == 4 && (n == 5 || n == 10)) return 5 * step / 2;
        for (unsigned parts = (n + steps - 1) / steps; parts && parts <= 4; ++parts) if (!(n % parts)) return n / parts * step;
        return steps * step;
    }

private:
    unsigned frame;
    bool ready_;
    void anchor(unsigned from) { gridAt = from; halfway = false; }
    bool longer(unsigned line)
    {
        if (!slow || line + 24 > step || (pair && most != want)) return false;     // the step and a half begins behind two short ones (rides)
        expect = most;
        return true;
    }
    void go(bool to, unsigned lines_, unsigned nowMs)
    {
        slow = to;
        ready_ = false;
        want = lines_;
        slowFrom = nowMs;
    }
    void note(unsigned target)
    {
        const unsigned n = target - shown;
        if (!n || n > 1u << 30) return;         // it goes along with the one before
        shown = target;
        // Half steps are for the even pace alone. One step more or less is the film's own, for it does not go into the beat; anything else is its end.
        if (!pair && want % step && (n + 1 < even || n > even + 1)) want = top();
        if (pair && byTurns >= pictures) other = 0;
        byTurns = gap && n + gap == 3 ? byTurns + 1 : 0;
        if (n == gap) ++same; else { same = 1; gap = n; }
        if (pair) {
            // One missing picture joins two gaps into three. An extra one splits a two, making four ones in a row.
            // Count breaks until the pictures alternate again. Late beats can give two ones and then two twos.
            if (n == 3 || same == 2) ++other;
            if (other >= pictures || n > 3 || same * n > 4) { pair = false; want = top(); even = n; byTurns = other = 0; if (n == 1) { slow = ready_ = halfway = false; } }
            return;
        }
        if (steps == 3 && byTurns >= turns) {
            pair = true;
            other = 0;
            want = step + half();
            if (!slow) ready_ = true;
            return;
        }
        if (n == 1) {
            run = span = 0;
            // Neighbours: something moves. One distance of a step alone is what 60 pictures in a second have every seven seconds at 119.73 Hz, and two in a row are a single picture between
            // two of a film: a text cursor that blinks twice a second beside it kept the panel at 120 Hz for half of the time [measured, 27.3-1.1.19]. A third step with long refreshes costs no
            // picture anything, for each of them ends the one under way.
            if (same >= (slow ? 3u : 2u)) { slow = false; ready_ = false; halfway = false; }
            return;
        }
        ++run;
        span += n;
        if (!slow) {
            if (run < pictures || span < calm) return;
            want = same >= 3 ? length(n) : top();
            even = n;
            ready_ = true;                      // from the next step on
            return;
        }
        if (same >= 3) { want = length(n); even = n; other = 0; }
        else if (length(n) == want) other = 0;
        else if (++other >= 3) { want = top(); other = 0; }
    }
};
} // namespace m7
