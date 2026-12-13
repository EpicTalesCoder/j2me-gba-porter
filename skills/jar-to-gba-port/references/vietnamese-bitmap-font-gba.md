# Font Bitmap Tiếng Việt Pre-Baked & Bố Cục UI `240x160` Trên GBA

## 1. Tại Sao Tuyệt Đối Cấm Dùng `.ttf` Lúc Chạy (Runtime) Trên GBA

Trên Desktop (`SDL2_ttf`), game có thể load file `.ttf` (`ui.ttf`) và rasterize glyph trực tiếp ở runtime. Trên Game Boy Advance, việc này **bất khả thi về mặt vật lý**:
1. **Không có FPU & CPU chỉ 16.78 MHz**: Giải mã đường cong Bézier TrueType/OpenType (`stb_truetype` / FreeType) và khử răng cưa tốn hàng triệu chu kỳ CPU — chỉ render 1 câu thoại ngắn đã rớt dưới 5 FPS.
2. **Thiếu RAM cực độ**: Toàn bộ **EWRAM chỉ có 256 KB** và **OBJ VRAM chỉ có 32 KB**. Không có chỗ chứa bộ đệm glyph `.ttf` động hay bề mặt alpha ARGB8888.
3. **PPU GBA chỉ đọc Tile 4bpp/8bpp**: Phần cứng GBA không vẽ pixel trực tiếp trong Mode 0 mà hiển thị các ô tile `8x8` chuẩn hóa sẵn bởi `grit`.

**Giải pháp bắt buộc:** Nướng sẵn (**pre-bake**) toàn bộ bộ ký tự tiếng Việt ra **Sprite Atlas `4bpp`** ngay từ bước chuẩn bị asset trên máy host bằng script [gen_vn_font_gba.py](../resources/gen_vn_font_gba.py).

---

## 2. Quy Trình Pre-Bake Qua `gen_vn_font_gba.py`

Chạy trên máy host (cần Python 3 + Pillow; `--dry-run` chạy không cần Pillow):

```bash
python3 ./resources/gen_vn_font_gba.py --project-dir <project_dir> --shadow
```

Script đọc file [ui.ttf](../resources/ui.ttf) (hoặc font tùy chọn qua `--ttf`) và sinh 2 thành phần phối hợp với `GbaBitmapFont`:

1. **Sprite Atlas `graphics/vn_font.bmp` + `graphics/vn_font.json` (`{"type": "sprite", "bpp_mode": "bpp_4", "height": 16}`)**:
   - Butano biên dịch thành **`bn::sprite_items::vn_font`** (`bn::sprite_item`), truyền thẳng vào `GbaBitmapFont::drawChar()` / `drawPlain()` / `drawAnchored()` / `drawUtf8()` qua `GbaSpriteRef` (mỗi ký tự tương ứng 1 `graphics_index` = `tileIndex`).
   - Đóng gói ở chuẩn **4bpp (16 màu)**:
     - Index `0`: Màu nền trong suốt (`#FF00FF`).
     - Index `1`: Nét chữ chính (Trắng `#FFFFFF` — dễ đổi màu bằng nhiều `bn::sprite_palette_item` khác nhau mà **không cần nhân bản tile**).
     - Index `2`: Cạnh mềm khử răng cưa (`#C8C8C8`) giúp nét mảnh tiếng Việt rõ ràng trên LCD GBA.
     - Index `3`: Bóng đen 1 px (`#181820`, bật bằng cờ `--shadow`) giúp chữ sắc nét trên nền map J2ME sáng/tối.
   - Hai cỡ thường dùng cho màn `240x160`:
     - **`8x16` với `--font-size 8`, `--line-height 12` (mặc định, khuyên dùng cho hộp thoại, menu, tên NPC)**: Kích thước sprite hợp lệ `8x16` (`64 B`/glyph trong ROM; 229 glyph ≈ `14.6 KB` ROM, và mỗi glyph đang hiển thị trên màn chỉ tốn 2 tile = `64 B` OBJ VRAM). `--baseline-y` mặc định `auto` để ký tự 2 tầng dấu cao nhất (`Ậ`, `Ệ`, `Ộ`, `Ự`, `Ằ`, `Ắ`, `Ẳ`, `Ẵ`, `Ặ`) bắt đầu từ hàng `0` mà không bị cắt ngọn.
     - **`8x8` siêu gọn cho HUD (`HP/MP/Lv`, mini-label)**: Dùng `--tile-width 8 --tile-height 8 --font-size 6 --line-height 8` (nhớ dùng font size nhỏ hơn 8; script sẽ cảnh báo nếu có glyph bị cắt dọc). Để giảm ROM/VRAM hơn nữa, bật `--no-uppercase-accents` để bỏ 67 glyph chữ hoa có dấu (còn 162 glyph: 95 ASCII + 67 chữ thường có dấu); lúc chạy `GbaBitmapFont::lookupGlyph()` sẽ tự fallback chữ hoa có dấu về chữ thường tương ứng (`GbaBitmapFont::vietnameseFallback`: `Ự -> ự`, `Đ -> đ`).

2. **Bảng Tra Cứu Tĩnh `src/gba_engine/GbaFontGlyphs.inc` (Nằm Trong ROM, `0` byte RAM)**:
   - Chứa mảng `constexpr gba_engine::FontGlyph kGbaFontGlyphs[]` đã sắp xếp tăng dần theo `char16_t codepoint`:
     - 95 ký tự ASCII in được (`0x0020..0x007E`).
     - 134 ký tự tiếng Việt dựng sẵn (**NFC**): 67 chữ thường + 67 chữ hoa (`ă â ê ô ơ ư đ` + 5 dấu thanh `sắc huyền hỏi ngã nặng`, tổng `229` glyph mặc định — khớp sẵn với bảng mặc định trong `GbaBitmapFont`).
   - Lưu `tileIndex`, `advanceWidth` và `glyphWidth` (`uint8_t`) để bước nhảy chữ mảnh (`i`, `l`, `t`, `.`) tự nhiên thay vì monospace thô.
   - Tra cứu bằng **Binary Search `O(log N)`** (`~8` bước cho 229 glyph) trực tiếp trên ROM.
   - Cách nạp vào runtime (include trong **một** file `.cpp` sau `GbaBitmapFont.hpp`):
     ```cpp
     #include "gba_engine/GbaBitmapFont.hpp"
     #include "gba_engine/GbaFontGlyphs.inc"

     void initFont() {
         gba_engine::GbaBitmapFont::registerGlyphTable(
             kGbaFontGlyphs, kGbaFontGlyphCount, kGbaFontLineHeight);
         gba_engine::GbaBitmapFont::setTileSize(kGbaFontTileWidth, kGbaFontTileHeight);
     }
     ```

---

## 3. Giải Mã UTF-8 / UTF-16, Mã Màu & Ngân Sách OAM Cho Chữ

### A. Giải Mã Chuỗi Từ J2ME (`Modified UTF-8` / `UTF-8` / `UTF-16`)
- Dữ liệu text trích từ `.jar` (qua `ByteReader::readUTF()` hoặc bảng chuỗi trong ROM) dùng **Modified UTF-8**, **UTF-8**, hoặc **UTF-16 Big-Endian**.
- `GbaBitmapFont` ([GbaBitmapFont.hpp](../resources/gba_engine/GbaBitmapFont.hpp)) duyệt chuỗi tại chỗ bằng con trỏ `const char*` hoặc `char16_t` trên `FixedU16String<N>` tĩnh (không cấp phát heap):
  - **Chuẩn hóa NFC offline trước khi đóng gói ROM**: `GbaBitmapFont::lookupGlyph()` tra cứu trực tiếp theo codepoint dựng sẵn (NFC) và **không ghép tổ hợp NFD (`U+0300..U+0323`) ở runtime**. Nếu dữ liệu nguồn có chuỗi NFD, chuẩn hóa bằng `unicodedata.normalize("NFC", text)` trong bước trích xuất trên host để tránh dấu thanh rơi thành `?`.
  - **Mã màu J2ME (`#0..#7`, `#RRGGBB`)**: `GbaBitmapFont` mặc định vẽ chuỗi thuần và không tự cắt mã màu. Nếu game gốc có tag màu trong hội thoại, hãy tách/gỡ tag ở lớp dialog của game trước khi gọi `GbaBitmapFont::wrapLines()` và `drawPlain()`, rồi đổi `bn::sprite_palette_item` tương ứng cho các đoạn chữ đổi màu (nhờ đó tag màu không bị tính nhầm vào độ rộng dòng).

### B. Quản Lý Ngân Sách OAM (`128` Sprites) Khi Vẽ Chữ Tiếng Việt
Đây là cạm bẫy lớn nhất khi port UI lên GBA: nếu mỗi chữ cái tốn `1` `bn::sprite_ptr`, một đoạn hội thoại 100 chữ sẽ ngốn **100 / 128 OAM**, làm biến mất nhân vật và quái trên màn hình!

Áp dụng 3 quy tắc bắt buộc khi dùng `GbaBitmapFont`:
1. **Dành Trần OAM Cho Chữ (`32–48` OAM)**: Chừa ít nhất **64–80 OAM** cho nhân vật, NPC, đạn và Quick-Wheel (`GbaGraphics` chặn cứng tổng số sprite ở `128` và báo qua `isOamBudgetExceeded()` / `spritesDroppedOam()`).
2. **Phân Trang Ngắn (Bỏ Qua Dấu Cách)**: `GbaBitmapFont::drawChar()` **không tạo sprite cho dấu cách `' '`**. Chia hộp thoại thành từng trang **2–3 dòng ngắn** (~18–24 ký tự không tính khoảng trắng mỗi trang, hoặc tối đa ~45 ký tự hiển thị cùng lúc).
3. **BG Tilemap Cho Menu Dày Chữ**: Với màn hình Menu / Bảng kỹ năng có >60 ký tự cùng lúc, hiển thị theo **danh sách 4–5 dòng** có thanh cuộn (`scrollTop`), hoặc dựng nhãn cố định lên một lớp `bn::regular_bg_ptr` để không tốn OAM.

---

## 4. Quy Tắc Ngắt Dòng & Bố Cục HUD Trên Màn Hình `240x160`

So với J2ME `240x320` hoặc Desktop `1920x1080`, màn hình GBA rộng `240 px` nhưng **chỉ cao `160 px`**. Khi Việt hóa từ game gốc CJK (chữ Hán ngắn hơn):

1. **Thuật Toán Word-Boundary Wrapping (`GbaBitmapFont::wrapLines`)**:
   - **Không trừ ngưỡng `spaceRefWidth`** (lỗi kinh điển khi port engine J2ME cũ): `wrapLines()` duyệt trước trọn từ (ngắt tại khoảng trắng, `-`, `/`, `\n`, bỏ khoảng trắng thừa đầu dòng mới) để lấy lại 25–35% bề ngang và tránh chẻ chữ kiểu `"sủng v\nật"`.
   - Chỉ cắt giữa từ khi 1 từ đơn dài hơn toàn bộ chiều rộng khung `maxWidth`.
2. **Thông Số Bố Cục Chuẩn Cho `240x160`**:
   - **HUD Trên (Top Bar)**: Cao `16–24 px` (tối đa 2 hàng số gọn: HP/MP bên trái, tên map/tọa độ bên phải).
   - **Hộp Thoại Dưới (Dialog Box)**: Rộng `224 px` (lề 8 px mỗi bên), cao `44–56 px` (vừa **3 dòng** với `lineHeight = 12–14 px`, ~26–30 ký tự/dòng). Hiển thị mũi tên nhấp nháy `▼` góc phải dưới để bấm **`A` sang trang**.
   - **Menu / Danh Sách**: Thanh chọn cao `14–16 px/mục`, hiển thị **4–6 mục/trang** với tiêu đề trên (`16 px`) và gợi ý phím dưới đáy (`14 px`: `A:Chọn  B:Thoát  L/R:Nhanh`).
3. **Kiểm Tra Tự Động Bằng Host Test**:
   - Đưa chuỗi tiếng Việt có đủ nguyên âm + thanh vào `HOST_QA_TEST` ([test_gba_smoke_template.cpp](../resources/qa/test_gba_smoke_template.cpp)) để xác nhận `GbaBitmapFont::lookupGlyph()` khớp chính xác `100%` (không rơi về `?`), `wrapLines()` không vượt `maxWidth`, và số sprite chữ nằm trong ngân sách OAM.
