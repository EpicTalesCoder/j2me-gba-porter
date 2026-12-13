# j2me-gba-porter

Plugin chuyên biệt cho việc port game **J2ME / Java `.jar`** và demake game **2D Mobile (`.apk` / `.ipa`)** sang **Game Boy Advance (`.gba` ROM)** bằng **Butano + devkitARM** (mã nguồn tương thích C++20, biên dịch C++23 qua Butano với `-fno-exceptions -fno-rtti`, không cấp phát heap).

## Kiến Trúc Cốt Lõi: Modular Frontend -> Shared GBA Backend

`j2me-gba-porter` tách rõ **Frontend bóc tách theo nền tảng nguồn** khỏi **Shared GBA Backend** dùng chung để tái sử dụng toàn bộ lớp phần cứng GBA, công cụ asset và quy trình kiểm thử:

```text
  [.jar J2ME] ──► skills/jar-to-gba-port/ (Phase 1: Vineflower + CFR) ──┐
                                                                        ├──► Shared GBA Backend
  [.apk/.ipa] ──► skills/mobile-2d-to-gba-demake/                       │    (Butano, gba_platform/,
                  (inspect_mobile_pkg.sh + Feasibility Gate + Demake) ──┘     gba_engine/, grit, mmutil)
                                                                                  │
                                                                                  ▼
                                                                     skills/gba-port-qa-debug/
                                                                     (Budget, VRAM/OAM, mGBA QA)
```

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

## Cấu Trúc Gói (3 Skills)

- **`skills/jar-to-gba-port/`** *(Primary Pipeline & Shared GBA Backend)*:
  - Quy trình 5 giai đoạn từ `.jar` -> Decompile kép (**Vineflower + CFR**) -> Chuẩn hóa asset `grit`/Maxmod/Font tiếng Việt -> Runtime **Butano** (`gba_platform/`, `gba_engine/`) -> Build `.gba` (hỗ trợ cả `--docker`), kiểm tra cảnh báo nguồn, đo ngân sách `arm-none-eabi-size -A` và chạy kiểm thử `mgba` (xác minh vòng lặp `bn::core::update()` qua GDB).
- **`skills/gba-port-qa-debug/`** *(GBA QA & Debugging Playbook)*:
  - Xử lý tràn `IWRAM`/`EWRAM`/`ROM`, cạn `OAM`/`VRAM`/affine matrix, quá tải CPU (`>100%`), xung đột bảng màu `grit` 4bpp/8bpp, rè âm thanh Maxmod, lỗi `SRAM` CRC, kẹt `Quick-Wheel`, cắt chữ tiếng Việt và chạy `HOST_QA_TEST` / `mgba` headless.
- **`skills/mobile-2d-to-gba-demake/`** *(APK/IPA Frontend Extractor + Feasibility Gate)*:
  - Chạy `inspect_mobile_pkg.sh` và áp dụng **Feasibility Gate** để từ chối sớm game 3D (Unreal, ≥3 mesh 3D), **IL2CPP không có `global-metadata.dat`**, native `.so`/Swift bị strip (trong khi **IL2CPP có `global-metadata.dat`**, Cocos2d-x C++/`.luac`/`.jsc`, Godot, Flutter, React Native/Hermes, GameMaker nhận **WARN**, cần xác nhận demake clean-room).
  - Với game 2D khả thi (**PASS**: Java/Kotlin 2D / LibGDX DEX, Unity Mono `Assembly-CSharp.dll`, Cocos2d-x Lua/JS, LÖVE2D, RPG Maker MV/MZ, HTML5/Cordova), bóc tách logic/asset (`jadx`, `apktool`, `ilspycmd`, `unzip`), lập Demake Spec (cắt Ads/IAP/HD bloat, chuyển cảm ứng -> D-pad+A/B/L/R) rồi đẩy thẳng vào Shared GBA Backend của `jar-to-gba-port` qua `--raw-dir <work>/demake_assets`.

## Cài Đặt Nhanh (Antigravity / AI Agent)

- **Cách 1 — Cài trọn bộ Plugin ở Local (Khuyên dùng cho Antigravity trên máy cá nhân)**:
  Chạy `./install.sh` (tự sao chép vào `~/.gemini/config/plugins/j2me-gba-porter/` và lọc bỏ `.git`/`__pycache__`/`.agents`). Plugin tự kích hoạt từ lượt chat tiếp theo.
- **Cách 2 — Chỉ cài 3 Skill ở Local hoặc cho một Repo dự án**:
  Chạy `./install.sh --skills` (vào `~/.gemini/config/skills/`) hoặc `./install.sh --workspace /duong/dan/project` (vào `.agents/skills/`).
  *(Lưu ý giữ cả 3 thư mục `jar-to-gba-port`, `gba-port-qa-debug` và `mobile-2d-to-gba-demake` đặt cạnh nhau vì các skill tham chiếu chéo bằng đường dẫn tương đối `../jar-to-gba-port/...`).*
- **Cách 3 — Dùng trong Cloud Session (Antigravity Remote Agents)**:
  Cloud session không đồng bộ plugin local trong `~/.gemini/config/plugins/`. Có 2 cách dùng trực tiếp trên Cloud:
  1. **Personal Skills (dùng trên mọi Cloud session của tài khoản):** chạy `./install.sh --cloud-bundle ./cloud-skills` để xuất 3 thư mục skill gọn `< 2 MiB` (bỏ sẵn 2 file `.jar` decompiler — `decompile_jar.sh` tự tải từ GitHub Releases và kiểm tra SHA-256 khi chạy), rồi upload từng thư mục trong **Customizations → Skills → `+ Add Skill`**.
  2. **Repository Skills (theo dự án):** repo này đã kèm sẵn [`.agents/skills.json`](./.agents/skills.json) trỏ tới `skills/` (hoặc chạy `./install.sh --workspace <repo-game>` để commit `.agents/skills/` thẳng vào repo game) rồi gắn repo vào **Project Settings → Resources → GitHub**.

## Yêu Cầu Môi Trường Máy Đích

- **GBA Toolchain**: **devkitPro `gba-dev`** (`DEVKITPRO`, `DEVKITARM`, `arm-none-eabi-g++`, `arm-none-eabi-size`, `grit`, `mmutil`, `gbafix`) — hoặc **Wonderful Toolchain** (`WONDERFUL_TOOLCHAIN`), hoặc dùng Docker `devkitpro/devkitarm` qua cờ `--docker` của `build_and_verify_gba.sh`; kèm biến môi trường `BUTANO` trỏ tới **thư mục gốc repo [Butano](https://github.com/GValiente/butano)** (chứa `butano/butano.mak`).
- **Kiểm thử & Giả lập**: `mgba` (hoặc `mgba-qt`) + `gdb-multiarch` (cho kiểm thử đếm frame `bn::core::update()` tự động), `g++` trên host (hỗ trợ C++20 cho `--host-tests`).
- **Decompile & Xử lý Asset**: Java JDK (`java` cho Vineflower/CFR), Python 3 + `Pillow`, `ffmpeg` hoặc `sox` (chuyển audio sang `.wav` mono 8-bit).
- **Frontend `.apk` / `.ipa` (tùy chọn cho `mobile-2d-to-gba-demake`)**: `unzip`, `apktool`, `jadx`, `ilspycmd` (Unity Mono); tùy chọn cho mức WARN: `Il2CppDumper`, `gdre_tools`, `AssetRipper`.
