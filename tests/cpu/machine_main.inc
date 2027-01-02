#include "wallpaper.inc"
#include "desk.inc"
uint64_t SurfaceCPU::identity(unsigned n) { return n; }
// The driver's own thread stands on core 3 then, and the scheduler tells when it goes.
static bool mumbles;                // at the first question after each beginning every core says that it has work, though it has none
static unsigned mumbled;
bool SurfaceCPU::idles(unsigned cpu)
{
    static unsigned at[12];
    if (mumbles && at[cpu] != told->drop.round) { at[cpu] = told->drop.round; ++mumbled; return false; }
    return desk ? desk->without[cpu] = desk->on[cpu] < 0 : false;
}
// Four seconds of each: from every mode to every other, with much to do and with little, with external power and without, cool and hot. What a step has come to is looked at just before the
// next one. In the last ones the power goes and comes back while performance is wanted.
// COOLS: a level comes back every half second, so the clock is not looked at yet.
struct Step { unsigned wanted; bool external; unsigned load, warmth; bool cools; };
static std::vector<Step> steps;
static unsigned stepsDone;
static void modes(const surface6::CpuGovernor *g)
{
    using surface6::Shared;
    auto &b = surface6::board;
    if (stepsDone > steps.size() || hw.us < 25000000 + 4000000ull * stepsDone) return;
    if (stepsDone && stepsDone <= steps.size()) {
        const Step &s = steps[stepsDone - 1];
        const unsigned mode = s.wanted == 2 && !s.external ? 0 : s.wanted, first = hw.mhz(0), second = hw.mhz(6);
        const bool rest = mode == Shared::Saver;
        assert(g[0].mode == mode && g[1].mode == mode && hw.cores == (rest ? 0x3f : ~0ull) && surface6::Told::on == !rest);
        if (rest) assert(second == 355);
        if (s.warmth > 920) {       // three seconds and more above 92 degrees: held down in every mode, and no lower than ever
            assert(g[0].mhz[g[0].cap] <= 2343 && first <= g[0].mhz[g[0].cap] && first >= 902 && second <= g[1].mhz[g[1].cap]);
        } else if (s.cools) {
            assert(first >= 902);
        } else if (s.load == 100) {
            assert(first == (rest ? 2918 : 3417) && (rest || second == 4032));
        } else {
            static constexpr unsigned low[3][2] = {{902, 902}, {902, 355}, {1939, 1996}};
            assert(first == low[mode][0] && second == low[mode][1]);
        }
    }
    if (stepsDone < steps.size()) {
        const Step &s = steps[stepsDone];
        b.wantedMode = s.wanted;
        b.power(s.external, 70, s.external ? 0 : 9000, unsigned(hw.us / 1000));
        hw.load = s.load;
        hw.warmth = s.warmth;
    }
    ++stepsDone;
}
static bool films, writes;          // pictures are shown, and programs wait for the disk
static unsigned seldomFrom;         // from so many seconds on the journal wants few lines
// The steps of the first group's own channel, a second apart, as root would write them: how many, and what came of each.
static unsigned firstPlan, firstGone;
static int firstSaid[4];
static bool firstLies, firstDeaf, firstLate;      // LATE: it lies from the third step on
static bool firstAstray;                          // behind the third step a request that fits nothing any more
static unsigned firstMute, firstRefuses;          // calls that are not taken in the second step; the message for a level that is refused in the first
static std::string firstOld;
static void firstSteps()
{
    if (firstAstray && firstGone == 3) { firstAstray = false; firstWanted = 1; return; }
    if (!firstPlan || hw.us < 12000000 + 1000000ull * firstGone || firstGone >= firstPlan) return;
    if (!firstGone) { hw.firstLies = firstLies; hw.firstDeaf = firstDeaf; hw.firstFile = firstOld; }
    if (firstLate && firstGone == 2) hw.firstLies = true;
    if (!firstGone) hw.refuses = firstRefuses;
    if (firstGone == 1) hw.mute = firstMute;
    assert(firstGone != 1 || !hw.firstRungs);           // the first step has written nothing
    const int to = firstGone < 3 ? int(firstGone) + 1 : 0;
    sysctl_req r{&to, -1};
    firstSaid[firstGone++] = firstSwitch(nullptr, nullptr, 0, &r);
}
static unsigned sleepRefuses;       // messages for the first group's level that are refused after each sleep
static bool calledOff;              // the last of the three sleeps does not come
// Sleeps to the end. In Burst a core asks every ten seconds, if it was told to.
uint32_t SurfaceCPU::nap(unsigned ms)
{
    firstSteps();
    // Three sleeps, 20 s apart and a second long. The share is still there after the first. After the second it is off, after the third its settings are gone as well.
    if (static unsigned turn; hw.what == Machine::Sleeps || hw.what == Machine::Refuses || hw.what == Machine::SleepsSaving) {
        if (hw.us < 29000000) turn = 0;
        if (hw.us >= 29000000 + 20000000ull * (turn / 2) + turn % 2 * 1000000 && turn < 6) {
            using P = surface6::PlatformClient;
            const auto tell = [](UInt32 m) { assert(!hears(hearer, nullptr, m, nullptr, nullptr, 0)); };
            if (turn++ % 2 == 0) tell(kIOMessageSystemWillSleep);
            else if (calledOff && turn == 6) tell(kIOMessageSystemWillNotSleep);
            else {
                if (turn > 2) P::state = 2;
                if (turn > 4) P::size = 0;
                if (hw.what == Machine::SleepsSaving || quietWanted) { hw.level[0] = 16; hw.level[1] = 13; hw.refuses = sleepRefuses; }      // as after a start
                tell(kIOMessageSystemWillPowerOn);
                tell(kIOMessageSystemHasPoweredOn);
            }
        }
    } else turn = 0;
    if (hw.what == Machine::Modes) modes(governor);
    if (desk) {             // the same with threads on both groups
        for (unsigned t = 0; t < ms * 1000 && !desk->wanted; t += Desk::stride) passes(Desk::stride);
        desk->looked();
        const uint32_t who = desk->wanted;
        desk->wanted = 0;
        return who;
    }
    if (film) {             // until the time is up, or a core has asked
        for (unsigned t = 0; t < ms * 1000 && !film->wanted; t += Film::stride) film->step(Film::stride);
        const uint32_t who = film->wanted;
        film->wanted = 0;
        return who;
    }
    surface6::board.frames += films;
    surface6::board.disk += writes ? 50 : 0;
    if (seldomFrom && hw.us > seldomFrom * 1000000ull) surface6::board.seldom = 1;
    static uint64_t next, asked;
    if (hw.what != Machine::Burst) { next = asked = 0; IOSleep(ms); return 0; }
    if (asked && hw.us - asked < 1000) { if (hw.mhz(8) > burstTo) burstTo = hw.mhz(8); burstOther = hw.mhz(2); }
    if (!next) next = hw.us + 30000000;
    if (hw.us < next) { IOSleep(ms); return 0; }
    next = hw.us + 10000000;
    if (!(surface_clock_slow >> 8 & 1)) return 0;
    IOSleep(3);
    burstFrom = hw.mhz(8);
    asked = hw.us;
    ++bursts;
    return 1u << 8;
}
void SurfaceCPU::measure(void *p)
{
    auto &w = *static_cast<Work *>(p);
    const unsigned core = unsigned(&w - reinterpret_cast<Work *>(workBase));
    w.ticks = uint64_t(rounds) * 16 * 19200000 / (uint64_t(hw.mhz(core)) * 1000000);
    w.place = core / 6 << 16 | core % 6 << 8;
    w.done = 1;
}
static kern_return_t cpu_xcall(int n, void (*f)(void *), void *p)
{
    assert(n >= 0 && n < 12 && n != 3 && f && p);       // without a parameter the kernel stops (cpu_xcall_internal()); and the core that asks is not called
    if (hw.what == Machine::DeadCore && n == 9 && hw.rings) return KERN_SUCCESS;     // it never does it
    if (n < 6 && hw.mute) { --hw.mute; return KERN_FAILURE; }
    assert(!late.f || n != late.core);                  // it would answer both at once, with the clock from before
    if (n == late.core && hw.sets && !late.over) { late.over = true; late.f = f; late.p = p; late.at = late.after == ~0u ? ~0ull : hw.us + late.after; return KERN_SUCCESS; }
    onCore = n;
    hw.us += hw.listens;
    f(p);
    onCore = 3;
    return KERN_SUCCESS;
}
static void run(Machine::Case what, const char *before, unsigned seconds, void (*look)(), bool orderly = false)
{
    hw = Machine();
    hw.what = what;
    hw.chan[1] = 1;
    if (before) { hw.file = before; hw.have = true; }
    if (what == Machine::Lowered) { hw.limited[0] = true; hw.level[0] = 0; }
    for (unsigned i = 0; i < 12; ++i) processor_array[i] = coreMemory[i];
    surface6::board = {};
    surface6::PlatformClient::size = surface6::PlatformClient::looks = 0;
    surface6::PlatformClient::state = 2;
    hears = ends = nullptr;
    surface6::HeatNote::now = -1;
    for (unsigned n = 0; n < 2; ++n) surface6::ClockNote::say(n, 0, 0);
    if (what == Machine::OnBattery) surface6::board.power(false, 60, 9000, 1);
    if (what == Machine::Early || what == Machine::FallsSaving || what == Machine::FirstDeaf || what == Machine::SleepsSaving) surface6::board.wantedMode = 1;
    hw.limit = 9000000 + uint64_t(seconds) * 1000000;
    firstWanted = firstDone = 0;
    idleDue = false;
    firstGone = 0;
    auto *cpu = static_cast<SurfaceCPU *>(calloc(1, sizeof(SurfaceCPU)));
    new (cpu) SurfaceCPU();
    workBase = cpu->work;
    try { cpu->run(); hw.trail += "end"; } catch (Done) {}
    if (orderly) {
        // As reboot_kernel() does it, and the notices that come after the volumes are gone.
        const std::string word = hw.file;
        for (const UInt32 m : {UInt32(kIOMessageSystemWillSleep), UInt32(kIOMessageSystemHasPoweredOn)}) assert(!ends(ender, nullptr, m, nullptr, nullptr, 0));
        assert(hw.file == word);
        assert(!ends(ender, nullptr, kIOMessageSystemPagingOff, nullptr, nullptr, 0));
        const std::string trail = hw.trail;
        assert(!ends(ender, nullptr, kIOMessageSystemPagingOff, nullptr, nullptr, 0) && !ends(ender, nullptr, kIOMessageSystemWillRestart, nullptr, nullptr, 0) && hw.trail == trail);
    }
    look();
    heard = {};                 // the machine is gone
    SurfaceCPU::told = nullptr;
    for (uint64_t &v : surface6::QuietNote::film) v = 0;
    free(cpu);
}
// The lock screen for a minute, with a program started every GAP milliseconds; less than 0: of which the kernel says nothing.
// The desk for a minute and a half with the switch at QUIET, and MODE.
static unsigned deskBehind;         // threads in the background that never rest
static bool listensForBack() { return SurfaceCPU::told && SurfaceCPU::told->heardFor == SurfaceCPU::Back; }
static std::string quietSaid;      // what debug.surface_quiet_seen said at the end of the last one
static bool deskUtility;            // Desk::utility
static bool deskBeside;             // Desk::beside
static int deskIdle;                  // debug.surface_idle_clock meanwhile
static unsigned deskSeconds = 24;      // of each run; 90 for a comparison (argument "desk")
struct Worth { double watts, first, second, most, waited; unsigned event, changes, late, pictures, moved; uint64_t stood[3]; unsigned doubts; double turns; };       // TURNS: other arrangements in a minute
static Worth atDesk(int quiet, Desk::Scene scene, Desk::Event event, bool tell, unsigned mode = 0, unsigned hands = 0)
{
    static Worth w;
    static unsigned wantsMode;
    Desk d;
    desk = &d;
    d.scene = scene;
    d.event = event;
    d.behind = deskBehind;
    d.beside = deskBeside;
    d.utility = deskUtility;
    d.hands = hands;
    d.every = event == Desk::Mixed ? 2000 : deskSeconds < 60 ? 2500 : 5000;
    wantsMode = mode;            // 8: switched off after 16 seconds; 9: another one every four seconds, and at the end the balanced one
    passes = [](unsigned us) { desk->pass(us); surface6::board.wantedMode = wantsMode == 8 && hw.us > 25000000 ? quietWanted = 0 : wantsMode < 8 ? wantsMode : wantsMode == 8 ? 0 : hw.us < 21000000 ? hw.us / 2000000 % 3 : 0; surface6::board.external = 1; };
    quietWanted = quiet;
    idleWanted = deskIdle != 0;
    firstPlan = deskIdle == 2 ? 3 : 0;      // 2: with the first group's own channel
    for (uint64_t &v : surface6::QuietNote::ms) v = 0;
    surface6::QuietNote::changes = 0;
    run(Machine::Good, "ok", deskSeconds, [] {
        w = {desk->joules / desk->seconds, desk->ms[0] / desk->seconds, desk->ms[1] / desk->seconds, desk->most, desk->waited, desk->middle(), desk->changes, desk->late, desk->pictures, desk->moved, {}, unsigned(atoi(strstr(hw.has(" doubts="), " doubts=") + 8)), surface6::QuietNote::changes * 60 / desk->seconds};
        for (unsigned i = 0; i < 3; ++i) w.stood[i] = surface6::QuietNote::ms[i];
        sysctl_req r{nullptr, 0};
        assert(!surface6::QuietNote::show(nullptr, nullptr, 0, &r));
        quietSaid = sysctlSaid;
        assert(!SurfaceCPU::seen(nullptr, nullptr, 0, &r));
        assert(!hw.has("cpu state=5"));
    });
    desk = nullptr;
    passes = nullptr;
    quietWanted = idleWanted = 0;
    firstPlan = 0;
    static const char *scenes[] = {"wallpaper", "drag", "still", "film"}, *names[] = {"-", "program", "single", "twelve", "waits", "mixed"};
    if (tell) printf("%-9s quiet %d%s%s%s %-7s %.2f W, %4.0f + %4.0f MHz, all/one/little %5llu/%5llu/%5llu ms, %6.1f changes/s, it takes %6.1f ms, longest picture %5.1f ms, %u of %u late, %u moved, %.0f arrangements a minute\n", scenes[scene], quiet,
                     mode == 9 ? " modes" : mode == 8 ? " off" : mode ? " saver" : "", hands ? " hands" : "", deskIdle == 2 ? " idle, first" : deskIdle ? " idle" : deskBehind ? " behind" : "", names[event], w.watts, w.first, w.second, (unsigned long long)w.stood[0], (unsigned long long)w.stood[1], (unsigned long long)w.stood[2], double(w.changes) / deskSeconds, w.event / 1000.,
                     w.most / 1000, w.late, w.pictures, w.moved, w.turns);
    return w;
}
struct Seen { unsigned high, busiest, together, start, doubts; double longest, power; };
static Seen lockScreen(int floor, int gap, bool tell)
{
    static Seen s;
    Film f;
    film = &f;
    f.deaf = gap < 0;
    f.gap = unsigned(f.deaf ? -gap : gap);
    passes = [](unsigned us) { film->pass(us); };
    floorWanted = floor;
    run(Machine::Good, "ok", 60, [] {
        s = {};
        for (uint64_t b : film->busyUs) { const unsigned part = unsigned(b * 100 / film->all); if (part > s.busiest) s.busiest = part; s.together += part; }
        s.high = unsigned(film->at3436 * 100 / film->all);
        s.start = film->middle();
        s.longest = film->most;
        s.power = film->volts / film->all / 3436 / 3436 / 3436;
        const char *line = hw.has("doubts=");
        s.doubts = line ? unsigned(atoi(strstr(line, "doubts=") + 7)) : 0;
    });
    if (tell) printf("floor %4d, a program every %4d ms: %2u%% of the time at 3436 MHz or more, busiest core %u%%, together %u%%, doubts %u, a start %u us, longest picture %.0f us, power %.3f\n", floor, gap, s.high, s.busiest, s.together,
                     s.doubts, s.start, s.longest, s.power);
    floorWanted = 0;
    passes = nullptr;
    film = nullptr;
    return s;
}
#define SAYS(x) (hw.has(x) != nullptr)
int main(int argc, char **argv)
{
    // As the driver starts since 27.3-1.1.18. What follows says itself which rule it is about.
    assert(quietWanted == 2);
    quietWanted = 0;
    // The lower clock beside a film.
    assert(filmWanted == 0);
    filmWanted = 0;

    // What is in the background asks for less.
    assert(backWanted == 1500);
    backWanted = 0;

    // And longer work.
    assert(utilityWanted == 2841);
    utilityWanted = 0;

    // How long the work stays with the slower cores.
    assert(stayWanted == 1);

    // As it starts, with all of it: what the scheduler is listened to for, and the clock of cores without work only after a minute.
    assert(idleWanted == idleByItself);
    quietWanted = 2; backWanted = 1500; utilityWanted = 2841;
    static unsigned had;
    const auto reads = [] { sysctl_req r{nullptr, -1}; assert(!idleSwitch(nullptr, nullptr, 0, &r)); return r.got; };
    static int (*reading)();
    reading = reads;
    run(Machine::Good, "ok", 50, [] { assert(listensForBack() && !reading() && hw.has("cpuidle on=0 back=1") && !hw.has("cpuidle on=1")); });
    run(Machine::Good, "ok", 90, [] { assert(!listensForBack() && reading() == 1 && hw.has("cpuidle on=1 back=1 why=0") && !hw.has("cpu state=5") && hw.mhz(6) == 355 && hw.mhz(0) == 902); });
    // Three sleeps, the last one called off or not: nobody listens in them, and both uses are back behind each.
    for (const bool off : {false, true}) { calledOff = off; run(Machine::Sleeps, nullptr, 140, [] { assert(!listensForBack() && heard.csw && heard.state_update && reading() == 1 && hw.has("cpu state=6") && hw.mhz(6) == 355 && hw.mhz(0) == 902); }); }
    calledOff = false;
    // Every mode, the balanced one at the end (MODES counts the cores that rest without the levels; with them see atDesk() with 9); and a power processor that falls silent: nobody listens, and all the cores work.
    for (const unsigned m : {0u, 1u, 0u, 2u, 0u, 1u, 2u, 1u, 0u, 2u, 1u, 0u, 2u, 0u, 1u, 2u, 0u, 1u, 0u, 2u, 0u, 1u, 0u, 2u, 0u, 1u, 0u}) steps.push_back({m, true, 5, 450, false});
    stepsDone = 0;
    quietWanted = 0;
    run(Machine::Modes, nullptr, 30 + 4 * unsigned(steps.size()), [] { assert(stepsDone == steps.size() + 1 && hw.has("cpumode at=") && hw.has("cpuidle on=1") && !listensForBack() && heard.csw && !hw.has("state=5")); });
    steps.clear();
    quietWanted = 2;
    run(Machine::Falls, nullptr, 200, [] { assert(hw.has("cpu state=5") && !heard.csw && hw.cores == ~0ull); });
    // Root's word counts at once and for good, before the minute and after it.
    had = registered;
    idleWanted = 0;
    run(Machine::Good, "ok", 90, [] { assert(listensForBack() && !reading() && registered == had + 1); });
    idleWanted = 1;
    run(Machine::Good, "ok", 20, [] { assert(!listensForBack() && heard.csw && reading() == 1); });
    quietWanted = backWanted = utilityWanted = idleWanted = 0;
    stayWanted = 0;

    if (argc > 1 && !strcmp(argv[1], "desk")) {
        deskSeconds = 90;
        if (argc > 2) {          // "desk idle": with and without the clock of cores without work
            for (const auto scene : {Desk::Wallpaper, Desk::Drag, Desk::Still}) for (const auto event : {Desk::None, Desk::Program, Desk::Single, Desk::Twelve, Desk::Waits}) for (const int quiet : {0, 1, 2})
                for (deskIdle = 0; deskIdle < 2; ++deskIdle) atDesk(quiet, scene, event, true);
            for (const auto scene : {Desk::Wallpaper, Desk::Drag, Desk::Still}) { deskIdle = 2; atDesk(2, scene, Desk::None, true); atDesk(2, scene, Desk::Program, true); atDesk(2, scene, Desk::Waits, true); }
            for (const int quiet : {1, 2}) for (deskIdle = 0; deskIdle < 2; ++deskIdle) { atDesk(quiet, Desk::Wallpaper, Desk::None, true, 0, 400); atDesk(quiet, Desk::Still, Desk::None, true, 0, 400); }
            return 0;
        }
        for (const auto scene : {Desk::Wallpaper, Desk::Drag, Desk::Still}) for (const auto event : {Desk::None, Desk::Program, Desk::Single, Desk::Twelve, Desk::Waits}) {
            for (const int quiet : {0, 1, 2}) atDesk(quiet, scene, event, true);
            if (event == Desk::None) atDesk(0, scene, event, true, 1);
        }
        return 0;
    }
    using M = Machine;
    // The first start: three words on the disk, the clocks measured before the power processor is asked, then governed.
    run(M::Good, nullptr, 100, [] {
        assert(hw.trail == "ask set fast ok " && SAYS("cpu state=6 step=3 why=0") && SAYS("cpuruns first=1 second=1 nofast=0 why=0") && SAYS("cpucost n=1 from=0 c0=100 c1=101") && !SAYS("state=5") && SAYS("cpucache why=0 size=2800 state=1") && !SAYS("cpucachewake") && surface6::PlatformClient::looks == 1);
        assert(hw.lines[2].find("cpuclock round=1") != std::string::npos && hw.lines[2].find("c0=30") != std::string::npos);
        assert(surface6::HeatNote::now == 450);
        // What is told is what the model's groups run at, and no more than they may.
        for (unsigned n = 0; n < 2; ++n) assert(surface6::ClockNote::mhz[n] && surface6::ClockNote::mhz[n] / 20 == hw.mhz(6 * n) / 20 && surface6::ClockNote::mhz[n] <= surface6::ClockNote::cap[n]);
        assert(SAYS("cpulimits n=0 highest=0 lowest=0 start=16") && SAYS("cpulimits n=1 highest=0 lowest=0 start=13") && SAYS("cpudomain n=0 why=0 offers=3925868544 sustained=3417600 top=18 count=19 left=0"));
        assert(SAYS("cpudomain n=1 why=0 offers=3925868544 sustained=4032000 top=17 count=18 left=0"));
        assert(SAYS("cputrial n=1 place=17 want=4032 back=13 slow=40") && !hw.raises);
        // Little to do: at the floor, seldom changed.
        assert(hw.mhz(0) >= 900 && hw.mhz(0) < 1200 && hw.mhz(6) >= 900 && hw.mhz(6) < 1200 && hw.sets < 20 && !hw.ignored && surface6::mostNeed < 400 && surface6::Told::on && surface6::Told::turns == 1);
    });
    if (argc > 1) for (auto &l : hw.lines) fputs(l.c_str(), stdout);
    // Again: no word is written, and nothing is left out.
    run(M::Good, "ok", 80, [] { assert(hw.trail.empty() && SAYS("cpu state=6")); });
    // 27.3-1.1.5. The journal's first file is full: one record in five minutes, and its times are those of all the five minutes, not of the last ten seconds.
    seldomFrom = 100;
    run(M::Good, "ok", 1100, [] {
        std::vector<unsigned> sums;
        unsigned moves = 0, records = 0;
        for (auto &l : hw.lines) {
            unsigned n, low, middle, high, most;
            if (const char *t = strstr(l.c_str(), "cputime n="); t && strstr(t, "cluster=0") && sscanf(t, "cputime n=%u", &n) == 1 && sscanf(strstr(t, "low="), "low=%u middle=%u high=%u most=%u", &low, &middle, &high, &most) == 4)
                sums.push_back(low + middle + high + most);
            if (sums.size() > 9) { moves += l.find("cpumoves") != std::string::npos; records += l.find("cpugov") != std::string::npos; }
        }
        assert(sums.size() >= 12 && sums.size() <= 14 && records == 2 && moves <= 3);
        for (size_t i = 1; i < sums.size(); ++i) assert(sums[i] > 9000 && sums[i] < 11000 ? i < 9 : sums[i] > 295000 && sums[i] < 305000);
    });
    // A clock that moves every few seconds: of all the moves of five minutes the last eight, in one line before the record.
    run(M::Burst, "ok", 1100, [] {
        unsigned lines = 0, records = 0, at = 0;
        for (auto &l : hw.lines) {
            unsigned when = 0, v[16]{};
            if (const char *g = strstr(l.c_str(), "cpugov n="); g && sscanf(strstr(g, "at="), "at=%u", &when) == 1 && when > 110000) ++records, at = when;
            const char *m = strstr(l.c_str(), "cpumoves t0=");
            if (!m || sscanf(m, "cpumoves t0=%u p0=%u t1=%u p1=%u t2=%u p2=%u t3=%u p3=%u t4=%u p4=%u t5=%u p5=%u t6=%u p6=%u t7=%u p7=%u", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8, v + 9, v + 10,
                             v + 11, v + 12, v + 13, v + 14, v + 15) != 16 || v[0] < 120000) continue;
            ++lines;
            for (unsigned i = 2; i < 16; i += 2) assert(v[i] >= v[i - 2]);
            assert(v[14] > at + 280000);                // the newest, just before the next record
        }
        assert(records == 3 && lines >= 2 && lines <= 3);
    });
    seldomFrom = 0;
    // After a sleep the processors' share is looked at once, and turned on again where it is off.
    run(M::Sleeps, nullptr, 100, [] {
        assert(SAYS("cpucachewake why=0 size=2800 state=1 lost=0") && SAYS("cpucachewake why=0 size=2800 state=1 lost=1") && SAYS("cpucachewake why=0 size=2800 state=1 lost=2"));
        assert(surface6::PlatformClient::looks == 4 && SAYS("cpu state=6") && hw.trail == "ask set fast ok ");
    });
    if (argc > 1) for (auto &l : hw.lines) if (l.find("cpucachewake") != std::string::npos) fputs(l.c_str(), stdout);
    // It does not come on again: said, and everything else goes on.
    run(M::Refuses, nullptr, 100, [] { assert(SAYS("cpucachewake why=5 size=2800 state=2 lost=1") && SAYS("cpucachewake why=5 size=0 state=2 lost=2") && SAYS("cpu state=6")); });
    // The highest level is not reached; that is the firmware's to decide.
    run(M::Capped, nullptr, 80, [] { assert(SAYS("cpu state=6") && hw.trail == "ask set fast ok "); });
    // The clocks do not follow: the boot's levels again, and hands off.
    run(M::Deaf, nullptr, 80, [] { assert(SAYS("cpu state=5 step=4 why=17") && SAYS("cpuruns first=0 second=0") && hw.level[0] == 16 && hw.level[1] == 13 && hw.trail == "ask set fast ok end"); });
    // They follow, but take their time.
    run(M::Slow, nullptr, 80, [] { assert(SAYS("cpu state=6") && !SAYS("state=5")); });
    // The second cluster stays where it is, or its way is another: the first alone is governed.
    run(M::FastDeaf, nullptr, 80, [] { assert(SAYS("cpuruns first=1 second=0 nofast=0 why=17") && SAYS("cpu state=6") && hw.level[1] == 13 && hw.mhz(0) < 1200 && hw.trail == "ask set fast ok "); });
    run(M::NoFast, nullptr, 80, [] { assert(SAYS("cpuruns first=1 second=0 nofast=0 why=0") && SAYS("cpu state=6") && !surface6::Told::turns && !hw.rungs && hw.trail == "ask set ok "); });
    // 27.3-1.1.5. A restart in order less than a minute after the first start, as 27.3-1.1.4 had it: the checks were passed, and the next start finds "ok".
    run(M::Good, nullptr, 20, [] { assert(hw.trail == "ask set fast ok " && hw.file == "ok" && SAYS("cpu state=6") && SAYS("cpuruns first=1 second=1 nofast=0 why=0 again=0")); }, true);
    // The machine dies there instead: the word stays.
    run(M::Good, nullptr, 20, [] { assert(hw.trail == "ask set fast " && hw.file == "fast" && SAYS("cpu state=6")); });
    // The next start tries once more, whichever step it was, and after a minute, or a restart in order, all is well for good.
    for (const char *w : {"ask", "set", "fast"}) for (const bool inOrder : {false, true})
        run(M::Good, w, inOrder ? 20 : 80, [] { assert(hw.trail == "ask2 set2 fast2 ok " && SAYS("cpuruns first=1 second=1 nofast=0 why=0 again=1") && SAYS("cpu state=6")); }, inOrder);
    // It dies there a second time: the word says so,
    run(M::Good, "fast", 20, [] { assert(hw.trail == "ask2 set2 fast2 " && hw.file == "fast2"); });
    // Restarted in order while the checks are still going on, or after the clocks were given up: nothing is excused.
    for (const unsigned early : {0u, 1u}) run(M::Good, nullptr, early, [] { assert(hw.trail.find("ok") == std::string::npos || SAYS("cpuruns first=1")); }, true);
    run(M::Falls, nullptr, 200, [] { assert(SAYS("cpu state=5") && hw.trail == "ask set fast end" && hw.file == "fast"); }, true);
    run(M::FastDeaf, nullptr, 20, [] { assert(SAYS("cpuruns first=1 second=0 nofast=0 why=17") && hw.trail == "ask set fast ok "); }, true);
    // and from then on, now and later, only the first cluster is governed. A restart in order does not change that.
    for (const char *w : {"fast2", "nofast"}) for (const bool inOrder : {false, true})
        run(M::Good, w, 80, [] { assert(SAYS("cpuruns first=1 second=0 nofast=1 why=0 again=0") && SAYS("cpu state=6") && !hw.rungs && hw.trail == "nofast " && hw.mhz(0) < 1200); }, inOrder);
    // What 27.3-0.0.3 got: an answer, but no table. No level is set.
    run(M::NoTable, nullptr, 80, [] { assert(SAYS("cpu state=5 step=1 why=16") && !hw.sets && hw.level[0] == 16 && hw.trail == "ask ok end"); });
    // The second time ended in the middle, too: the power processor hears nothing.
    run(M::Good, "ask2", 80, [] { assert(SAYS("cpu state=2 step=0 why=97") && !hw.rings && SAYS("cpuclock round=1")); });
    run(M::Good, "set2", 80, [] { assert(SAYS("cpu state=2 step=0 why=115") && !hw.rings); });
    // It falls silent within the first minute: the next start leaves it alone.
    run(M::Falls, nullptr, 200, [] { assert(SAYS("cpu state=6") && SAYS("cpu state=5") && hw.trail == "ask set fast end" && surface6::HeatNote::now == -1 && !surface6::ClockNote::mhz[0] && !surface6::ClockNote::cap[1]); });
    // A limit that somebody has left: raised, and the clocks follow.
    run(M::Lowered, nullptr, 80, [] { assert(hw.raises == 1 && SAYS("cpuraised n=0 why=0 status=0 was=0 now=18") && SAYS("cpu state=6") && SAYS("cputrial n=0 place=18 want=3417 back=18 slow=34")); });
    // The kernel's account is not what it was taken for; a core that does not answer.
    run(M::Garbage, nullptr, 80, [] { assert(SAYS("cpu state=5 step=3 why=19") && SAYS("cpuaccount core=") && !surface6::Told::on && surface6::Told::turns == 2 && hw.level[0] == 16 && hw.level[1] == 13); });
    // 27.3-1.1.17. A core that says nothing for 100 ms while the first levels are tried: its group gets the level of the start back and is left alone, the other one is governed. What it says later counts for
    // nothing, and it is not asked again before.
    late = {4, 300000};
    run(M::Good, nullptr, 130, [] { assert(SAYS("cpuruns first=0 second=1 nofast=0 why=20") && hw.mhz(0) == 3072 && !late.f && !SAYS("cpu state=5") && SAYS("cpuclock round=4")); });
    late = {4, ~0u};
    run(M::Good, nullptr, 130, [] { assert(SAYS("cpuruns first=0 second=1 nofast=0 why=20") && hw.mhz(0) == 3072 && hw.mhz(6) >= 3400 && late.f && SAYS("cpu state=5 step=4 why=20")); });      // and a minute later it is over, as before
    late = {};
    run(M::DeadCore, nullptr, 80, [] { assert(SAYS("cpu state=5 step=1 why=20") && hw.trail == "ask end" && !hw.sets); });
    // On the battery with much to do: the highest levels, as on the mains.
    run(M::OnBattery, nullptr, 80, [] { assert(SAYS("supply=1") && hw.level[0] == 18 && hw.level[1] == 17 && surface6::mostNeed == 4032); });
    // A core that works after a pause: its cluster has as much as frames get before the next look, the other stays, and it comes down again.
    run(M::Burst, nullptr, 100, [] {
        assert(bursts >= 5 && burstFrom < 1200 && burstTo >= 3000 && burstOther < 1200 && hw.mhz(6) < 1200 && atoi(strstr(hw.has("quick="), "quick=") + 6) >= 5);
        assert(surface_clock_slow == 0xfff);
    });
    run(M::OnBattery, nullptr, 80, [] { assert(!surface_clock_slow); });        // at the highest level nobody has to ask
    // 27.3-1.1.7, debug.surface_floor: with pictures the second group stays at the clock of its start, 3436 MHz, or as low as somebody lets it; not while the disk works, and with the switch at 0 as before.
    for (const int wrong : {999, 4001, -1}) { sysctl_req r{&wrong, -1}; assert(floorSwitch(nullptr, nullptr, 0, &r) == EINVAL && !r.got && !floorWanted); }
    films = true;
    run(M::Good, "ok", 60, [] { assert(hw.mhz(6) >= 3400 && hw.mhz(6) < 3460 && hw.mhz(0) >= 3000 && hw.mhz(0) < 3100); });
    for (const int to : {3000, 1800}) {
        sysctl_req r{&to, -1};
        assert(!floorSwitch(nullptr, nullptr, 0, &r) && floorWanted == to);
        static int floor;
        floor = to;
        run(M::Good, "ok", 60, [] { assert(int(hw.mhz(6)) >= floor - 10 && int(hw.mhz(6)) < floor + 250 && int(hw.mhz(0)) >= floor - 10 && hw.mhz(0) < 3100); });
        writes = true;
        run(M::Good, "ok", 60, [] { assert(hw.mhz(6) >= 3400 && hw.mhz(6) < 3460); });
        writes = false;
    }
    floorWanted = 0;
    films = false;
    // 27.3-1.1.8. The lit lock screen (wallpaper.inc). Without a lower floor it is as its journals have it; with one of 3000 the second group stays there, and a program that is started takes no longer.
    // 27.3-1.1.11: the balanced mode by need, on a desk with threads on both groups.
    for (const int wrong : {-1, 3}) { sysctl_req r{&wrong, -1}; assert(quietSwitch(nullptr, nullptr, 0, &r) == EINVAL && !r.got && !quietWanted); }
    for (const auto scene : {Desk::Wallpaper, Desk::Drag, Desk::Still}) for (const auto event : {Desk::None, Desk::Program, Desk::Single, Desk::Twelve, Desk::Waits}) {
        const Worth was = atDesk(0, scene, event, argc > 1), one = atDesk(1, scene, event, argc > 1), two = atDesk(2, scene, event, argc > 1);
        assert(was.stood[0] && !was.stood[1] && !was.stood[2] && one.stood[1] > (event == Desk::Twelve ? 15000 : 20000) && !one.stood[2] && (scene == Desk::Drag ? !two.stood[2] : two.stood[2] > (event == Desk::Twelve ? 10000 : 13000)));      // a picture at every refresh stays where it is
        for (const Worth *w : {&one, &two}) {
            assert(w->watts < was.watts && w->changes < 25 * deskSeconds && w->late <= was.late + was.late / 8 && w->most <= was.most + 1500);
            // At most so much longer, once: what a burst needs to be told from a picture's, and for twelve threads until the other group has its clock.
            assert(w->event + (event == Desk::Program && scene != Desk::Drag ? 1000 : 0) <= was.event + (event == Desk::Program || (event == Desk::Waits && scene == Desk::Still) ? 0 : event == Desk::Single ? 6000 : event != Desk::Twelve ? 5000 : scene == Desk::Drag ? 8000 : 3500));
        }
        if (event == Desk::None) {
            assert(one.changes < 2 * was.changes + 30 && two.changes < 2 * was.changes + 80);
            for (const Worth *w : {&one, &two}) assert(w->doubts <= w->pictures + w->pictures / 8 || scene == Desk::Still);      // one second look for a picture, not two
            if (scene == Desk::Drag) assert(one.watts < was.watts * .8 && two.watts < was.watts * .8);
            if (scene == Desk::Wallpaper) assert(one.watts < was.watts * .65 && two.watts < was.watts * .4 && one.second < 2300 && one.first < 1000 && two.first < 2300 && two.second < 450);
        }
    }
    // 27.3-1.1.17. What comes between beside a film on the Surface: most of it is no reason for the other group, and a request for the disk alone is none. It was 73 arrangements a minute and 0.82 W.
    for (const auto scene : {Desk::Wallpaper, Desk::Drag}) {
        const Worth one = atDesk(1, scene, Desk::Mixed, argc > 1), two = atDesk(2, scene, Desk::Mixed, argc > 1);
        assert(!surface6::QuietNote::of[surface6::CpuQuiet::Disk] && !two.late && two.event <= one.event + 500 && two.most <= one.most + 500);
        if (scene == Desk::Drag) assert(!two.stood[2] && !two.moved && two.turns < 20);
        else assert(two.turns < 60 && two.stood[2] > 15000 && two.watts < one.watts - .25);
    }
    // A disk that goes on working gets all cores, in the second look.
    {
        surface6::DiskWatch d;
        assert(d.look(0, 100) == false && d.look(40, 108) && d.hard && !d.on && d.look(41, 116) && !d.hard && !d.on && d.look(70, 124) && d.hard && !d.on && d.look(100, 132) && d.hard && d.on);
        surface6::CpuQuiet q;
        surface6::CpuQuiet::Signs none{false, false, false, false, 0, 500, 400}, busy = none, heavy = none, full = none;
        busy.busy = true; heavy.steady = 1400; full.work = 4000;
        unsigned t = 1000;
        q.leave(t);
        while (t < 2500) (void)q.look(2, none, t += 8);
        assert(q.who == surface6::CpuQuiet::Little && q.changes == 2);
        assert(q.look(2, busy, t += 8) == surface6::CpuQuiet::Little && q.look(2, none, t += 8) == surface6::CpuQuiet::Little && q.look(2, busy, t += 8) == surface6::CpuQuiet::Little);     // one look each
        assert(q.look(2, busy, t += 8) == surface6::CpuQuiet::One && q.why == surface6::CpuQuiet::Busy);
        for (const unsigned from = t; t < from + 2000;) assert(q.look(2, heavy, t += 8) == surface6::CpuQuiet::One);        // a picture at every refresh
        for (const unsigned from = t; t < from + 700;) (void)q.look(2, none, t += 8);
        assert(q.who == surface6::CpuQuiet::Little);
        for (const unsigned from = t; t < from + 2000;) assert(q.look(2, full, t += 8) == surface6::CpuQuiet::Little);      // 4000 MHz are still enough there, and too much to begin with
        full.work = 5000;
        for (const unsigned from = t; t < from + 1000;) (void)q.look(2, full, t += 8);
        assert(q.who == surface6::CpuQuiet::One && q.why == surface6::CpuQuiet::Work);
    }
    // A hand: the usual clock at once, and a while after it is gone the low one again.
    for (const int quiet : {1, 2}) {
        const Worth w = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1, 0, 4000);
        assert(w.waited < 1000 && w.stood[quiet] > 10000);
    }
    // Twelve threads at once while a hand has the clock up already: seen after 3 ms and not at the next look.
    for (const int quiet : {1, 2}) {
        const Worth was = atDesk(0, Desk::Drag, Desk::Twelve, argc > 1, 0, 400), w = atDesk(quiet, Desk::Drag, Desk::Twelve, argc > 1, 0, 400);
        assert(w.event < was.event + 6500 && w.watts < was.watts && w.changes < 5 * deskSeconds && w.late <= was.late + was.late / 8);      // and nothing goes to and fro under that hand
    }
    // Switched off in the middle: as it was before.
    { const Worth w = atDesk(2, Desk::Wallpaper, Desk::None, argc > 1, 8); assert(w.stood[2] > 5000 && hw.cores == ~0ull && hw.mhz(6) > 3400 && hw.mhz(0) > 3000 && !surface6::board.calm); }
    // From each arrangement into every mode and back; the scheduler's own checks are in machine.inc.
    // The saving and the performance mode know no levels: the same to the last figure with 1 and 2, and with 0 but for the first 30 ms, until the mode that is wanted has been read.
    for (const unsigned mode : {1u, 2u}) for (const auto event : {Desk::None, Desk::Program}) {
        const Worth none = atDesk(0, Desk::Wallpaper, event, argc > 1, mode), one = atDesk(1, Desk::Wallpaper, event, argc > 1, mode), two = atDesk(2, Desk::Wallpaper, event, argc > 1, mode);
        assert(two.watts == one.watts && two.first == one.first && two.second == one.second && two.event == one.event && two.most == one.most && !two.stood[1] && !two.stood[2]);
        assert(std::abs(one.watts - none.watts) < none.watts / 1000 && one.event == none.event && one.most == none.most);
    }
    for (const int quiet : {1, 2}) { const Worth w = atDesk(quiet, Desk::Wallpaper, Desk::Program, argc > 1, 9); assert(w.stood[quiet] > 3000 && hw.cores == (quiet == 2 ? 0x3full : 0xfc0ull)); }
    // 27.3-1.1.14: cores without work have the lowest clock.
    for (const int wrong : {-1, 2}) { sysctl_req r{&wrong, -1}; assert(idleSwitch(nullptr, nullptr, 0, &r) == EINVAL && !idleWanted); }
    for (const auto scene : {Desk::Wallpaper, Desk::Drag, Desk::Still}) for (const auto event : {Desk::None, Desk::Program, Desk::Waits}) for (const int quiet : {0, 1}) {
        if (!quiet && event != Desk::None) continue;
        deskIdle = 0;
        const Worth was = atDesk(quiet, scene, event, argc > 1);
        deskIdle = 1;
        const Worth now = atDesk(quiet, scene, event, argc > 1);
        deskIdle = 0;
        assert(now.watts < was.watts - .03 && now.event <= was.event + 1000 && now.late <= was.late && now.most <= was.most + 300);
    }
    // In every mode and back, in a sleep and behind it, and when the power processor falls silent: taken off in time, and nobody keeps the lowest clock who has work (the desk would be late).
    deskIdle = 1;
    { const unsigned had = registered; const Worth w = atDesk(2, Desk::Wallpaper, Desk::Program, argc > 1, 9); assert(registered - had > 2 && w.late == 0 && w.most < 6000); }
    deskIdle = 0;
    // The first group's own channel.
    for (const int wrong : {-1, 2, 3, 4}) { firstDone = 0; sysctl_req r{&wrong, -1}; assert(firstSwitch(nullptr, nullptr, 0, &r) == EINVAL && !firstWanted); }
    idleWanted = 0;
    firstPlan = 4;
    run(M::Good, "ok", 12, [] {
        assert(!firstSaid[0] && !firstSaid[1] && !firstSaid[2] && !firstSaid[3] && !firstDone && SAYS("cpufirst step=1 why=0 direct=0") && SAYS("cpufirst step=2 why=0 direct=0") && SAYS("cpufirst step=3 why=0 direct=1"));
        assert(hw.firstTrail == "same0 fine1 other1 other2 fine3 " && hw.firstFile == "fine");       // the word is on the disk before each of the first writes
        assert(hw.mhz(0) == 902);
    });
    firstPlan = 3;
    run(M::Good, "ok", 12, [] { assert(firstDone == 3 && hw.firstRungs > 3 && hw.mhz(0) == 902); const unsigned had = hw.rings; (void)had; });
    firstLies = true;
    run(M::Good, "ok", 12, [] { assert(SAYS("cpufirst step=1 why=3 direct=0") && !hw.firstRungs && hw.firstTrail.empty() && firstSaid[1] == EINVAL && firstSaid[2] == EINVAL && hw.mhz(0) == 902); });
    firstLies = false; firstDeaf = true;
    run(M::Good, "ok", 12, [] { assert(SAYS("cpufirst step=3 why=6 direct=0") && hw.firstTrail == "same0 fine1 other1 " && hw.firstRungs == 2 && hw.mhz(0) == 902); });
    // The first write alone, and the next start may go on; one in whose middle the machine stood still may not.
    firstDeaf = false; firstPlan = 2;
    static std::string left;
    run(M::Good, "ok", 12, [] { left = hw.firstFile; assert(firstDone == 2 && left == "fine" && hw.firstRungs == 1); });
    firstOld = left; firstPlan = 3;
    run(M::Good, "ok", 12, [] { assert(firstDone == 3); });
    firstOld.clear();
    // A core that does not take the call is asked again; if none is measured, that is no proof.
    firstMute = 6;
    run(M::Good, "ok", 12, [] { assert(firstDone == 3); });
    firstMute = 200;
    run(M::Good, "ok", 12, [] { assert(SAYS("cpufirst step=2 why=7 direct=0") && hw.mhz(0) == 902); });
    firstMute = 0;
    firstAstray = true;
    run(M::Good, "ok", 16, [] { assert(!firstAstray && firstDone == 3 && firstWanted == 3); });
    // The level from before does not come back at once: then the driver knows that it is another one, and the next look sets it.
    for (firstRefuses = 1; firstRefuses <= 4; ++firstRefuses) run(M::Good, "ok", 12, [] { assert(SAYS("cpufirst step=1 why=2 direct=0") && !hw.refuses && hw.mhz(0) == 902 && hw.rings < 100); });      // and once it is right nothing more is sent
    firstRefuses = 0;
    // Requests that come while one is waiting, or after a step that has failed.
    {
        const auto ask = [](int to) { sysctl_req r{&to, -1}; return firstSwitch(nullptr, nullptr, 0, &r); };
        firstWanted = firstDone = 2; assert(!ask(0) && ask(3) == EBUSY && !firstWanted);        // 0 is on its way
        firstWanted = 3; firstDone = 1; assert(ask(2) == EBUSY && firstWanted == 3);
        firstWanted = firstDone = 2; assert(ask(2) == EINVAL && ask(1) == EINVAL && !ask(3) && firstWanted == 3);
        firstWanted = 2; firstDone = 9; assert(ask(3) == EINVAL && ask(1) == EINVAL && !ask(0) && firstWanted == 2);
        firstWanted = firstDone = 0;
    }
    firstLate = true;
    run(M::Good, "ok", 12, [] { assert(SAYS("cpufirst step=3 why=5 direct=0") && hw.firstRungs == 2 && hw.mhz(0) == 902); });     // the level that was comes back by message
    firstLate = false; firstOld = "other";
    run(M::Good, "ok", 12, [] { assert(SAYS("cpufirst step=2 why=4 direct=0") && !hw.firstRungs && firstSaid[2] == EINVAL); });
    firstOld.clear(); firstPlan = 0;
    {
        for (const auto scene : {Desk::Wallpaper, Desk::Still}) {
        deskIdle = 1;
        const Worth was = atDesk(2, scene, Desk::None, argc > 1);
        deskIdle = 2;
        const Worth now = atDesk(2, scene, Desk::None, argc > 1);
        deskIdle = 0;
        assert(now.watts < was.watts - (scene == Desk::Still ? .01 : .03) && !now.late && now.most < 8300);        // one picture falls into the steps, which set 1536 MHz for a moment
        }
    }
    {   // 27.3-1.1.17. Cores that have no work and have not said so are asked again, or their group would never fall. And what the sysctl says of it.
        deskIdle = 1;
        const Worth good = atDesk(1, Desk::Wallpaper, Desk::None, argc > 1);
        // Nobody is asked again who speaks for himself, also if he has a little work whenever the driver looks.
        const auto asked = [] { return atoi(strstr(sysctlSaid.c_str(), "asked=") + 6); };
        assert(asked() < 5);
        deskBeside = true;
        (void)atDesk(1, Desk::Still, Desk::None, argc > 1);
        deskBeside = false;
        assert(asked() < 5);
        // Another limit, beside a film whose rests are 7.8 ms at the longest in this model.
        { const int to = 20000; sysctl_req r{&to, -1}; assert(!restSwitch(nullptr, nullptr, 0, &r) && idleRest == to); }
        assert(atDesk(1, Desk::Wallpaper, Desk::None, argc > 1).changes < good.changes / 20 && sysctlSaid.find(" rest=20000 ") != std::string::npos);
        idleRest = idleRestBuiltIn;
        // Also those that had said something before the kernel was last told to listen: other modes come and go.
        const Worth modes = atDesk(1, Desk::Wallpaper, Desk::None, argc > 1, 9);
        mumbles = true;
        const Worth quietly = atDesk(1, Desk::Wallpaper, Desk::None, argc > 1, 9);
        assert(mumbled >= 33 && quietly.changes > modes.changes * 9 / 10);
        mumbled = 0;
        const Worth odd = atDesk(1, Desk::Wallpaper, Desk::None, argc > 1);
        mumbles = false;
        deskIdle = 0;
        {
            assert(sysctlSaid.size() < 1200);
            if (argc > 1) puts(sysctlSaid.c_str());
            for (const char *key : {"on=1", " why=0", " rest=1000", " asked=", " falls1=", " working1=", " target1=", " lowest1=", " written1=", " last1=", " longest1=", " lasts1=", " cores="}) assert(sysctlSaid.find(key) != std::string::npos);
            assert(sysctlSaid.find(" asked=0 ") == std::string::npos);
        }
        assert(mumbled >= 11 && odd.changes > good.changes * 9 / 10 && odd.watts < good.watts + .02);
    }
    // 27.3-1.1.18, debug.surface_film_floor. Beside a film the clock is lower and no picture late; a window that moves by itself and a hand have what they had.
    for (const int wrong : {-1, 999, 4001}) { sysctl_req r{&wrong, -1}; assert(mhzSwitch(nullptr, &filmWanted, 1000, &r) == EINVAL && !filmWanted); }
    for (const int wrong : {-1, 299, 4001}) { sysctl_req r{&wrong, -1}; assert(mhzSwitch(nullptr, &backWanted, 300, &r) == EINVAL && !backWanted && mhzSwitch(nullptr, &utilityWanted, 300, &r) == EINVAL && !utilityWanted); }
    for (const int quiet : {1, 2}) {
        const Worth film = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1), moves = atDesk(quiet, Desk::Drag, Desk::None, argc > 1), hand = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1, 0, 3000);
        for (const int to : {1900, 1690}) {
            sysctl_req r{&to, -1};
            assert(!mhzSwitch(nullptr, &filmWanted, 1000, &r) && filmWanted == to);
            const Worth now = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1);
            assert(now.watts < film.watts - .04 && !now.late && now.most < 7000 && surface6::QuietNote::film[quiet == 1] == 0);      // the count is of this run alone
            const Worth same = atDesk(quiet, Desk::Drag, Desk::None, argc > 1);
            assert(same.late <= moves.late && same.most <= moves.most + 100 && same.watts > moves.watts - .01 && same.second > moves.second - 10);
            const Worth touched = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1, 0, 3000);
            assert(touched.waited <= hand.waited + 1000 && !touched.late && touched.watts < hand.watts);
        }
        filmWanted = 0;
    }
    {   // The rule itself: a second of quiet after a hand and after no pictures at all; heavy pictures and the disk end it only for as long as they last.
        using G = surface6::CpuGovernor;
        G g;
        surface6::PowerLimit p;
        const unsigned khz[] = {355000, 902000, 1536000, 1690000, 1900000, 2208000, 3072000, 3436000, 4032000};
        g.table(9, khz, 7);
        g.need = true;
        unsigned t = 1000;
        const auto looks = [&](unsigned n, unsigned busy, bool frames = true) { for (unsigned i = 0; i < n; ++i) g.at = g.next(busy, busy, frames, p, t += 8); };
        looks(1, 20); g.film = 1690;
        looks(100, 20); assert(!g.easy && g.filmNo == G::Wait && g.mhz[g.at] == 2208);
        looks(60, 20); assert(g.easy && g.filmNo == G::Easy && g.mhz[g.at] == 1690);
        looks(1, 80); assert(g.easy);                               // one burst
        looks(20, 20); assert(g.easy && g.mhz[g.at] == 1690);
        looks(2, 80); assert(!g.easy && g.filmNo == G::Heavy && g.mhz[g.at] >= 2208);       // pictures that are heavy each time
        looks(200, 80); assert(!g.easy && g.mhz[g.at] >= 2208);
        looks(25, 20); assert(g.easy);                              // and no second of waiting behind them
        g.disk = g.input = true; looks(1, 20); assert(!g.easy && g.filmNo == G::Disk);
        g.disk = g.input = false; looks(1, 20); assert(g.easy);
        g.input = true; looks(1, 20); assert(!g.easy && g.filmNo == G::Hand && g.mhz[g.at] >= 3072);
        g.input = false; looks(100, 20); assert(!g.easy && g.filmNo == G::Wait);
        looks(60, 20); assert(g.easy);
        looks(1, 20, false); assert(!g.easy && g.filmNo == G::NoPictures);
        looks(100, 20); assert(!g.easy);
        g.film = 0; looks(200, 20); assert(!g.easy && g.mhz[g.at] == 2208);
    }
    {   // 27.3-1.1.19. The film as it is on the Surface, where the rule of 27.3-1.1.18 allowed the lower floor for 20 % of the time in this model and for 32 to 45 there.
        filmWanted = 1900;
        for (auto &v : surface6::QuietNote::filmNo) v = 0;
        (void)atDesk(2, Desk::Film, Desk::None, argc > 1);
        uint64_t all = 0;
        for (const uint64_t v : surface6::QuietNote::filmNo) all += v;
        assert(surface6::QuietNote::filmNo[0] * 100 > all * 93 && surface6::QuietNote::filmNo[surface6::CpuGovernor::Hand] == 0);
        for (const char *key : {" filmno=", " filmends="}) assert(quietSaid.find(key) != std::string::npos);
        // A hand has what it had: the usual clock at once, and a second of quiet behind it.
        for (auto &v : surface6::QuietNote::filmNo) v = 0;
        const Worth touched = atDesk(2, Desk::Film, Desk::None, argc > 1, 0, 3000);
        filmWanted = 0;
        const Worth hand = atDesk(2, Desk::Film, Desk::None, argc > 1, 0, 3000);
        assert(touched.waited <= hand.waited + 1000 && surface6::QuietNote::filmNo[surface6::CpuGovernor::Hand] > 1000 && surface6::QuietNote::filmNo[surface6::CpuGovernor::Wait] > 1000);
        // debug.surface_quiet_stay: less for the faster group, no picture more that is late, and what has to be quick is hardly slower.
        for (const int wrong : {-1, 2}) { sysctl_req r{&wrong, -1}; assert(staySwitch(nullptr, nullptr, 0, &r) == EINVAL && !stayWanted); }
        struct One { Desk::Scene scene; Desk::Event event; unsigned hands; } some[] = {{Desk::Film, Desk::None, 0}, {Desk::Film, Desk::Program, 0}, {Desk::Film, Desk::Single, 0}, {Desk::Film, Desk::None, 3000},
            {Desk::Wallpaper, Desk::Mixed, 0}, {Desk::Still, Desk::Mixed, 0}, {Desk::Still, Desk::Single, 0}, {Desk::Drag, Desk::Mixed, 0}};
        for (const auto &x : some) {
            stayWanted = 0;
            const Worth before = atDesk(2, x.scene, x.event, argc > 1, 0, x.hands);
            const int to = 1;
            sysctl_req r{&to, -1};
            assert(!staySwitch(nullptr, nullptr, 0, &r) && stayWanted == 1);
            const Worth after = atDesk(2, x.scene, x.event, argc > 1, 0, x.hands);
            assert(x.scene == Desk::Drag ? after.watts < before.watts + .01 : after.watts < before.watts * .97);
            assert(after.late <= before.late + 5 && after.most <= before.most + 300 && after.event <= before.event + 3500 && after.waited <= before.waited + 1000);
        }
        // The lower floor saves something only with that: a burst takes longer with it, and sent the work to the faster group twice as often.
        stayWanted = 1;
        const Worth high = atDesk(2, Desk::Film, Desk::None, argc > 1);
        filmWanted = 1900;
        const Worth low = atDesk(2, Desk::Film, Desk::None, argc > 1);
        assert(low.watts < high.watts * .99);
        filmWanted = stayWanted = 0;
    }
    // debug.surface_background. A thread in the background fills a core while a film is shown: the clock is the film's own, and the pictures are as they were. With as many as there are cores, too.
    for (const int quiet : {1, 2}) {
        const Worth film = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1);
        for (const unsigned n : {1u, 6u, 12u}) {
            deskBehind = n;
            const Worth was = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1);
            backWanted = 1500;
            const Worth now = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1);
            const unsigned seen = surface6::QuietNote::back[quiet == 1];
            const Worth starts = atDesk(quiet, Desk::Wallpaper, Desk::Program, argc > 1);
            assert(was.watts > now.watts * 2 && !now.late && now.most <= film.most + 200 && starts.event < 12500 && !starts.late && seen > 50);
            assert((quiet == 1 ? now.second < film.second + 20 && now.first < 950 : now.first < film.first + 20));
            backWanted = deskBehind = 0;
        }
    }
    // 27.3-1.1.19. Work of the class "utility" has a limit of its own, and each of the two switches is for its own kind alone.
    for (const int quiet : {1, 2}) {
        deskBehind = 1;
        const Worth film = [&] { deskBehind = 0; const Worth w = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1); deskBehind = 1; return w; }();
        deskUtility = true; backWanted = 1500;
        const Worth other = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1);
        assert(other.second > 3900 && surface6::QuietNote::utility[0] + surface6::QuietNote::utility[1] == 0);        // not held back, and not told apart
        utilityWanted = 2400;
        const Worth held = atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1);
        const unsigned seen = surface6::QuietNote::utility[quiet == 1], back = surface6::QuietNote::back[quiet == 1];
        assert(held.watts < other.watts * .6 && !held.late && held.most <= film.most + 200 && seen > 50 && !back && (quiet == 1 ? held.second : held.first) >= 2390 && (quiet == 1 ? held.second : held.first) < 2600);
        const Worth alone = atDesk(quiet, Desk::Still, Desk::None, argc > 1);
        assert((quiet == 1 ? alone.second : alone.first) >= 2390 && (quiet == 1 ? alone.second : alone.first) < 2700);
        deskUtility = false; backWanted = 0;
        assert(atDesk(quiet, Desk::Wallpaper, Desk::None, argc > 1).second > 3900);        // and the other way round
        utilityWanted = 0; deskBehind = 0;
    }
    {   // Nothing else to do: what was asked for, and the kernel listens only while it is wanted.
        deskBehind = 1; backWanted = 1500;
        const Worth alone = atDesk(1, Desk::Still, Desk::None, argc > 1);
        assert(alone.second >= 1500 && alone.second < 2300);
        backWanted = 300;
        const Worth less = atDesk(1, Desk::Still, Desk::None, argc > 1);
        assert(less.watts < alone.watts);
        // Both uses at once.
        backWanted = 1500; deskIdle = 1;
        const Worth both = atDesk(1, Desk::Wallpaper, Desk::None, argc > 1);
        assert(both.watts < atDesk(1, Desk::Wallpaper, Desk::Single, argc > 1).watts && sysctlSaid.find("on=1") != std::string::npos);
        deskIdle = 0; deskBehind = 0;
        static unsigned had;
        had = registered;
        run(M::FallsSaving, nullptr, 60, [] { assert(registered > had && listensForBack()); });       // the saving mode listens for this alone
        backWanted = 0;
    }
    for (const int wrong : {0, 199, 20001, -1}) { sysctl_req r{&wrong, -1}; assert(restSwitch(nullptr, nullptr, 0, &r) == EINVAL && idleRest == idleRestBuiltIn); }
    {   // Groups are closed sooner with it.
        const Worth was = atDesk(2, Desk::Wallpaper, Desk::Program, argc > 1);
        deskIdle = 1;
        const Worth now = atDesk(2, Desk::Wallpaper, Desk::Program, argc > 1);
        deskIdle = 0;
        assert(now.stood[2] > was.stood[2] + 1500);
    }
    // The second group's way has failed its proof: nothing is written there, and nobody asks to be told.
    idleWanted = 1;
    { static unsigned had; had = registered; run(M::FastDeaf, nullptr, 40, [] { assert(SAYS("cpuruns first=1 second=0") && registered == had && !heard.csw); }); }
    // A system that sleeps and wakes: taken off before, begun again behind it.
    idleWanted = 1;
    for (const bool off : {false, true}) { static unsigned had; had = registered; calledOff = off; run(M::Sleeps, nullptr, 100, [] { assert(registered - had == 4 && SAYS("cpu state=6") && heard.csw); }); }
    calledOff = false;
    run(M::Falls, nullptr, 200, [] { assert(SAYS("cpu state=5") && !heard.csw); });
    idleWanted = 0;
    // Both new rules on for good, with the second level as after a start: through three sleeps, the modes one after the other, a power processor that falls silent, and a second group that is not governed.
    quietWanted = 2; filmWanted = 1900; backWanted = 1500;
    for (const bool off : {false, true}) { static unsigned had; had = registered; calledOff = off; run(M::Sleeps, nullptr, 100, [] { assert(registered - had == 4 && SAYS("cpu state=6") && heard.csw && heard.state_update && hw.mhz(6) == 355 && hw.mhz(0) == 902); }); }
    calledOff = false;
    run(M::Falls, nullptr, 200, [] { assert(SAYS("cpu state=5") && !heard.csw && hw.cores == ~0ull); });
    run(M::FastDeaf, nullptr, 80, [] { assert(SAYS("cpuruns first=1 second=0") && hw.cores == ~0ull && hw.mhz(0) < 1200 && heard.csw); });
    for (const unsigned n : {0u, 1u}) for (const auto event : {Desk::None, Desk::Program}) {
        deskBehind = n;
        filmWanted = 1900; backWanted = 1500;
        const Worth on = atDesk(2, Desk::Wallpaper, event, argc > 1, 9);            // other modes in between
        assert(heard.csw == nullptr && on.stood[2] > 2500 && !on.late);
        for (const unsigned mode : {1u, 2u}) {
            filmWanted = 1900; backWanted = 1500;
            const Worth with = atDesk(2, Desk::Wallpaper, event, argc > 1, mode);
            filmWanted = backWanted = 0;
            const Worth without = atDesk(2, Desk::Wallpaper, event, argc > 1, mode);
            // The performance mode knows neither. In the saving mode what is in the background asks for less as well.
            if (mode == 1 && n) assert(with.watts < without.watts * .8 && with.most <= without.most + 1500 && !with.late);
            else assert(std::abs(with.watts - without.watts) < without.watts / 100 && with.event <= without.event + 100 && with.most <= without.most + 100);
        }
    }
    deskBehind = 0;
    // The power processor does not answer any more: all cores have work again. And after a sleep the one group that works is the same, with its clock told anew.
    quietWanted = 2;
    run(M::Falls, nullptr, 200, [] { assert(SAYS("cpu state=5") && hw.cores == ~0ull && !surface6::board.calm); });
    run(M::Sleeps, nullptr, 100, [] { assert(SAYS("cpucachewake") && SAYS("cpu state=6") && hw.cores == 0x3f && hw.mhz(6) == 355 && hw.mhz(0) == 902); });
    // One group alone is governed: nobody rests.
    run(M::FastDeaf, nullptr, 80, [] { assert(SAYS("cpuruns first=1 second=0") && hw.cores == ~0ull && hw.mhz(0) < 1200); });
    quietWanted = 0;
    for (const int wrong : {0, 13}) { sysctl_req r{&wrong, -1}; assert(patienceSwitch(nullptr, nullptr, 0, &r) == EINVAL && r.got == 3); }
    { const int to = 3; sysctl_req r{&to, -1}; assert(!patienceSwitch(nullptr, nullptr, 0, &r) && patienceWanted == 3); }
    const Seen as = lockScreen(0, 0, argc > 1), seldom = lockScreen(0, 5000, argc > 1), often = lockScreen(0, 400, argc > 1);
    assert(as.high >= 95 && as.busiest >= 12 && as.busiest <= 18 && as.together >= 33 && as.together <= 45 && !as.doubts && seldom.start && often.start);
    const Seen low = lockScreen(3000, 0, argc > 1);
    assert(low.high <= 5 && low.power < as.power * 0.85 && low.longest <= as.longest + 600 && low.doubts > 100);
    for (const int floor : {3000, 2400, 1800}) {
        const Seen alone = lockScreen(floor, 0, argc > 1), few = lockScreen(floor, 5000, argc > 1), many = lockScreen(floor, 400, argc > 1);
        // A burst that is too long for it is as without, and not worse. Programs start as soon as before or sooner; one after the other may cost a little more for it.
        assert(alone.power <= as.power * 1.03 && few.power <= seldom.power * 1.03 && many.power <= often.power * 1.12);
        assert(few.start <= seldom.start && many.start <= often.start);
    }
    // A kernel that says nothing of a program's start: noticed by its work, later.
    { const Seen deaf = lockScreen(3000, -5000, argc > 1); assert(deaf.start > seldom.start && deaf.start * 100 < seldom.start * 115); }
    // The modes.
    for (const bool external : {true, false}) for (const unsigned warmth : {450u, 950u}) for (const unsigned load : {100u, 5u})
        for (const unsigned m : {0u, 1u, 0u, 2u, 0u, 1u, 2u, 1u, 0u}) {
            steps.push_back({m, external, load, warmth, false});
            if (warmth == 450) continue;
            steps.push_back({m, external, load, 500, true});
            steps.push_back({m, external, load, 500, true});
            steps.push_back({m, external, load, 500, false});
        }
    for (const bool external : {true, false, true, false, true}) for (const unsigned load : {5u, 100u}) steps.push_back({2, external, load, 450, false});
    steps.push_back({0, true, 5, 450, false});
    for (idleWanted = 1; idleWanted >= 0; --idleWanted) {       // with the clock of cores without work as well
    stepsDone = 0;
    run(M::Modes, nullptr, 30 + 4 * unsigned(steps.size()), [] {
        assert(stepsDone == steps.size() + 1 && SAYS("cpumode at=") && SAYS("now=1 rests=1") && SAYS("now=2 rests=0") && SAYS("now=0 rests=0") && !SAYS("state=5") && hw.cores == ~0ull);
    });
    }
    idleWanted = 0;
    if (argc > 1) for (auto &l : hw.lines) if (l.find("cpumode") != std::string::npos) { fputs(l.c_str(), stdout); break; }
    // Somebody has asked for the saver before the processors' driver was ready: it begins with it.
    run(M::Early, nullptr, 80, [] { assert(SAYS("now=1 rests=1") && hw.cores == 0x3f && hw.mhz(0) == 902 && hw.mhz(6) == 355 && surface6::Told::rests == 1 && hw.trail == "ask set fast ok "); });
    // The power processor falls silent while they rest: nobody governs any more, and all the cores work again.
    run(M::FallsSaving, nullptr, 200, [] { assert(SAYS("now=1 rests=1") && SAYS("cpu state=5") && hw.cores == ~0ull && surface6::Told::rests == 2 && !surface6::Told::on && hw.level[1] == 13); });
    // The saver where only the faster group can be governed: it has to do its share of the work, at no more than the saver's clock, and nobody rests.
    run(M::FirstDeaf, nullptr, 80, [] { assert(SAYS("cpuruns first=0 second=1") && SAYS("now=1 rests=0") && hw.cores == ~0ull && !surface6::Told::rests && hw.mhz(6) == 902); });
    // After a sleep the power processor has the levels of a start: the resting group is set down again, and the scheduler is not told twice.
    run(M::SleepsSaving, nullptr, 100, [] { assert(SAYS("cpucachewake") && hw.cores == 0x3f && hw.mhz(6) == 355 && hw.mhz(0) == 902 && surface6::Told::rests == 1); });
    sleepRefuses = 1;
    run(M::SleepsSaving, nullptr, 100, [] { assert(!hw.refuses && hw.mhz(6) == 355 && hw.mhz(0) == 902); });     // the level from before does not come back at the first try
    sleepRefuses = 0;
    puts("PASS SurfaceCPU.cpp from its start to a minute of governing, every change of the mode, and eighteen ways in which it ends or holds back");
}
