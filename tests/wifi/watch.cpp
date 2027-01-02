// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/wifi/RadioWatch.h on a clock that only the test moves, looked at every 250 ms as the Wi-Fi driver's thread does when nothing comes.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "../../drivers/wifi/RadioWatch.h"
using surface6::RadioWatch;
using surface6::RadioWord;
// The network, the radio and macOS as far as the watch has to do with them.
struct Plant {
    RadioWatch w;
    unsigned now = 0xffff0000u;                     // the clock goes round in it
    double in = 4, out = 4, partIn = 0, partOut = 0;
    unsigned came = 0, went = 0;
    bool up = true, joining = false, wished = true, radio = true;
    bool acts = true;
    unsigned silents = 0, heards = 0;
    bool deafResting = false, dropped = false;      // what the radio misses while it rests; the access point has forgotten us
    unsigned joinAfter = 4000, joinAt = 0;          // how long macOS takes for a new connection, 0: it gets none
    unsigned awake = 0, leaves = 0, offs = 0, ons = 0;
    void run(unsigned ms)
    {
        for (unsigned end = now + ms; int(end - now) > 0;) {
            now += 250;
            const bool rests = w.mayRest(now);
            const bool hears = up && !dropped && !(deafResting && rests);
            partIn += hears ? in / 4 : 0; partOut += up ? out / 4 : 0;
            came += unsigned(partIn); partIn -= unsigned(partIn);
            went += unsigned(partOut); partOut -= unsigned(partOut);
            if (!up && radio && joinAt && int(now - joinAt) >= 0) { up = true; dropped = false; joinAt = 0; }
            switch (w.look(up, joining, wished, came, went, now, acts)) {
            case RadioWatch::Silent: ++silents; break;
            case RadioWatch::Heard: ++heards; break;
            case RadioWatch::Awake: ++awake; break;
            case RadioWatch::Leave: ++leaves; up = false; joinAt = joinAfter ? now + joinAfter : 0; break;
            case RadioWatch::Off: assert(radio && !up); ++offs; radio = false; break;
            case RadioWatch::On: assert(!radio); ++ons; radio = true; if (joinAfter) joinAt = now + joinAfter; break;
            case RadioWatch::Nothing: break;
            }
        }
    }
};
static std::string word(const char *line)
{
    char out[RadioWord::room];
    const unsigned n = RadioWord::take(line, out);
    assert(n == strlen(out) || !n);
    return n ? out : "";
}
int main()
{
    // A network as it is, for a day; one that says nothing while we say nothing; one that only answers every four seconds. Nobody is disturbed.
    for (const double in : {4.0, 200.0, 0.25}) for (const double out : {0.0, 0.2, 4.0, 400.0}) {
        Plant a; a.in = in; a.out = out;
        a.run(86400000);
        assert(!a.awake && !a.leaves && !a.offs && a.w.mayRest(a.now));
    }
    { Plant a; a.in = a.out = 0; a.run(86400000); assert(!a.awake); }
    // The access point has given us up: 20 seconds later it is left, and macOS joins again. Nothing else is switched.
    {
        Plant a; a.run(60000); a.dropped = true;
        a.run(7500); assert(!a.awake);
        a.run(1000); assert(a.awake == 1 && !a.leaves && !a.w.mayRest(a.now));
        a.run(13000); assert(a.leaves == 1 && !a.up);
        a.run(5000); assert(a.up && !a.offs && a.w.left == 1 && !a.w.cured);
        a.run(600000); assert(a.awake == 1 && a.leaves == 1 && a.w.mayRest(a.now) && a.w.longest >= 20000);
    }
    // With next to nothing to send it takes longer, and it is not given up for two packets without an answer.
    { Plant a; a.out = 0.25; a.run(60000); a.dropped = true; a.run(14000); assert(!a.awake); a.run(4000); assert(a.awake == 1); a.run(20000); assert(!a.leaves); a.run(8000); assert(a.leaves == 1); }
    // Deaf while it rests: awake it hears. Twice, and it rests no more.
    {
        Plant a; a.run(60000); a.deafResting = true;
        a.run(10000); assert(a.awake == 1 && a.w.cured == 1 && !a.w.mayRest(a.now) && !a.leaves);
        a.run(50000); assert(a.awake == 1);
        a.run(20000); assert(a.awake == 2 && a.w.cured == 2 && a.w.spoilt());
        a.run(86400000); assert(a.awake == 2 && !a.w.mayRest(a.now) && !a.leaves && a.up);
    }
    // No new connection: off and on, twice and no more, and then the machine is left in peace. On again in any case.
    {
        Plant a; a.joinAfter = 0; a.run(60000); a.dropped = true;
        a.run(25000); assert(a.leaves == 1);
        a.run(44000); assert(a.offs == 1);
        a.run(3000); assert(a.ons == 1 && a.radio);
        a.run(86400000); assert(a.offs == 2 && a.ons == 2 && a.radio && a.w.cycled == 2 && !a.w.wanted);
    }
    // Behind a sleep of the machine. It is there in time; it is not, and comes with the second start; macOS is about to join.
    { Plant a; a.up = false; a.w.expect(a.now); a.joinAt = a.now + 7000; a.run(600000); assert(a.up && !a.offs); }
    { Plant a; a.up = false; a.w.expect(a.now); a.run(60000); assert(a.offs == 1 && a.ons == 1); a.run(10000); assert(a.up && a.offs == 1 && !a.w.wanted); }
    { Plant a; a.up = false; a.w.expect(a.now); a.joining = true; a.run(600000); assert(!a.offs); a.joining = false; a.run(1000); assert(a.offs == 1); }
    // The user has switched it off or has left: nothing is missed, and nothing is switched on. Also in the two seconds in which it is off.
    { Plant a; a.up = false; a.w.expect(a.now); a.wished = false; a.run(600000); assert(!a.offs && !a.w.wanted); a.wished = true; a.run(600000); assert(!a.offs); }
    { Plant a; a.joinAfter = 0; a.up = false; a.w.expect(a.now); a.run(45250); assert(a.offs == 1 && !a.ons); a.wished = false; a.run(600000); assert(!a.ons && a.offs == 1); }
    // Not behind a sleep: each silence is told once, and its end, and nothing is done. If the machine sleeps then, it acts again.
    {
        Plant a; a.acts = false; a.run(60000);
        for (unsigned n = 1; n < 4; ++n) { a.dropped = true; a.run(3600000); assert(a.silents == n && a.heards == n - 1 && a.w.mayRest(a.now)); a.dropped = false; a.run(60000); assert(a.heards == n); }
        assert(a.up && !a.awake && !a.leaves && !a.offs && !a.w.cured);
        a.dropped = true; a.run(60000); a.acts = true; a.run(500); assert(a.awake == 1);
        a.run(20000); assert(a.leaves == 1);
    }
    // A connection that the access point ends in order is macOS' own business.
    { Plant a; a.run(60000); a.up = false; a.run(600000); assert(!a.offs && !a.leaves); }

    // What may go into the journal: faults without names and addresses.
    assert(word("ath12k_pci 0004:01:00.0: wmi command 12295 timeout") == "ath12k_pci *: wmi command 12295 timeout");
    assert(word("ath12k_pci: failed to delete peer 0a:1b:2c:3d:4e:5f vdev 0: -110") == "ath12k_pci: failed to delete peer * vdev 0: -110");
    assert(word("stuck: wmi credits 0, mhi ee 2 state 3") == "stuck: wmi credits 0, mhi ee 2 state 3");
    assert(word("wifi: access point ended the connection: reason 4 (inactive)") == "wifi: access point ended the connection: reason 4 (inactive)");
    assert(word("ath12k: peer FE80:0:0:0:1234:56FF:FE78:9ABC is gone") == "ath12k: peer * is gone");
    assert(word("ath12k: 192.0.2.12 asked") == "ath12k: * asked");
    assert(word("ath12k: key 00112233445566778899aabbccddeeff") == "ath12k: key *");
    for (const char *no : {"wifi: joining \"home\"", "ath12k: SSID home", "ath12k: 'home' is gone", "wifi: network home not in the list", "", "a line of somebody"}) assert(word(no).empty());
    assert(word(("ath12k " + std::string(400, 'x')).c_str()).size() == RadioWord::room - 1);
    assert(word(("ath12k " + std::string(131, 'x') + "aa:bb:cc:dd:ee:ff").c_str()).find("aa:") == std::string::npos);
    assert(word("ath12k a\tb\x01\xc3\xa9") == "ath12k a b");
    puts("PASS a Wi-Fi connection that carries nothing: kept awake, given up, switched off and on, and nothing of that on a quiet network; and the words for the journal have no names");
}
