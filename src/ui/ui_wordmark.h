// Alpha-only, cached wordmark halo. SPDX-License-Identifier: MIT
#ifndef UI_WORDMARK_H
#define UI_WORDMARK_H
#include <stdint.h>
#include <stdlib.h>

// A padded separable Gaussian blur. Original RGB and pixels remain untouched.
// A white silhouette can be tinted light or dark without rebuilding it.
static uint32_t *ui_wordmark_halo(const uint32_t *pixels, int w, int h, int *ow, int *oh)
{
    if (!pixels || w <= 0 || h <= 0) return 0;
    int mw = w > 192 ? 192 : w, mh = (int)((int64_t)h * mw / w);
    if (mh < 1) mh = 1;
    if (mh > 192) { mh = 192; mw = (int)((int64_t)w * mh / h); if (mw < 1) mw = 1; }
    *ow = mw + 16; *oh = mh + 16;
    size_t n = (size_t)*ow * *oh;
    unsigned char *a = calloc(n, 1), *b = calloc(n, 1);
    uint32_t *out = malloc(n * sizeof *out);
    if (!a || !b || !out) { free(a); free(b); free(out); return 0; }
    for (int y = 0; y < mh; y++) for (int x = 0; x < mw; x++)
        a[(y + 8) * *ow + x + 8] = pixels[(int)((int64_t)y * h / mh) * w + (int)((int64_t)x * w / mw)] >> 24;
    static const int k[9] = { 1, 8, 28, 56, 70, 56, 28, 8, 1 };
    for (int y = 0; y < *oh; y++) for (int x = 4; x < *ow - 4; x++) {
        int sum = 0;
        for (int i = -4; i <= 4; i++) sum += a[y * *ow + x + i] * k[i + 4];
        b[y * *ow + x] = (sum + 128) / 256;
    }
    for (int y = 0; y < *oh; y++) for (int x = 0; x < *ow; x++) {
        int sum = 0;
        if (y >= 4 && y < *oh - 4)
            for (int i = -4; i <= 4; i++) sum += b[(y + i) * *ow + x] * k[i + 4];
        out[y * *ow + x] = ((uint32_t)((sum + 128) / 256) << 24) | 0xFFFFFFu;
    }
    free(a); free(b);
    return out;
}
#endif
