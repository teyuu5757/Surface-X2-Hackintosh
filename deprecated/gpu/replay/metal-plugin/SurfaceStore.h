// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. Finished passes of one command that still have to reach
// their attachment, in order. SnapMetal 8fe64cb stores an attachment once per
// render pass, and Core Animation draws one display in several. Only the last
// of the stores that cover each other is of use, so none is encoded before
// something else of this command is, or the command is complete.
#pragma once
#include <memory>
#include <vector>
namespace surface29 {
struct Canvas;
struct Store {
    XcmTexture *target=nil;
    NSUInteger level=0,slice=0;
    MTLScissorRect region{};
    std::shared_ptr<Canvas> canvas;
    unsigned jobs=0,mixed=0,originals=0; // what the command counts for it
    unsigned turn=0;                     // the order of the passes
    id layer=nil;                        // draws all of it again, with XCM
    std::vector<Store> covered;          // left out, all of them, in order
};
} // namespace surface29
