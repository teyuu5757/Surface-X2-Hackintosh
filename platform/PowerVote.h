// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. One request to the power processor (RPMh), by the second of the two boxes for requests that count at once. The packets are
// Guoguang's QcomRpmh.c (eaa3489, BSD-2-Clause-Patent); that the boxes of the X2 lie 0xd00 further is glymur.dtsi's. BOARD: get and set for
// the place Rsc, pause(microseconds), and alone(bool): nobody else is at the box in between.
#pragma once
#include "RailVotes.h"
extern "C" {
#include "../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomRpmh.h"
}

namespace surface8 {
// FILL writes DATA when nobody else is at it any more: for what depends on the wishes of others (RailVotes.h).
template<class Board, class Fill> bool powerVote(Board &b, const uint32_t *address, uint32_t *data, unsigned count, Fill fill)
{
    constexpr unsigned box = 1, offset = 0xd00;
    QcomRpmhWrite w[24]{};
    b.alone(true);
    fill(data);
    const QcomRscLayout l = qcom_rsc_layout(b.get(Board::Rsc, 0));
    const unsigned n = qcom_rpmh_active_request(&l, box, address, data, count, w, 24);
    bool done = false;
    if (n) {
        b.set(Board::Rsc, offset, b.get(Board::Rsc, offset) | 1u << box);       // that it is done can be seen only if it may interrupt
        for (unsigned i = 0; i < n; ++i) b.set(Board::Rsc, offset + w[i].offset, w[i].value);
        for (unsigned i = 0; i < 2000 && !(done = b.get(Board::Rsc, offset + l.irq_status) >> box & 1); ++i) b.pause(50);
        done = done || b.get(Board::Rsc, offset + l.irq_status) >> box & 1;      // the last pause may have brought it
        const unsigned m = qcom_rpmh_finish(&l, box, w, 24);
        for (unsigned i = 0; i < m; ++i) b.set(Board::Rsc, offset + w[i].offset, w[i].value);
        b.set(Board::Rsc, offset, b.get(Board::Rsc, offset) & ~(1u << box));
    }
    b.alone(false);
    return done;
}
template<class Board> bool powerVote(Board &b, const uint32_t *address, const uint32_t *data, unsigned count)
{
    uint32_t copy[4]{};
    if (count > 4) return false;
    for (unsigned i = 0; i < count; ++i) copy[i] = data[i];
    return powerVote(b, address, copy, count, [](uint32_t *) {});
}
} // namespace surface8
