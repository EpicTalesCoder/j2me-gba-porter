# Checklist Tiền Phát Hành Bản Port GBA (`Butano C++20` + `devkitARM`)

Chạy đủ toàn bộ danh sách dưới đây trước khi kết luận bàn giao ROM `.gba`:

## 1. Biên Dịch & Vệ Sinh Code C++20
- [ ] Biên dịch sạch với `-std=c++20 -fno-rtti -fno-exceptions -Wall -Wextra -Werror`: **0 warnings**, **0 errors** trong `src/`.
- [ ] **Zero heap allocation**: không dùng `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`; toàn bộ danh sách động dùng `StaticPool<T, Capacity>` hoặc mảng kích thước cố định.
- [ ] **Không soft-float**: kiểm tra `arm-none-eabi-nm` không chứa `__aeabi_f*` / `__aeabi_d*`; thay toàn bộ `float`/`double`/`<cmath>` bằng `bn::fixed` / `FixedQ12`.
- [ ] Thay chia âm bằng `floorDiv16` / `floorDivPow2`, thay dịch bit trái số âm (`dir << k`) bằng `dir * (1 << k)`, kiểm tra chỉ số mảng trong biên trước mọi truy cập.
- [ ] Xóa sạch cổng kích hoạt SMS, giới hạn chơi thử (`Midlet.a`), chuỗi `"vnđ"`, và hướng dẫn phím Desktop/điện thoại cũ.

## 2. Ngân Sách Bộ Nhớ Phần Cứng (`arm-none-eabi-size` & `.map`)
- [ ] **IWRAM (32 KB / 32,768 bytes)**: `.iwram + .data + .bss + .sbss` ≤ **28 KB** (chừa tối thiểu 4 KB cho stack + IRQ).
- [ ] **EWRAM (256 KB / 262,144 bytes)**: `.ewram` ≤ **240 KB**; mọi state/pool/buffer lớn đều gắn `GBA_EWRAM_DATA` (`BN_DATA_EWRAM`).
- [ ] **ROM (32 MB / 33,554,432 bytes)**: tổng ROM `.gba` ≤ **32 MB**; bảng tra cứu, font glyph (`GbaFontGlyphs.inc`) và metadata map đều là `constexpr`/`const` nằm trong `.rodata`.

## 3. PPU (`240x160`), `grit` & Hiệu Năng CPU (60 FPS)
- [ ] **OAM (128 sprites)**: `bn::sprites::used_items_count()` ≤ **112/128** ở cảnh đông nhất (combat + HUD + Quick-Wheel), giải phóng `bn::sprite_ptr` khi entity ra khỏi khung `240x160`.
- [ ] **VRAM**: OBJ VRAM ≤ **32 KB** (1024 tiles 4bpp), BG VRAM ≤ **64 KB** (2048 tiles 4bpp); ưu tiên `4bpp` và dùng chung `sprite_tiles_item` / `sprite_palette_item`.
- [ ] **`grit` & Palette**: mọi sprite/BG căn lề bội số **8px** (kích thước OAM hợp lệ), index `0` là màu trong suốt (`#FF00FF` / alpha = 0), không lỗi loang màu do xung đột palette 4bpp/8bpp.
- [ ] **CPU & Mode 0**: chạy Mode 0 tiled BG + OAM sprites (không software blit Mode 3/4), hàm nóng gắn `GBA_IWRAM_CODE` (`BN_CODE_IWRAM`); `bn::core::last_cpu_usage()` (`GbaDisplay::updateCpuBudget()`) < **0.85** và `last_missed_frames() == 0` khi chơi bình thường.
- [ ] **Display Mode (`GbaDisplay`)**: kiểm tra `ViewportMode::Crop`, `PanCamera`, `Fit` từ độ phân giải gốc (`128x160`, `176x208`, `240x320`) sang `240x160` không cắt mất HUD hay nhân vật.

## 4. Điều Khiển D-Pad & L/R Quick-Wheel (`GbaInput` + `GbaQuickWheel`)
- [ ] D-pad, `A` (`FIRE -5`), `B` (`RSK -7` / Quay lại), `Select` (`LSK -6`), `Start` (`RSK -7` / Tạm dừng) ánh xạ chuẩn mã phím J2ME.
- [ ] Giữ `L` (`Radial8`) hoặc `R` (`Keypad3x4`) mở Quick-Wheel chọn `0..9`, `*`, `#`: không làm nhân vật tự di chuyển/đánh trong lúc đang chọn wheel; nhả `L`/`R` hoặc gọi `GbaInput::resetAllState()`/`clearEventQueue()` phát key-release sạch (không kẹt phím).
- [ ] Chỉ dẫn phím trong game khớp điều khiển GBA (`D-Pad, A/B, L/R Quick-Wheel, Start/Select`).

## 5. Âm Thanh Maxmod (`GbaAudio`) & Lưu Game SRAM (`GbaSave`)
- [ ] SFX `.wav` chuẩn **mono, 8-bit PCM, 16000 Hz** không metadata rác, không rè/nổ DMA; BGM dùng `.mod`/`.xm`/`.it` nhẹ ROM và giới hạn số kênh trộn đồng thời.
- [ ] `GbaSave` ghi/đọc qua `bn::sram` (`<= 32 KB`, `4 x 8 KB` slots) có **magic `"JGB1"` + version + CRC16 + CRC32**; SRAM trắng (`0xFF`) hoặc sai CRC tự phục hồi về mặc định sạch sẽ, không crash.

## 6. UI Tiếng Việt Bitmap Font (`240x160`)
- [ ] Pre-baked 4bpp bitmap font (`gen_vn_font_gba.py` -> `GbaFontGlyphs.inc`) hiển thị đủ `ăâêôơưđ` + 5 dấu thanh và fallback chữ hoa (`À->A`, `Đ->D`), không lỗi glyph rỗng/ô vuông.
- [ ] Tự động ngắt dòng vừa khung `240x160` (chiều rộng văn bản ≤ 224px), không rớt ký tự cuối dòng, không cạn OAM sprite khi mở hộp thoại dài (chỉ cập nhật sprite chữ khi nội dung đổi).

## 7. Kiểm Thử Tự Động (`HOST_QA_TEST`) & Soak Test Trên `mGBA`
- [ ] Chạy unit test trên host (`g++ -std=c++20 -Wall -Wextra -Werror -DHOST_QA_TEST` với `test_gba_smoke_template.cpp` qua `--host-tests`): **0 warnings, 100% pass** (`ByteReader`, `floorDiv16`, `StaticPool`, `GbaInput`+`GbaQuickWheel`, `GbaSave` CRC, `GbaBitmapFont` UTF-8).
- [ ] Chạy `./scripts/build_and_verify_gba.sh <project_dir>` đạt toàn bộ ngưỡng `arm-none-eabi-size` và qua smoke test `mgba`.
- [ ] Soak test trực tiếp trên `mGBA` (60–120 giây): đi qua các map/cửa, combat, bật/tắt Quick-Wheel liên tục, Save -> Reset ROM -> Load lại từ SRAM; xác nhận 0 crash, 0 softlock, 0 rò rỉ OAM/VRAM.
