#pragma once

#include "gba_engine/GbaGraphics.hpp"
#include "gba_engine/GbaTypes.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace gba_engine {

struct FontGlyph {
    char16_t codepoint = 0;
    uint16_t tileIndex = 0;
    uint8_t advanceWidth = 6;
    uint8_t glyphWidth = 6;
};

struct GlyphLookupResult {
    uint16_t tileIndex = 0;
    uint8_t advanceWidth = 6;
    bool exactMatch = false;
};

struct FontLineSlice {
    uint16_t offset = 0;
    uint16_t length = 0;
    uint16_t pixelWidth = 0;
};

class GbaBitmapFont {
public:
    static constexpr int kDefaultTileWidth = 8;   // glyph sprite cell width  (gen_vn_font_gba.py --tile-width)
    static constexpr int kDefaultTileHeight = 16; // glyph sprite cell height (gen_vn_font_gba.py --tile-height)
    static constexpr int kDefaultLineHeight = 12; // line advance only; NOT the sprite height
    static constexpr size_t kBuiltInGlyphCount = 229; // 95 ASCII + 134 Vietnamese precomposed

    static void init(int lineAdvance = kDefaultLineHeight);
    static void registerGlyphTable(const FontGlyph* sortedTable, size_t count,
                                   int lineAdvance = kDefaultLineHeight,
                                   int cellWidth = 0, int cellHeight = 0);

    template <typename EntryT>
    requires (!std::is_same_v<EntryT, FontGlyph> &&
              requires(const EntryT& e) { e.codepoint; e.tileIndex; e.advanceX; e.width; })
    static void registerGlyphTable(const EntryT* sortedTable, size_t count,
                                   int lineAdvance = kDefaultLineHeight,
                                   int cellWidth = 0, int cellHeight = 0) {
        static std::array<FontGlyph, 256> s_adaptedTable{};
        const size_t n = (sortedTable && count > 0)
                             ? (count < s_adaptedTable.size() ? count : s_adaptedTable.size())
                             : 0;
        for (size_t i = 0; i < n; ++i) {
            s_adaptedTable[i] = FontGlyph{
                static_cast<char16_t>(sortedTable[i].codepoint),
                static_cast<uint16_t>(sortedTable[i].tileIndex),
                static_cast<uint8_t>(sortedTable[i].advanceX),
                static_cast<uint8_t>(sortedTable[i].width)
            };
        }
        registerGlyphTable(n > 0 ? s_adaptedTable.data() : nullptr, n, lineAdvance, cellWidth, cellHeight);
    }

    /// Sprite cell size of each glyph in the font sprite_item (must be a legal Butano sprite shape, e.g. 8x16 or 8x8).
    /// Call with kGbaFontTileWidth / kGbaFontTileHeight from GbaFontGlyphs.inc.
    static void setTileSize(int cellWidth, int cellHeight);
    static int tileWidth();
    static int tileHeight();

    static int lineHeight();
    static size_t glyphCount();

    /// Binary-searches the sorted constexpr glyph table; applies Vietnamese case/accent fallback if needed.
    static GlyphLookupResult lookupGlyph(char16_t ch);
    static char16_t vietnameseFallback(char16_t ch);
    static bool isVietnameseCodepoint(char16_t ch);

    /// Decodes one UTF-8 codepoint starting at `pos` (advances `pos`), zero heap allocation.
    static char16_t nextUtf8Codepoint(const char* utf8, size_t byteLen, size_t& pos);

    static int charWidth(char16_t ch);
    static int stringWidth(const char16_t* str, size_t len);
    static int rangeWidth(const char16_t* str, size_t len, size_t start, size_t end);
    static int stringWidthUtf8(const char* utf8, size_t byteLen);
    static int stringWidthUtf8(const char* utf8);

    /// Zero-allocation word-wrapping (splits on spaces, '-', '/', and '\n') for 240x160 HUD/dialog boxes.
    static size_t wrapLines(const char16_t* str, size_t len, int maxWidth,
                            FontLineSlice* outLines, size_t maxLines);

    static int drawChar(GbaGraphics& g, GbaSpriteRef fontSheet, char16_t ch, int x, int y, uint8_t zOrder = 0);
    static void drawPlain(GbaGraphics& g, GbaSpriteRef fontSheet, const char16_t* str, size_t len,
                          int x, int y, uint8_t zOrder = 0);
    static void drawAnchored(GbaGraphics& g, GbaSpriteRef fontSheet, const char16_t* str, size_t len,
                             int x, int y, int anchor, uint8_t zOrder = 0);
    static void drawUtf8(GbaGraphics& g, GbaSpriteRef fontSheet, const char* utf8,
                         int x, int y, int anchor, uint8_t zOrder = 0);
};

} // namespace gba_engine
