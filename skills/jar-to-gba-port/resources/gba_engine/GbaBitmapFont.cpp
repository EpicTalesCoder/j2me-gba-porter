#include "gba_engine/GbaBitmapFont.hpp"
#include "gba_platform/GbaPlatform.hpp"

#include <array>

namespace gba_engine {

namespace {

constexpr uint8_t asciiAdvance(char16_t ch) {
    if (ch == u' ') return 4;
    if (ch == u'i' || ch == u'l' || ch == u'!' || ch == u'.' || ch == u',' ||
        ch == u':' || ch == u';' || ch == u'\'' || ch == u'|') return 3;
    if (ch == u'I' || ch == u'j' || ch == u't' || ch == u'r' || ch == u'f' ||
        ch == u'(' || ch == u')' || ch == u'[' || ch == u']') return 4;
    if (ch == u'm' || ch == u'w' || ch == u'M' || ch == u'W') return 7;
    return 6;
}

constexpr uint8_t vnAdvance(char16_t ch) {
    if (ch == u'\u00EC' || ch == u'\u00ED' || ch == u'\u0129' || ch == u'\u1EC9' || ch == u'\u1ECB') {
        return 4; // ì, í, ĩ, ỉ, ị
    }
    if (ch == u'\u00CC' || ch == u'\u00CD' || ch == u'\u0128' || ch == u'\u1EC8' || ch == u'\u1ECA') {
        return 5; // Ì, Í, Ĩ, Ỉ, Ị
    }
    return 6;
}

consteval std::array<FontGlyph, GbaBitmapFont::kBuiltInGlyphCount> buildDefaultGlyphTable() {
    std::array<FontGlyph, GbaBitmapFont::kBuiltInGlyphCount> tbl{};
    size_t idx = 0;

    // 1. Printable ASCII: U+0020 .. U+007E (95 glyphs)
    for (uint16_t cp = 0x0020u; cp <= 0x007Eu; ++cp) {
        const char16_t ch = static_cast<char16_t>(cp);
        const uint8_t adv = asciiAdvance(ch);
        const uint8_t vis = (ch == u' ') ? 0u : static_cast<uint8_t>(adv > 1u ? adv - 1u : adv);
        tbl[idx] = FontGlyph{ch, static_cast<uint16_t>(idx), adv, vis};
        ++idx;
    }

    // 2. Latin-1 Supplement Vietnamese vowels (32 glyphs, sorted strictly ascending)
    constexpr char16_t kLatin1Vn[32] = {
        u'\u00C0', u'\u00C1', u'\u00C2', u'\u00C3', // À Á Â Ã
        u'\u00C8', u'\u00C9', u'\u00CA',            // È É Ê
        u'\u00CC', u'\u00CD',                       // Ì Í
        u'\u00D2', u'\u00D3', u'\u00D4', u'\u00D5', // Ò Ó Ô Õ
        u'\u00D9', u'\u00DA',                       // Ù Ú
        u'\u00DD',                                  // Ý
        u'\u00E0', u'\u00E1', u'\u00E2', u'\u00E3', // à á â ã
        u'\u00E8', u'\u00E9', u'\u00EA',            // è é ê
        u'\u00EC', u'\u00ED',                       // ì í
        u'\u00F2', u'\u00F3', u'\u00F4', u'\u00F5', // ò ó ô õ
        u'\u00F9', u'\u00FA',                       // ù ú
        u'\u00FD'                                   // ý
    };
    for (char16_t ch : kLatin1Vn) {
        const uint8_t adv = vnAdvance(ch);
        tbl[idx] = FontGlyph{ch, static_cast<uint16_t>(idx), adv, static_cast<uint8_t>(adv - 1u)};
        ++idx;
    }

    // 3. Latin Extended-A/B Vietnamese characters (12 glyphs, sorted ascending)
    constexpr char16_t kExtAbVn[12] = {
        u'\u0102', u'\u0103', // Ă ă
        u'\u0110', u'\u0111', // Đ đ
        u'\u0128', u'\u0129', // Ĩ ĩ
        u'\u0168', u'\u0169', // Ũ ũ
        u'\u01A0', u'\u01A1', // Ơ ơ
        u'\u01AF', u'\u01B0'  // Ư ư
    };
    for (char16_t ch : kExtAbVn) {
        const uint8_t adv = vnAdvance(ch);
        tbl[idx] = FontGlyph{ch, static_cast<uint16_t>(idx), adv, static_cast<uint8_t>(adv - 1u)};
        ++idx;
    }

    // 4. Latin Extended Additional U+1EA0 .. U+1EF9 (90 glyphs)
    for (uint16_t cp = 0x1EA0u; cp <= 0x1EF9u; ++cp) {
        const char16_t ch = static_cast<char16_t>(cp);
        const uint8_t adv = vnAdvance(ch);
        tbl[idx] = FontGlyph{ch, static_cast<uint16_t>(idx), adv, static_cast<uint8_t>(adv - 1u)};
        ++idx;
    }

    return tbl;
}

constexpr auto kDefaultGlyphTable = buildDefaultGlyphTable();

const FontGlyph* g_table = kDefaultGlyphTable.data();
size_t g_tableCount = kDefaultGlyphTable.size();
int g_lineHeight = GbaBitmapFont::kDefaultLineHeight;
int g_tileWidth = GbaBitmapFont::kDefaultTileWidth;
int g_tileHeight = GbaBitmapFont::kDefaultTileHeight;

const FontGlyph* binarySearchGlyph(const FontGlyph* tbl, size_t count, char16_t ch) {
    if (!tbl || count == 0) {
        return nullptr;
    }
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        const size_t mid = lo + ((hi - lo) >> 1);
        const char16_t midCp = tbl[mid].codepoint;
        if (midCp == ch) {
            return &tbl[mid];
        }
        if (midCp < ch) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return nullptr;
}

} // namespace

void GbaBitmapFont::init(int lineAdvance) {
    g_table = kDefaultGlyphTable.data();
    g_tableCount = kDefaultGlyphTable.size();
    g_lineHeight = lineAdvance > 0 ? lineAdvance : kDefaultLineHeight;
    g_tileWidth = kDefaultTileWidth;
    g_tileHeight = kDefaultTileHeight;
}

void GbaBitmapFont::registerGlyphTable(const FontGlyph* sortedTable, size_t count,
                                       int lineAdvance, int cellWidth, int cellHeight) {
    if (sortedTable && count > 0) {
        g_table = sortedTable;
        g_tableCount = count;
    } else {
        g_table = kDefaultGlyphTable.data();
        g_tableCount = kDefaultGlyphTable.size();
    }
    g_lineHeight = lineAdvance > 0 ? lineAdvance : kDefaultLineHeight;
    if (cellWidth > 0) {
        g_tileWidth = cellWidth;
    }
    if (cellHeight > 0) {
        g_tileHeight = cellHeight;
    }
}

void GbaBitmapFont::setTileSize(int cellWidth, int cellHeight) {
    g_tileWidth = cellWidth > 0 ? cellWidth : kDefaultTileWidth;
    g_tileHeight = cellHeight > 0 ? cellHeight : kDefaultTileHeight;
}

int GbaBitmapFont::tileWidth() {
    return g_tileWidth;
}

int GbaBitmapFont::tileHeight() {
    return g_tileHeight;
}

int GbaBitmapFont::lineHeight() {
    return g_lineHeight;
}

size_t GbaBitmapFont::glyphCount() {
    return g_tableCount;
}

bool GbaBitmapFont::isVietnameseCodepoint(char16_t ch) {
    if (ch >= 0x1EA0 && ch <= 0x1EF9) {
        return true;
    }
    switch (ch) {
        case u'\u00C0': case u'\u00C1': case u'\u00C2': case u'\u00C3':
        case u'\u00C8': case u'\u00C9': case u'\u00CA':
        case u'\u00CC': case u'\u00CD':
        case u'\u00D2': case u'\u00D3': case u'\u00D4': case u'\u00D5':
        case u'\u00D9': case u'\u00DA': case u'\u00DD':
        case u'\u00E0': case u'\u00E1': case u'\u00E2': case u'\u00E3':
        case u'\u00E8': case u'\u00E9': case u'\u00EA':
        case u'\u00EC': case u'\u00ED':
        case u'\u00F2': case u'\u00F3': case u'\u00F4': case u'\u00F5':
        case u'\u00F9': case u'\u00FA': case u'\u00FD':
        case u'\u0102': case u'\u0103':
        case u'\u0110': case u'\u0111':
        case u'\u0128': case u'\u0129':
        case u'\u0168': case u'\u0169':
        case u'\u01A0': case u'\u01A1':
        case u'\u01AF': case u'\u01B0':
            return true;
        default:
            return false;
    }
}

char16_t GbaBitmapFont::vietnameseFallback(char16_t ch) {
    // Uppercase Vietnamese -> lowercase counterpart (odd codepoints in 1EA0..1EF9 are lowercase)
    if (ch >= 0x1EA0 && ch <= 0x1EF8 && ((ch - 0x1EA0) & 1) == 0) {
        return static_cast<char16_t>(ch + 1);
    }
    switch (ch) {
        case u'\u00C0': case u'\u00C1': case u'\u00C2': case u'\u00C3': return static_cast<char16_t>(ch + 0x20);
        case u'\u00C8': case u'\u00C9': case u'\u00CA': return static_cast<char16_t>(ch + 0x20);
        case u'\u00CC': case u'\u00CD': return static_cast<char16_t>(ch + 0x20);
        case u'\u00D2': case u'\u00D3': case u'\u00D4': case u'\u00D5': return static_cast<char16_t>(ch + 0x20);
        case u'\u00D9': case u'\u00DA': case u'\u00DD': return static_cast<char16_t>(ch + 0x20);
        case u'\u0102': return u'\u0103';
        case u'\u0110': return u'\u0111';
        case u'\u0128': return u'\u0129';
        case u'\u0168': return u'\u0169';
        case u'\u01A0': return u'\u01A1';
        case u'\u01AF': return u'\u01B0';
        default: break;
    }
    return u'?';
}

GlyphLookupResult GbaBitmapFont::lookupGlyph(char16_t ch) {
    if (const FontGlyph* exact = binarySearchGlyph(g_table, g_tableCount, ch)) {
        return GlyphLookupResult{exact->tileIndex, exact->advanceWidth, true};
    }

    const char16_t lower = vietnameseFallback(ch);
    if (lower != ch) {
        if (const FontGlyph* fb = binarySearchGlyph(g_table, g_tableCount, lower)) {
            return GlyphLookupResult{fb->tileIndex, fb->advanceWidth, false};
        }
    }

    if (const FontGlyph* q = binarySearchGlyph(g_table, g_tableCount, u'?')) {
        return GlyphLookupResult{q->tileIndex, q->advanceWidth, false};
    }
    return GlyphLookupResult{0, 6, false};
}

char16_t GbaBitmapFont::nextUtf8Codepoint(const char* utf8, size_t byteLen, size_t& pos) {
    if (!utf8 || pos >= byteLen) {
        return u'\0';
    }
    const uint32_t cp = decodeUtf8Codepoint(reinterpret_cast<const uint8_t*>(utf8), byteLen, pos);
    if (cp == kUtf8Invalid || cp > 0xFFFFu) {
        // Malformed input, or a supplementary-plane codepoint (emoji etc.) that no GBA glyph table covers.
        return kUnicodeReplacementChar;
    }
    return static_cast<char16_t>(cp);
}

int GbaBitmapFont::charWidth(char16_t ch) {
    if (ch == u'\n' || ch == u'\r' || ch == u'\0') {
        return 0;
    }
    return static_cast<int>(lookupGlyph(ch).advanceWidth);
}

int GbaBitmapFont::rangeWidth(const char16_t* str, size_t len, size_t start, size_t end) {
    if (!str || start >= end || start >= len) {
        return 0;
    }
    const size_t clampedEnd = end < len ? end : len;
    int sum = 0;
    for (size_t i = start; i < clampedEnd; ++i) {
        sum += charWidth(str[i]);
    }
    return sum;
}

int GbaBitmapFont::stringWidth(const char16_t* str, size_t len) {
    return rangeWidth(str, len, 0, len);
}

int GbaBitmapFont::stringWidthUtf8(const char* utf8, size_t byteLen) {
    if (!utf8 || byteLen == 0) {
        return 0;
    }
    size_t pos = 0;
    int sum = 0;
    while (pos < byteLen) {
        const char16_t ch = nextUtf8Codepoint(utf8, byteLen, pos);
        sum += charWidth(ch);
    }
    return sum;
}

int GbaBitmapFont::stringWidthUtf8(const char* utf8) {
    if (!utf8) {
        return 0;
    }
    return stringWidthUtf8(utf8, cstrLen(utf8));
}

size_t GbaBitmapFont::wrapLines(const char16_t* str, size_t len, int maxWidth,
                                FontLineSlice* outLines, size_t maxLines) {
    if (!str || !outLines || maxLines == 0) {
        return 0;
    }
    if (len == 0) {
        return 0;
    }
    const int effMax = maxWidth > 1 ? maxWidth : 1;

    size_t lineCount = 0;
    size_t curStart = 0;
    size_t curLen = 0;
    int curW = 0;

    auto emitLine = [&](size_t start, size_t length, int width) {
        if (lineCount < maxLines) {
            outLines[lineCount++] = FontLineSlice{
                static_cast<uint16_t>(start),
                static_cast<uint16_t>(length),
                static_cast<uint16_t>(width > 0 ? width : 0)
            };
        }
    };

    size_t i = 0;
    while (i < len && lineCount < maxLines) {
        const char16_t ch = str[i];
        if (ch == u'\r') {
            if (curLen == 0) {
                curStart = i + 1;
            }
            ++i;
            continue;
        }
        if (ch == u'\n') {
            emitLine(curStart, curLen, curW);
            curLen = 0;
            curW = 0;
            ++i;
            curStart = i;
            continue;
        }
        if (ch == u' ') {
            size_t spEnd = i;
            int spW = 0;
            while (spEnd < len && str[spEnd] == u' ') {
                spW += charWidth(u' ');
                ++spEnd;
            }
            if (spEnd >= len || str[spEnd] == u'\n' || str[spEnd] == u'\r') {
                i = spEnd;
                continue;
            }
            size_t tokEnd = spEnd;
            int tokW = 0;
            while (tokEnd < len && str[tokEnd] != u' ' && str[tokEnd] != u'\n' && str[tokEnd] != u'\r') {
                const char16_t tc = str[tokEnd];
                tokW += charWidth(tc);
                ++tokEnd;
                if (tc == u'-' || tc == u'/') {
                    break;
                }
            }
            if (curLen > 0 && curW + spW + tokW > effMax) {
                emitLine(curStart, curLen, curW);
                curLen = 0;
                curW = 0;
                i = spEnd;
                curStart = spEnd;
                continue;
            }
            if (curLen == 0 && spW + tokW > effMax) {
                // Drop leading spaces and let the normal token path split an overlong word within effMax.
                i = spEnd;
                curStart = spEnd;
                continue;
            }
            if (curLen == 0) {
                curStart = i;
            }
            curLen = tokEnd - curStart;
            curW += spW + tokW;
            i = tokEnd;
            continue;
        }

        size_t tokEnd = i;
        int tokW = 0;
        while (tokEnd < len && str[tokEnd] != u' ' && str[tokEnd] != u'\n' && str[tokEnd] != u'\r') {
            const char16_t tc = str[tokEnd];
            tokW += charWidth(tc);
            ++tokEnd;
            if (tc == u'-' || tc == u'/') {
                break;
            }
        }
        if (curLen > 0 && curW + tokW > effMax) {
            emitLine(curStart, curLen, curW);
            curLen = 0;
            curW = 0;
            curStart = i;
            continue;
        }
        if (curLen == 0 && tokW > effMax) {
            size_t split = i;
            int partW = 0;
            while (split < tokEnd) {
                const int cw = charWidth(str[split]);
                if (split > i && partW + cw > effMax) {
                    break;
                }
                partW += cw;
                ++split;
            }
            emitLine(i, split - i, partW);
            i = split;
            curStart = split;
            continue;
        }
        if (curLen == 0) {
            curStart = i;
        }
        curLen = tokEnd - curStart;
        curW += tokW;
        i = tokEnd;
    }

    if (curLen > 0 && lineCount < maxLines) {
        emitLine(curStart, curLen, curW);
    }
    return lineCount;
}

int GbaBitmapFont::drawChar(GbaGraphics& g, GbaSpriteRef fontSheet, char16_t ch, int x, int y, uint8_t zOrder) {
    if (ch == u'\0' || ch == u'\n' || ch == u'\r') {
        return 0;
    }
    const GlyphLookupResult gl = lookupGlyph(ch);
    if (ch != u' ') {
        // Sprite size = glyph cell (e.g. 8x16), not the line advance: the font sprite_item has one graphics
        // index per glyph and GbaGraphics places it by its top-left corner.
        g.drawSprite(fontSheet, x, y, g_tileWidth, g_tileHeight, LEFT | TOP,
                     TRANS_NONE, gl.tileIndex, zOrder);
    }
    return static_cast<int>(gl.advanceWidth);
}

void GbaBitmapFont::drawPlain(GbaGraphics& g, GbaSpriteRef fontSheet, const char16_t* str, size_t len,
                              int x, int y, uint8_t zOrder) {
    if (!str) {
        return;
    }
    int cx = x;
    for (size_t i = 0; i < len; ++i) {
        cx += drawChar(g, fontSheet, str[i], cx, y, zOrder);
    }
}

void GbaBitmapFont::drawAnchored(GbaGraphics& g, GbaSpriteRef fontSheet, const char16_t* str, size_t len,
                                 int x, int y, int anchor, uint8_t zOrder) {
    int dx = x;
    int dy = y;
    if (anchor & HCENTER) {
        dx = x - stringWidth(str, len) / 2;
    } else if (anchor & RIGHT) {
        dx = x - stringWidth(str, len);
    }
    if (anchor & VCENTER) {
        dy = y - g_lineHeight / 2;
    } else if (anchor & (BOTTOM | BASELINE)) {
        dy = y - g_lineHeight;
    }
    drawPlain(g, fontSheet, str, len, dx, dy, zOrder);
}

void GbaBitmapFont::drawUtf8(GbaGraphics& g, GbaSpriteRef fontSheet, const char* utf8,
                             int x, int y, int anchor, uint8_t zOrder) {
    if (!utf8) {
        return;
    }
    std::array<char16_t, 128> buf{};
    const size_t u16Len = gba_platform::GbaPlatform::utf8ToU16(utf8, buf.data(), buf.size());
    drawAnchored(g, fontSheet, buf.data(), u16Len, x, y, anchor, zOrder);
}

} // namespace gba_engine
