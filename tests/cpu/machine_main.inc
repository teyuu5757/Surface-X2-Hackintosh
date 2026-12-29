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
    if (hw.what == Machine::DeadCore && n == 9 && hw.rings) return KERN_SUCCESS;     // it never does it
    f(p);
    return KERN_SUCCESS;
}
static SurfaceCPU *service;
static void run(Machine::Case what, const char *before, unsigned seconds, void (*look)(), void (*every)() = nullptr)
{
    hw = Machine();
    hw.what = what;
    hw.every = every;
    hw.chan[1] = 1;
    if (before) { hw.file = before; hw.have = true; }
    if (what == Machine::Lowered) { hw.limited[0] = true; hw.level[0] = 0; }
    for (unsigned i = 0; i < 12; ++i) processor_array[i] = coreMemory[i];
    surface6::board = {};
    if (what == Machine::OnBattery) surface6::board.power(false, 60, 9000, 1);
    hw.limit = 9000000 + uint64_t(seconds) * 1000000;
    auto *cpu = static_cast<SurfaceCPU *>(calloc(1, sizeof(SurfaceCPU)));
    new (cpu) SurfaceCPU();
    workBase = cpu->work;
    service = cpu;
    try { cpu->run(); hw.trail += "end"; } catch (Done) {}
    look();
    free(cpu);
}
#define SAYS(x) (hw.has(x) != nullptr)
int main(int argc, char **)
{
    using M = Machine;
    // The first start: three words on the disk, the clocks measured before the power processor is asked, then governed.
    run(M::Good, nullptr, 100, [] {
        assert(hw.trail == "ask set fast ok " && SAYS("cpu state=6 step=3 why=0") && SAYS("cpuruns first=1 second=1 nofast=0 why=0") && !SAYS("state=5"));
        assert(hw.lines[1].find("cpuclock round=1") != std::string::npos && hw.lines[1].find("c0=30") != std::string::npos);
        assert(SAYS("cpulimits n=0 highest=0 lowest=0 start=16") && SAYS("cpulimits n=1 highest=0 lowest=0 start=13") && SAYS("cpudomain n=0 why=0 offers=3925868544 sustained=3417600 top=18 count=19 left=0"));
        assert(SAYS("cpudomain n=1 why=0 offers=3925868544 sustained=4032000 top=17 count=18 left=0"));
        assert(SAYS("cputrial n=1 place=17 want=4032 back=13 slow=40") && !hw.raises);
        // Little to do: at the floor, seldom changed.
        assert(hw.mhz(0) >= 900 && hw.mhz(0) < 1200 && hw.mhz(6) >= 900 && hw.mhz(6) < 1200 && hw.sets < 20 && !hw.ignored);
    });
    if (argc > 1) for (auto &l : hw.lines) fputs(l.c_str(), stdout);
    // 27.3-0.1.1, a test holds both clusters down while the cores have all they can do: for twenty seconds, and no longer if nobody
    // asks again. Every other property is refused.
    run(M::Good, "ok", 80, [] { assert(SAYS("cpuhold mhz=1000 at=") && SAYS("p0=1 p1=1") && SAYS("cpuhold mhz=0") && SAYS("cpu state=6")); },
        [] {
            hw.load = 100;
            const unsigned ms = surface6::uptimeMs();
            static unsigned asked;
            if (ms < 30000) asked = 0;
            if (ms >= 30000 && !asked) {
                OSNumber low(1000), odd(9000);
                OSDictionary d;
                d.key = "SurfaceCPUHold"; d.object = &odd;
                assert(service->setProperties(&d) == kIOReturnUnsupported && service->setProperties(&low) == kIOReturnUnsupported);
                d.object = &low; d.count = 2;
                assert(service->setProperties(&d) == kIOReturnUnsupported);
                d.count = 1;
                assert(service->setProperties(&d) == kIOReturnSuccess);
                asked = ms;
            }
            if (ms > 20000 && ms < 30000) assert(hw.mhz(0) == 3417 && hw.mhz(6) == 4032);
            if (asked && ms > asked + 100 && ms < asked + 19900) assert(hw.mhz(0) == 902 && hw.mhz(6) == 902);
            if (asked && ms > asked + 20200) assert(hw.mhz(0) == 3417 && hw.mhz(6) == 4032);
        });
    if (argc > 1) for (auto &l : hw.lines) if (l.find("cpuhold") != std::string::npos) fputs(l.c_str(), stdout);
    // Again: no word is written, and nothing is left out.
    run(M::Good, "ok", 80, [] { assert(hw.trail.empty() && SAYS("cpu state=6")); });
    // The highest level is not reached; that is the firmware's to decide.
    run(M::Capped, nullptr, 80, [] { assert(SAYS("cpu state=6") && hw.trail == "ask set fast ok "); });
    // The clocks do not follow: the boot's levels again, and hands off.
    run(M::Deaf, nullptr, 80, [] { assert(SAYS("cpu state=5 step=4 why=17") && SAYS("cpuruns first=0 second=0") && hw.level[0] == 16 && hw.level[1] == 13 && hw.trail == "ask set fast ok end"); });
    // They follow, but take their time.
    run(M::Slow, nullptr, 80, [] { assert(SAYS("cpu state=6") && !SAYS("state=5")); });
    // The second cluster stays where it is, or its way is another: the first alone is governed.
    run(M::FastDeaf, nullptr, 80, [] { assert(SAYS("cpuruns first=1 second=0 nofast=0 why=17") && SAYS("cpu state=6") && hw.level[1] == 13 && hw.mhz(0) < 1200 && hw.trail == "ask set fast ok "); });
    run(M::NoFast, nullptr, 80, [] { assert(SAYS("cpuruns first=1 second=0 nofast=0 why=0") && SAYS("cpu state=6") && !hw.rungs && hw.trail == "ask set ok "); });
    // The last start ended there: not again, neither now nor later, and the first cluster is governed.
    for (const char *w : {"fast", "nofast"})
        run(M::Good, w, 80, [] { assert(SAYS("cpuruns first=1 second=0 nofast=1") && SAYS("cpu state=6") && !hw.rungs && hw.trail == "nofast " && hw.mhz(0) < 1200); });
    // What 27.3-0.0.3 got: an answer, but no table. No level is set.
    run(M::NoTable, nullptr, 80, [] { assert(SAYS("cpu state=5 step=1 why=16") && !hw.sets && hw.level[0] == 16 && hw.trail == "ask ok end"); });
    // The last start ended in the middle: the power processor hears nothing.
    run(M::Good, "ask", 80, [] { assert(SAYS("cpu state=2 step=0 why=97") && !hw.rings && SAYS("cpuclock round=1")); });
    run(M::Good, "set", 80, [] { assert(SAYS("cpu state=2 step=0 why=115") && !hw.rings); });
    // It falls silent within the first minute: the next start leaves it alone.
    run(M::Falls, nullptr, 200, [] { assert(SAYS("cpu state=6") && SAYS("cpu state=5") && hw.trail == "ask set fast end"); });
    // A limit that somebody has left: raised, and the clocks follow.
    run(M::Lowered, nullptr, 80, [] { assert(hw.raises == 1 && SAYS("cpuraised n=0 why=0 status=0 was=0 now=18") && SAYS("cpu state=6") && SAYS("cputrial n=0 place=18 want=3417 back=18 slow=34")); });
    // The kernel's account is not what it was taken for; a core that does not answer.
    run(M::Garbage, nullptr, 80, [] { assert(SAYS("cpu state=5 step=3 why=19") && SAYS("cpuaccount core=") && hw.level[0] == 16 && hw.level[1] == 13); });
    run(M::DeadCore, nullptr, 80, [] { assert(SAYS("cpu state=5 step=1 why=20") && hw.trail == "ask end" && !hw.sets); });
    // On the battery with much to do: the highest levels, as on the mains.
    run(M::OnBattery, nullptr, 80, [] { assert(SAYS("supply=1") && hw.level[0] == 18 && hw.level[1] == 17); });
    puts("PASS SurfaceCPU.cpp from its start to a minute of governing, and fourteen ways in which it ends or holds back");
}
