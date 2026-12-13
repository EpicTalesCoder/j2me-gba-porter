# Font Bitmap Tiếng Việt Pre-Baked & Bố Cục UI `240x160` Trên GBA

## 1. Tại Sao Tuyệt Đối Cấm Dùng `.ttf` Lúc Chạy (Runtime) Trên GBA

Trên Desktop (`SDL2_ttf`), game có thể load file `.ttf` (`ui.ttf`) và rasterize glyph trực tiếp ở runtime. Trên Game Boy Advance, việc này **bất khả thi về mặt vật lý**:
1. **Không có FPU & CPU chỉ 16.78 MHz**: Giải mã đường cong Bézier TrueType/OpenType (`stb_truetype` / FreeType) và khử răng cưa tốn hàng triệu chu kỳ CPU — chỉ render 1 câu thoại ngắn đã rớt dưới 5 FPS.
2. **Thiếu RAM cực độ**: Toàn bộ **EWRAM chỉ có 256 KB** và **VRAM OBJ chỉ có 32 KB**. Không có chỗ chứa bộ đệm glyph `.ttf` động hay bề mặt alpha ARGB8888.
3. **PPU GBA chỉ đọc Tile 4bpp/8bpp**: Phần cứng GBA không vẽ pixel trực tiếp trong Mode 0 mà hiển thị các ô tile `8x8` chuẩn hóa sẵn bởi `grit`.

**Giải pháp bắt buộc:** Nướng sẵn (**pre-bake**) toàn bộ bộ ký tự tiếng Việt ra **Sprite-Tile Atlas `4bpp`** ngay từ bước chuẩn bị asset trên máy host bằng script [gen_vn_font_gba.py](../resources/gen_vn_font_gba.py).

---

## 2. Quy Trình Pre-Bake `6x8` / `8x12` Qua `gen_vn_font_gba.py`

Script `./resources/gen_vn_font_gba.py` đọc file [ui.ttf](../resources/ui.ttf) bằng Pillow (`PIL`) và sinh ra 2 thành phần phối hợp chặt chẽ:

1. **Tile Atlas `.bmp` + `.json` (`{"type": "sprite_tiles"}`) trong `graphics/`**:
   - Đóng gói ở chuẩn **4bpp (16 màu)**:
     - Index `0`: Màu nền trong suốt (`#FF00FF`).
     - Index `1`: Màu chữ chính (Trắng `#FFFFFF` — dễ đổi màu bằng nhiều palette khác nhau trong 16 slot palette OBJ mà **không cần nhân bản tile**).
     - Index `2`: Viền khử răng cưa / cạnh mềm (soft edge, mặc định xám sáng) giúp nét mảnh tiếng Việt rõ ràng trên LCD GBA.
     - Index `3`: Viền bóng đen (`#101018`, tự động sinh khi truyền cờ `--shadow`) giúp chữ sắc nét trên mọi nền map J2ME sáng/tối.
   - Hai cỡ chuẩn cho màn `240x160`:
     - **`8x12` trong tile `8x16` (mặc định của `gen_vn_font_gba.py`, khuyên dùng cho hộp thoại, menu, tên NPC)**: Chiều cao chữ `12 px` (`GbaBitmapFont::kDefaultLineHeight = 12`) nằm gọn trong ô sprite phần cứng `8x16` (bội số `8px` hợp lệ cho GBA OAM), đủ chiều cao đặt **đủ 2 tầng dấu** của chữ Việt (`ậ`, `ệ`, `ộ`, `ự`, `ằ`, `ắ`, `ẳ`, `ẵ`, `ặ`) mà không bị dính nét.
     - **`6x8` trong tile `8x8` (chế độ siêu gọn cho HUD chỉ số `HP/MP/Lv`, mini-label)**: Nằm gọn trong 1 tile `8x8` đơn (advance width `6 px`), hỗ trợ hiển thị tới 40 ký tự/dòng trên `240 px`. Do chiều cao `8 px` quá thấp cho dấu mũ + dấu thanh kép ở chữ hoa, bật **fallback chữ hoa không dấu / giản lược** (`À->A`, `Đ->D`, `Ự->Ư`) ở chế độ `8x8` (`--no-uppercase-accents`) để tránh bết chữ.

2. **Bảng Tra Cứu Tĩnh `src/gba_engine/GbaFontGlyphs.inc` (Nằm Trong ROM)**:
   - Chứa mảng `constexpr` đã sắp xếp tăng dần theo `char16_t` / `uint16_t codepoint`:
     - Toàn bộ ASCII (`0x0020..0x007E`).
     - Đủ **134 ký tự tiếng Việt dựng sẵn (NFC)**: `ă â ê ô ơ ư đ` + 5 dấu thanh (`sắc huyền hỏi ngã nặng`) ở cả **chữ thường và chữ hoa** (`Á..Ỹ`, `Đ`, `Ă`, `Â`, `Ê`, `Ô`, `Ơ`, `Ư`).
   - Lưu kèm `tileIndex` và `advanceWidth` (`uint8_t`) để kerning/bước nhảy chữ mảnh (`i`, `l`, `t`, `.`) tự nhiên, không bị rỗng như monospace thô.
   - Tra cứu bằng **Binary Search `O(log N)`** (`~7-8` lần so sánh cho ~230 glyph) trực tiếp trên ROM — **0 byte RAM**, biên dịch được cả trên GBA lẫn host `HOST_QA_TEST`.

---

## 3. Giải Mã UTF-8 / UTF-16 & Ngân Sách OAM Cho Chữ

### A. Giải Mã Chuỗi Từ J2ME (`Modified UTF-8` / `UTF-8` / `UTF-16`)
- Dữ liệu text trích từ `.jar` (qua `ByteReader::readUTF()` hoặc bảng chuỗi trong ROM) dùng **Modified UTF-8** hoặc **UTF-16 Big-Endian**.
- `GbaBitmapFont` ([GbaBitmapFont.hpp](../resources/gba_engine/GbaBitmapFont.hpp)) duyệt chuỗi tại chỗ bằng con trỏ `const char*` hoặc `char16_t` trên buffer tĩnh (không cấp phát `std::string`/`std::u16string` trên heap):
  - Nếu gặp **tổ hợp NFD** (ký tự gốc + dấu thanh tổ hợp `U+0300..U+0323`), gộp về mã dựng sẵn NFC hoặc rơi về ký tự gốc để không biến mất chữ cái trên màn hình.
  - Nếu gặp mã màu J2ME (`#0..#7` hoặc `#RRGGBB`), đổi `bn::sprite_palette_item` tương ứng trên các glyph sprite kế tiếp mà **không tính vào độ rộng chữ (`measureWidth`)**.

### B. Quản Lý Ngân Sách OAM (`128` Sprites) Khi Vẽ Chữ Tiếng Việt
Đây là cạm bẫy lớn nhất khi port UI lên GBA: nếu mỗi chữ cái tốn `1` `bn::sprite_ptr`, một đoạn hội thoại 100 chữ sẽ ngốn **100 / 128 OAM**, làm biến mất toàn bộ nhân vật và quái trên màn hình!

Áp dụng 3 quy tắc bắt buộc trong `GbaBitmapFont`:
1. **Giới hạn Pool Sprite Chữ Cố Định (`kMaxTextSprites = 48` hoặc `64`)**: Khai báo `StaticPool<bn::sprite_ptr, 48>` (hoặc `bn::vector<bn::sprite_ptr, 48>`), giữ lại ít nhất **64–80 OAM** cho nhân vật, NPC, đạn và Quick-Wheel.
2. **Phân Trang Ngắn Thay Vì Đổ Dài Vô Hạn**: Chia hộp thoại thành từng trang **2–3 dòng ngắn** (~15–22 ký tự/dòng = tối đa ~45 ký tự hiển thị đồng thời, bỏ qua ký tự khoảng trắng `' '` — **không tạo OAM sprite cho dấu cách!**).
3. **Gom Nhóm Tile Hoặc Đổ Ra BG Tilemap Khi Cần Mật Độ Cao**: Với màn hình Menu / Bảng kỹ năng nhiều chữ (>60 ký tự), ưu tiên hiển thị theo **danh sách 3–5 dòng** có con trỏ cuộn (`scrollTop`), hoặc gom 2–4 glyph hẹp (`6x8`) vào chung sprite `16x16`/`32x16` để cắt giảm 50% số lượng OAM.

---

## 4. Quy Tắc Ngắt Dòng & Bố Cục HUD Trên Màn Hình `240x160`

So với J2ME `240x320` hoặc Desktop `1920x1080`, màn hình GBA rộng `240 px` nhưng **chỉ cao `160 px`**. Khi Việt hóa từ game gốc CJK (vốn chữ hán rất ngắn):

1. **Thuật Toán Lookahead Word-Boundary Wrapping (Cấm Lỗi `maxW - spaceRefWidth`)**:
   - **Không trừ ngưỡng `spaceRefWidth`** (lỗi thường gặp khi port engine J2ME gốc): luôn duyệt trước trọn vẹn từ tiếp theo (tách tại khoảng trắng, giữ `-`/`/` cuối dòng cũ, bỏ khoảng trắng thừa tại điểm ngắt) để lấy lại 25–35% bề ngang và xóa bỏ triệt để lỗi chẻ chữ kiểu `"sủng v\nật"`.
   - Chỉ cắt giữa từ khi 1 từ đơn dài hơn toàn bộ chiều rộng khung `maxW`.
2. **Thông Số Bố Cục Chuẩn Cho `240x160`**:
   - **HUD Trên (Top Bar)**: Cao `16–24 px` (tối đa 2 hàng số `6x8`: HP/MP bên trái, tên map/tọa độ bên phải).
   - **Hộp Thoại Dưới (Dialog Box)**: Rộng `224 px` (lề 8 px mỗi bên), cao `44–56 px` (chứa vừa **3 dòng `8x12`** với `lineHeight = 14 px`, ~26–30 ký tự/dòng). Hiển thị icon nhấp nháy `▼` góc phải dưới để bấm **`A` sang trang**, tránh cuộn dòng nhỏ li ti khó đọc trên màn 240×160.
   - **Menu / Danh Sách**: Dùng thanh chọn (`selection highlight`) cao `14–16 px/mục`, hiển thị **4–6 mục/trang** với tiêu đề ở trên (`16 px`) và gợi ý phím ở đáy (`14 px`: `A:Chọn  B:Thoát  L/R:Nhanh`).
3. **Kiểm Tra Tự Động Bằng Host Test**:
   - Đưa toàn bộ chuỗi đối thoại tiếng Việt dài tiêu biểu qua kiểm thử `HOST_QA_TEST` ([test_gba_smoke_template.cpp](../resources/qa/test_gba_smoke_template.cpp)) để xác nhận `GbaBitmapFont` ánh xạ đúng `100%` nguyên âm có dấu (`ă â ê ô ơ ư đ` + thanh) và không sinh ra mã glyph rỗng (`?`) hay tràn số sprite cho phép.
