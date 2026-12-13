# Ngân Sách Phần Cứng GBA, Kiến Trúc PPU & Kỷ Luật Bộ Nhớ Tĩnh

Game Boy Advance vận hành trên vi xử lý **ARM7TDMI 16.78 MHz** **không có FPU (phần cứng dấu phẩy động)** và **không có lệnh chia số nguyên phần cứng (`idiv`)**. Mọi game port từ J2ME (hoặc demake từ [mobile-2d-to-gba-demake](../../mobile-2d-to-gba-demake/SKILL.md)) phải tuân thủ nghiêm ngặt ngân sách phần cứng sau.

## 1. Bảng Ngân Sách Phần Cứng Cứng (Hard Hardware Budgets)

| Vùng Nhớ / Tài Nguyên | Dung Lượng Tối Đa | Vai Trò & Quy Tắc Sử Dụng Bắt Buộc |
| :--- | :--- | :--- |
| **IWRAM** (Internal Work RAM) | **32 KB** (`32,768 B`) | RAM tốc độ 1-cycle (32-bit bus). Chứa stack, biến toàn cục mặc định nhỏ, con trỏ hệ thống Butano, và hàm nóng (`BN_CODE_IWRAM`). **Cấm để mảng lớn ở đây.** |
| **EWRAM** (External Work RAM) | **256 KB** (`262,144 B`) | RAM 16-bit bus (chậm hơn IWRAM nhưng lớn gấp 8x). Đặt toàn bộ state game, map tiles động, entity pool, save buffer vào đây bằng `BN_DATA_EWRAM`. |
| **VRAM** (Video RAM) | **96 KB** tổng | Chia cố định trong Mode 0/1: **64 KB BG VRAM** (tile + tilemap nền) + **32 KB OBJ VRAM** (tile sprite OAM). |
| **OAM** (Object Attribute Memory) | **128 entries** | Tối đa **128 sprite phần cứng** hiển thị đồng thời (trong đó tối đa **32 ma trận affine** chia sẻ và giới hạn ~**1,210 OBJ pixel/scanline**). |
| **Palette RAM (PRAM)** | **1 KB** (`512 B` BG + `512 B` OBJ) | **256 màu RGB555** cho BG + **256 màu RGB555** cho OBJ. Chế độ **4bpp** cho 16 bảng x 16 màu (index `0` trong suốt); **8bpp** chỉ có 1 bảng 256 màu dùng chung. |
| **ROM** (Game Pak) | **32 MB** (`33,554,432 B`) | Chứa code, dữ liệu `const`/`constexpr`, asset `grit` (`.bmp`), audio Maxmod (`.wav`/`.mod`). **Dữ liệu `const` nằm ở ROM tiêu tốn 0 byte RAM.** |
| **SRAM** | **32 KB** (`32,768 B`) | Lưu trữ bền vững (`RecordStore` / save slot) qua `GbaSave`. |

> Script [build_and_verify_gba.sh](../scripts/build_and_verify_gba.sh) chạy `arm-none-eabi-size` sau mỗi lần biên dịch và **ép lỗi (fail build)** ngay nếu vượt ngưỡng IWRAM `> 32,768 B`, EWRAM `> 262,144 B`, hoặc ROM `> 33,554,432 B`.

---

## 2. So Sánh Chế Độ PPU: Mode 0 / Mode 1 vs Mode 3 / Mode 4

| Chế Độ PPU | Cấu Hình Lớp | Chiếm VRAM | Tốc Độ CPU (16.78 MHz) | Đánh Giá Cho Port J2ME / 2D Demake |
| :--- | :--- | :--- | :--- | :--- |
| **Mode 0 (Khuyên dùng mặc định)** | **4 Regular BG** (cuộn/ưu tiên phần cứng) + **128 OAM Sprite** | 64 KB BG + 32 KB OBJ | **Cực nhanh**: PPU tự ghép tile, CPU chỉ cập nhật tọa độ/frame | **Tối ưu nhất** cho J2ME `TiledLayer` + `Sprite` + HUD. Đạt 60 FPS ổn định trên mọi game RPG/Action/Platformer. |
| **Mode 1** | **2 Regular BG** + **1 Affine BG** (xoay/zoom nền) + **128 OAM** | 64 KB BG + 32 KB OBJ | Nhanh (giảm 1 lớp BG thường) | Chỉ dùng khi cần nền xoay/Mode-7 (đua xe, bản đồ xoay). |
| **Mode 3 (Bitmap 16bpp)** | 1 framebuffer `240x160` RGB555 (`75 KB`) | **75 KB** (không thể double-buffer, chỉ còn 16 KB OBJ) | **Rất chậm**: CPU phải ghi `38,400` halfword mỗi frame, dễ xé hình | **Cấm dùng cho gameplay.** Chỉ dùng tạm cho màn logo tĩnh nếu cần. |
| **Mode 4 (Bitmap 8bpp)** | 2 framebuffer `240x160` 8bpp (`38.4 KB x 2 = 76.8 KB`) | **76.8 KB** (còn vỏn vẹn 19.2 KB OBJ) | **Chậm**: Vẽ pixel mềm (`Graphics::drawLine/fillRect`) tốn >100% CPU nếu nhiều lớp | Chỉ cân nhắc nếu game gốc thuần vẽ vector/raycaster không dùng tile, và vẫn phải viết blitter bằng ASM/IWRAM. |

### Quy tắc Asset `grit` & Butano cho Mode 0:
1. **Ưu tiên `4bpp` (16 màu/palette)** thay vì `8bpp` (256 màu): Tiết kiệm **50% VRAM** và **50% băng thông DMA**, đồng thời cho phép dùng 16 bảng màu độc lập cho BG và 16 bảng màu cho OBJ (hiệu ứng nhấp nháy trúng đòn, đổi màu quái, tag màu chữ `#0..#7`).
2. **Căn lề bội số `8 px`**: Mọi tile BG và kích thước sprite hợp lệ trên GBA (`8x8`, `16x16`, `32x32`, `64x64`, `16x8`, `32x8`, `32x16`, `64x32`, ...) đều là bội số của `8 px`. [prepare_gba_assets.py](../resources/prepare_gba_assets.py) tự động pad/crop ảnh sang kích thước hợp lệ và gán màu trong suốt vào **palette index `0`**.
3. **Nén hoặc chia map lớn**: Một Regular BG kích thước tối đa phần cứng là `512x512 px` (`64x64` tiles). Với map J2ME rộng hơn `512x512`, stream tilemap vào một `bn::regular_bg_map_ptr` động kích thước `256x256` hoặc `512x256` theo camera (`floorDivPow2`) thay vì nạp cả ảnh PNG khổng lồ vào ROM.

---

## 3. Toán Học Dấu Phẩy Tĩnh (`bn::fixed`) & Tránh Phép Chia

Trên ARM7TDMI, phép tính `float`/`double` bị giả lập bằng phần mềm (tốn hàng trăm chu kỳ CPU) và phép `/` dùng hàm thư viện `__aeabi_idiv` rất chậm.

1. **Dùng `bn::fixed` (Q20.12) hoặc `engine::FixedQ12`**:
   - Với `HOST_QA_TEST` (chạy trên host không có Butano), [GbaTypes.hpp](../resources/gba_engine/GbaTypes.hpp) cung cấp `FixedQ12` tương thích API với `bn::fixed`.
   - Tuyệt đối không dùng `float`/`double` trong vòng lặp tick game, vật lý, hay nội suy tọa độ.
2. **Thay phép chia lũy thừa 2 bằng `floorDivPow2` / `floorDiv16`**:
   - Giống lỗi kinh điển khi port J2ME: Java `v >> 4` chia làm tròn xuống âm vô cực (`-4 >> 4 == -1`), trong khi C++ `-4 / 16 == 0` gây kẹt camera khi đi sang trái/lên trên.
   - Dùng `engine::floorDivPow2(v, shift)` / `engine::floorDiv16(v)` (chỉ dùng dịch bit, **0 phép chia**, **0 gọi `__aeabi_idiv`**).
3. **Thay dịch trái số âm bằng phép nhân**:
   - Đổi `dir << k` (UBSan undefined behavior khi `dir < 0`) thành `dir * (1 << k)`.

---

## 4. Mẫu Cấp Phát Tĩnh (`StaticPool`) & Đặt Code/Data Vào `EWRAM` / `IWRAM`

### A. Static Pool Thay Cho `new` / `std::vector`
Mọi danh sách thực thể (quái, đạn, hiệu ứng, vật phẩm, glyph HUD) phải có trần cứng tại compile-time qua `StaticPool<T, Capacity>` trong [GbaTypes.hpp](../resources/gba_engine/GbaTypes.hpp):

```cpp
// Đặt toàn bộ pool lớn vào 256 KB EWRAM, tuyệt đối không để tràn 32 KB IWRAM
// Dùng GBA_EWRAM_DATA (tương đương BN_DATA_EWRAM trên GBA, rỗng khi chạy HOST_QA_TEST)
GBA_EWRAM_DATA gba_engine::StaticPool<Enemy, 64> g_enemies;
GBA_EWRAM_DATA gba_engine::StaticPool<Projectile, 48> g_projectiles;
```

- Khi hết chỗ (`pool.full()`), bỏ qua hiệu ứng trang trí (tuyết, chữ bay) thay vì crash hoặc cấp phát thêm.
- Trước khi nạp map mới, gọi `.clear()` (sau khi đã `.reset()` mọi `bn::sprite_ptr` giữ trong pool).

### B. Quy Tắc Đặt `BN_DATA_EWRAM` (`GBA_EWRAM_DATA`), `BN_CODE_IWRAM` (`GBA_IWRAM_CODE`), và `const` ROM

| Dữ Liệu / Hàm | Macro / Từ Khóa | Vùng Nhớ Đích | Lý Do |
| :--- | :--- | :--- | :--- |
| Bảng tra cứu, dữ liệu map gốc, `GbaFontGlyphs.inc` | `constexpr` / `const` (không khởi tạo động) | **ROM (32 MB)** | Không tốn 1 byte RAM nào; đọc trực tiếp từ cartridge. |
| Mảng map động, danh sách entity, buffer save, state UI | `GBA_EWRAM_DATA` / `BN_DATA_EWRAM` | **EWRAM (256 KB)** | Tránh làm đầy 32 KB IWRAM (lỗi `.bss`/`.data` overflow). |
| Vòng lặp va chạm AABB, giải nén tile hàng loạt, thuật toán tìm đường nóng | `GBA_IWRAM_CODE` / `BN_CODE_IWRAM` | **IWRAM (32 KB)** | Thực thi ARM 32-bit 1-cycle không bị wait-state của ROM/EWRAM; chỉ gắn cho hàm thật sự nóng khi `bn::core::last_cpu_usage()` vượt ~85%. |
| Hàm logic game thông thường | Mặc định (Thumb 16-bit trong ROM) | **ROM (32 MB)** | Tiết kiệm IWRAM tối đa. |

### C. Kiểm Tra Bằng `arm-none-eabi-size` & `bn::core::last_cpu_usage()`
- Chạy `arm-none-eabi-size -A build/<target>.elf` hoặc dùng [build_and_verify_gba.sh](../scripts/build_and_verify_gba.sh) để soi chi tiết kích thước `.iwram`, `.ewram`, `.sbss`, `.bss`, `.rom`.
- Trong lúc chạy game, `GbaDisplay::updateCpuBudget()` đọc `bn::core::last_cpu_usage()`: nếu `warn` (`>= 85%`) hoặc `critical` (`>= 100%`), giảm số hạt hiệu ứng, tách cập nhật AI không quan trọng sang tick chẵn/lẻ, hoặc chuyển inner-loop sang `GBA_IWRAM_CODE` / `BN_CODE_IWRAM`.
