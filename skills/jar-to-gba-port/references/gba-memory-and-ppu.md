# Ngân Sách Phần Cứng GBA, Kiến Trúc PPU & Kỷ Luật Bộ Nhớ Tĩnh

Game Boy Advance vận hành trên vi xử lý **ARM7TDMI 16.78 MHz** **không có FPU (phần cứng dấu phẩy động)** và **không có lệnh chia số nguyên phần cứng (`idiv`)**. Mọi game port từ J2ME (hoặc demake từ [mobile-2d-to-gba-demake](../../mobile-2d-to-gba-demake/SKILL.md)) phải tuân thủ nghiêm ngặt ngân sách phần cứng sau.

## 1. Bảng Ngân Sách Phần Cứng Cứng (Hard Hardware Budgets)

| Vùng Nhớ / Tài Nguyên | Dung Lượng Tối Đa | Vai Trò & Quy Tắc Sử Dụng Bắt Buộc |
| :--- | :--- | :--- |
| **IWRAM** (Internal Work RAM) | **32 KB** (`32,768 B`) | RAM 32-bit bus, 1 chu kỳ/truy cập. Chứa stack, `.data`/`.bss` mặc định (biến toàn cục/static), dữ liệu nội bộ của Butano, và hàm nóng (`BN_CODE_IWRAM` trong file `*.bn_iwram.cpp`). **Cấm để mảng lớn ở đây.** |
| **EWRAM** (External Work RAM) | **256 KB** (`262,144 B`) | RAM 16-bit bus, 2 wait state (chậm hơn IWRAM nhưng lớn gấp 8x). Đặt state game, map tiles động, entity pool, save buffer vào đây bằng `BN_DATA_EWRAM` (có khởi tạo) hoặc `BN_DATA_EWRAM_BSS` (khởi tạo 0). |
| **VRAM** (Video RAM) | **96 KB** tổng | Chia cố định trong Mode 0/1: **64 KB BG VRAM** (tile + tilemap nền) + **32 KB OBJ VRAM** (tile sprite OAM). |
| **OAM** (Object Attribute Memory) | **1 KB** = **128 entries** | Tối đa **128 sprite phần cứng** đồng thời, **32 ma trận affine** dùng chung, và giới hạn **1210 chu kỳ render OBJ mỗi scanline** (954 nếu bật H-Blank Interval Free) — quá ngưỡng thì sprite cuối scanline bị mất. |
| **Palette RAM (PRAM)** | **1 KB** (`512 B` BG + `512 B` OBJ) | **256 màu RGB555** cho BG + **256 màu RGB555** cho OBJ. Chế độ **4bpp** cho 16 bảng x 16 màu (index `0` trong suốt); **8bpp** chỉ có 1 bảng 256 màu dùng chung. |
| **ROM** (Game Pak) | **32 MB** (`33,554,432 B`) | Chứa code, dữ liệu `const`/`constexpr`, asset `grit` (`.bmp`), audio Maxmod (`.wav`/`.mod`). **Dữ liệu `const` nằm ở ROM tiêu tốn 0 byte RAM.** |
| **SRAM** | **32 KB** (`32,768 B`, `bn::sram::size()`) | Lưu trữ bền vững (`RecordStore` / save slot) qua `GbaSave` + `bn::sram`. Bus **8-bit**: chỉ truy cập từng byte (Butano lo việc này). Cart Flash 64/128 KB hay EEPROM không được `bn::sram` hỗ trợ. |

> Script [build_and_verify_gba.sh](../scripts/build_and_verify_gba.sh) chạy `arm-none-eabi-size -A` sau mỗi lần biên dịch và **ép lỗi (fail build)** ngay nếu vượt ngưỡng IWRAM `> 32,768 B`, EWRAM `> 262,144 B`, hoặc ROM `> 33,554,432 B` (đồng thời cảnh báo khi IWRAM `> 28 KiB` hoặc EWRAM `> 240 KiB`).

---

## 2. So Sánh Chế Độ PPU: Mode 0 / Mode 1 vs Mode 3 / Mode 4

| Chế Độ PPU | Cấu Hình Lớp | Chiếm VRAM | Tốc Độ CPU (16.78 MHz) | Đánh Giá Cho Port J2ME / 2D Demake |
| :--- | :--- | :--- | :--- | :--- |
| **Mode 0 (Khuyên dùng mặc định)** | **4 Regular BG** (cuộn/ưu tiên phần cứng) + **128 OAM Sprite** | 64 KB BG + 32 KB OBJ | **Cực nhanh**: PPU tự ghép tile, CPU chỉ cập nhật tọa độ/frame | **Tối ưu nhất** cho J2ME `TiledLayer` + `Sprite` + HUD. Đạt 60 FPS ổn định trên mọi game RPG/Action/Platformer. |
| **Mode 1** | **2 Regular BG** + **1 Affine BG** (xoay/zoom nền) + **128 OAM** | 64 KB BG + 32 KB OBJ | Nhanh (giảm 1 lớp BG thường) | Chỉ dùng khi cần nền xoay/Mode-7 (đua xe, bản đồ xoay). |
| **Mode 3 (Bitmap 16bpp)** | 1 framebuffer `240x160` RGB555 (`76,800 B = 75 KB`) | **75 KB** (không thể double-buffer, OBJ chỉ còn 16 KB) | **Rất chậm**: CPU phải ghi `38,400` halfword mỗi frame, dễ xé hình | **Cấm dùng cho gameplay.** Chỉ dùng tạm cho màn logo tĩnh nếu cần. |
| **Mode 4 (Bitmap 8bpp)** | 2 framebuffer `240x160` 8bpp (`37.5 KB x 2 = 75 KB`, palette 256 màu) | **75 KB** (OBJ chỉ còn 16 KB, tile 512–1023) | **Chậm**: Vẽ pixel mềm (`Graphics::drawLine/fillRect`) tốn >100% CPU nếu nhiều lớp | Chỉ cân nhắc nếu game gốc thuần vẽ vector/raycaster không dùng tile, và vẫn phải viết blitter bằng ASM/IWRAM. |

### Quy tắc Asset `grit` & Butano cho Mode 0:
1. **Ưu tiên `4bpp` (16 màu/palette)** thay vì `8bpp` (256 màu): Tiết kiệm **50% VRAM** và **50% băng thông DMA**, đồng thời cho phép dùng 16 bảng màu độc lập cho BG và 16 bảng màu cho OBJ (hiệu ứng nhấp nháy trúng đòn, đổi màu quái, đổi màu chữ bằng palette khác).
2. **Kích thước hợp lệ theo Butano**: Sprite đơn phải là một trong 12 `bn::sprite_shape_size`: vuông `8x8`, `16x16`, `32x32`, `64x64`; ngang `16x8`, `32x8`, `32x16`, `64x32`; dọc `8x16`, `8x32`, `16x32`, `32x64` (sheet nhiều frame dùng `--sprite-frame GLOB=WxH` để xếp dọc kèm trường `"height"` trong `.json`). Ảnh BMP phải là 16 hoặc 256 màu, không nén, màu đầu tiên của palette là màu trong suốt. [prepare_gba_assets.py](../resources/prepare_gba_assets.py) tự động pad sprite đơn lên shape hợp lệ gần nhất, pad `regular_bg` lên bội số `256x256` và gán màu trong suốt vào **palette index `0`**.
3. **Kích thước Regular BG**: Phần cứng chỉ có map `256x256`, `512x256`, `256x512`, `512x512 px` (tối đa `64x64` tiles), và mỗi `regular_bg` của Butano tối đa **1024 tile** khác nhau. Butano hỗ trợ "big" BG (bội số 256, tới 16384 px) bằng cách tự stream map theo camera nhưng tốn CPU hơn; với map J2ME dạng tile, tốt hơn là dựng `bn::regular_bg_map_ptr` động từ bảng tile gốc trong ROM thay vì nạp một ảnh PNG khổng lồ.

---

## 3. Toán Học Dấu Phẩy Tĩnh (`bn::fixed`) & Tránh Phép Chia

Trên ARM7TDMI, phép tính `float`/`double` bị giả lập bằng phần mềm (tốn hàng trăm chu kỳ CPU) và phép `/` dùng hàm thư viện `__aeabi_idiv` rất chậm.

1. **Dùng `bn::fixed` (Q20.12) hoặc `gba_engine::FixedQ12`**:
   - Với `HOST_QA_TEST` (chạy trên host không có Butano), [GbaTypes.hpp](../resources/gba_engine/GbaTypes.hpp) cung cấp `FixedQ12` tương thích API với `bn::fixed`.
   - Tuyệt đối không dùng `float`/`double` trong vòng lặp tick game, vật lý, hay nội suy tọa độ.
2. **Thay phép chia lũy thừa 2 bằng `floorDivPow2` / `floorDiv16`**:
   - Giống lỗi kinh điển khi port J2ME: Java `v >> 4` chia làm tròn xuống âm vô cực (`-4 >> 4 == -1`), trong khi C++ `-4 / 16 == 0` gây kẹt camera khi đi sang trái/lên trên.
   - Dùng `gba_engine::floorDivPow2(v, shift)` / `gba_engine::floorDiv16(v)` (chỉ dùng dịch bit, **0 phép chia**, **0 gọi `__aeabi_idiv`**).
3. **Thay dịch trái số âm bằng phép nhân**:
   - Đổi `dir << k` (UBSan undefined behavior khi `dir < 0`) thành `dir * (1 << k)`.

---

## 4. Mẫu Cấp Phát Tĩnh (`StaticPool`) & Đặt Code/Data Vào `EWRAM` / `IWRAM`

### A. Static Pool Thay Cho `new` / `std::vector`
Mọi danh sách thực thể (quái, đạn, hiệu ứng, vật phẩm, glyph HUD) phải có trần cứng tại compile-time qua `StaticPool<T, Capacity>` trong [GbaTypes.hpp](../resources/gba_engine/GbaTypes.hpp):

```cpp
// Đặt toàn bộ pool lớn vào 256 KB EWRAM, tuyệt đối không để tràn 32 KB IWRAM.
// GBA_EWRAM_BSS = BN_DATA_EWRAM_BSS (section .sbss, crt0 tự xóa về 0, không tốn ROM) trên GBA,
// rỗng khi chạy HOST_QA_TEST. Dùng GBA_EWRAM_DATA (= BN_DATA_EWRAM) cho dữ liệu có giá trị khởi tạo khác 0.
GBA_EWRAM_BSS gba_engine::StaticPool<Enemy, 64> g_enemies;
GBA_EWRAM_BSS gba_engine::StaticPool<Projectile, 48> g_projectiles;
```

- Khi hết chỗ (`pool.full()`), bỏ qua hiệu ứng trang trí (tuyết, chữ bay) thay vì crash hoặc cấp phát thêm.
- Trước khi nạp map mới, gọi `.clear()` (sau khi đã `.reset()` mọi `bn::sprite_ptr` giữ trong pool).

### B. Quy Tắc Đặt `BN_DATA_EWRAM` / `BN_DATA_EWRAM_BSS` (`GBA_EWRAM_DATA` / `GBA_EWRAM_BSS`), `BN_CODE_IWRAM` (`GBA_IWRAM_CODE`), và `const` ROM

| Dữ Liệu / Hàm | Macro / Từ Khóa | Vùng Nhớ Đích | Lý Do |
| :--- | :--- | :--- | :--- |
| Bảng tra cứu, dữ liệu map gốc, `GbaFontGlyphs.inc` | `constexpr` / `const` (không khởi tạo động) | **ROM (32 MB)** | Không tốn 1 byte RAM nào; đọc trực tiếp từ cartridge. |
| Mảng map động, danh sách entity, buffer save, state UI | `GBA_EWRAM_BSS` / `BN_DATA_EWRAM_BSS` (khởi tạo 0) hoặc `GBA_EWRAM_DATA` / `BN_DATA_EWRAM` | **EWRAM (256 KB)** | Tránh làm đầy 32 KB IWRAM (lỗi `.bss`/`.data` overflow). |
| Vòng lặp va chạm AABB, giải nén tile hàng loạt, thuật toán tìm đường nóng | `BN_CODE_IWRAM` / `GBA_IWRAM_CODE` + định nghĩa trong file `*.bn_iwram.cpp` | **IWRAM (32 KB)** | Butano biên dịch file `*.bn_iwram.cpp` thành mã ARM 32-bit (`-marm -mlong-calls`), chạy không bị wait-state của ROM; chỉ dùng cho hàm thật sự nóng khi `bn::core::last_cpu_usage()` vượt ~85%. |
| Hàm logic game thông thường | Mặc định (Thumb 16-bit trong ROM) | **ROM (32 MB)** | Tiết kiệm IWRAM tối đa. |

### C. Kiểm Tra Bằng `arm-none-eabi-size` & `bn::core::last_cpu_usage()`
- Chạy `arm-none-eabi-size -A <TARGET>.elf` (file `.elf`/`.gba` nằm ở thư mục gốc project, `build/` chỉ chứa object) hoặc dùng [build_and_verify_gba.sh](../scripts/build_and_verify_gba.sh) để soi kích thước theo địa chỉ: IWRAM `0x03000000` (`.iwram`, `.data`, `.bss`), EWRAM `0x02000000` (`.ewram`, `.sbss`), ROM `0x08000000` (`.text`, `.rodata`, asset).
- Trong lúc chạy game, `GbaDisplay::updateCpuBudget()` đọc `bn::core::last_cpu_usage()`: nếu `warn` (`>= 85%`) hoặc `critical` (`>= 100%`), giảm số hạt hiệu ứng, tách cập nhật AI không quan trọng sang tick chẵn/lẻ, hoặc chuyển inner-loop sang `GBA_IWRAM_CODE` / `BN_CODE_IWRAM`.
