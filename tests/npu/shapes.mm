// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Networks with several shapes (drivers/npu/user/patches/0011), calculated by the system's Espresso on the processor. The networks are the test's own (test_npu.py): each makes of every
// two neighbours in a row the greater one, so a picture that is taken for one of another width gives other numbers. The pictures are behind the kernel's door, as other programs' are.
#undef NDEBUG
#import <Foundation/Foundation.h>
#include "ane_bridge/X1EAneCore.hpp"
#include "ane_bridge/X1EAneEspressoCpu.hpp"
#include <cassert>
#include <map>
using namespace x1e_ane;
static std::map<uint32_t, std::vector<uint8_t>> door;
static int rw(uint32_t sid, bool write, uint64_t off, uint64_t len, void *data, uint64_t *cap)
{
    const auto i = door.find(sid); if (i == door.end() || off + len > i->second.size()) return -1;
    if (cap) *cap = i->second.size();
    if (len) { if (write) memcpy(i->second.data() + off, data, len); else memcpy(data, i->second.data() + off, len); }
    return 0;
}
using Shape = std::array<size_t, 4>;
static float value(size_t i) { return float((i * 7919) % 1013); }
// Rows in the door are as the NPU has them, a multiple of 64 bytes.
static size_t row(size_t w) { return (w * 2 + 63) / 64 * 64; }
// Whether what comes out for pictures of these shapes is right.
static bool right(const std::shared_ptr<EspressoCpuPlan> &ep, const std::vector<Shape> &in, uint32_t proc)
{
    std::vector<uint32_t> is, os; door.clear();
    for (size_t k = 0; k < in.size(); ++k) {
        const auto [w, h, c, n] = in[k]; auto &a = door[10 + k], &b = door[20 + k]; a.assign(row(w) * h * c * n, 0); b.assign(row(w / 2) * h * c * n, 0); is.push_back(10 + k); os.push_back(20 + k);
        for (size_t y = 0; y < h * c * n; ++y) for (size_t x = 0; x < w; ++x) { const uint16_t v = esp_f32_to_f16(value(k + y * w + x)); memcpy(&a[y * row(w) + x * 2], &v, 2); }
    }
    const char *e = nullptr; if (!run_espresso_cpu_surface_ids(ep, is.data(), is.size(), os.data(), os.size(), &e, nullptr, proc)) return false;
    for (size_t k = 0; k < in.size(); ++k) {
        const auto [w, h, c, n] = in[k]; const auto &b = door[20 + k];
        for (size_t y = 0; y < h * c * n; ++y) for (size_t x = 0; x < w / 2; ++x) {
            uint16_t v; memcpy(&v, &b[y * row(w / 2) + x * 2], 2); if (esp_f16_to_f32(v) != std::max(value(k + y * w + 2 * x), value(k + y * w + 2 * x + 1))) return false; }
    }
    return true;
}
static std::shared_ptr<EspressoCpuPlan> open(const std::string &name)
{
    auto ep = compile_espresso_cpu_from_url([NSURL fileURLWithPath:@((name + ".espresso.net").c_str())]); if (!ep || !ep->ready) { fprintf(stderr, "%s: %s\n", name.c_str(), ep ? ep->fail_reason.c_str() : "nothing"); abort(); } return ep;
}

int main(int, char **argv)
{
    @autoreleasepool {
        g_picture_rw = rw; const std::string at = std::string(argv[1]) + "/"; const std::vector<std::string> three = {"res_0", "res_1", "res_2"};
        const Shape square = {64, 64, 4, 1}, low = {64, 32, 4, 1}, high = {32, 64, 4, 1};
        // Plain or packed with xz: the same three shapes, and each is calculated as it is asked for, in any order and after the plans were given back.
        for (const char *name : {"plain", "xz"}) {
            auto ep = open(at + name); assert(ep->config_names == three && ep->config_shapes == (std::vector<std::vector<Shape>>{{square}, {low}, {high}}));
            assert(!ep->other_shapes(0) && ep->other_shapes(1) && ep->other_shapes(2) && !ep->other_shapes(3) && !ep->other_shapes(UINT32_MAX));
            for (int i = 0; i < 2; ++i) { assert(right(ep, {square}, 0) && right(ep, {low}, 1) && right(ep, {high}, 2) && right(ep, {low}, 1) && right(ep, {square}, 0)); ep->evict_idle_plans(); }
            assert(right(ep, {low}, 1));
        }
        // Two inputs of which one changes.
        { auto ep = open(at + "two"); const Shape small = {16, 8, 4, 1}; assert(ep->inputs.size() == 2 && ep->config_shapes.size() == 2 && ep->config_shapes[1].size() == 2);
          const bool turned = ep->inputs[0].name != "x"; const auto both = [&](Shape a) { return turned ? std::vector<Shape>{small, a} : std::vector<Shape>{a, small}; };
          for (int i = 0; i < 2; ++i) { assert(right(ep, both(square), 0) && right(ep, both(low), 1)); ep->evict_idle_plans(); } }
        // Two inputs that fit each other only when both have changed: chosen by name, for one after the other is refused.
        { auto ep = open(at + "joined"); const auto *low2 = ep->shapes_of(1); assert(ep->inputs.size() == 2 && low2 && *low2 == (std::vector<Shape>{low, low}) && !ep->find_or_build_subplan(low2, true));
          const auto *plan = ep->find_or_build_subplan(low2, true, "b"); assert(plan && plan->shape_key == *low2 && plan->outputs[0].h == 32 && plan->outputs[0].c == 4);
          for (const auto &[shape, proc] : {std::pair{low, 1u}, {square, 0u}, {low, 1u}}) {
              const size_t w = shape[0], rows = shape[1] * shape[2]; ep->evict_idle_plans(); door.clear(); for (uint32_t k : {10u, 11u, 20u}) door[k].assign(row(w) * rows, 0);
              for (size_t y = 0; y < rows; ++y) for (size_t x = 0; x < w; ++x) for (uint32_t k : {10u, 11u}) { const uint16_t v = esp_f32_to_f16(value(y * w + x) + (k == 11 ? 1 : 0)); memcpy(&door[k][y * row(w) + x * 2], &v, 2); }
              const uint32_t is[] = {10, 11}, os[] = {20}; const char *e = nullptr; assert(run_espresso_cpu_surface_ids(ep, is, 2, os, 1, &e, nullptr, proc));
              for (size_t y = 0; y < rows; ++y) for (size_t x = 0; x < w; ++x) { uint16_t v; memcpy(&v, &door[20][y * row(w) + x * 2], 2); assert(esp_f16_to_f32(v) == esp_f16_to_f32(esp_f32_to_f16(2 * value(y * w + x) + 1))); }
          } }
        // Only the width of the one input changes, as in the networks that read text: found by the size of the picture, whatever the procedure says, as before.
        { auto ep = open(at + "width"); assert(ep->config_names.size() == 2 && ep->config_shapes.empty() && !ep->other_shapes(1)); for (const uint32_t p : {0u, 1u, UINT32_MAX}) assert(right(ep, {square}, p) && right(ep, {{128, 64, 4, 1}}, p)); }
        // None or one: no choice, and the network's own shape is right whatever is asked for.
        for (const char *name : {"none", "one"}) { auto ep = open(at + name); assert(ep->config_shapes.empty() && right(ep, {square}, 0) && right(ep, {square}, 7)); }
        // A shape that is not known, or that is none, or a longer sequence: Apple's reader refuses some of them, so only the list is read here. The names stay, and nothing is chosen.
        for (const char *name : {"unknown", "zero", "five"}) {
            auto ep = open(at + "plain"); ep->orig_net_path = at + name + ".espresso.net"; read_espresso_configurations(*ep); assert(ep->config_names.size() == 2 && ep->config_shapes.empty() && right(ep, {square}, 1)); }
        // In many pieces, which Apple's own reader does not take: read all the same.
        assert([read_espresso_net(@((at + "pieces.espresso.net").c_str()))[@"layers"] isEqual:read_espresso_net(@((at + "plain.espresso.net").c_str()))[@"layers"]]);
        // Packed wrongly: nothing is read, and nobody reads beyond the end.
        for (const char *name : {"cut", "long", "huge", "empty"}) assert(!read_espresso_net(@((at + name + ".espresso.net").c_str())));
        puts("PASS several shapes: read from every kind of file, and calculated in the one that is asked for");
    }
}
