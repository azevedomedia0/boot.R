/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Steven Azevedo */
#include "bm.h"

INTN SW, SH;
static UINT32 *bb;
static EFI_GRAPHICS_OUTPUT_PROTOCOL *gop;
static INTN cx0, cy0, cx1, cy1;

static UINT32 isq(UINT32 n) {
  UINT32 r = 0, b = 1u << 30;
  while (b > n) b >>= 2;
  while (b) { if (n >= r + b) { n -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
  return r;
}

/* Largest mode the UI is laid out for. */
#define MAX_W 3840
#define MAX_H 2160

#if !defined(FORCE_W) || !defined(FORCE_H)
/* The monitor's native resolution: the first detailed timing in its EDID. Returns 0 if the firmware has none. */
static int native_size(UINT32 *w, UINT32 *h) {
  EFI_GUID ids[2] = { EFI_EDID_ACTIVE_PROTOCOL_GUID, EFI_EDID_DISCOVERED_PROTOCOL_GUID };
  int i;
  for (i = 0; i < 2; i++) {
    EFI_EDID_PROTOCOL *p = NULL;
    const UINT8 *e;
    if (EFI_ERROR(uefi_call_wrapper(BS->LocateProtocol, 3, &ids[i], NULL, (void **)&p))) continue;
    if (!p || !p->Edid || p->SizeOfEdid < 128) continue;
    e = p->Edid;
    if (!e[54] && !e[55]) continue;            /* not a timing descriptor */
    *w = e[56] | (UINT32)(e[58] & 0xf0) << 4;
    *h = e[59] | (UINT32)(e[61] & 0xf0) << 4;
    if (*w && *h) return 1;
  }
  return 0;
}
#endif

EFI_STATUS gfx_init(void) {
  EFI_GUID g = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
  EFI_STATUS s;
  UINT32 i, best, bw = 0, bh = 0;
  if (bb) return EFI_SUCCESS;
  s = uefi_call_wrapper(BS->LocateProtocol, 3, &g, NULL, (void **)&gop);
  if (EFI_ERROR(s)) return s;
  best = gop->Mode->Mode;
  {
#if defined(FORCE_W) && defined(FORCE_H)
    /* Test builds ask for an exact size. OVMF often has 1360x768 instead of 1366x768; pick the nearest
     * mode. Prefer widths divisible by 32: QEMU's VGA screendump shears on 1360x768 even when pitch==width. */
    INTN best_d = 0x7fffffff;
#else
    /* A mode other than the panel's own gets rescaled by the monitor, which blurs everything. So use the native
     * size from the EDID. Without an EDID, trust the mode the firmware chose unless it is smaller than 1366x768,
     * which is usually a fallback default rather than the panel's size. */
    UINT32 lw = MAX_W, lh = MAX_H, nw, nh;
    if (native_size(&nw, &nh)) {
      if (nw < lw) lw = nw;
      if (nh < lh) lh = nh;
    } else {
      UINT32 w = gop->Mode->Info->HorizontalResolution, h = gop->Mode->Info->VerticalResolution;
      /* Keep a usable mode the firmware already chose, including 3840x2160. Modes larger than
       * 3840x2160, or a tiny fallback mode, pick the largest size that fits a 4K panel. */
      if (w >= 1366 && h >= 768 && w <= MAX_W && h <= MAX_H) goto chosen;
      lw = MAX_W; lh = MAX_H;
    }
#endif
    for (i = 0; i < gop->Mode->MaxMode; i++) {
      UINTN sz; EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *inf;
      UINT32 w, h, pitch;
      if (EFI_ERROR(uefi_call_wrapper(gop->QueryMode, 4, gop, i, &sz, &inf))) continue;
      w = inf->HorizontalResolution; h = inf->VerticalResolution; pitch = inf->PixelsPerScanLine;
      FreePool(inf);
#if defined(FORCE_W) && defined(FORCE_H)
      {
        INTN dw = (INTN)w - (INTN)FORCE_W, dh = (INTN)h - (INTN)FORCE_H, d;
        if (dw < 0) dw = -dw;
        if (dh < 0) dh = -dh;
        d = dw * 2 + dh;                       /* prefer matching width a bit more than height */
        if (w % 32) d += 200;                  /* avoid QEMU screendump shear on widths like 1360 */
        if (pitch != w) d += 20;               /* prefer a packed scanline */
        if (d < best_d) { best_d = d; bw = w; bh = h; best = i; }
      }
#else
      (void)pitch;
      if (w > lw || h > lh || w > MAX_W || h > MAX_H) continue;
      /* Prefer a true 3840x2160 mode when the panel (or the 4K fallback) can show it. */
      if (w == 3840 && h == 2160 && lw >= 3840 && lh >= 2160) { bw = w; bh = h; best = i; }
      else if (!(bw == 3840 && bh == 2160) && (UINT64)w * h > (UINT64)bw * bh) { bw = w; bh = h; best = i; }
#endif
    }
    /* If nothing fits, bw stays 0 and the firmware's current mode is kept. */
  }
#if !defined(FORCE_W) || !defined(FORCE_H)
chosen:
#endif
  if (bw && bh && best != gop->Mode->Mode) uefi_call_wrapper(gop->SetMode, 2, gop, best);
  /* Always trust the mode the firmware actually set; never invent a resolution. */
  SW = gop->Mode->Info->HorizontalResolution;
  SH = gop->Mode->Info->VerticalResolution;
  bb = AllocatePool((UINTN)SW * (UINTN)SH * 4);
  if (!bb) return EFI_OUT_OF_RESOURCES;
  gfx_noclip();
  return EFI_SUCCESS;
}

/* Mouse pointer: an arrow sprite composited over the back buffer and blitted on its own, so moving it
 * does not redraw the screen. gfx_flush puts it back after each full redraw. */
#define CUR_W 12
#define CUR_H 19
static const char *cur_art[CUR_H] = {
  "X           ", "XX          ", "X.X         ", "X..X        ", "X...X       ", "X....X      ",
  "X.....X     ", "X......X    ", "X.......X   ", "X........X  ", "X.....XXXXX ", "X..X..X     ",
  "X.X X..X    ", "XX  X..X    ", "X    X..X   ", "     X..X   ", "      X..X  ", "      X..X  ",
  "       XX   " };
static UINT32 cur_save[CUR_W * 3 * CUR_H * 3];
static INTN cur_x, cur_y; static int cur_vis;

INTN ui_scale(void) { return (SH >= 2160 || SW >= 3840) ? 25 : SH >= 1400 ? 20 : 10; }

/* The sprite sits at the pointer, nudged inward at the right and bottom edges so it never gets clipped away. */
static void cur_rect(INTN *x, INTN *y, INTN *w, INTN *h) {
  *w = CUR_W * ui_scale() / 10; *h = CUR_H * ui_scale() / 10; *x = cur_x; *y = cur_y;
  if (*x > SW - *w) *x = SW - *w;
  if (*y > SH - *h) *y = SH - *h;
  if (*x < 0) *x = 0;
  if (*y < 0) *y = 0;
}

/* Keeps the pixels under the sprite in cur_save, so moving it is just: put them back, save, draw. */
static void cur_under(INTN x, INTN y, INTN w, INTN h, int restore) {
  INTN i, j;
  for (j = 0; j < h; j++) for (i = 0; i < w; i++) {
    if (restore) bb[(y + j) * SW + x + i] = cur_save[j * w + i];
    else cur_save[j * w + i] = bb[(y + j) * SW + x + i];
  }
}

static void cur_draw(INTN x, INTN y, INTN w, INTN h) {
  INTN i, j;
  for (j = 0; j < h; j++) for (i = 0; i < w; i++) {
    char a = cur_art[j * CUR_H / h][i * CUR_W / w];
    if (a == 'X') bb[(y + j) * SW + x + i] = 0x000000; else if (a == '.') bb[(y + j) * SW + x + i] = 0xffffff;
  }
}

/* Sends just this rectangle of the back buffer to the screen, the same call gfx_flush makes for the whole of it. */
static void cur_present(INTN x, INTN y, INTN w, INTN h) {
  uefi_call_wrapper(gop->Blt, 10, gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)bb, EfiBltBufferToVideo,
                    (UINTN)x, (UINTN)y, (UINTN)x, (UINTN)y, (UINTN)w, (UINTN)h, (UINTN)SW * 4);
}

static void cur_erase(void) {
  INTN x, y, w, h;
  cur_rect(&x, &y, &w, &h);
  cur_under(x, y, w, h, 1);
  cur_present(x, y, w, h);
}

void gfx_cursor_move(INTN x, INTN y) {
  INTN rx, ry, w, h;
  if (cur_vis) cur_erase();
  cur_x = x; cur_y = y; cur_vis = 1;
  cur_rect(&rx, &ry, &w, &h);
  cur_under(rx, ry, w, h, 0);
  cur_draw(rx, ry, w, h);
  cur_present(rx, ry, w, h);
}

void gfx_cursor_hide(void) {
  if (cur_vis) cur_erase();
  cur_vis = 0;
}

void gfx_flush(void) {
  if (cur_vis) {
    INTN x, y, w, h;
    cur_rect(&x, &y, &w, &h);
    cur_under(x, y, w, h, 0);
    cur_draw(x, y, w, h);
  }
  uefi_call_wrapper(gop->Blt, 10, gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)bb, EfiBltBufferToVideo,
                    (UINTN)0, (UINTN)0, (UINTN)0, (UINTN)0, (UINTN)SW, (UINTN)SH, (UINTN)0);
}

void gfx_noclip(void) { cx0 = 0; cy0 = 0; cx1 = SW; cy1 = SH; }
void gfx_clip(INTN x, INTN y, INTN w, INTN h) {
  cx0 = x < 0 ? 0 : x; cy0 = y < 0 ? 0 : y;
  cx1 = x + w > SW ? SW : x + w; cy1 = y + h > SH ? SH : y + h;
}

static void px(INTN x, INTN y, UINT32 c, UINT32 a) {
  UINT32 *p, d, r, g, b;
  if (a == 0 || x < cx0 || y < cy0 || x >= cx1 || y >= cy1) return;
  p = &bb[y * SW + x];
  if (a >= 255) { *p = c & 0xffffff; return; }
  d = *p;
  r = (((c >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a)) / 255;
  g = (((c >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a)) / 255;
  b = ((c & 255) * a + (d & 255) * (255 - a)) / 255;
  *p = (r << 16) | (g << 8) | b;
}

/* A colour's top byte is its alpha; 0 means opaque. */
static UINT32 calpha(UINT32 c) { UINT32 a = c >> 24; return a ? a : 255; }

void fill_rect(INTN x, INTN y, INTN w, INTN h, UINT32 c) {
  INTN i, j, x0 = x < cx0 ? cx0 : x, y0 = y < cy0 ? cy0 : y;
  INTN x1 = x + w > cx1 ? cx1 : x + w, y1 = y + h > cy1 ? cy1 : y + h;
  UINT32 a = calpha(c);
  c &= 0xffffff;
  if (a < 255) { for (j = y0; j < y1; j++) for (i = x0; i < x1; i++) px(i, j, c, a); return; }
  for (j = y0; j < y1; j++) for (i = x0; i < x1; i++) bb[j * SW + i] = c;
}

/* Coverage (0..255) of the pixel at local (lx, ly) in a w x h rounded rectangle of corner radius r. */
static UINT32 rr_cov(INTN lx, INTN ly, INTN w, INTN h, INTN r) {
  INTN dxc = 0, dyc = 0;
  if (lx < 0 || ly < 0 || lx >= w || ly >= h) return 0;
  if (ly < r) dyc = r * 16 - (ly * 16 + 8); else if (ly >= h - r) dyc = (ly * 16 + 8) - (h - r) * 16;
  if (lx < r) dxc = r * 16 - (lx * 16 + 8); else if (lx >= w - r) dxc = (lx * 16 + 8) - (w - r) * 16;
  if (dxc > 0 && dyc > 0) {
    INTN d = (INTN)isq((UINT32)(dxc * dxc + dyc * dyc));
    INTN cv = ((r * 16 - d) + 8) * 255 / 16;
    return cv < 0 ? 0 : cv > 255 ? 255 : (UINT32)cv;
  }
  return 255;
}

void fill_rrect(INTN x, INTN y, INTN w, INTN h, INTN r, UINT32 c) {
  INTN i, j, x0, y0, x1, y1;
  UINT32 ca = calpha(c);
  c &= 0xffffff;
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  x0 = x < cx0 ? cx0 : x; y0 = y < cy0 ? cy0 : y;
  x1 = x + w > cx1 ? cx1 : x + w; y1 = y + h > cy1 ? cy1 : y + h;
  for (j = y0; j < y1; j++)
    for (i = x0; i < x1; i++) px(i, j, c, rr_cov(i - x, j - y, w, h, r) * ca / 255);
}

/* The outline of a rounded rectangle, t pixels thick, drawn inwards from its edge. */
void stroke_rrect(INTN x, INTN y, INTN w, INTN h, INTN r, INTN t, UINT32 c) {
  INTN i, j, x0, y0, x1, y1, ri;
  UINT32 ca = calpha(c);
  c &= 0xffffff;
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  ri = r > t ? r - t : 0;
  x0 = x < cx0 ? cx0 : x; y0 = y < cy0 ? cy0 : y;
  x1 = x + w > cx1 ? cx1 : x + w; y1 = y + h > cy1 ? cy1 : y + h;
  for (j = y0; j < y1; j++)
    for (i = x0; i < x1; i++) {
      UINT32 o = rr_cov(i - x, j - y, w, h, r), n = rr_cov(i - x - t, j - y - t, w - 2 * t, h - 2 * t, ri);
      px(i, j, c, o * (255 - n) / 255 * ca / 255);
    }
}

/* Text scale is in tenths: 10 is 1x, 20 is 2x, 25 is 2.5x. Glyphs come from the smallest set at least that large (or
 * the largest there is). At the set's own size they are copied as they are; otherwise each screen pixel averages the
 * glyph pixels it covers, which keeps edges smooth and stroke widths even at in-between sizes like the 1.4x titles. */
static const Font *glyphs(const Font *f, INTN sc, INTN *base) {
  INTN b = 10;
  while (sc > b && f->hi) { f = f->hi; b *= 2; }
  *base = b; return f;
}
INTN text_w(const Font *f, const char *s, INTN sc) {
  INTN w = 0, b; const Font *g = glyphs(f, sc, &b);
  for (; *s; s++) { int ch = (unsigned char)*s; if (ch < 32 || ch > 126) ch = '?'; w += g->adv[ch - 32] * sc; }
  return w / b;
}

/* Average coverage of one screen pixel. In units of 1/sc of a glyph pixel, glyph pixel i spans [i*sc, (i+1)*sc) and
 * screen pixel d spans [d*b, (d+1)*b), so the overlaps are whole numbers and sum to b*b. */
static UINT32 glyph_cov(const Font *g, const UINT8 *gl, INTN dx, INTN dy, INTN sc, INTN b) {
  INTN x0 = dx * b, y0 = dy * b, x1 = x0 + b, y1 = y0 + b, i, j, sum = 0;
  for (j = y0 / sc; j < g->ch && j * sc < y1; j++) {
    INTN oh = ((j + 1) * sc < y1 ? (j + 1) * sc : y1) - (j * sc > y0 ? j * sc : y0);
    for (i = x0 / sc; i < g->cw && i * sc < x1; i++) {
      INTN ow = ((i + 1) * sc < x1 ? (i + 1) * sc : x1) - (i * sc > x0 ? i * sc : x0);
      sum += gl[j * g->cw + i] * ow * oh;
    }
  }
  return (UINT32)(sum / (b * b));
}

void draw_text(const Font *f, INTN x, INTN y, const char *s, UINT32 c, INTN sc) {
  INTN b, pen = 0; const Font *g = glyphs(f, sc, &b);
  for (; *s; s++) {
    int ch = (unsigned char)*s; INTN gi, gx, dx, dy, dw, dh; const UINT8 *gl;
    if (ch < 32 || ch > 126) ch = '?';
    gi = ch - 32; gl = g->data + gi * g->cw * g->ch;
    dw = (g->cw * sc + b - 1) / b; dh = (g->ch * sc + b - 1) / b;
    gx = x + pen / b;
    for (dy = 0; dy < dh; dy++) for (dx = 0; dx < dw; dx++) {
      UINT32 a = sc == b ? gl[dy * g->cw + dx] : glyph_cov(g, gl, dx, dy, sc, b);
      if (a) px(gx + dx, y + dy, c, a);
    }
    pen += g->adv[gi] * sc;    /* kept in fractions of a pixel, so letter spacing does not drift */
  }
}

static INTN cl(INTN v, INTN n) { return v < 0 ? 0 : v >= n ? n - 1 : v; }

/* Bilinear sample of an n x n mask at (fx, fy), in 1/256ths of a mask pixel. */
static INTN sample(const UINT8 *m, INTN n, INTN fx, INTN fy) {
  INTN x0 = fx >> 8, tx = fx & 255, y0 = fy >> 8, ty = fy & 255;
  INTN xa = cl(x0, n), xb = cl(x0 + 1, n), ya = cl(y0, n), yb = cl(y0 + 1, n);
  return (m[ya * n + xa] * (256 - tx) * (256 - ty) + m[ya * n + xb] * tx * (256 - ty) +
          m[yb * n + xa] * (256 - tx) * ty + m[yb * n + xb] * tx * ty) >> 16;
}

/* Draws an n x n alpha mask in colour c at size x size. When shrinking, each pixel averages k x k samples so that
 * thin parts of a large mask do not break up. */
void draw_alpha(const UINT8 *m, INTN n, INTN x, INTN y, INTN size, UINT32 c) {
  INTN i, j, u, v, k, d;
  if (size <= 0) return;
  k = (n + size - 1) / size; d = size * k;
  for (j = 0; j < size; j++)
    for (i = 0; i < size; i++) {
      INTN a = 0;
      for (v = 0; v < k; v++) {
        INTN fy = ((2 * (j * k + v) + 1) * n * 128) / d - 128;
        for (u = 0; u < k; u++) a += sample(m, n, ((2 * (i * k + u) + 1) * n * 128) / d - 128, fy);
      }
      px(x + i, y + j, c, (UINT32)(a / (k * k)));
    }
}
void draw_mask(int icon, INTN x, INTN y, INTN size, UINT32 c) { draw_alpha(masks[icon], 48, x, y, size, c); }
static void tex(UINT32 t, INTN *o) {
  INTN a = t >> 24;
  o[0] = a; o[1] = (((t >> 16) & 255) * a) / 255; o[2] = (((t >> 8) & 255) * a) / 255; o[3] = ((t & 255) * a) / 255;
}

/* Draws an n x n ARGB image at size x size, resampled like draw_alpha, with premultiplied alpha. */
void draw_image(const UINT32 *m, INTN n, INTN x, INTN y, INTN size) {
  INTN i, j, u, v, c, k, d;
  if (size <= 0) return;
  k = (n + size - 1) / size; d = size * k;
  for (j = 0; j < size; j++) {
    for (i = 0; i < size; i++) {
      INTN o[4] = { 0, 0, 0, 0 };
      if (x + i < cx0 || y + j < cy0 || x + i >= cx1 || y + j >= cy1) continue;
      for (v = 0; v < k; v++) {
        INTN fy = ((2 * (j * k + v) + 1) * n * 128) / d - 128, y0 = fy >> 8, ty = fy & 255;
        INTN ya = cl(y0, n), yb = cl(y0 + 1, n);
        for (u = 0; u < k; u++) {
          INTN fx = ((2 * (i * k + u) + 1) * n * 128) / d - 128, x0 = fx >> 8, tx = fx & 255;
          INTN xa = cl(x0, n), xb = cl(x0 + 1, n);
          INTN t00[4], t10[4], t01[4], t11[4];
          tex(m[ya * n + xa], t00); tex(m[ya * n + xb], t10); tex(m[yb * n + xa], t01); tex(m[yb * n + xb], t11);
          for (c = 0; c < 4; c++)
            o[c] += (t00[c] * (256 - tx) * (256 - ty) + t10[c] * tx * (256 - ty) + t01[c] * (256 - tx) * ty +
                     t11[c] * tx * ty) >> 16;
        }
      }
      for (c = 0; c < 4; c++) o[c] /= k * k;
      if (o[0] > 0) {
        UINT32 *p = &bb[(y + j) * SW + x + i], q = *p;
        INTN ia = 255 - o[0];
        INTN r = o[1] + (((q >> 16) & 255) * ia) / 255, g = o[2] + (((q >> 8) & 255) * ia) / 255, b = o[3] + ((q & 255) * ia) / 255;
        if (r > 255) { r = 255; }
        if (g > 255) { g = 255; }
        if (b > 255) { b = 255; }
        *p = ((UINT32)r << 16) | ((UINT32)g << 8) | (UINT32)b;
      }
    }
  }
}

/* All sizes come from the LOGO_HI images (see tools/mklogos.py); the draw functions average them down. */
void draw_logo(int idx, INTN x, INTN y, INTN size) {
  if (logos_art[idx]) draw_image(logos_art[idx], LOGO_HI, x, y, size);
  else draw_alpha(logos_hi[idx], LOGO_HI, x, y, size, logo_col[idx]);
}
void draw_icon(INTN x, INTN y, INTN size) { draw_image(icon_bootr, 128, x, y, size); }

/* ---------- themes ---------- */
const Theme themes[NTHEMES] = {
  /* Classic: black/silver marble — cool charcoal panels, accent from the blue-grey stone veins. */
  { "Classic", 0x0e1014, 0x1c1f26, 0x2c3139, 0x363b44, 0x7a90a8, 0xf1f3f5, 0x1a1d22, 0xa7adb6,
    0x424851, 0x8aa0b6, 0x15181e, 0x858b94, 0x6f757e, 0x3a3f47, L_PANEL, BG_PHOTO },
  /* Mist: plain white glyphs floating over a dark water-and-spray photo. */
  { "Mist", 0x0b0d10, 0x1c2228, 0x2a323a, 0x36404a, 0xe8eef2, 0xf5f7f8, 0x1b2026, 0xaab4bb,
    0x4a5560, 0xc0ccd4, 0x141a1f, 0x7d8890, 0x6b757d, 0x3a434b, L_MIST, BG_METAL },
  /* Sandstorm: monochrome dune photo — deeper cool charcoal so ridge greys stay readable behind UI. */
  { "Sandstorm", 0x090a0c, 0x141619, 0x22262b, 0x2e3339, 0xb0b6bc, 0xf0f1f2, 0x101214, 0x9a9fa5,
    0x353a40, 0x7a828a, 0x121417, 0x7c8288, 0x686e74, 0x262a2f, L_SANDSTORM, BG_SAND },
};
const Theme *ct = &themes[0];
void theme_set(UINT32 i) { ct = &themes[i < NTHEMES ? i : 0]; }

/* ---------- image backdrops (Classic and Mist) ---------- */
/* A backdrop photo is cover-fitted to the screen (centred, cropped to its aspect), bilinear-sampled in 16.16 fixed point,
 * and built once per resolution. Each photo has its own cache, so switching themes costs one repaint at most. */
typedef struct { const UINT8 *src; INTN w, h; UINT32 *px; int tried; } Backdrop;
static Backdrop backdrops[3] = { { bg_img, BG_IW, BG_IH, 0, 0 }, { bg_metal, BG_MW, BG_MH, 0, 0 }, { bg_sand, BG_ST_W, BG_ST_H, 0, 0 } };

static INTN clampi(INTN v, INTN lo, INTN hi) { return v < lo ? lo : v > hi ? hi : v; }
static INTN lerp16(INTN a, INTN b, INTN f) { return a + (b - a) * f / 65536; }

static void backdrop_paint(Backdrop *b) {
  INTN x, y, s16, ox, oy;
  if (b->w * SH >= b->h * SW) s16 = (b->h << 16) / SH;   /* wider than the screen: fit the height */
  else s16 = (b->w << 16) / SW;                           /* taller than the screen: fit the width */
  ox = ((b->w << 16) - SW * s16) / 2;
  oy = ((b->h << 16) - SH * s16) / 2;
  for (y = 0; y < SH; y++) {
    INTN sy = oy + y * s16, y0 = clampi(sy >> 16, 0, b->h - 1), y1 = clampi(y0 + 1, 0, b->h - 1);
    INTN fy = clampi(sy - (y0 << 16), 0, 65536);
    for (x = 0; x < SW; x++) {
      INTN sx = ox + x * s16, x0 = clampi(sx >> 16, 0, b->w - 1), x1 = clampi(x0 + 1, 0, b->w - 1);
      INTN fx = clampi(sx - (x0 << 16), 0, 65536), c[3], k;
      const UINT8 *p00 = b->src + (y0 * b->w + x0) * 3, *p10 = b->src + (y0 * b->w + x1) * 3;
      const UINT8 *p01 = b->src + (y1 * b->w + x0) * 3, *p11 = b->src + (y1 * b->w + x1) * 3;
      for (k = 0; k < 3; k++) c[k] = lerp16(lerp16(p00[k], p10[k], fx), lerp16(p01[k], p11[k], fx), fy);
      b->px[y * SW + x] = ((UINT32)c[0] << 16) | ((UINT32)c[1] << 8) | (UINT32)c[2];
    }
  }
}

/* Clears the screen to the theme's backdrop. Ignores any clip. */
void paint_bg(void) {
  Backdrop *b = ct->bgstyle == BG_PHOTO ? &backdrops[0] : ct->bgstyle == BG_METAL ? &backdrops[1]
             : ct->bgstyle == BG_SAND ? &backdrops[2] : 0;
  if (b) {
    if (!b->px && !b->tried) {
      b->tried = 1; b->px = AllocatePool((UINTN)SW * (UINTN)SH * 4);
      if (b->px) backdrop_paint(b);
    }
    if (b->px) { INTN i, n = SW * SH; for (i = 0; i < n; i++) bb[i] = b->px[i]; return; }
  }
  gfx_noclip();
  fill_rect(0, 0, SW, SH, ct->bgstyle == BG_METAL ? 0x1f2327 : C_BG);
}
