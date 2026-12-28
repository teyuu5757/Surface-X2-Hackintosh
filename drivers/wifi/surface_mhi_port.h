/* SPDX-License-Identifier: GPL-2.0-only */
/* Private to the generated Surface MHI transport. */
#pragma once
#include "MhiPort.h"

static inline void surface_note(struct mhi_controller *c, unsigned step, int rc)
{
    surface_mhi_mark(step, rc, c->ee, c->dev_state, c->pm_state, 0, 0);
}

static inline int surface_mhi_limits(struct mhi_controller *c)
{
    unsigned long long low, high;
    int rc = surface_mhi_window(&low, &high);
    if (rc) return rc;
    if (low < c->iova_start || high > c->iova_stop || low >= high) return -ERANGE;
    c->iova_start = low;
    c->iova_stop = high;
    return 0;
}

/* The controller fetches these three host allocations by DMA. Publish
 * them before making their addresses visible through the MMIO registers. */
static inline int surface_host_contexts(struct mhi_controller *c)
{
    struct mhi_ctxt *ctx = c->mhi_ctxt;
    if (!ctx) return -EINVAL;
    int rc = surface_mhi_context(ctx->chan_ctxt, ctx->chan_ctxt_addr,
                                 sizeof(*ctx->chan_ctxt) * c->max_chan, 0);
    if (!rc) rc = surface_mhi_context(ctx->er_ctxt, ctx->er_ctxt_addr,
                                      sizeof(*ctx->er_ctxt) * c->total_ev_rings, 1);
    if (!rc) rc = surface_mhi_context(ctx->cmd_ctxt, ctx->cmd_ctxt_addr,
                                      sizeof(*ctx->cmd_ctxt) * NR_OF_CMD_RINGS, 2);
    return rc;
}

/* A readback also drains posted configuration writes before IMGTXDB. */
static inline int surface_image_registers(struct mhi_controller *c)
{
    u32 lo, hi, bytes;
    if (mhi_read_reg(c, c->bhi, BHI_IMGADDR_LOW, &lo) ||
        mhi_read_reg(c, c->bhi, BHI_IMGADDR_HIGH, &hi) ||
        mhi_read_reg(c, c->bhi, BHI_IMGSIZE, &bytes))
        return -EIO;
    return surface_mhi_programmed(lo, hi, bytes);
}

static inline void surface_reply(struct mhi_controller *c, int vector, int waited, unsigned status)
{
    unsigned code = 0;
    int rc = !waited ? -ETIMEDOUT : (status == 2 ? 0 : -EIO);
    if (MHI_PM_IN_ERROR_STATE(c->pm_state)) rc = -EIO;
    if (!vector && status == BHI_STATUS_ERROR && MHI_REG_ACCESS_VALID(c->pm_state)) {
        u32 lo, hi, detail;
        if (mhi_read_reg(c, c->bhi, BHI_ERRCODE, &code)) code = 0;
        if (!mhi_read_reg(c, c->bhi, BHI_ERRDBG1, &lo) &&
            !mhi_read_reg(c, c->bhi, BHI_ERRDBG2, &hi) &&
            !mhi_read_reg(c, c->bhi, BHI_ERRDBG3, &detail))
            surface_mhi_debug(lo, hi, detail);
    }
    surface_mhi_mark(vector ? M6BhieReply : M6BhiReply, rc, c->ee, c->dev_state,
                     c->pm_state, status, code);
}
