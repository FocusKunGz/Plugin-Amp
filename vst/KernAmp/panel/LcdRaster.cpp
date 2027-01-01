// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "LcdRaster.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

// A private copy of stb_truetype (the one NanoVG ships), static so it cannot clash with NanoVG's.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

// generated at configure time from resources/fonts (see CMakeLists.txt): PixelOperator8, PixelOperator,
// PixelOperator-Bold, m5x7 -- in LcdRaster::Font order
extern const unsigned char* const kLcdFonts[4];

namespace kernamp {

namespace {

constexpr int kGrid[4] = {8, 16, 16, 16};   // design pixel grid (em size) of each font
stbtt_fontinfo g_fonts[4];
bool g_fontInit = false, g_fontOk = false;

bool fontsReady() {
  if (!g_fontInit) {
    g_fontInit = true;
    g_fontOk = true;
    for (int i = 0; i < 4; ++i)
      g_fontOk = g_fontOk && stbtt_InitFont(&g_fonts[i], kLcdFonts[i], stbtt_GetFontOffsetForIndex(kLcdFonts[i], 0)) != 0;
  }
  return g_fontOk;
}

// UTF-8 -> code points (invalid bytes become '?')
std::vector<int> decode(const std::string& s) {
  std::vector<int> out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = (unsigned char)s[i];
    int cp = '?', n = 1;
    if (c < 0x80) cp = c;
    else if ((c >> 5) == 6 && i + 1 < s.size()) { cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F); n = 2; }
    else if ((c >> 4) == 14 && i + 2 < s.size()) { cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F); n = 3; }
    else if ((c >> 3) == 30 && i + 3 < s.size()) { n = 4; }
    out.push_back(cp);
    i += (size_t)n;
  }
  return out;
}

int advance(const stbtt_fontinfo& f, float sc, int cp, int next, int space = -1) {
  if (cp == ' ' && space >= 0) return space;
  int adv, lsb;
  stbtt_GetCodepointHMetrics(&f, cp, &adv, &lsb);
  float a = adv * sc;
  if (next) a += stbtt_GetCodepointKernAdvance(&f, cp, next) * sc;
  return (int)(a + 0.5f);   // pixel fonts advance in whole pixels
}

// small tab icons (one LCD pixel per character): the rig filter (an eye), the sort order (arrows), a check box
const char* const kEye[] = {"..#####..", ".#.....#.", "#...#...#", ".#.....#.", "..#####..", nullptr};
const char* const kSort[] = {".#.....", "###....", ".#...#.", ".#...#.", ".#...#.", "....###", ".....#.", nullptr};
const char* const kBox[] = {"#######", "#.....#", "#.....#", "#.....#", "#.....#", "#.....#", "#######", nullptr};
const char* const kTick[] = {"#######", "#....##", "#...###", "#.#.#.#", "#.###.#", "#..#..#", "#######", nullptr};
const char* const* const kIcons[] = {nullptr, kEye, kSort, kBox, kTick};   // LcdState::softIcon

}  // namespace

LcdRaster::LcdRaster() : m_px((size_t)kW * kH, 0) { m_fontOk = fontsReady(); }

void LcdRaster::clear() { std::fill(m_px.begin(), m_px.end(), 0); }

void LcdRaster::fill(int x, int y, int w, int h, uint8_t level) {
  for (int yy = std::max(0, y); yy < std::min(kH, y + h); ++yy)
    for (int xx = std::max(0, x); xx < std::min(kW, x + w); ++xx) m_px[(size_t)yy * kW + xx] = level;
}

void LcdRaster::frame(int x, int y, int w, int h, uint8_t level) {
  fill(x, y, w, 1, level);
  fill(x, y + h - 1, w, 1, level);
  fill(x, y, 1, h, level);
  fill(x + w - 1, y, 1, h, level);
}

void LcdRaster::hline(int x, int y, int w, uint8_t level) { fill(x, y, w, 1, level); }

int LcdRaster::textWidth(const std::string& utf8, Font f, int scale, int space) const {
  if (!m_fontOk) return 0;
  const stbtt_fontinfo& F = g_fonts[f];
  const float sc = stbtt_ScaleForMappingEmToPixels(&F, (float)kGrid[f]);
  const auto cps = decode(utf8);
  int w = 0;
  for (size_t i = 0; i < cps.size(); ++i) w += advance(F, sc, cps[i], i + 1 < cps.size() ? cps[i + 1] : 0, space);
  return w * scale;
}

void LcdRaster::fitText(const std::string& utf8, int x, int baseline, int w, Align a, uint8_t level) {
  text(utf8, x, baseline, w, Narrow, 1, a, level);
}

void LcdRaster::text(const std::string& full, int x, int baseline, int w, Font f, int scale, Align a, uint8_t level, int space) {
  if (!m_fontOk || full.empty()) return;
  const stbtt_fontinfo& F = g_fonts[f];
  const float sc = stbtt_ScaleForMappingEmToPixels(&F, (float)kGrid[f]);
  // A text too long for its place stays still and is cut short with ".." (owner's request 2026-12-12: no scrolling
  // marquee, no squeezed letters; before, it ran as an endless loop).
  std::string utf8 = full;
  if (w > 0 && textWidth(utf8, f, scale, space) > w) {
    while (utf8.size() > 1) {
      utf8.pop_back();
      while (!utf8.empty() && ((unsigned char)utf8.back() & 0xC0) == 0x80) utf8.pop_back();   // whole UTF-8 characters
      if (textWidth(utf8 + "..", f, scale, space) <= w) break;
    }
    utf8 += "..";
  }
  const int tw = textWidth(utf8, f, scale, space);
  const int pen = a == Left ? x : a == Centre ? x + (w - tw) / 2 : x + w - tw;
  const int period = 0;
  const auto cps = decode(utf8);
  std::vector<unsigned char> g;
  // one copy of the text at `start`; a looping marquee draws two (the second follows after the gap)
  auto draw = [&](int start) {
    int p = start;
    for (size_t i = 0; i < cps.size(); ++i) {
      int x0, y0, x1, y1;
      stbtt_GetCodepointBitmapBox(&F, cps[i], sc, sc, &x0, &y0, &x1, &y1);
      const int gw = x1 - x0, gh = y1 - y0;
      if (gw > 0 && gh > 0 && p + x1 * scale >= x && p + x0 * scale < x + w) {   // skip glyphs outside the clip
        g.assign((size_t)gw * gh, 0);
        stbtt_MakeCodepointBitmap(&F, g.data(), gw, gh, gw, sc, sc, cps[i]);
        // at its design grid a pixel font covers whole pixels: on/off; `scale` repeats each pixel
        for (int yy = 0; yy < gh; ++yy)
          for (int xx = 0; xx < gw; ++xx) {
            if (g[(size_t)yy * gw + xx] < 128) continue;
            for (int sy = 0; sy < scale; ++sy)
              for (int sx = 0; sx < scale; ++sx) {
                const int X = p + (x0 + xx) * scale + sx, Y = baseline + (y0 + yy) * scale + sy;
                if (X < x || X >= x + w || X < 0 || X >= kW || Y < 0 || Y >= kH) continue;
                m_px[(size_t)Y * kW + X] = level;
              }
          }
      }
      p += advance(F, sc, cps[i], i + 1 < cps.size() ? cps[i + 1] : 0, space) * scale;
    }
  };
  draw(pen);
  if (period > 0) draw(pen + period);
}

void LcdRaster::render(const LcdState& L) {
  m_scrolling = false;
  const uint32_t rev = m_rev;
  const std::vector<uint8_t> before = m_px;
  renderPage(L);
  // a soft knob of an edit page turning: "Label value [stored]" and a bar in the box right of the name box (device look)
  if (L.popup && L.popupBar >= 0 && !L.home && !L.dialog && !L.noFirmware && (L.mode == 2 || L.mode == 3)) {
    const int x = 159, y = 33, w = 254;
    fill(x + 1, y + 1, w - 2, 28, 0);
    const std::string t = L.popupLabel + " " + L.popupValue, was = " [" + L.popupOrig + "]";
    text(!L.popupOrig.empty() && textWidth(t + was, Bold, 1) <= w - 8 ? t + was : t, x + 4, y + 13, w - 8, Bold, 1, Centre, 3);
    const int bx = x + 8, bw = w - 16, by = y + 18;
    frame(bx, by, bw, 8, 3);
    const bool bi = !L.popupValue.empty() && (L.popupValue[0] == '+' || L.popupValue[0] == '-');   // signed value: bar from the middle
    const int p = (int)std::lround(std::max(0.f, std::min(1.f, L.popupBar)) * (bw - 4));
    if (bi) { const int c = (bw - 4) / 2; fill(bx + 2 + std::min(c, p), by + 2, std::abs(p - c), 4, 3); }
    else fill(bx + 2, by + 2, p, 4, 3);
    if (m_rev == rev && before != m_px) ++m_rev;
    return;
  }
  // the value of the knob being turned: a framed box over the middle rows (soft-button tabs stay visible)
  if (L.popup && !L.dialog && !L.noFirmware && (L.mode == 2 || L.mode == 3)) {
    const uint8_t ink = 3, faint = 1, off = 0;
    const int x = 3, y = 17, w = kW - 6, h = 62;   // where a dialog goes: covers the page between tabs and knob labels
    fill(0, y - 1, kW, h + 2, off);
    frame(x, y, w, h, ink);
    frame(x + 1, y + 1, w - 2, h - 2, faint);
    text(L.popupLabel, x + 4, y + 20, w - 8, Bold, 1, Centre, ink);
    text(L.popupValue, x + 4, y + 50, w - 8, Normal, 2, Centre, ink);
    if (m_rev == rev && before != m_px) ++m_rev;
  }
}

void LcdRaster::renderPage(const LcdState& L) {
  std::vector<uint8_t> before = m_px;
  clear();
  const uint8_t ink = 3, grey = 2, faint = 1, off = 0;
  // greedy word wrap for the longer texts (a text is cut short, never scrolled)
  auto wrap = [&](const std::string& t, int w, Font f) {
    std::vector<std::string> lines;
    std::string line, word;
    auto put = [&]() {
      if (word.empty()) return;
      const std::string cand = line.empty() ? word : line + " " + word;
      if (!line.empty() && textWidth(cand, f, 1) > w) { lines.push_back(line); line = word; }
      else line = cand;
      word.clear();
    };
    for (char c : t) { if (c == ' ') put(); else word += c; }
    put();
    if (!line.empty()) lines.push_back(line);
    return lines;
  };
  auto drawChain = [&]() {
  // row 1: the signal chain A B C D | amp | X MOD DLY REV, boxes joined by short dashes; on an MK 2 closer together, with two
  // small ones for the fixed effects before A and after MOD (positions from its page builder)
  const int wSlot = L.fixedFx ? 32 : 30, gap = L.fixedFx ? 1 : 7, wAmp = L.fixedFx ? 107 : kW - 8 * wSlot - 10 * gap, y = 17, h = 13;
  int x = L.fixedFx ? 21 : 0;
  for (int i = 0; L.fixedFx && i < 2; ++i) {
    const int fx = i ? 329 : 4;
    const bool on = !L.fixedOn[(size_t)i].empty() && !L.morphPage;
    if (on) fill(fx, y, 17, h, ink);
    else frame(fx, y, 17, h, faint);
    if (on) fitText("Fx", fx + 1, y + 10, 15, Centre, off);
  }
  for (int i = 0; i <= 9; ++i) {
    if (!L.fixedFx) hline(x + 2, y + h / 2, 3, grey);   // dash before each box and after the last
    x += gap;
    if (i == 9) break;
    if (L.fixedFx && i == 7) x = 347;
    const int w = i == 4 ? wAmp : wSlot;
    const std::string& tag = L.chainTag[(size_t)i];
    if (L.morphPage) {   // RIG's Morph page: filled = has Morph values
      const bool m = L.chainMorph[(size_t)i];
      if (m) fill(x, y, w, h, ink);
      else frame(x, y, w, h, grey);
      fitText(tag, x + 1, y + 10, w - 2, Centre, m ? off : grey);
    } else if (i == 4) {   // the amplifier: an outlined box with the amp's name
      frame(x, y, w, h, grey);
      fitText(tag, x + 2, y + 10, w - 4, Centre, L.chainOn[(size_t)i] ? ink : grey);
    } else if (L.chainOn[(size_t)i]) {
      fill(x, y, w, h, ink);
      fitText(tag, x + 1, y + 10, w - 2, Centre, off);
    } else if (L.chainEmpty[(size_t)i]) {
      fill(x, y, w, h, grey);
      frame(x + 1, y + 1, w - 2, h - 2, faint);
      fitText(tag, x + 1, y + 10, w - 2, Centre, ink);
    } else {        // an effect that is switched off
      frame(x, y, w, h, grey);
      fitText(tag, x + 1, y + 10, w - 2, Centre, grey);
    }
    if (L.chainLocked[(size_t)i]) {   // locked: a small notch in the box's top-right corner
      const uint8_t c = L.chainOn[(size_t)i] && i != 4 ? off : ink;
      for (int k = 0; k < 4; ++k) fill(x + w - 4 + k, y + k, 4 - k, 1, c);
    }
    x += w;
  }
  };
  // a list: a dark bar with its title, one row, and the windows of the BROWSE and TYPE knobs, laid out like the device's
  // (quick start 2025 p. 7, main manual 14.2 p. 25)
  auto bar = [&](int x, int y, int w, const std::string& t) {
    fill(x, y, w, 12, ink);
    fitText(t, x + 2, y + 10, w - 4, Centre, off);
  };
  auto fits = [&](const ListView::Row& r, int w) { return textWidth(r.text, Bold, 1) <= w - (r.factory ? 13 : 4); };
  auto row = [&](const ListView::Row& r, int x, int y, int w, int h, bool sel, bool bold) {
    if (sel) fill(x, y, w, h, ink);
    else if (r.heading) fill(x, y, w, h, faint);
    const uint8_t c = sel ? off : ink;
    const int base = y + h - 3;
    int tx = x + 3;
    if (r.factory) {   // it came with the firmware: a small icon
      for (int k = 0; k < 5; ++k) hline(tx + std::abs(2 - k), base - 7 + k, 5 - 2 * std::abs(2 - k), c);
      tx += 9;
    }
    const int tw = x + w - 1 - tx;
    if (bold) text(r.text, tx, base, tw, Bold, 1, Left, c);
    else fitText(r.text, tx, base, tw, Left, c);
  };
  auto drawWindow = [&]() {
    const ListView& v = L.list;
    if (v.kind == ListView::Columns) {
      static const int kX[3] = {3, 106, 249}, kColW[3] = {100, 140, 164};
      static const char* const kHead[3] = {"Category", "Type", "Preset"};
      for (int c = 0; c < 3; ++c) {
        const int x = kX[c], w = kColW[c];
        frame(x, 18, w, 75, ink);
        bar(x, 18, w, kHead[c]);
        for (int i = 0; i < (int)v.rows[(size_t)c].size(); ++i) {
          const ListView::Row& r = v.rows[(size_t)c][(size_t)i];
          row(r, x + 1, 31 + 15 * i, w - 2, 15, i == v.sel, fits(r, w - 2));
          for (int k = 0; i == v.sel && c < 2 && k < 7; ++k) {   // the first two point at what they hold
            fill(x + w - 8 + k, 31 + 15 * i, 1, k, off);
            fill(x + w - 8 + k, 46 + 15 * i - k, 1, k, off);
          }
        }
      }
      return;
    }
    const int lw = v.info.empty() ? kW - 6 : 292;
    frame(3, 18, lw, 75, ink);
    fill(3, 18, lw, 12, ink);
    fitText(v.title, 7, 28, lw - 90, Left, off);
    fitText(v.count, 3 + lw - 84, 28, 80, Right, off);
    const int cw = lw / 2;
    if (v.rows[0].empty()) text("no items", 3, 62, lw, Bold, 1, Centre, grey);
    else fill(3 + cw, 30, 1, 62, grey);
    bool bold = true;   // the names on one page look alike
    for (const auto& r : v.rows[0]) bold = bold && fits(r, cw - 2);
    for (int i = 0; i < (int)v.rows[0].size(); ++i) row(v.rows[0][(size_t)i], (i < 4 ? 4 : 4 + cw), 31 + 15 * (i % 4), cw - 2, 15, i == v.sel, bold);
    if (v.info.empty()) return;
    frame(299, 18, kW - 302, 75, grey);
    for (int i = 0; i < (int)v.info.size(); ++i) {
      const ListView::Row& r = v.info[(size_t)i];
      if (r.heading) fill(299, 18 + 10 * i, kW - 302, 11, grey);
      fitText(r.text, 302, 27 + 10 * i, kW - 308, Left, r.heading ? off : ink);
    }
  };
  if (L.noFirmware || (!L.message.empty() && L.home)) {
    const auto lines = wrap(L.noFirmware ? std::string("Load your unpacked firmware to see the panel") : L.message, kW - 8, Normal);
    const int n = (int)std::min<size_t>(lines.size(), 4), y0 = 54 - 6 * (n - 1);
    for (int k = 0; k < n; ++k) text(lines[(size_t)k], 4, y0 + 12 * k, kW - 8, Normal, 1, Centre, ink);
    if (L.noFirmware) { if (before != m_px) ++m_rev; return; }
  }
  if (L.mode == 0) { if (before != m_px) ++m_rev; return; }   // off: screen dark
  if (L.mode == 1) {
    // The device's tuner screen (laid out from photos of it, 2026-12-13). Row 0: soft-button tabs 1 "Mute Signal",
    // 3 "Show # Sharp" and 4 "Tuner@Volume 0" (a check box; the tab is dark while on), 2 the display style. Left: a dark box with TUNER, the
    // note and its octave, under it the Reference Pitch ("A= <440.0>", knob 1). Right: one of two displays, switched by
    // soft key 2 (L.tunerBubble; bricks or the hatched tube with the bubble). The error in cents (+ 2) under it.
    auto checkTab = [&](int i, const char* label, bool on) {
      const int x = 104 * i + 4, w = 96;
      if (on) fill(x, 1, w, 13, ink);
      else { frame(x, 1, w, 13, faint); hline(x, 13, w, ink); fill(x, 8, 1, 6, ink); fill(x + w - 1, 8, 1, 6, ink); }
      const uint8_t fg = on ? off : ink;
      frame(x + 3, 4, 7, 7, fg);
      if (on) { fill(x + 5, 7, 1, 2, fg); fill(x + 6, 8, 1, 2, fg); fill(x + 7, 6, 1, 3, fg); fill(x + 8, 5, 1, 2, fg); }
      fitText(label, x + 13, 11, w - 15, Centre, fg);
    };
    checkTab(0, "Mute Signal", L.tunerMute);
    {
      // the display style (soft key 2): filled tab (photo 2) while selected, open tab (photo 1) after the next press
      const int x = 104 + 4, w = 96;
      if (L.tunerBubble) fill(x, 1, w, 13, ink);
      else { frame(x, 1, w, 13, faint); hline(x, 13, w, ink); fill(x, 8, 1, 6, ink); fill(x + w - 1, 8, 1, 6, ink); }
      fitText("Bubble Tuner", x + 2, 11, w - 4, Centre, L.tunerBubble ? off : ink);
    }
    checkTab(2, "Show # Sharp", L.softButtonOn[2]);
    checkTab(3, "Tuner@Volume 0", L.tunerAtVolume0);

    const int lx = 12, ly = 20, lw = 106, lh = 42;   // left box
    fill(lx, ly, lw, lh, ink);
    text("TUNER", lx + 4, ly + 12, 48, Normal, 1, Left, off);
    if (L.tunerValid) {
      const int nw = textWidth(L.tunerNote, Bold, 2);
      const int nx = lx + (lw - nw - 14) / 2;
      text(L.tunerNote, nx, ly + 36, nw + 2, Bold, 2, Left, off);
      text(std::to_string(L.tunerOctave), nx + nw + 3, ly + 20, 14, Normal, 1, Left, off);
    } else {
      text("- -", lx, ly + 34, lw, Bold, 1, Centre, grey);
    }
    fitText("A= <" + L.tunerRef + ">", lx, ly + 49, lw, Centre, ink);
    fitText("Reference Pitch", lx + 2, ly + 61, lw, Left, ink);

    const int rx = 124, ry = 20, rw = 281, rh = 42;   // right panel
    fill(rx, ry, rw, rh, grey);
    const int px0 = rx + 3, px1 = rx + rw - 3;        // inner span of the display
    if (!L.tunerBubble) {
      // style 1 (photo 1): two rows of bricks drifting with the error (the top row runs left when flat, right when sharp, like a strobe disc)
      if (L.tunerValid) {
        const int P = 59, top = ry + 5, bh = 15;
        const int off1 = (int)std::lround(-L.tunerPhase * P), off2 = (int)std::lround(L.tunerPhase * P);
        for (int x = px0; x < px1; ++x) {
          const int t = ((x - px0 + off1) % P + P) % P, b = ((x - px0 + off2) % (P / 2) + P / 2) % (P / 2);
          if (t < P / 2) fill(x, top, 1, bh, off);
          if (b < P / 4) fill(x, top + bh + 2, 1, bh, off);
        }
      }
    } else {
      // style 2 (photo 2, a strobe look): a white tube with diagonal hatching left and right of a middle cell; the
      // hatching runs with the error, the bubble sits in the middle cell when in tune and slides out of it otherwise
      const int ty = ry + 7, th = 28, cw = 52, c0 = rx + rw / 2 - cw / 2, c1 = c0 + cw;
      const int sh = (int)std::lround(L.tunerPhase * 32) % 8;
      fill(px0, ty, px1 - px0, th, off);
      for (int y = ty; y < ty + th; ++y)
        for (int x = px0; x < px1; ++x) {
          const bool mid = x >= c0 && x < c1;
          if ((((x - y + (mid ? 0 : sh)) % 8) + 8) % 8 < 3) fill(x, y, 1, 1, mid ? grey : faint);
        }
      fill(c0, ty, 1, th, ink); fill(c1 - 1, ty, 1, th, ink);
      frame(px0, ty - 1, px1 - px0, th + 2, ink);
      if (L.tunerValid) {
        const int bw = 40, bh2 = th - 6, by = ty + 3;
        const float k = std::max(-1.f, std::min(1.f, L.tunerCents / 50.f));
        const int bx = std::fabs(L.tunerCents) < 1.0f ? rx + rw / 2 - bw / 2 : (int)std::lround(rx + rw / 2 - bw / 2 + k * ((px1 - px0) / 2 - bw / 2 - 4));
        for (int y = 0; y < bh2; ++y)   // an ellipse: filled white, outlined dark
          for (int x = 0; x < bw; ++x) {
            const double dx = (x + 0.5 - bw / 2.0) / (bw / 2.0), dy = (y + 0.5 - bh2 / 2.0) / (bh2 / 2.0), r = dx * dx + dy * dy;
            if (r <= 1.0) fill(bx + x, by + y, 1, 1, r > 0.78 ? ink : (y < bh2 / 2 - 3 && r > 0.35 ? faint : off));
          }
      }
    }
    if (L.tunerValid) {
      char ct[16];
      const int c = (int)std::lround(L.tunerCents);
      std::snprintf(ct, sizeof ct, "%c %d", c < 0 ? '-' : '+', std::abs(c));
      if (L.tunerStrobe) std::snprintf(ct, sizeof ct, "%+.2f", L.tunerCents);
      text(ct, rx, ry + 54, rw, Bold, 1, Centre, ink);
    }
    if (before != m_px) ++m_rev;
    return;
  }
  if ((L.mode == 4 && !L.profiling) || (L.mode == 3 && !L.perfValid)) {
    text(L.message, 4, 54, kW - 8, Normal, 1, Centre, ink);
    if (before != m_px) ++m_rev;
    return;
  }
  // Layout and grey levels follow the device's screen: a light screen, dark ink, framed boxes.
  // row 0: four soft-button tabs, one per soft button (104 px pitch) -- a thin frame closed by a dark
  // bracket at the bottom; an active tab is filled
  for (int i = 0; i < 4; ++i) {
    if (L.softButton[(size_t)i].empty()) continue;
    const int x = 104 * i + 4, w = 96;
    const bool on = L.softButtonOn[(size_t)i];
    if (on) {
      fill(x, 1, w, 13, ink);
    } else {
      frame(x, 1, w, 13, faint);
      hline(x, 13, w, ink);
      fill(x, 8, 1, 6, ink);
      fill(x + w - 1, 8, 1, 6, ink);
    }
    const uint8_t fg = on ? off : ink;
    int tx = x + 2;
    if (const char* const* icon = kIcons[L.softIcon[(size_t)i]]) {
      for (int r = 0; icon[r]; ++r)
        for (int c = 0; icon[r][c]; ++c)
          if (icon[r][c] == '#') fill(x + 3 + c, 4 + r, 1, 1, fg);
      tx = x + 13;
    }
    fitText(L.softButton[(size_t)i], tx, 11, x + w - 1 - tx, Centre, fg);
  }
  const bool window = L.list.kind == ListView::Names || L.list.kind == ListView::Columns;   // over the whole page
  if (L.mode == 3 && L.home && !L.dialog && !window) {
    // performance, laid out like the device's screen: the five slots as boxes joined by dashes (the active one
    // filled, with its slot name), the MIDI program / bank box, the performance's number and name, the active rig's
    // name in a dark bar, and the four soft-knob names underneath
    const int sw = 74, sgap = 10, sy = 16, sh = 13;
    auto still = [&](const std::string& t, int x, int y, int w, Align a, Font f, uint8_t c) { text(t, x, y, w, f, 1, a, c); };
    for (int i = 0; i < 5; ++i) {
      const int x = 3 + i * (sw + sgap);
      const bool on = L.perfActive == i, empty = L.perfSlotEmpty[(size_t)i], used = L.perfSlotOn[(size_t)i];   // not used: grey
      if (i) hline(x - sgap + 2, sy + sh / 2, sgap - 4, grey);   // dash between two boxes
      if (on) fill(x, sy, sw, sh, used ? ink : grey);
      else frame(x, sy, sw, sh, empty || !used ? faint : grey);
      if (!empty) still(L.perfSlot[(size_t)i], x + 2, sy + 10, sw - 4, Centre, Narrow, on ? off : used ? ink : faint);
    }
    // MIDI address of the active slot: the slots counted in order, 128 programs to a bank (performance 125 slot 5 =
    // bank 5, program 113 -- the device shows them from 1)
    const int at = L.perfNumber > 0 ? (L.perfNumber - 1) * 5 + std::max(0, L.perfActive) : 0;
    const int prg = L.perfNumber > 0 ? at % 128 + 1 : 0, bank = L.perfNumber > 0 ? at / 128 + 1 : 0;
    fill(3, 30, 88, 38, ink);
    fitText("MIDI Prg #", 6, 45, 60, Left, off);
    text(std::to_string(prg), 60, 45, 28, Bold, 1, Right, off);
    fitText("MIDI Bank #", 6, 61, 66, Left, off);
    text(std::to_string(bank), 60, 61, 28, Bold, 1, Right, off);
    // number | name, and the rig's name in a dark bar under them
    frame(95, 30, 318, 38, faint);
    text(std::to_string(L.perfNumber), 97, 50, 47, Normal, 2, Centre, ink);
    fill(145, 33, 1, 18, grey);
    if (textWidth(L.perfName, Normal, 2) <= 230) text(L.perfName, 148, 50, 230, Normal, 2, Centre, ink);
    else still(L.perfName, 148, 47, 230, Centre, Bold, ink);
    text(L.symbols + (L.edited ? "E" : ""), 380, 42, 30, Bold, 1, Right, ink);   // E: the rig has changes not stored yet
    fill(95, 54, 318, 14, ink);
    still(L.perfActive < 0 || L.title.empty() ? std::string("-") : L.title, 98, 65, 312, Centre, Narrow, off);
    hline(0, 70, kW, faint);
    for (int i = 0; i < 4; ++i) still(L.knobLabel[(size_t)i], 104 * i, 87, 104, Centre, Bold, ink);
    if (before != m_px) ++m_rev;
    return;
  }
  if (L.dialog) {
    // a question or notice: framed box with the title, the text under it
    frame(3, 17, kW - 6, 62, ink);
    frame(4, 18, kW - 8, 60, faint);
    text(L.dialogTitle, 8, 44, kW - 16, Normal, 2, Centre, ink);
    const auto lines = wrap(L.dialogText, kW - 16, Bold);
    const int n = (int)std::min<size_t>(lines.size(), 2), y0 = n > 1 ? 61 : 66;
    for (int k = 0; k < n; ++k) text(lines[(size_t)k], 8, y0 + 11 * k, kW - 16, Bold, 1, Centre, ink);
  } else if (window) {
    drawWindow();
  } else if (L.profiling) {
    // PROFILER: state in a framed box (side note at its right end), then the explanation / result text,
    // word-wrapped onto the rest of the screen
    frame(3, 17, kW - 6, 30, faint);
    fill(3, 45, kW - 6, 2, ink);
    const int infoW = L.profInfo.empty() ? 0 : std::min(160, textWidth(L.profInfo, Bold, 1) + 8);
    text(L.profTitle, 8, 40, kW - 16 - infoW, Normal, 2, Left, ink);
    if (infoW) text(L.profInfo, kW - 8 - infoW, 36, infoW, Bold, 1, Right, grey);
    std::vector<std::string> lines;
    {
      std::string para;
      auto flush = [&](const std::string& p) {   // greedy word wrap of one paragraph
        std::string line, word;
        auto put = [&]() {
          if (word.empty()) return;
          const std::string t = line.empty() ? word : line + " " + word;
          if (!line.empty() && textWidth(t, Bold, 1) > kW - 12) { lines.push_back(line); line = word; }
          else line = t;
          word.clear();
        };
        for (char c : p) { if (c == ' ') put(); else word += c; }
        put();
        if (!line.empty()) lines.push_back(line);
      };
      for (char c : L.profText) { if (c == '\r' || c == '\n') { flush(para); para.clear(); } else para += c; }
      flush(para);
    }
    for (size_t k = 0; k < lines.size() && k < 4; ++k) text(lines[k], 6, 60 + 11 * (int)k, kW - 12, Bold, 1, Centre, ink);
  } else if (L.home) {
    drawChain();
    // rig name, centred in a framed box with a heavy rule underneath; author / date box beside it
    frame(3, 33, 295, 31, faint);
    fill(3, 62, 295, 2, ink);
    text(L.title, 5, 56, 291, Normal, 2, Centre, ink);
    text(L.symbols + (L.edited ? "E" : ""), 266, 44, 30, Bold, 1, Right, ink);   // E: changed since loaded / stored
    if (!L.info1.empty() || !L.info2.empty()) {
      fill(302, 33, kW - 304, 31, ink);
      text(L.info1, 305, 46, kW - 309, Bold, 1, Left, off);
      const Font f2 = textWidth(L.info2, Normal, 1) <= kW - 309 ? Normal : Small;
      text(L.info2, 305, 59, kW - 309, f2, 1, Left, off);
    }
    hline(0, 68, kW, faint);
    for (int i = 0; i < 4; ++i) text(L.knobLabel[(size_t)i], 104 * i, 87, 104, Bold, 1, Centre, ink);
    if (L.list.kind == ListView::Box) {   // Views / Sorting: a box under its soft key, over the page
      const auto& rows = L.list.rows[0];
      const int x = 104 * L.list.key + 3, w = 104, h = 14 + 13 * (int)rows.size();
      fill(x - 1, 1, w + 2, h + 2, off);
      frame(x, 2, w, h, ink);
      bar(x, 2, w, L.list.title);
      for (int i = 0; i < (int)rows.size(); ++i) row(rows[(size_t)i], x + 1, 14 + 13 * i, w - 2, 13, i == L.list.sel, false);
    }
  } else {
    // edit page (as on the device): the signal chain with the open slot marked, the slot name small over the
    // effect name in a dark box, page n/m and the padlock in the box beside it, then per knob its value (small)
    // over its label
    // name box 148 px wide, as photographed (Output pages): small section name and "[Page n/m]" over the bold page name;
    // the box on its right (254 px) is empty / holds the padlock, and shows the value of a soft knob while it turns
    if (!L.plain) drawChain();
    fill(4, 33, 148, 30, ink);
    const std::string tag = L.subtitle.empty() ? std::string() : "[Page " + L.subtitle + "]";
    std::string sec = L.slotName;   // "OUTPUT Section" gives way to "OUTPUT" when it would run into the page tag
    if (textWidth(sec, Small, 1) + textWidth(tag, Small, 1) + 4 > 140 && sec.size() > 8 && sec.compare(sec.size() - 8, 8, " Section") == 0) sec.erase(sec.size() - 8);
    text(sec, 8, 44, 140 - textWidth(tag, Small, 1) - 2, Small, 1, Left, off);
    if (!tag.empty()) text(tag, 8, 44, 140, Small, 1, Right, off);
    text(L.title, 8, 58, 140, Bold, 1, Left, off);
    frame(159, 33, 254, 30, ink);
    text(L.note, 165, 51, 228, Normal, 1, Left, ink);
    if (L.locked) {   // padlock: shackle + body
      const int lx = 396, ly = 37;
      frame(lx + 1, ly, 5, 5, ink);
      fill(lx, ly + 4, 7, 6, ink);
      fill(lx + 3, ly + 6, 1, 2, off);
    }
    for (int i = 0; i < 4; ++i) {
      const bool m = L.knobMorph[(size_t)i];
      text(L.knobValue[(size_t)i], 104 * i + 1, 80, m ? 90 : 102, Small, 1, Centre, grey);
      if (m) text("M", 104 * i + 91, 80, 12, Small, 1, Right, ink);
      text(L.knobLabel[(size_t)i], 104 * i + 1, 92, 102, Bold, 1, Centre, ink);
    }
  }
  if (before != m_px) ++m_rev;
}

}  // namespace kernamp
