// SPDX-License-Identifier: BSD-2-Clause-Patent
// The NPU's wishes, answered by upstream's X1EFastRpcCore.c (Guoguang, eb4b443) with one number put right: what "I do not know this function" is.
//
// The programs that run on the X2's NPU (V81) ask for a file by a newer function first, fopen_with_env_fd (36), and go back to the one that
// upstream knows, fopen_with_env (19), only when the answer is 0x14, the host's AEE_EUNSUPPORTED (Qualcomm's AEEStdErr.h, fastrpc, BSD-3-Clause).
// Upstream says 5, which is a failure for them: no module could be loaded (measured with 27.3-0.4.3; with 0x14 it takes 10 ms). The X1E's V73
// asks by 19 at once, so that it does not show there.
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EFastRpcCore.h"
#undef X1E_FRPC_AEE_EUNSUPPORTED
#define X1E_FRPC_AEE_EUNSUPPORTED 0x14u
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EFastRpcCore.c"
