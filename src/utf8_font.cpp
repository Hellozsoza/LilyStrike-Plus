#include "utf8_font.h"
#include "utf8_font_data.h"
#include <vector>

namespace utf8font {

namespace {

struct Token {
    bool isNewline;
    bool isEmoji;
    uint32_t cp;       // Unicode codepoint (if !isEmoji && !isNewline)
    uint16_t emojiIdx; // Index into EMOJI_TABLE (if isEmoji)
};

static uint32_t nextCodepoint(const uint8_t* s, size_t len, size_t& i) {
    if (i >= len) return 0;
    uint8_t c0 = s[i++];
    if (c0 < 0x80) return c0;
    if ((c0 & 0xE0) == 0xC0 && i < len) {
        uint8_t c1 = s[i++];
        return ((uint32_t)(c0 & 0x1F) << 6) | (c1 & 0x3F);
    }
    if ((c0 & 0xF0) == 0xE0 && i + 1 < len) {
        uint8_t c1 = s[i++];
        uint8_t c2 = s[i++];
        return ((uint32_t)(c0 & 0x0F) << 12) |
               ((uint32_t)(c1 & 0x3F) << 6)  |
               (c2 & 0x3F);
    }
    if ((c0 & 0xF8) == 0xF0 && i + 2 < len) {
        uint8_t c1 = s[i++];
        uint8_t c2 = s[i++];
        uint8_t c3 = s[i++];
        return ((uint32_t)(c0 & 0x07) << 18) |
               ((uint32_t)(c1 & 0x3F) << 12) |
               ((uint32_t)(c2 & 0x3F) << 6)  |
               (c3 & 0x3F);
    }
    return 0xFFFD;
}

static int findEmoji(uint64_t key) {
    int lo = 0, hi = (int)EMOJI_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint64_t k = EMOJI_TABLE[mid].key;
        if (k == key) return mid;
        if (k < key) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

static const Utf8Glyph* findGlyph(const Utf8Font& f, uint32_t cp) {
    int lo = 0, hi = (int)f.count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint32_t k = f.glyphs[mid].cp;
        if (k == cp) return &f.glyphs[mid];
        if (k < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return nullptr;
}

static bool isRegionalIndicator(uint32_t cp) {
    return cp >= 0x1F1E6 && cp <= 0x1F1FF;
}

static bool isIgnorableEmojiMod(uint32_t cp) {
    return cp == 0xFE0F || cp == 0xFE0E || cp == 0x200D ||
           (cp >= 0x1F3FB && cp <= 0x1F3FF);
}

static std::vector<Token> tokenize(const String& text) {
    std::vector<Token> out;
    const uint8_t* raw = (const uint8_t*)text.c_str();
    const size_t len = text.length();
    size_t i = 0;

    while (i < len) {
        uint32_t cp = nextCodepoint(raw, len, i);
        if (cp == '\r') continue;
        if (cp == '\n') {
            out.push_back(Token{true, false, '\n', 0});
            continue;
        }
        if (isIgnorableEmojiMod(cp)) continue;

        // Check 2-codepoint Regional Indicator flag (e.g., 🇭🇺)
        if (isRegionalIndicator(cp) && i < len) {
            size_t save = i;
            uint32_t cp2 = nextCodepoint(raw, len, i);
            if (isRegionalIndicator(cp2)) {
                uint64_t key = ((uint64_t)cp << 32) | cp2;
                int ei = findEmoji(key);
                if (ei >= 0) {
                    out.push_back(Token{false, true, 0, (uint16_t)ei});
                    continue;
                }
            }
            i = save;
        }

        // Check single-codepoint emoji
        int ei = findEmoji((uint64_t)cp);
        if (ei >= 0) {
            out.push_back(Token{false, true, 0, (uint16_t)ei});
            // Consume trailing variation selectors / skin-tone modifiers
            while (i < len) {
                size_t save = i;
                uint32_t nxt = nextCodepoint(raw, len, i);
                if (nxt == 0xFE0F || nxt == 0xFE0E ||
                    (nxt >= 0x1F3FB && nxt <= 0x1F3FF)) {
                    continue;
                }
                i = save;
                break;
            }
            continue;
        }

        out.push_back(Token{false, false, cp, 0});
    }
    return out;
}

static uint16_t blend565(uint16_t bg, uint16_t fg, uint8_t alpha3) {
    if (alpha3 == 0) return bg;
    if (alpha3 >= 3) return fg;
    uint32_t br = (bg >> 11) & 0x1F, bgc = (bg >> 5) & 0x3F, bb = bg & 0x1F;
    uint32_t fr = (fg >> 11) & 0x1F, fgc = (fg >> 5) & 0x3F, fb = fg & 0x1F;
    uint32_t inv = 3 - alpha3;
    uint32_t r = (br * inv + fr * alpha3 + 1) / 3;
    uint32_t g = (bgc * inv + fgc * alpha3 + 1) / 3;
    uint32_t b = (bb * inv + fb * alpha3 + 1) / 3;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static int tokenAdvance(const Token& tk, const Utf8Font& f, int scale) {
    if (tk.isNewline) return 0;
    if (tk.isEmoji) return f.pxSize * scale + 2;
    const Utf8Glyph* g = findGlyph(f, tk.cp);
    if (!g) g = findGlyph(f, 0xFFFD);
    if (!g) g = findGlyph(f, '?');
    return g ? (int)g->adv * scale : (f.pxSize * scale) / 2;
}

struct Line {
    std::vector<Token> tokens;
    int pxWidth = 0;
};

static std::vector<Line> wrapTokens(const std::vector<Token>& toks,
                                    const Utf8Font& f, int scale, int maxW) {
    std::vector<Line> lines;
    Line cur;

    auto pushLine = [&]() {
        // Trim trailing spaces
        while (!cur.tokens.empty() && !cur.tokens.back().isEmoji && cur.tokens.back().cp == ' ') {
            cur.pxWidth -= tokenAdvance(cur.tokens.back(), f, scale);
            cur.tokens.pop_back();
        }
        lines.push_back(std::move(cur));
        cur = Line{};
    };

    size_t i = 0;
    const size_t n = toks.size();
    while (i < n) {
        if (toks[i].isNewline) {
            pushLine();
            i++;
            continue;
        }
        // Skip leading spaces on a wrapped line
        if (cur.tokens.empty() && !toks[i].isEmoji && toks[i].cp == ' ') {
            i++;
            continue;
        }

        // Gather next word (contiguous non-space, non-newline tokens;
        // emojis can also break individually if needed)
        size_t wStart = i;
        int wPx = 0;
        if (!toks[i].isEmoji && toks[i].cp == ' ') {
            wPx = tokenAdvance(toks[i], f, scale);
            i++;
        } else {
            while (i < n && !toks[i].isNewline && (toks[i].isEmoji || toks[i].cp != ' ')) {
                wPx += tokenAdvance(toks[i], f, scale);
                i++;
            }
        }

        if (cur.tokens.empty() || cur.pxWidth + wPx <= maxW) {
            if (wPx <= maxW || cur.tokens.empty()) {
                // Append word (hard-break if single word > maxW)
                if (wPx <= maxW) {
                    for (size_t k = wStart; k < i; ++k) cur.tokens.push_back(toks[k]);
                    cur.pxWidth += wPx;
                } else {
                    for (size_t k = wStart; k < i; ++k) {
                        int tw = tokenAdvance(toks[k], f, scale);
                        if (!cur.tokens.empty() && cur.pxWidth + tw > maxW) {
                            pushLine();
                        }
                        cur.tokens.push_back(toks[k]);
                        cur.pxWidth += tw;
                    }
                }
            } else {
                pushLine();
                i = wStart; // retry word on fresh line
            }
        } else {
            pushLine();
            // If the token that overflowed was a space, drop it
            if (i == wStart + 1 && !toks[wStart].isEmoji && toks[wStart].cp == ' ') {
                continue;
            }
            i = wStart;
        }
    }

    if (!cur.tokens.empty() || lines.empty()) {
        pushLine();
    }
    return lines;
}

static void drawGlyph(Adafruit_GFX* tft, const Utf8Font& f, const Utf8Glyph* g,
                      int16_t x, int16_t y, int scale, const uint16_t blend[4],
                      int16_t W, int16_t H) {
    if (!g || g->w == 0 || g->h == 0) return;
    int16_t bx = x + (int16_t)g->xOff * scale;
    int16_t by = y + (int16_t)g->yOff * scale;
    const uint8_t* p = f.bitmap + g->offset;
    uint32_t bitIdx = 0;

    for (uint8_t gy = 0; gy < g->h; ++gy) {
        int16_t py = by + gy * scale;
        for (uint8_t gx = 0; gx < g->w; ++gx) {
            uint8_t byte = p[bitIdx >> 2];
            uint8_t shift = 6 - ((bitIdx & 3) << 1);
            uint8_t a = (byte >> shift) & 3;
            bitIdx++;
            if (a == 0) continue;
            int16_t px = bx + gx * scale;
            if (scale == 1) {
                if (px >= 0 && px < W && py >= 0 && py < H) {
                    tft->writePixel(px, py, blend[a]);
                }
            } else {
                if (px + scale > 0 && px < W && py + scale > 0 && py < H) {
                    int16_t rx = px < 0 ? 0 : px;
                    int16_t ry = py < 0 ? 0 : py;
                    int16_t rw = (px + scale > W ? W : px + scale) - rx;
                    int16_t rh = (py + scale > H ? H : py + scale) - ry;
                    if (rw > 0 && rh > 0) tft->writeFillRect(rx, ry, rw, rh, blend[a]);
                }
            }
        }
    }
}

static void drawEmoji(Adafruit_GFX* tft, const EmojiSprite& sp,
                      int16_t x, int16_t y, int targetPx,
                      int16_t W, int16_t H) {
    if (targetPx < 1) return;
    for (int dy = 0; dy < targetPx; ++dy) {
        int16_t py = y + dy;
        if (py < 0 || py >= H) continue;
        int sy = (dy * EMOJI_PX) / targetPx;
        int rowBase = sy * EMOJI_PX;
        for (int dx = 0; dx < targetPx; ++dx) {
            int16_t px = x + dx;
            if (px < 0 || px >= W) continue;
            int sx = (dx * EMOJI_PX) / targetPx;
            int pidx = rowBase + sx;
            uint8_t b = sp.pix[pidx >> 1];
            uint8_t cidx = (pidx & 1) ? (b & 0x0F) : (b >> 4);
            if (cidx == 0) continue;
            tft->writePixel(px, py, sp.pal[cidx - 1]);
        }
    }
}

} // anonymous namespace

void drawCenteredText(Adafruit_GFX* tft, const String& text,
                      uint16_t fg565, uint16_t bg565) {
    if (!tft) return;
    const int16_t W = tft->width();
    const int16_t H = tft->height();
    const int16_t padX = 4;
    const int16_t padY = 3;
    const int16_t maxW = W - padX * 2;
    const int16_t maxH = H - padY * 2;

    tft->fillScreen(bg565);
    if (text.length() == 0) return;

    std::vector<Token> toks = tokenize(text);
    if (toks.empty()) return;

    // Candidate tiers: (fontIdx in UTF8_FONTS [0=12px, 1=16px, 2=24px], scale)
    struct Tier { uint8_t fi; uint8_t scale; };
    static constexpr Tier TIERS[] = {
        {2, 2}, // 48px
        {1, 2}, // 32px
        {2, 1}, // 24px (native anti-aliased)
        {1, 1}, // 16px (native anti-aliased)
        {0, 1}, // 12px (native anti-aliased)
    };

    Tier best = TIERS[4];
    std::vector<Line> bestLines;

    for (size_t t = 0; t < sizeof(TIERS) / sizeof(TIERS[0]); ++t) {
        const Utf8Font& f = UTF8_FONTS[TIERS[t].fi];
        int sc = TIERS[t].scale;
        int lineH = f.lineHeight * sc;
        std::vector<Line> lines = wrapTokens(toks, f, sc, maxW);

        bool widthOk = true;
        for (const auto& ln : lines) {
            if (ln.pxWidth > maxW) { widthOk = false; break; }
        }
        int totalH = (int)lines.size() * lineH;
        if (t == (sizeof(TIERS) / sizeof(TIERS[0]) - 1) || (widthOk && totalH <= maxH)) {
            best = TIERS[t];
            bestLines = std::move(lines);
            break;
        }
    }

    const Utf8Font& f = UTF8_FONTS[best.fi];
    const int sc = best.scale;
    const int lineH = f.lineHeight * sc;
    int maxVisible = maxH / lineH;
    if (maxVisible < 1) maxVisible = 1;
    int drawCount = (int)bestLines.size();
    if (drawCount > maxVisible) drawCount = maxVisible;

    int totalH = drawCount * lineH;
    int16_t startY = (H - totalH) / 2;
    if (startY < 0) startY = 0;

    uint16_t blend[4] = {
        bg565,
        blend565(bg565, fg565, 1),
        blend565(bg565, fg565, 2),
        fg565
    };

    tft->startWrite();
    for (int i = 0; i < drawCount; ++i) {
        const Line& ln = bestLines[i];
        int16_t x = (W - ln.pxWidth) / 2;
        if (x < 0) x = 0;
        int16_t y = startY + i * lineH;
        int emojiPx = f.pxSize * sc;
        int16_t emojiY = y + (lineH - emojiPx) / 2;

        for (const auto& tk : ln.tokens) {
            if (tk.isEmoji) {
                drawEmoji(tft, EMOJI_TABLE[tk.emojiIdx], x + 1, emojiY, emojiPx, W, H);
                x += emojiPx + 2;
            } else {
                const Utf8Glyph* g = findGlyph(f, tk.cp);
                if (!g) g = findGlyph(f, 0xFFFD);
                if (!g) g = findGlyph(f, '?');
                if (g) {
                    drawGlyph(tft, f, g, x, y, sc, blend, W, H);
                    x += (int16_t)g->adv * sc;
                }
            }
        }
    }
    tft->endWrite();
}

} // namespace utf8font
