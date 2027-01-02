// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The weights that x1e-aned keeps of each network (drivers/npu/user/patches/0007): the saved file's own pages after it is saved, the same bytes as before, whatever happens to the file.
#undef NDEBUG
#include "ane_bridge/X1EAneCore.hpp"
#include <cassert>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <random>
#include <sys/resource.h>
#include <thread>
using namespace x1e_ane;

static double footprint()
{
    task_vm_info_data_t v; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, task_info_t(&v), &n) ? 0 : double(v.phys_footprint) / (1 << 20);
}
static std::shared_ptr<CompiledModelPlan> network(size_t bytes, unsigned seed)
{
    auto p = std::make_shared<CompiledModelPlan>();
    std::mt19937_64 dice(seed);
    auto &w = p->host_wt_init.building();
    w.resize(bytes);
    for (size_t i = 0; i + 8 <= bytes; i += 8) { const uint64_t x = dice(); memcpy(w.data() + i, &x, 8); }
    p->exec_plan.assign(1000 + seed, uint8_t(seed));       // so the weights begin at no round place of the file, and something comes after them
    p->prepacks.resize(seed % 5);
    p->inputs.resize(1); p->inputs[0].name = "in"; p->inputs[0].dtype = "float16"; p->inputs[0].shape = {1, 3, seed};
    p->procs.resize(2); p->procs[1].name = "second"; p->procs[1].exec_plan.assign(77, 9);
    p->host_wt_init.seal();
    p->total_wt_bytes = uint32_t(std::max<size_t>(4096, bytes));
    p->checked = p->supported = true;
    return p;
}
static bool same(const PlanWeights &a, const std::vector<uint8_t> &b) { const auto v = a.view(); return a.size() == b.size() && v && v->bytes == b.size() && !memcmp(v->at, b.data(), b.size()); }
static int files() { int n = 0; for (int i = 0; i < 256; ++i) n += fcntl(i, F_GETFD) != -1; return n; }
static std::vector<uint8_t> copy(const PlanWeights &a) { const auto v = a.view(); return {v->at, v->at + v->bytes}; }
int main(int, char **argv)
{
    const std::string file = std::string(argv[1]) + "/net.x1ec", other = std::string(argv[1]) + "/other.x1ec";
    const int filesWere = files();
    for (const size_t bytes : {size_t(1), size_t(4095), size_t(16384), size_t(3000001)}) {
        auto p = network(bytes, unsigned(bytes % 97) + 1);
        const auto bytesWere = copy(p->host_wt_init);
        const auto id = compute_plan_cache_id(*p);
        auto t = clone_compiled_plan_template(*p);
        assert(t->host_wt_init.view() == p->host_wt_init.view() && !t->host_wt_init.inFile());                  // one piece for both
        assert(save_plan_cache(file.c_str(), *t, &t->host_wt_init) && t->host_wt_init.inFile() && !p->host_wt_init.inFile() && same(t->host_wt_init, bytesWere) && same(p->host_wt_init, bytesWere));
        p->host_wt_init.share(t->host_wt_init);
        assert(p->host_wt_init.inFile() && compute_plan_cache_id(*p) == id && compute_plan_cache_id(*t) == id);
        auto again = load_plan_cache(file.c_str());
        assert(again && again->host_wt_init.inFile() && same(again->host_wt_init, bytesWere) && compute_plan_cache_id(*again) == id && again->exec_plan == p->exec_plan && again->procs.size() == 2 &&
               again->procs[1].exec_plan == p->procs[1].exec_plan && again->inputs[0].shape == p->inputs[0].shape && again->total_wt_bytes == p->total_wt_bytes);
        std::vector<uint8_t> npu(bytes + 2, 0xee);
        for (const auto &w : {p->host_wt_init, again->host_wt_init, network(bytes, unsigned(bytes % 97) + 1)->host_wt_init}) { memset(npu.data(), 0xee, npu.size()); w.copyTo(npu.data() + 1); assert(npu[0] == 0xee && npu[bytes + 1] == 0xee && !memcmp(npu.data() + 1, bytesWere.data(), bytes)); }
        // Another network takes the file's name, as the service does it, and then the file goes: what is mapped stays.
        auto q = network(bytes, 50);
        assert(save_plan_cache(file.c_str(), *q) && same(again->host_wt_init, bytesWere) && !q->host_wt_init.inFile() && !unlink(file.c_str()) && same(again->host_wt_init, bytesWere) && same(t->host_wt_init, bytesWere));
        again->host_wt_init.copyTo(npu.data()); assert(!memcmp(npu.data(), bytesWere.data(), bytes));          // also from a file that has no name any more
        // It was saved elsewhere with other bytes: not taken.
        assert(save_plan_cache(other.c_str(), *q) && !p->host_wt_init.moveTo(other.c_str(), 0));
        PlanWeights mine; mine.building().assign(bytesWere.begin(), bytesWere.end()); mine.seal();
        assert(!mine.moveTo(other.c_str(), 5) && !mine.moveTo("/nowhere/at/all", 0) && !mine.inFile() && same(mine, bytesWere));
    }
    {
        // A network without weights is one still, and a file that ends anywhere is refused, not read behind its end.
        auto p = network(0, 3);
        assert(save_plan_cache(file.c_str(), *p, &p->host_wt_init));
        auto e = load_plan_cache(file.c_str());
        assert(e && e->host_wt_init.empty() && e->exec_plan == p->exec_plan);
        p = network(40000, 4);
        assert(save_plan_cache(file.c_str(), *p));
        struct stat st; assert(!stat(file.c_str(), &st));
        for (off_t cut = st.st_size - 1; cut >= 0; cut -= 997) { assert(!truncate(file.c_str(), cut)); assert(!load_plan_cache(file.c_str())); }
    }
    {
        // 0013: what is there already is not written again, but its date is today's; what differs anywhere is as if nothing had been there.
        const auto read = [](const std::string &f) { NSData *d = [NSData dataWithContentsOfFile:@(f.c_str())]; assert(d); const auto *b = static_cast<const uint8_t *>(d.bytes); return std::vector<uint8_t>(b, b + d.length); };
        const auto node = [](const std::string &f) { struct stat st; assert(!stat(f.c_str(), &st)); return st; };
        auto p = network(3000001, 11);
        assert(save_plan_cache(file.c_str(), *p));
        const auto first = read(file);
        const struct timespec old[2] = {{1000000, 0}, {1000000, 0}};
        for (const bool own : {false, true}) {
            assert(!utimensat(AT_FDCWD, file.c_str(), old, 0));
            const auto was = node(file);
            auto t = clone_compiled_plan_template(*network(3000001, 11));
            assert(save_plan_cache(file.c_str(), *t, own ? &t->host_wt_init : nullptr) && t->host_wt_init.inFile() == own && same(t->host_wt_init, copy(p->host_wt_init)));
            const auto is = node(file);
            assert(is.st_ino == was.st_ino && is.st_size == was.st_size && is.st_mtimespec.tv_sec > 1000000 && access((file + ".tmp").c_str(), F_OK) && read(file) == first);
        }
        const auto change = [&](auto what) { auto q = network(3000001, 11); what(*q); return q; };
        const std::shared_ptr<CompiledModelPlan> others[] = {
            change([](CompiledModelPlan &q) { q.total_in_bytes ^= 1; }), change([](CompiledModelPlan &q) { q.procs[1].exec_plan.back() ^= 1; }), change([](CompiledModelPlan &q) { q.procs.pop_back(); }),
            change([](CompiledModelPlan &q) { q.procs[1].exec_plan.push_back(9); }), network(3000001, 12), network(2999999, 11), network(0, 11)};
        for (const auto &q : others) for (const int there : {0, 1, 2}) {       // the whole one of before, one that ends early, one with more behind it
            assert(save_plan_cache(other.c_str(), *q)); const auto want = (unlink(other.c_str()), save_plan_cache(other.c_str(), *q), read(other));
            assert(!unlink(file.c_str()) && save_plan_cache(file.c_str(), *(there ? q : p)));
            if (there == 1) assert(!truncate(file.c_str(), off_t(want.size() * 2 / 3)));
            if (there == 2) { FILE *f = fopen(file.c_str(), "ab"); fputc(7, f); fclose(f); }
            const auto was = node(file);
            assert(save_plan_cache(file.c_str(), *q, &q->host_wt_init) && read(file) == want && node(file).st_ino != was.st_ino && access((file + ".tmp").c_str(), F_OK));
            auto e = load_plan_cache(file.c_str()); assert(e && compute_plan_cache_id(*e) == compute_plan_cache_id(*q));
        }
    }
    {
        // Never more than the file has, whatever is asked for.
        const int fd = open(other.c_str(), O_RDONLY);
        struct stat st; assert(fd >= 0 && !fstat(fd, &st));
        const uint64_t has = uint64_t(st.st_size);
        PlanWeights w;
        assert(!w.map(fd, 0, has + 1, has) && !w.map(fd, has, 1, has) && !w.map(fd, ~0ull, 2, has) && !w.map(fd, 1, SIZE_MAX, has) && !w.map(fd, 0, 0, has) && w.empty() && w.map(fd, has - 1, 1, has) && w.size() == 1);
        // No more files may be opened: then they come through the mapping, and are the same.
        struct rlimit was, few; assert(!getrlimit(RLIMIT_NOFILE, &was)); few = was; few.rlim_cur = 3; assert(!setrlimit(RLIMIT_NOFILE, &few));
        PlanWeights poor; assert(poor.map(fd, 0, has, has) && !setrlimit(RLIMIT_NOFILE, &was));
        std::vector<uint8_t> got(has), want(has), parts; assert(pread(fd, want.data(), has, 0) == ssize_t(has));
        poor.copyTo(got.data()); poor.each([&](const uint8_t *q, size_t n) { parts.insert(parts.end(), q, q + n); });
        assert(got == want && parts == want);
        close(fd);
    }
    {
        // Programs take copies and read while the piece is exchanged.
        for (unsigned round = 0; round < 20; ++round) {
            auto p = network(200000, 60 + round); const auto was = copy(p->host_wt_init); std::atomic<bool> stop{false}; std::vector<std::thread> t;
            for (int i = 0; i < 4; ++i) t.emplace_back([&] { while (!stop) { auto c = clone_compiled_plan_template(*p); assert(same(c->host_wt_init, was)); } });
            assert(save_plan_cache(file.c_str(), *p, &p->host_wt_init)); usleep(2000); stop = true; for (auto &x : t) x.join();
            assert(p->host_wt_init.inFile() && same(p->host_wt_init, was));
        }
    }
    {
        // What it is for: the memory of its own.
        const double before = footprint(); std::vector<std::shared_ptr<CompiledModelPlan>> kept;
        for (unsigned i = 0; i < 4; ++i) { auto p = network(50 << 20, 90 + i); auto t = clone_compiled_plan_template(*p); kept.push_back(t); if (i == 3) { const double held = footprint() - before; printf("weights of %d MB in memory: %.0f MB of its own\n", 200, held); } }
        for (unsigned i = 0; i < 4; ++i) assert(save_plan_cache((file + char('0' + i)).c_str(), *kept[i], &kept[i]->host_wt_init));
        malloc_zone_pressure_relief(nullptr, 0);
        const double after = footprint() - before;
        printf("after they are saved: %.0f MB\n", after); assert(after < 20);
    }
    assert(files() == filesWere);           // every file is closed with the last who has its weights
    puts("PASS a network's weights: shared by its copies, the file's own pages once saved, right when the file goes or is damaged");
}
