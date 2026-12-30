// SPDX-License-Identifier: BSD-2-Clause-Patent
// The NPU of the Snapdragon X2: a Hexagon processor (CDSP) with vector and matrix units. It is loaded and started as the audio processor is
// (drivers/audio/AdspStart.h, which has run on the Surface since 27.3-0.1.9), with its own numbers.
//
// The numbers are those of Linux's glymur.dtsi, qcom_q6v5_pas.c ("qcom,sm8550-cdsp-pas"), rpmhpd.c and interconnect/qcom/glymur.c, read as
// specifications; mahua.dtsi (this chip) leaves them as they are. Guoguang's Yoga (X1ECdspPas.h, eb4b443, BSD-2-Clause-Patent) has the same numbers
// of the secure world, of the shared memory and of the doorbell, and other places.
#pragma once
#include "../audio/AdspStart.h"

namespace surface12 {
struct NpuNumbers {
    static constexpr uint32_t images[2] = {37, 18};
    static constexpr uint16_t itemOut = 432, itemIn = 94, itemReason = 601, processor = 5;
    static constexpr unsigned doorbell = 6;
    static constexpr unsigned self = 0x2400, mask = 0x400;
    // CX and MXC feed the display, the video unit and more, by the firmware's vote. Ours takes its place, so it is the highest and stays, as in
    // VideoPower.h; what that costs on the battery is not known. NSP is the NPU's alone.
    static constexpr unsigned rails = 3, stay = 2;
    static const char *rail(unsigned i) { return i == 0 ? "cx.lvl" : i == 1 ? "mxc.lvl" : "nsp.lvl"; }
    static const char *way() { return "CO0"; }
    static const char *state(bool on) { return on ? "{class: image, res: load_state, name: cdsp, val: on}" : "{class: image, res: load_state, name: cdsp, val: off}"; }
    template<class Board> static constexpr typename Board::Place place(unsigned i) { return i ? Board::Cdsp : Board::CdspDtb; }
};
template<class Board> using NpuStart = surface8::AdspStart<Board, NpuNumbers>;
} // namespace surface12
