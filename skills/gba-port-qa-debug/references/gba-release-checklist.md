# Checklist Tiền Phát Hành Bản Port GBA (`Butano` + `devkitARM`)

Chạy đủ **100%** danh sách dưới đây trước khi kết luận bàn giao ROM `.gba`. Tham chiếu bắt buộc: [strict-1to1-fidelity-rules.md](../../jar-to-gba-port/references/strict-1to1-fidelity-rules.md) (`R0`–`R10`), [port-audit-manifest-schema.md](../../jar-to-gba-port/references/port-audit-manifest-schema.md), [verify_port_fidelity.py](../../jar-to-gba-port/scripts/verify_port_fidelity.py) và [test_parity_template.cpp](../../jar-to-gba-port/resources/qa/test_parity_template.cpp).

---

## Section A: Strict 1:1 Content & Fidelity Release Gates (ZERO-TOLERANCE — CHẶN PHÁT HÀNH NẾU THIẾU BẤT KỲ Ô NÀO!)

> [!CAUTION]
> **Không chấp nhận thỏa hiệp tốc độ đổi lấy chất lượng (`R0`).** Nếu bất kỳ mục nào dưới đây chưa đạt, **CHẶN PHÁT HÀNH** và sửa tận gốc trước khi bàn giao.

### A1. Audit Manifest & Cổng Kiểm Tra Tự Động (`R0`, `R1`, `R10`)
- [ ] `PORT_AUDIT_MANIFEST.json` hoàn chỉnh 100% theo `schema_version: "1.0"` (`playable_characters`, `game_states`, `maps`, `java_class_inventory`, `binary_assets_inventory`, `formulas_and_mechanics`, `save_schema`, `hardware_deviations`).
- [ ] Chạy `python3 ../../jar-to-gba-port/scripts/verify_port_fidelity.py --strict --project-dir <project_dir>` đạt **exit code 0** (**0 lỗi**, **0 cảnh báo chặn**).

### A2. Kiểm Kê 100% Mã Nguồn Decompile & Tài Nguyên Nhị Phân (`R1`)
- [ ] **100% file/class `.java` đã decompile** (`decompiled_java/src_vineflower/`, có đối chiếu `src_cfr/` ở các đoạn bytecode rối) được kê khai đầy đủ trong `java_class_inventory` với trạng thái hợp lệ (`ported` | `merged_into` | `platform_replaced` | `stripped_sms_drm`) cùng `target` và `notes` cụ thể — **0 class bị bỏ qua âm thầm**.
- [ ] **0 file dữ liệu/map/nhị phân gốc** (`.map`, `.dat`, `.bin`, `.lvl`, `.tmx`, `.pak`, `.ui`, `.str`, `.tbl`...) bị bỏ sót ngoài `binary_assets_inventory` (`parsed_at_runtime` | `converted_offline` | `stripped_unused`).

### A3. Danh Sách Nhân Vật Chơi Được & Màn Chọn Nhân Vật 1:1 (`R2`)
- [ ] Số lượng nhân vật chơi được (`playable_characters.exact_count`) khớp chính xác hằng/ký hiệu C++ (`cpp_count_symbol`, ví dụ `kPlayableCharacterCount`) và khớp nguồn gốc (`source_evidence`) — **ZERO nhân vật tự bịa, thêm thừa hoặc bớt thiếu** (ví dụ: game gốc chỉ có **2** nhân vật thì bản GBA và màn chọn nhân vật chỉ được có đúng **2**, tuyệt đối không sinh nhân vật thứ 3+).
- [ ] Tên, chỉ số khởi đầu (HP/MP/ATK/DEF/tốc độ), sprite, chân dung, animation, kỹ năng/trang bị ban đầu và biên cuộn con trỏ màn chọn nhân vật (`0 .. exact_count - 1`) khớp bản gốc **1:1**.

### A4. Bản Đồ, Tilemap, Va Chạm, Warp & Spawn 1:1 (`R3`)
- [ ] **MỌI map gốc** (`0 .. maps.exact_count - 1`) đều được nạp từ **dữ liệu nhị phân/tài nguyên gốc thật (`raw_asset`) qua parser thật (`ByteReader`)** — **ZERO mảng map viết tay hoặc mô phỏng xấp xỉ**.
- [ ] Đã kiểm chứng từng map: kích thước (`width x height`), đọc signed `readByte()` vs unsigned `readUByte()`, endianness, giải nén RLE/LZ/zlib, `reader.eof()` sạch (0 byte rác dư/thiếu), thứ tự vẽ layer (BG/mid/FG/overhead), chỉ số cuộn âm bằng `floorDiv16`/`floorDivPow2`, bitmask va chạm, tọa độ nguồn/đích của toàn bộ warp/cổng (`targetMapId < exact_count`), trigger zone, bảng spawn NPC/quái/vật phẩm/boss và giới hạn camera.

### A5. Máy Trạng Thái Game & Luồng Chuyển Màn 1:1 (`R4`)
- [ ] `enum class GameState` và bảng chuyển trạng thái khớp bản gốc **100%** (title, character select, gameplay, pause, shop/inventory, dialog/cutscene, battle, save/load, game over, victory...) — **0 trạng thái tự bịa, bị gộp, bị bỏ hoặc sai thứ tự**.
- [ ] Mọi chuyển trạng thái đi qua luồng `onExit` -> `GbaInput::clearEventQueue()` + `GbaInput::resetAllState()` (đóng `GbaQuickWheel`, nhả sạch phím ảo) -> dọn OAM/BG -> snap camera (`interp.valid = false`) -> `onEnter` (reset timer, đổi BGM); các opcode cutscene/sự kiện giữ nguyên giá trị trả về chuyển map/trạng thái.

### A6. Công Thức, Vật Lý, AI, Animation, Cutscene, Chuỗi & Save Schema 1:1 (`R5`–`R8`)
- [ ] Mọi công thức chiến đấu, sát thương, chí mạng, EXP, lên cấp, kinh tế/cửa hàng, vật lý (`FixedQ12`), hitbox/hurtbox và RNG bảo toàn đúng phép toán số nguyên & thứ tự cắt đuôi Java (`/` vs `>>`, signed vs unsigned) với `verified_vectors: true`.
- [ ] Toàn bộ máy trạng thái AI quái/boss (tầm phát hiện, cooldown, giai đoạn boss), mảng frame/thời lượng/anchor/transform animation (`GbaGraphics::decomposeTransform`) và 100% opcode kịch bản/cutscene (`switch(opcode)`) khớp bản gốc.
- [ ] Toàn bộ chuỗi lời thoại/menu giữ nguyên văn từ bảng chuỗi gốc (chỉ gỡ cổng SMS/IAP/DRM/`vnđ` và cập nhật hướng dẫn phím sang GBA); toàn bộ ID BGM/SFX + cờ lặp (`loopCount`) và cấu trúc lưu `RecordStore` -> `GbaSave` SRAM (thứ tự trường, kiểu dữ liệu, giá trị mặc định) khớp bản gốc **1:1**.

### A7. Parity Host Tests (ASan/UBSan) & Anti-Shortcut Hygiene (`R0`, `R10`)
- [ ] `qa/test_parity.cpp` (tùy biến từ [test_parity_template.cpp](../../jar-to-gba-port/resources/qa/test_parity_template.cpp) với dữ liệu thật của game: `testPlayableCharacterParity`, `testAllMapsParity`, `testStateMachineParity`, `testFormulaGoldenVectors`, `testSaveRoundTripParity`) biên dịch sạch **0 warnings** và **100% pass** dưới `g++ -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror` + **ASan/UBSan**.
- [ ] **0 từ khóa cắt xén / stub** trong `src/`: không còn `TODO`, `FIXME`, `XXX`, `HACK`, `STUB`, `PLACEHOLDER`, `NOT IMPLEMENTED`, `SIMPLIFIED`, `DUMMY_MAP`, `FAKE_CHAR`, `MOCK_`.

### A8. Báo Cáo `FIDELITY_REPORT.md` & Chơi Thử Trực Quan Trên `mGBA` (`R9`, `R10`)
- [ ] `FIDELITY_REPORT.md` hoàn tất với **0 ô `- [ ]` chưa đánh dấu**; mọi khác biệt phần cứng GBA bắt buộc (nếu có) đã ghi rõ trong `hardware_deviations` và được người dùng phê duyệt trước khi bàn giao.
- [ ] Đã chơi thử và xác minh trực quan trên **mGBA** toàn tuyến: **boot -> title -> character select (đúng số nhân vật gốc) -> các map thật (tile, va chạm, warp, spawn) -> pause/menu/shop/dialog -> save vào SRAM -> reset ROM -> reload khôi phục đúng trạng thái**.

---

## Section B: Cổng Phần Cứng GBA, PPU, Bộ Nhớ, Âm Thanh, SRAM & `mGBA`

### 1. Biên Dịch & Vệ Sinh Code C++20/23
- [ ] Biên dịch sạch với Butano (`-std=c++23 -fno-rtti -fno-exceptions` cùng bộ warning nghiêm ngặt của Butano) và cổng kiểm tra của [build_and_verify_gba.sh](../../jar-to-gba-port/scripts/build_and_verify_gba.sh): **0 warnings**, **0 errors** trong `src/`.
- [ ] **Zero heap allocation**: không dùng `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`; toàn bộ danh sách động dùng `StaticPool<T, Capacity>`, `bn::vector<T, N>`, `bn::string<N>`, hoặc mảng kích thước cố định.
- [ ] **Không soft-float**: kiểm tra `arm-none-eabi-nm <target>.elf` không chứa `__aeabi_f*` / `__aeabi_d*`; thay toàn bộ `float`/`double`/`<cmath>` bằng `bn::fixed` / `FixedQ12`.
- [ ] Thay chia âm bằng `floorDiv16` / `floorDivPow2`, thay dịch bit trái số âm (`dir << k`) bằng `dir * (1 << k)`, kiểm tra chỉ số mảng trong biên trước mọi truy cập.
- [ ] Xóa sạch cổng kích hoạt SMS, giới hạn chơi thử (`Midlet.a`), chuỗi `"vnđ"`, và hướng dẫn phím Desktop/điện thoại cũ.

### 2. Ngân Sách Bộ Nhớ Phần Cứng (`arm-none-eabi-size -A <target>.elf` & `build/<target>.map`)
- [ ] **IWRAM (`0x03000000`, 32 KB / 32,768 bytes)**: `.iwram + .bss + .data + .init_array + .fini_array` ≤ **28 KiB** (`28,672 B`), chừa tối thiểu 4 KiB cho stack user/IRQ (`__sp_usr`/`__sp_irq`).
- [ ] **EWRAM (`0x02000000`, 256 KB / 262,144 bytes)**: `.ewram + .sbss` ≤ **240 KiB** (`245,760 B`); buffer/pool lớn khởi tạo 0 gắn `GBA_EWRAM_BSS` (`BN_DATA_EWRAM_BSS`, nằm trong `.sbss` không tốn ROM), dữ liệu khởi tạo khác 0 gắn `GBA_EWRAM_DATA` (`BN_DATA_EWRAM`).
- [ ] **ROM (`0x08000000`, 32 MB / 33,554,432 bytes)**: tổng dung lượng file `<target>.gba` ≤ **32 MiB**; bảng tra cứu, font glyph (`GbaFontGlyphs.inc`), mảng nhị phân map gốc và metadata đều là `constexpr`/`const` nằm trong `.rodata`.

### 3. PPU (`240x160`), `grit` & Hiệu Năng CPU (60 FPS)
- [ ] **OAM (128 sprites)**: `bn::sprites::used_items_count()` ≤ **112/128** ở cảnh đông nhất (combat + HUD + Quick-Wheel), giải phóng `bn::optional<bn::sprite_ptr>` khi entity ra khỏi khung `240x160`.
- [ ] **VRAM**: kiểm tra `bn::sprite_tiles::available_tiles_count()` (**32 KB OBJ VRAM** = 1024 tiles 4bpp) và `bn::bg_tiles::available_tiles_count()` / `bn::bg_maps::available_cells_count()` (**64 KB BG VRAM** = 32 block × 2 KB dùng chung cho BG tiles và BG tilemaps; mỗi regular BG tối đa 1024 tiles); ưu tiên `4bpp` và dùng chung `sprite_tiles_item` / `sprite_palette_item`.
- [ ] **`grit` & Palette**: mọi `sprite` đúng 12 kích thước OAM hợp lệ (`8x8..64x64`, strip nhiều frame khai báo `"height"`), mọi `regular_bg` có cả chiều rộng lẫn chiều cao **chia hết cho 256** (`256x256`, `512x256`, `256x512`, `512x512`, ≤ 1024 tiles), BMP không nén với index `0` là màu trong suốt (`#FF00FF` / alpha = 0), không lỗi loang màu do xung đột palette 4bpp/8bpp.
- [ ] **CPU & Mode 0**: chạy Mode 0 tiled BG + OAM sprites (không software blit Mode 3/4); hàm nóng cần biên dịch ARM 32-bit trong IWRAM (`-marm -mlong-calls`) đặt trong file `*.bn_iwram.cpp` cùng `GBA_IWRAM_CODE` (`BN_CODE_IWRAM`); `bn::core::last_cpu_usage()` (`GbaDisplay::updateCpuBudget()`) < **0.85** và `bn::core::last_missed_frames() == 0` khi chơi bình thường.
- [ ] **Display Mode (`GbaDisplay`)**: kiểm tra `ViewportMode::Crop`, `PanCamera`, `Fit` từ độ phân giải gốc (`128x160`, `176x208`, `240x320` hoặc mobile `WxH`) sang `240x160` không cắt mất HUD hay nhân vật.

### 4. Điều Khiển D-Pad & L/R Quick-Wheel (`GbaInput` + `GbaQuickWheel`)
- [ ] D-pad, `A` (`FIRE -5`), `B` (`RSK -7` / Quay lại), `Select` (`LSK -6`), `Start` (`RSK -7` / Tạm dừng) ánh xạ chuẩn mã phím J2ME / sơ đồ demake.
- [ ] Giữ `L` (`Radial8`) hoặc `R` (`Keypad3x4`) mở Quick-Wheel chọn `0..9`, `*`, `#`: không làm nhân vật tự di chuyển/đánh trong lúc đang chọn wheel; nhả `L`/`R` hoặc gọi `GbaInput::resetAllState()`/`clearEventQueue()` phát key-release sạch (không kẹt phím).
- [ ] Chỉ dẫn phím trong game khớp điều khiển GBA (`D-Pad, A/B, L/R Quick-Wheel, Start/Select`).

### 5. Âm Thanh Maxmod (`GbaAudio`) & Lưu Game SRAM (`GbaSave`)
- [ ] SFX `.wav` (`bn::sound_items::*`) chuẩn **mono, 8-bit unsigned PCM (`pcm_u8`), 16000 Hz** (khớp mặc định `BN_CFG_AUDIO_MIXING_RATE_16_KHZ`, hoặc 22050 Hz) không metadata rác, không rè/nổ DMA; BGM (`bn::music_items::*`) dùng tracker `.mod`/`.xm`/`.s3m`/`.it` nhẹ ROM và giới hạn số kênh SFX đồng thời (`BN_CFG_AUDIO_MAX_SOUND_CHANNELS = 4`).
- [ ] `GbaSave` ghi/đọc qua `bn::sram` (`<= 32 KB`, `4 x 8 KB` slots) có **magic `"JGB1"` + version + CRC16 + CRC32**; xác nhận ROM có chuỗi nhận diện SRAM (`grep -ao 'SRAM_V[0-9]*' <target>.gba` -> `SRAM_V113`); SRAM trắng (`0xFF`) hoặc sai CRC tự phục hồi về mặc định sạch sẽ, không crash.

### 6. UI Tiếng Việt Bitmap Font (`240x160`)
- [ ] Pre-baked 4bpp bitmap font (`gen_vn_font_gba.py` -> `graphics/vn_font.json` kiểu `"sprite"`, `height: 16` -> `bn::sprite_items::vn_font`, kèm `GbaFontGlyphs.inc`) hiển thị đủ `ăâêôơưđ` + 5 dấu thanh và fallback chữ hoa có dấu sang chữ thường giữ nguyên dấu (`À->à`, `Đ->đ`, `Ự->ự`, rồi `'?'`) khi dùng `--no-uppercase-accents`, không lỗi glyph rỗng/ô vuông.
- [ ] Tự động ngắt dòng vừa khung `240x160` (chiều rộng văn bản ≤ 224px), không rớt ký tự cuối dòng, không cạn OAM sprite khi mở hộp thoại dài (chỉ cập nhật sprite chữ khi nội dung đổi).

### 7. Kiểm Thử Tự Động (`HOST_QA_TEST`), Cổng Fidelity & Soak Test Trên `mGBA`
- [ ] Chạy unit + parity test trên host (`../../jar-to-gba-port/scripts/build_and_verify_gba.sh --host-tests <project_dir>`, biên dịch `g++ -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror` + các warning của Butano + ASan/UBSan với cả `test_gba_smoke_template.cpp` và `qa/test_parity.cpp`): **0 warnings, 100% pass**.
- [ ] Chạy `../../jar-to-gba-port/scripts/build_and_verify_gba.sh [--docker] --with-host-tests --fidelity-gate <project_dir>` đạt **0 warnings** trong `src/`, **exit 0** ở `verify_port_fidelity.py --strict`, đạt toàn bộ ngưỡng `arm-none-eabi-size`, và qua smoke test `mgba` + GDB (`120` khung hình `bn::core::update()` không treo/assert).
- [ ] Soak test trực tiếp trên `mGBA` (60–120 giây): đi qua các map/cửa, combat, bật/tắt Quick-Wheel liên tục, Save -> Reset ROM -> Load lại từ SRAM; xác nhận 0 crash, 0 softlock, 0 rò rỉ OAM/VRAM.
