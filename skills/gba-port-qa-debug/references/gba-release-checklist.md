# Checklist Tiền Phát Hành Bản Port GBA (`Butano` + `devkitARM`)

Chạy đủ toàn bộ danh sách dưới đây trước khi kết luận bàn giao ROM `.gba`:

## 1. Biên Dịch & Vệ Sinh Code C++20/23
- [ ] Biên dịch sạch với Butano (`-std=c++23 -fno-rtti -fno-exceptions` cùng bộ warning nghiêm ngặt của Butano) và cổng kiểm tra của `build_and_verify_gba.sh`: **0 warnings**, **0 errors** trong `src/`.
- [ ] **Zero heap allocation**: không dùng `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`; toàn bộ danh sách động dùng `StaticPool<T, Capacity>`, `bn::vector<T, N>`, `bn::string<N>`, hoặc mảng kích thước cố định.
- [ ] **Không soft-float**: kiểm tra `arm-none-eabi-nm <target>.elf` không chứa `__aeabi_f*` / `__aeabi_d*`; thay toàn bộ `float`/`double`/`<cmath>` bằng `bn::fixed` / `FixedQ12`.
- [ ] Thay chia âm bằng `floorDiv16` / `floorDivPow2`, thay dịch bit trái số âm (`dir << k`) bằng `dir * (1 << k)`, kiểm tra chỉ số mảng trong biên trước mọi truy cập.
- [ ] Xóa sạch cổng kích hoạt SMS, giới hạn chơi thử (`Midlet.a`), chuỗi `"vnđ"`, và hướng dẫn phím Desktop/điện thoại cũ.

## 2. Ngân Sách Bộ Nhớ Phần Cứng (`arm-none-eabi-size -A <target>.elf` & `build/<target>.map`)
- [ ] **IWRAM (`0x03000000`, 32 KB / 32,768 bytes)**: `.iwram + .bss + .data + .init_array + .fini_array` ≤ **28 KiB** (`28,672 B`), chừa tối thiểu 4 KiB cho stack user/IRQ (`__sp_usr`/`__sp_irq`).
- [ ] **EWRAM (`0x02000000`, 256 KB / 262,144 bytes)**: `.ewram + .sbss` ≤ **240 KiB** (`245,760 B`); buffer/pool lớn khởi tạo 0 gắn `GBA_EWRAM_BSS` (`BN_DATA_EWRAM_BSS`, nằm trong `.sbss` không tốn ROM), dữ liệu khởi tạo khác 0 gắn `GBA_EWRAM_DATA` (`BN_DATA_EWRAM`).
- [ ] **ROM (`0x08000000`, 32 MB / 33,554,432 bytes)**: tổng dung lượng file `<target>.gba` ≤ **32 MiB**; bảng tra cứu, font glyph (`GbaFontGlyphs.inc`) và metadata map đều là `constexpr`/`const` nằm trong `.rodata`.

## 3. PPU (`240x160`), `grit` & Hiệu Năng CPU (60 FPS)
- [ ] **OAM (128 sprites)**: `bn::sprites::used_items_count()` ≤ **112/128** ở cảnh đông nhất (combat + HUD + Quick-Wheel), giải phóng `bn::optional<bn::sprite_ptr>` khi entity ra khỏi khung `240x160`.
- [ ] **VRAM**: kiểm tra `bn::sprite_tiles::available_tiles_count()` (**32 KB OBJ VRAM** = 1024 tiles 4bpp) và `bn::bg_tiles::available_tiles_count()` / `bn::bg_maps::available_cells_count()` (**64 KB BG VRAM** = 32 block × 2 KB dùng chung cho BG tiles và BG tilemaps; mỗi regular BG tối đa 1024 tiles); ưu tiên `4bpp` và dùng chung `sprite_tiles_item` / `sprite_palette_item`.
- [ ] **`grit` & Palette**: mọi `sprite` đúng 12 kích thước OAM hợp lệ (`8x8..64x64`, strip nhiều frame khai báo `"height"`), mọi `regular_bg` có cả chiều rộng lẫn chiều cao **chia hết cho 256** (`256x256`, `512x256`, `256x512`, `512x512`, ≤ 1024 tiles), BMP không nén với index `0` là màu trong suốt (`#FF00FF` / alpha = 0), không lỗi loang màu do xung đột palette 4bpp/8bpp.
- [ ] **CPU & Mode 0**: chạy Mode 0 tiled BG + OAM sprites (không software blit Mode 3/4); hàm nóng cần biên dịch ARM 32-bit trong IWRAM (`-marm -mlong-calls`) đặt trong file `*.bn_iwram.cpp` cùng `GBA_IWRAM_CODE` (`BN_CODE_IWRAM`); `bn::core::last_cpu_usage()` (`GbaDisplay::updateCpuBudget()`) < **0.85** và `bn::core::last_missed_frames() == 0` khi chơi bình thường.
- [ ] **Display Mode (`GbaDisplay`)**: kiểm tra `ViewportMode::Crop`, `PanCamera`, `Fit` từ độ phân giải gốc (`128x160`, `176x208`, `240x320`) sang `240x160` không cắt mất HUD hay nhân vật.

## 4. Điều Khiển D-Pad & L/R Quick-Wheel (`GbaInput` + `GbaQuickWheel`)
- [ ] D-pad, `A` (`FIRE -5`), `B` (`RSK -7` / Quay lại), `Select` (`LSK -6`), `Start` (`RSK -7` / Tạm dừng) ánh xạ chuẩn mã phím J2ME.
- [ ] Giữ `L` (`Radial8`) hoặc `R` (`Keypad3x4`) mở Quick-Wheel chọn `0..9`, `*`, `#`: không làm nhân vật tự di chuyển/đánh trong lúc đang chọn wheel; nhả `L`/`R` hoặc gọi `GbaInput::resetAllState()`/`clearEventQueue()` phát key-release sạch (không kẹt phím).
- [ ] Chỉ dẫn phím trong game khớp điều khiển GBA (`D-Pad, A/B, L/R Quick-Wheel, Start/Select`).

## 5. Âm Thanh Maxmod (`GbaAudio`) & Lưu Game SRAM (`GbaSave`)
- [ ] SFX `.wav` (`bn::sound_items::*`) chuẩn **mono, 8-bit unsigned PCM (`pcm_u8`), 16000 Hz** (khớp mặc định `BN_CFG_AUDIO_MIXING_RATE_16_KHZ`, hoặc 22050 Hz) không metadata rác, không rè/nổ DMA; BGM (`bn::music_items::*`) dùng tracker `.mod`/`.xm`/`.s3m`/`.it` nhẹ ROM và giới hạn số kênh SFX đồng thời (`BN_CFG_AUDIO_MAX_SOUND_CHANNELS = 4`).
- [ ] `GbaSave` ghi/đọc qua `bn::sram` (`<= 32 KB`, `4 x 8 KB` slots) có **magic `"JGB1"` + version + CRC16 + CRC32**; xác nhận ROM có chuỗi nhận diện SRAM (`grep -ao 'SRAM_V[0-9]*' <target>.gba` -> `SRAM_V113`); SRAM trắng (`0xFF`) hoặc sai CRC tự phục hồi về mặc định sạch sẽ, không crash.

## 6. UI Tiếng Việt Bitmap Font (`240x160`)
- [ ] Pre-baked 4bpp bitmap font (`gen_vn_font_gba.py` -> `graphics/vn_font.json` kiểu `"sprite"`, `height: 16` -> `bn::sprite_items::vn_font`, kèm `GbaFontGlyphs.inc`) hiển thị đủ `ăâêôơưđ` + 5 dấu thanh và fallback chữ hoa có dấu sang chữ thường giữ nguyên dấu (`À->à`, `Đ->đ`, `Ự->ự`, rồi `'?'`) khi dùng `--no-uppercase-accents`, không lỗi glyph rỗng/ô vuông.
- [ ] Tự động ngắt dòng vừa khung `240x160` (chiều rộng văn bản ≤ 224px), không rớt ký tự cuối dòng, không cạn OAM sprite khi mở hộp thoại dài (chỉ cập nhật sprite chữ khi nội dung đổi).

## 7. Kiểm Thử Tự Động (`HOST_QA_TEST`) & Soak Test Trên `mGBA`
- [ ] Chạy unit test trên host (`./scripts/build_and_verify_gba.sh --host-tests <project_dir>`, biên dịch `g++ -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror` + các warning của Butano + ASan/UBSan với `test_gba_smoke_template.cpp`): **0 warnings, 100% pass** (`ByteReader`, `floorDiv16`, `StaticPool`, `GbaInput`+`GbaQuickWheel`, `GbaSave` CRC, `GbaBitmapFont` UTF-8).
- [ ] Chạy `./scripts/build_and_verify_gba.sh [--docker] --with-host-tests <project_dir>` đạt **0 warnings** trong `src/`, toàn bộ ngưỡng `arm-none-eabi-size`, và qua smoke test `mgba` + GDB (`120` khung hình `bn::core::update()` không treo/assert).
- [ ] Soak test trực tiếp trên `mGBA` (60–120 giây): đi qua các map/cửa, combat, bật/tắt Quick-Wheel liên tục, Save -> Reset ROM -> Load lại từ SRAM; xác nhận 0 crash, 0 softlock, 0 rò rỉ OAM/VRAM.
