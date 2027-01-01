// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A local rollback image uses one flag byte per 4 KiB page, followed by
// the nonzero pages in order. The caller pins both lengths and the CRC
// of the reconstructed kernel. No offsets or sizes come from the file.
#pragma once

static int M7ExpandPages(const unsigned char *src, unsigned long long size,
                         unsigned char *out, unsigned long long bytes)
{
    const unsigned page = 4096;
    unsigned long long pages = bytes / page, at = pages;
    if (!src || !out || !pages || bytes % page || size < pages || (size-pages) % page)
        return 0;
    for (unsigned long long i = 0; i < pages; ++i) {
        if (src[i] > 1 || (src[i] && size-at < page)) return 0;
        unsigned char *dst = out+i*page;
        if (src[i]) {
            for (unsigned j = 0; j < page; ++j) dst[j] = src[at+j];
            at += page;
        } else {
            for (unsigned j = 0; j < page; ++j) dst[j] = 0;
        }
    }
    return at == size;
}
