/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Surface Pro 2076 user-space preview. Direct reuse of Guoguang eaa3489
 * tools/stage5-camera/x1e_isp.h (BSD-2-Clause-Patent): MIPI RAW10 samples,
 * gray-world gains and sRGB transfer curve. Do not apply Yoga's OV02C10
 * GRBG-only demosaic, 2048-pixel limit or hand-tuned colour matrix.
 *
 * Board facts from omacom/omarchy-pkgs #5188 are Linux measurements on
 * the LCD X2 Plus. In particular the front IMX681 uses RGGB and pedestal
 * 64 there. Require independent frame metadata, including for the OV13858.
 * No calibration, IR input, temporal image history or on-disk output here.
 */
#include "SurfaceISP.h"
#include <dispatch/dispatch.h>
#include "../../third_party/snapdragon-hackintosh/stage5-camera/x1e_isp.h"

enum { PreviewW = 1280, PreviewH = 720, MaxW = 4608, MaxH = 3456 };
typedef struct { uint16_t r, g, b; } Pixel;
typedef struct { uint16_t first, a, b; } Taps;
typedef struct {
    Pixel cells[MaxW / 2 + 2];
    Pixel lines[3][PreviewW];
} Scratch;

/* One colour sample per 2x2 Bayer cell. Crop in cell coordinates, preserving
 * Bayer phase. Map an output pixel onto a fractional source interval using
 * exact integer coordinates. Max reduction is 2304/1280, so at most three
 * adjacent cells contribute. The Q8 weights always add up to 256. */
static Taps taps(unsigned i, unsigned src, unsigned dst, unsigned num, unsigned den)
{
    const unsigned unit = 2u * den;
    const unsigned left = src * den - dst * num + 2u * i * num;
    if (num < den) {
        /* Upscale smaller modes by interpolating between cell centres. */
        const unsigned center = left + num;
        if (center <= den) return (Taps){0, 256, 0};
        const unsigned pos = center - den;
        const unsigned w = ((pos % unit) * 256u + den) / unit;
        return (Taps){(uint16_t)(pos / unit), (uint16_t)(256u - w), (uint16_t)w};
    }
    const unsigned span = 2u * num;
    const unsigned first = unit - left % unit;
    const unsigned second = first + unit;
    const unsigned a = (first * 256u + num) / span;
    const unsigned ab = second >= span ? 256u : (second * 256u + num) / span;
    return (Taps){(uint16_t)(left / unit), (uint16_t)a, (uint16_t)(ab - a)};
}

static inline Pixel blend(Pixel x, Pixel y, Pixel z, Taps t)
{
    const unsigned a = t.a, b = t.b, c = 256u - a - b;
    return (Pixel){
        (uint16_t)((x.r * a + y.r * b + z.r * c + 128u) >> 8),
        (uint16_t)((x.g * a + y.g * b + z.g * c + 128u) >> 8),
        (uint16_t)((x.b * a + y.b * b + z.b * c + 128u) >> 8)
    };
}

static inline uint16_t sample(const uint8_t *line, unsigned x, bool packed)
{
    if (packed) return x1e_raw10_px(line, x);
    const uint8_t *p = line + 2u * x;
    return (uint16_t)(p[0] | ((unsigned)p[1] << 8));
}

static inline bool cell(const uint8_t *line, size_t stride, unsigned x, bool packed,
                        unsigned red, unsigned black, Pixel *value)
{
    const uint8_t *next = line + stride;
    const uint16_t s[4] = {
        sample(line, x, packed), sample(line, x + 1u, packed),
        sample(next, x, packed), sample(next, x + 1u, packed)
    };
    if ((s[0] | s[1] | s[2] | s[3]) > 1023) return false;
    const unsigned r = s[red], b = s[red ^ 3u];
    const unsigned g = (s[red ^ 1u] + s[red ^ 2u] + 1u) >> 1;
    value->r = r > black ? (uint16_t)(r - black) : 0;
    value->g = g > black ? (uint16_t)(g - black) : 0;
    value->b = b > black ? (uint16_t)(b - black) : 0;
    return true;
}

/* Use the same crop for white balance and rendering. Exclude saturated
 * highlights, deep shadows and strongly coloured objects. Start with unity
 * on every call, including a change of camera or a fresh permission grant. */
static bool colour(const ScFrame *f, const uint8_t *raw, unsigned red,
                   const Taps *cols, const Taps *rows, uint8_t table[3][1024])
{
    struct x1e_isp isp;
    x1e_isp_init(&isp, f->black);
    unsigned sum[3] = {0}, count = 0;
    for (unsigned y = 8; y < PreviewH; y += 16) {
        const uint8_t *line = raw + 2u * (size_t)rows[y].first * f->stride;
        for (unsigned x = 8; x < PreviewW; x += 16) {
            Pixel p;
            if (!cell(line, f->stride, 2u * cols[x].first, f->packing == SC_RAW10,
                      red, f->black, &p)) return false;
            const unsigned lo = (p.r < p.g ? p.r : p.g);
            const unsigned hi = (p.r > p.g ? p.r : p.g);
            const unsigned minv = lo < p.b ? lo : p.b;
            const unsigned maxv = hi > p.b ? hi : p.b;
            if (minv < 4u || maxv + f->black >= 1000u || maxv > 4u * minv) continue;
            sum[0] += p.r;
            sum[1] += p.g;
            sum[2] += p.b;
            ++count;
        }
    }
    if (count >= 32u) {
        float mean[3];
        for (unsigned i = 0; i < 3; ++i) mean[i] = (float)sum[i] / (float)count;
        x1e_isp_gray_world(&isp, mean, 1.0f);
    }
    for (unsigned i = 0; i < 3; ++i) {
        const float gain = 4095.0f * isp.wb[i] / (float)(1023u - f->black);
        for (unsigned j = 0; j < 1024; ++j) {
            const unsigned q = (unsigned)((float)j * gain + 0.5f);
            table[i][j] = isp.lut[q > 4095u ? 4095u : q];
        }
    }
    return true;
}

/* Output lines FROM to TO. Bands do not share anything but what they read. */
static bool band(const ScFrame *f, const uint8_t *raw, uint8_t *bgra, size_t pitch, bool mirror, unsigned red,
                 const Taps *cols, const Taps *rows, const uint8_t lut[3][1024], unsigned from, unsigned to, Scratch *work)
{
    const unsigned width = f->width / 2u, height = f->height / 2u;
    const bool flipY = f->rotation == 180u, flipX = flipY != mirror;
    unsigned cache[3] = {height, height, height};
    for (unsigned y = from; y < to; ++y) {
        const Pixel *line[3];
        for (unsigned j = 0; j < 3; ++j) {
            const unsigned id = rows[y].first + j;
            const unsigned sy = id < height ? id : height - 1u;
            const unsigned index = sy % 3u;
            Pixel *scaled = work->lines[index];
            if (cache[index] != sy) {
                const uint8_t *p = raw + 2u * (size_t)sy * f->stride;
                Pixel *data = work->cells;
                for (unsigned k = 0; k < width; ++k)
                    if (!cell(p, f->stride, 2u * k, f->packing == SC_RAW10,
                              red, f->black, &data[k])) return false;
                data[width + 1u] = data[width] = data[width - 1u];
                for (unsigned x = 0; x < PreviewW; ++x) {
                    const Pixel *s = data + cols[x].first;
                    scaled[x] = blend(s[0], s[1], s[2], cols[x]);
                }
                cache[index] = sy;
            }
            line[j] = scaled;
        }
        uint8_t *dst = bgra + (flipY ? PreviewH - 1u - y : y) * pitch;
        for (unsigned x = 0; x < PreviewW; ++x) {
            const Pixel p = blend(line[0][x], line[1][x], line[2][x], rows[y]);
            uint8_t *d = dst + (flipX ? PreviewW - 1u - x : x) * 4u;
            d[0] = lut[2][p.b];
            d[1] = lut[1][p.g];
            d[2] = lut[0][p.r];
            d[3] = 255;
        }
        if (pitch > 4u * PreviewW) memset(dst + 4u * PreviewW, 0, pitch - 4u * PreviewW);
    }
    return true;
}

static bool render(const ScFrame *f, const uint8_t *raw, uint8_t *bgra, size_t pitch, bool mirror, unsigned red)
{
    const unsigned width = f->width / 2u, height = f->height / 2u;
    const bool narrow = width * PreviewH <= height * PreviewW;
    const unsigned num = narrow ? width : height, den = narrow ? PreviewW : PreviewH;
    Taps cols[PreviewW], rows[PreviewH];
    for (unsigned x = 0; x < PreviewW; ++x) cols[x] = taps(x, width, PreviewW, num, den);
    for (unsigned y = 0; y < PreviewH; ++y) rows[y] = taps(y, height, PreviewH, num, den);
    uint8_t lut[3][1024];
    if (!colour(f, raw, red, cols, rows, lut)) return false;
    enum { Bands = 6 };
    const Taps *c = cols, *r = rows;
    const uint8_t (*table)[1024] = lut;
    struct { bool good[Bands]; } done = {{false}}, *all = &done;
    dispatch_apply(Bands, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t n) {
        Scratch work;
        all->good[n] = band(f, raw, bgra, pitch, mirror, red, c, r, table, (unsigned)n * PreviewH / Bands, ((unsigned)n + 1u) * PreviewH / Bands, &work);
        /* Only a few scan lines are live at a time. Scrub even a partial frame. */
        volatile uint8_t *p = (volatile uint8_t *)&work;
        for (size_t i = 0; i < sizeof(work); ++i) p[i] = 0;
    });
    for (unsigned n = 0; n < Bands; ++n) if (!done.good[n]) return false;
    return true;
}

bool sc_render(const ScFrame *frame, const uint8_t *raw, size_t rawBytes,
               uint8_t *bgra, size_t pitch, size_t outBytes, bool mirror)
{
    if (!bgra) return false;
    if (!frame || !raw || pitch < 4u * PreviewW || pitch > outBytes / PreviewH)
        goto invalid;
    const ScFrame f = *frame;
    if (!sc_valid_frame(&f, rawBytes) || f.width < 4u || f.width > MaxW ||
        f.height < 2u || f.height > MaxH || ((f.width | f.height) & 1u) ||
        f.black >= 1023u || (f.rotation != 0u && f.rotation != 180u) ||
        f.bytes > rawBytes) goto invalid;
    unsigned rowBytes;
    if (f.packing == SC_RAW10 && !(f.width & 3u)) rowBytes = f.width / 4u * 5u;
    else if (f.packing == SC_LE16) rowBytes = f.width * 2u;
    else goto invalid;
    if (f.stride < rowBytes || f.stride > f.bytes / f.height) goto invalid;
    unsigned red;
    switch (f.bayer) {
    case SC_RGGB: red = 0; break;
    case SC_GRBG: red = 1; break;
    case SC_GBRG: red = 2; break;
    case SC_BGGR: red = 3; break;
    default: goto invalid;
    }
    if (render(&f, raw, bgra, pitch, mirror, red)) return true;
invalid:
    memset(bgra, 0, outBytes);
    return false;
}
