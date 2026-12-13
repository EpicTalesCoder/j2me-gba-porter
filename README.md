# j2me-gba-porter

Plugin chuyên biệt (v1.1.0) cho việc port **1:1 nghiêm ngặt** game **J2ME / Java `.jar`** và demake game **2D Mobile (`.apk` / `.ipa`)** sang **Game Boy Advance (`.gba` ROM)** bằng **Butano + devkitARM** (mã nguồn tương thích C++20, biên dịch C++23 qua Butano với `-fno-exceptions -fno-rtti`, không cấp phát heap).

## Kiến Trúc Cốt Lõi: Modular Frontend -> Shared GBA Backend + Strict 1:1 Fidelity Gate

`j2me-gba-porter` tách rõ **Frontend bóc tách theo nền tảng nguồn** khỏi **Shared GBA Backend** dùng chung, đồng thời khóa chặt toàn bộ quy trình bằng bộ quy tắc & cổng kiểm định **Strict 1:1 Fidelity**:

```text
  rules/strict-1to1-fidelity.md (Rule cứng: Chất lượng trên tốc độ, cấm bịa nội dung / làm tắt)
  ═══════════════════════════════════════════════════════════════════════════════════════════════
  [.jar J2ME] ──► skills/jar-to-gba-port/ (Phase 1: Vineflower + CFR) ──┐
                                                                        ├──► HARD STOP: PORT_AUDIT_MANIFEST.json
  [.apk/.ipa] ──► skills/mobile-2d-to-gba-demake/                       │         │
                  (inspect_mobile_pkg.sh + Feasibility Gate + Demake) ──┘         ▼
                                                                      Shared GBA Backend
                                                                      (Butano, gba_platform/,
                                                                       gba_engine/, grit, mmutil)
                                                                                  │
                                                                                  ▼
                                                                      verify_port_fidelity.py --strict
                                                                      + test_parity_template.cpp
                                                                      + build_and_verify_gba.sh --fidelity-gate
                                                                      + skills/gba-port-qa-debug/ (mGBA QA)
```

## Cơ Chế Bắt Buộc Khớp 1:1 — Strict 1:1 Fidelity Enforcement (`v1.1.0`)

Phiên bản `v1.1.0` đặt **chất lượng bản rebuild lên trên tốc độ**, khóa cứng các lỗ hổng AI thường gặp khi port game (**tự bịa thêm nhân vật chọn** khi game gốc chỉ có 2 nhân vật, **tự vẽ/ước lượng map bằng tay** thay vì parse file map nhị phân gốc, **bỏ sót hoặc ghép sai trạng thái `GameState`**, hay để lại **`TODO`/`FIXME`/`STUB`/`PLACEHOLDER`**):

- **Rule cứng đi kèm plugin & repo ([`rules/strict-1to1-fidelity.md`](./rules/strict-1to1-fidelity.md))**: Tự động nạp khi cài plugin, tự động nhận diện khi gắn repo qua `.agents/rules.json`, và được `./install.sh --skills` / `--workspace` cài thẳng vào `~/.gemini/config/rules/` hoặc `<project>/.agents/rules/`. Kết hợp bộ quy chuẩn kỹ thuật `R0`–`R10` trong [`strict-1to1-fidelity-rules.md`](./skills/jar-to-gba-port/references/strict-1to1-fidelity-rules.md).
- **Chặn cứng trước Phase 3 (`PORT_AUDIT_MANIFEST.json`)**: Bắt buộc hoàn thành `PORT_AUDIT_MANIFEST.json` theo schema [`port-audit-manifest-schema.md`](./skills/jar-to-gba-port/references/port-audit-manifest-schema.md) trước khi viết bất kỳ dòng C++ gameplay nào — kê khai 100% class `.java`, toàn bộ tài nguyên nhị phân gốc, số lượng & danh sách chính xác `playable_characters`, đầy đủ `game_states` & chuyển trạng thái, 100% `maps` kèm đường dẫn parser nhị phân, công thức/cơ chế và schema lưu `RecordStore`.
- **Cổng kiểm định tự động bằng máy ([`verify_port_fidelity.py`](./skills/jar-to-gba-port/scripts/verify_port_fidelity.py) `--strict`)**: Đối chiếu `PORT_AUDIT_MANIFEST.json` với `src/` và `decompiled_java/`:
  - Khóa hằng số số lượng nhân vật trong C++ (`cpp_count_symbol`) phải bằng chính xác `playable_characters.exact_count` (chặn tuyệt đối lỗi bịa thêm nhân vật).
  - Xác minh mọi `cpp_enum` trong `game_states` đều tồn tại trong `src/` và mọi `raw_asset` của `maps` đều trỏ tới file map gốc thực sự (chặn map vẽ tay/ước lượng).
  - Kiểm tra 100% file `.java` và tài nguyên nhị phân gốc đều được kê khai (không bỏ qua âm thầm).
  - Quét chặn mọi dấu hiệu làm tắt (`TODO`, `FIXME`, `STUB`, `PLACEHOLDER`, `SIMPLIFIED`, `DUMMY_MAP`, `FAKE_CHAR`, ...) và mẫu cấm trên GBA (`std::vector`, `std::string`, `malloc`/`new`, `throw`, `float`/`double`), đồng thời yêu cầu `FIDELITY_REPORT.md` không còn ô `- [ ]` chưa hoàn thành.
- **Ép kiểm định trong pipeline build ([`build_and_verify_gba.sh`](./skills/jar-to-gba-port/scripts/build_and_verify_gba.sh) `--fidelity-gate`)**: Chạy tự động `verify_port_fidelity.py --strict` trong luồng build/verify và đánh trượt build ngay nếu vi phạm bất kỳ cổng fidelity nào.
- **Bộ test đối chiếu parity ([`test_parity_template.cpp`](./skills/jar-to-gba-port/resources/qa/test_parity_template.cpp)) & `FIDELITY_REPORT.md`**: Mẫu unit test C++20 (`-DHOST_QA_TEST`, ASan/UBSan) kiểm chứng chính xác số lượng nhân vật & giới hạn con trỏ, parse toàn bộ map gốc bằng `ByteReader`, kiểm tra mọi chuyển trạng thái `GameState` + dọn dẹp `onExit`/`onEnter`, đối chiếu golden vector công thức integer với bytecode Java và vòng tròn lưu/tải `GbaSave` SRAM; kết hợp kiểm chứng trực quan trên mGBA (boot → title → chọn nhân vật → map gameplay → pause/menu → lưu/tải lại) trước khi ký nghiệm thu trong `FIDELITY_REPORT.md`.

### Điểm Nhấn Kỹ Thuật GBA
- **Ngân sách phần cứng thực tế (`ARM7TDMI 16.78 MHz`, không FPU, không `idiv`)**:
  - Tuân thủ tuyệt đối `32 KB IWRAM`, `256 KB EWRAM`, `96 KB VRAM` (`64 KB BG` + `32 KB OBJ`), `128` entry OAM (`32` ma trận affine), `1 KB` Palette RAM và `32 MB ROM`.
  - Không dùng `new`/`malloc`, `std::vector`, `std::string`, ngoại lệ hay RTTI; dùng `StaticPool` cấp phát tĩnh, đặt mảng lớn ở `BN_DATA_EWRAM`/`BN_DATA_EWRAM_BSS` và toán tử fixed-point (`bn::fixed` / `FixedQ12`).
- **Đồ họa `240x160` PPU / Tile / OAM & `grit` 4bpp/8bpp**:
  - `GbaDisplay` hỗ trợ 3 chế độ hiển thị cho độ phân giải J2ME/mobile gốc (`128x160`, `176x208`, `240x320`): `Crop`, `PanCamera` và `Fit`, kèm cảnh báo tải CPU `bn::core::last_cpu_usage()`.
  - `prepare_gba_assets.py` khôi phục PNG lỗi header/CRC hoặc `.mid` ngụy trang, lượng tử hóa 4bpp (`15` màu + trong suốt) hoặc 8bpp (`255` + trong suốt) với index `0` trong suốt, tự pad sprite lên `bn::sprite_shape_size` hợp lệ (`--sprite-frame GLOB=WxH` cho sprite sheet), pad `regular_bg` lên bội số `256x256`, hỗ trợ `--resize-mode none|fit|crop` và xuất `.bmp` + `.json` cho Butano/`grit`.
- **Font Bitmap Tiếng Việt Pre-baked (Không `.ttf` runtime)**:
  - `gen_vn_font_gba.py` dựng trước sprite atlas `4bpp` `8x16` mặc định (`vn_font.bmp` + `vn_font.json` -> `bn::sprite_items::vn_font`) từ `ui.ttf` kèm bảng tra `GbaFontGlyphs.inc` (`constexpr` trong ROM, 229 glyph ASCII + tiếng Việt NFC `ăâêôơưđ` + 5 thanh) và `GbaBitmapFont::wrapLines()` chuẩn khung `240x160`.
- **Âm thanh Maxmod & Lưu trữ 32 KB SRAM**:
  - `GbaAudio` phát nhạc/SFX qua Maxmod (`.mod`/`.xm`/`.it`/`.s3m` hoặc `.wav` PCM 8-bit mono không nén sau chuyển đổi, mặc định 16 kHz hoặc 22050 Hz).
  - `GbaSave` chia 32 KB SRAM thành 4 slot × 8 KB (`recordId` 1..4) với magic header `"JGB1"`, version và kiểm tra toàn vẹn CRC16/CRC32.
- **Ánh xạ Bàn phím Điện thoại bằng L/R Quick-Wheel**:
  - `GbaInput` + `GbaQuickWheel` ánh xạ D-pad/A/B/Start/Select sang phím J2ME (`-1..-7`, `FIRE`), đồng thời giữ `L` mở vòng chọn nhanh `Radial8` (`1..8`) và giữ `R` mở lưới bàn phím `Keypad3x4` (`0..9`, `*`, `#`).

## Cấu Trúc Gói (1 Rule + 3 Skills)

- **[`rules/strict-1to1-fidelity.md`](./rules/strict-1to1-fidelity.md)** *(Strict 1:1 Fidelity Rule)*:
  - Quy tắc bắt buộc đi kèm plugin (và tự động mở trong workspace qua `.agents/rules.json`): cấm bịa nhân vật/map/trạng thái, cấm `TODO`/`STUB`, bắt buộc lập `PORT_AUDIT_MANIFEST.json`, chạy `verify_port_fidelity.py --strict`, viết test parity và ký `FIDELITY_REPORT.md`.
- **`skills/jar-to-gba-port/`** *(Primary Pipeline & Shared GBA Backend)*:
  - Quy trình 5 giai đoạn (+ cổng **Phase 1.5 Audit Gate**) từ `.jar` -> Decompile kép (**Vineflower + CFR**) -> `PORT_AUDIT_MANIFEST.json` -> Chuẩn hóa asset `grit`/Maxmod/Font tiếng Việt -> Runtime **Butano** (`gba_platform/`, `gba_engine/`) -> Bộ quy tắc `R0`–`R10`, `verify_port_fidelity.py --strict`, `test_parity_template.cpp`, và `build_and_verify_gba.sh --with-host-tests --fidelity-gate` (hỗ trợ cả `--docker`), đo ngân sách `arm-none-eabi-size -A` và chạy kiểm thử `mgba` (xác minh vòng lặp `bn::core::update()` qua GDB).
- **`skills/gba-port-qa-debug/`** *(GBA Hardware + Content Fidelity QA & Debugging Playbook)*:
  - Cẩm nang xử lý cả lỗi phần cứng GBA (tràn `IWRAM`/`EWRAM`/`ROM`, cạn `OAM`/`VRAM`/affine matrix, quá tải CPU `>100%`, lỗi bảng màu `grit` 4bpp/8bpp, rè Maxmod, lỗi `SRAM` CRC, kẹt `Quick-Wheel`, cắt chữ tiếng Việt) lẫn lỗi sai lệch nội dung 1:1 (map sai/lệch warp, sai `GameState`, dư nhân vật chọn, sai công thức/AI, trượt `verify_port_fidelity.py --strict`) kèm checklist phát hành không khoan nhượng.
- **`skills/mobile-2d-to-gba-demake/`** *(APK/IPA Frontend Extractor + Feasibility Gate)*:
  - Chạy `inspect_mobile_pkg.sh` và áp dụng **Feasibility Gate** để từ chối sớm game 3D (Unreal, ≥3 mesh 3D), **IL2CPP không có `global-metadata.dat`**, native `.so`/Swift bị strip (trong khi **IL2CPP có `global-metadata.dat`**, Cocos2d-x C++/`.luac`/`.jsc`, Godot, Flutter, React Native/Hermes, GameMaker nhận **WARN**, cần xác nhận demake clean-room).
  - Tuân thủ nguyên tắc **chỉ thích ứng phần cứng, tuyệt đối không bịa nội dung**: yêu cầu lập cả `DEMAKE_SPEC.md` lẫn `PORT_AUDIT_MANIFEST.json` (ghi rõ `hardware_deviations`) trước khi đẩy vào Shared GBA Backend của `jar-to-gba-port` qua `--raw-dir <work>/demake_assets` và chạy `--fidelity-gate` ở Phase 5.

## Cài Đặt Nhanh (Antigravity / AI Agent)

Xem hướng dẫn chi tiết trong [`INSTALL.md`](./INSTALL.md).

- **Cách 1 — Cài trọn bộ Plugin ở Local (Khuyên dùng cho Antigravity trên máy cá nhân)**:
  Chạy `./install.sh` (tự sao chép toàn bộ plugin gồm cả `skills/` và `rules/strict-1to1-fidelity.md` vào `~/.gemini/config/plugins/j2me-gba-porter/`, lọc bỏ `.git`/`__pycache__`/`.agents`). Plugin và rule tự kích hoạt từ lượt chat tiếp theo.
- **Cách 2 — Cài 3 Skill + Rule ở Local hoặc cho một Repo dự án**:
  Chạy `./install.sh --skills` (cài 3 skill vào `~/.gemini/config/skills/` và `strict-1to1-fidelity.md` vào `~/.gemini/config/rules/`) hoặc `./install.sh --workspace /duong/dan/project` (cài vào `.agents/skills/` và `.agents/rules/`).
  *(Lưu ý giữ cả 3 thư mục `jar-to-gba-port`, `gba-port-qa-debug` và `mobile-2d-to-gba-demake` đặt cạnh nhau vì các skill tham chiếu chéo bằng đường dẫn tương đối `../jar-to-gba-port/...`).*
- **Cách 3 — Dùng trong Cloud Session (Antigravity Remote Agents)**:
  Cloud session không đồng bộ plugin local trong `~/.gemini/config/plugins/`. Có 2 cách dùng trực tiếp trên Cloud:
  1. **Personal Skills (dùng trên mọi Cloud session của tài khoản):** chạy `./install.sh --cloud-bundle ./cloud-skills` để xuất 3 thư mục skill gọn `< 2 MiB` và `<= 100` file (bỏ sẵn 2 file `.jar` decompiler — `decompile_jar.sh` tự tải từ GitHub Releases và kiểm tra SHA-256 khi chạy — trong khi vẫn giữ trọn bộ quy tắc `strict-1to1-fidelity-rules.md`, `port-audit-manifest-schema.md`, `verify_port_fidelity.py` và `test_parity_template.cpp`), rồi upload từng thư mục trong **Customizations → Skills → `+ Add Skill`**.
  2. **Repository Skills & Rules (theo dự án):** repo này đã kèm sẵn `.agents/skills.json` (trỏ tới `skills/`) và `.agents/rules.json` (trỏ tới `rules/`, tự mở `rules/strict-1to1-fidelity.md` không trùng lặp file) — hoặc chạy `./install.sh --workspace <repo-game>` để commit `.agents/skills/` + `.agents/rules/` thẳng vào repo game — rồi gắn repo vào **Project Settings → Resources → GitHub**.

## Yêu Cầu Môi Trường Máy Đích

- **GBA Toolchain**: **devkitPro `gba-dev`** (`DEVKITPRO`, `DEVKITARM`, `arm-none-eabi-g++`, `arm-none-eabi-size`, `grit`, `mmutil`, `gbafix`) — hoặc **Wonderful Toolchain** (`WONDERFUL_TOOLCHAIN`), hoặc dùng Docker `devkitpro/devkitarm` qua cờ `--docker` của `build_and_verify_gba.sh`; kèm biến môi trường `BUTANO` trỏ tới **thư mục gốc repo [Butano](https://github.com/GValiente/butano)** (chứa `butano/butano.mak`).
- **Kiểm thử, Fidelity Gate & Giả lập**: `python3` (stdlib cho `verify_port_fidelity.py --strict`), `mgba` (hoặc `mgba-qt`) + `gdb-multiarch` (cho kiểm thử đếm frame `bn::core::update()` tự động), `g++` trên host (hỗ trợ C++20 cho `--host-tests` và `test_parity_template.cpp`).
- **Decompile & Xử lý Asset**: Java JDK (`java` cho Vineflower/CFR), Python 3 + `Pillow`, `ffmpeg` hoặc `sox` (chuyển audio sang `.wav` mono 8-bit).
- **Frontend `.apk` / `.ipa` (tùy chọn cho `mobile-2d-to-gba-demake`)**: `unzip`, `apktool`, `jadx`, `ilspycmd` (Unity Mono); tùy chọn cho mức WARN: `Il2CppDumper`, `gdre_tools`, `AssetRipper`.
