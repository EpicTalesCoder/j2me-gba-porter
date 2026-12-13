# j2me-gba-porter

Plugin chuyên biệt cho việc port game **J2ME / Java `.jar`** và demake game **2D Mobile (`.apk` / `.ipa`)** sang **Game Boy Advance (`.gba` ROM)** bằng **Butano C++20 + devkitARM** (`-fno-exceptions -fno-rtti`, không cấp phát heap).

## Kiến Trúc Cốt Lõi: Modular Frontend -> Shared GBA Backend

`j2me-gba-porter` tách rõ **Frontend bóc tách theo nền tảng nguồn** khỏi **Shared GBA Backend** dùng chung để tái sử dụng toàn bộ lớp phần cứng GBA, công cụ asset và quy trình kiểm thử:

```text
  [.jar J2ME] ──► skills/jar-to-gba-port/ (Phase 1: Vineflower + CFR) ──┐
                                                                        ├──► Shared GBA Backend
  [.apk/.ipa] ──► skills/mobile-2d-to-gba-demake/                       │    (Butano C++20, gba_platform/,
                  (inspect_mobile_pkg.sh + Feasibility Gate + Demake) ──┘     gba_engine/, grit, mmutil)
                                                                                  │
                                                                                  ▼
                                                                     skills/gba-port-qa-debug/
                                                                     (Budget, VRAM/OAM, mGBA QA)
```

### Điểm Nhấn Kỹ Thuật GBA
- **Ngân sách phần cứng thực tế (`ARM7TDMI 16.78 MHz`, không FPU)**:
  - Tuân thủ tuyệt đối `32KB IWRAM`, `256KB EWRAM`, `96KB VRAM` (`64KB BG` + `32KB OBJ`), `128` entry OAM và `32MB ROM`.
  - Không dùng `new`/`malloc`, `std::vector`, `std::string`, ngoại lệ hay RTTI; dùng `StaticPool` cấp phát tĩnh và toán tử fixed-point (`bn::fixed` / `FixedQ12`).
- **Đồ họa `240x160` PPU / Tile / OAM & `grit` 4bpp/8bpp**:
  - `GbaDisplay` hỗ trợ 3 chế độ hiển thị cho độ phân giải J2ME/mobile gốc (`128x160`, `176x208`, `240x320`): `Crop`, `PanCamera` và `Fit`, kèm cảnh báo tải CPU `bn::core::last_cpu_usage()`.
  - `prepare_gba_assets.py` khôi phục PNG lỗi header/CRC, thu phóng tối đa `240x160`, lượng tử hóa 16 màu (`4bpp`) hoặc 256 màu (`8bpp`) với index 0 trong suốt, căn bội số 8px và xuất `.bmp` + `.json` cho `grit`.
- **Font Bitmap Tiếng Việt Pre-baked (Không `.ttf` runtime)**:
  - `gen_vn_font_gba.py` dựng trước glyph atlas `4bpp` (`.bmp` + `.json`) từ `ui.ttf` kèm bảng tra `GbaFontGlyphs.inc` hỗ trợ đầy đủ dấu tiếng Việt (`ăâêôơưđ` + 5 thanh) và ngắt dòng chuẩn khung `240x160`.
- **Âm thanh Maxmod & Lưu trữ 32KB SRAM**:
  - `GbaAudio` phát nhạc/SFX qua Maxmod (`.mod`/`.xm`/`.it` hoặc `.wav` mono 16kHz 8-bit sau chuyển đổi).
  - `GbaSave` bọc 32KB SRAM với magic header, version và kiểm tra toàn vẹn CRC.
- **Ánh xạ Bàn phím Điện thoại bằng L/R Quick-Wheel**:
  - `GbaInput` + `GbaQuickWheel` ánh xạ D-pad/A/B/Start/Select sang phím J2ME (`-1..-7`, `FIRE`), đồng thời giữ `L` hoặc `R` để mở bánh xe chọn nhanh `0..9`, `*`, `#` hoặc phím tắt kỹ năng.

## Cấu Trúc Gói (3 Skills)

- **`skills/jar-to-gba-port/`** *(Primary Pipeline & Shared GBA Backend)*:
  - Quy trình 5 giai đoạn từ `.jar` -> Decompile kép (**Vineflower + CFR**) -> Chuẩn hóa asset `grit`/Maxmod/Font tiếng Việt -> Runtime **Butano C++20** (`gba_platform/`, `gba_engine/`) -> Build `.gba`, kiểm tra `arm-none-eabi-size` và chạy thử **mGBA**.
- **`skills/gba-port-qa-debug/`** *(GBA QA & Debugging Playbook)*:
  - Xử lý tràn `IWRAM`/`EWRAM`/`ROM`, cạn `OAM`/`VRAM`, quá tải CPU (`>100%`), xung đột bảng màu `grit` 4bpp/8bpp, rè âm thanh Maxmod, lỗi `SRAM` CRC, kẹt `Quick-Wheel`, cắt chữ tiếng Việt và chạy `HOST_QA_TEST` / `mgba` headless.
- **`skills/mobile-2d-to-gba-demake/`** *(APK/IPA Frontend Extractor + Feasibility Gate)*:
  - Chạy `inspect_mobile_pkg.sh` và áp dụng **Feasibility Gate** để từ chối sớm game 3D (OpenGL/Metal/Unity3D), IL2CPP/native `.so`/Swift bị strip, game thuần cảm ứng đa điểm hoặc phụ thuộc server.
  - Với game 2D khả thi (Java/Kotlin 2D APK, Unity Mono `Assembly-CSharp.dll`, LÖVE2D/Lua, RPG Maker, Godot 2D), bóc tách logic/asset (`jadx`, `apktool`, `ilspycmd`, `unzip`), lập Demake Spec (cắt Ads/IAP/HD bloat, chuyển cảm ứng -> D-pad+A/B/L/R) rồi đẩy thẳng vào Shared GBA Backend của `jar-to-gba-port`.

## Cài Đặt Nhanh (Antigravity / AI Agent)

- **Cách 1 — Cài trọn bộ Plugin (Khuyên dùng cho Antigravity)**:
  Copy thư mục `j2me-gba-porter/` vào `~/.gemini/config/plugins/j2me-gba-porter/` (hoặc chạy `./install.sh`). Plugin sẽ tự kích hoạt từ lượt chat tiếp theo.
- **Cách 2 — Chỉ cài 3 Skill (Dùng chung cho project hoặc agent hỗ trợ Agent Skills)**:
  Chạy `./install.sh --skills` (vào `~/.gemini/config/skills/`) hoặc `./install.sh --workspace /duong/dan/project` (vào `.agents/skills/`).
  *(Lưu ý giữ cả 3 thư mục `jar-to-gba-port`, `gba-port-qa-debug` và `mobile-2d-to-gba-demake` đặt cạnh nhau vì các skill tham chiếu chéo bằng đường dẫn tương đối `../jar-to-gba-port/...`).*

## Yêu Cầu Môi Trường Máy Đích

- **GBA Toolchain**: `devkitARM` (`arm-none-eabi-g++`, `arm-none-eabi-size`), `grit`, `mmutil`, biến môi trường `DEVKITARM` và `BUTANO` (thư mục nguồn thư viện [Butano](https://github.com/GValiente/butano)).
- **Kiểm thử & Giả lập**: `mgba` (hoặc `mgba-qt`), `g++` trên host (hỗ trợ C++20 cho `HOST_QA_TEST`).
- **Decompile & Xử lý Asset**: Java JDK (`java` cho Vineflower/CFR), Python 3 + `Pillow`, `ffmpeg` hoặc `sox` (chuyển audio sang `.wav` 16kHz 8-bit).
- **Frontend `.apk` / `.ipa` (tùy chọn cho `mobile-2d-to-gba-demake`)**: `unzip`, `apktool`, `jadx`, `ilspycmd` (nếu game là Unity Mono).
