# Hướng Dẫn Cài Đặt & Chia Sẻ `j2me-gba-porter`

Gói này chứa trọn bộ **plugin + 3 skill** theo kiến trúc **Modular Frontend -> Shared GBA Backend** để port game **J2ME `.jar`** và demake game **2D Mobile (`.apk` / `.ipa`)** sang **GBA ROM (`.gba`)** chạy trên **Butano + devkitARM** (hoặc Wonderful Toolchain).

---

## 1. Cài Đặt Tự Động (macOS / Linux)

Mở Terminal trong thư mục `j2me-gba-porter/` và chạy 1 trong 3 lệnh sau:

- **Cài trọn bộ Plugin vào Antigravity (Khuyên dùng):**
  ```bash
  ./install.sh
  ```
  *(Chép plugin vào `~/.gemini/config/plugins/j2me-gba-porter`, tự bỏ `.git`, `.DS_Store`, `__pycache__`)*

- **Chỉ cài 3 Skill dùng chung mọi dự án (Global Skills):**
  ```bash
  ./install.sh --skills
  ```
  *(Chép `jar-to-gba-port`, `gba-port-qa-debug` và `mobile-2d-to-gba-demake` vào `~/.gemini/config/skills/`)*

- **Cài riêng cho một thư mục dự án (Team Workspace `.agents/skills/`):**
  ```bash
  ./install.sh --workspace /duong/dan/toi/project
  ```

> Chạy `./install.sh --dry-run` để kiểm tra đường dẫn cài đặt và trạng thái toàn bộ công cụ (`arm-none-eabi-g++`, `arm-none-eabi-size`, `grit`, `mmutil`, `gbafix`, `make`, `python3`, `g++`, `java`, `mgba`/`mgba-sdl`/`mgba-qt`, `ffmpeg`/`sox`, `apktool`, `jadx`) cùng biến môi trường `DEVKITPRO`, `DEVKITARM`, `BUTANO` trước khi chép file.

---

## 2. Cài Đặt Thủ Công (Windows / macOS / Linux)

1. **Cho Antigravity (Full Plugin):** copy nguyên thư mục `j2me-gba-porter/` (không cần `.git`) vào:
   - macOS/Linux: `~/.gemini/config/plugins/j2me-gba-porter/`
   - Windows: `%USERPROFILE%\.gemini\config\plugins\j2me-gba-porter\`
2. **Hoặc chỉ dùng 3 Skill (bất kỳ AI Agent hỗ trợ Agent Skills):**
   Copy **cả 3** thư mục bên trong `skills/` đặt **cạnh nhau** trong `~/.gemini/config/skills/` hoặc `<project>/.agents/skills/`:
   - `jar-to-gba-port/`
   - `gba-port-qa-debug/`
   - `mobile-2d-to-gba-demake/`
   *(Giữ cạnh nhau để các liên kết tương đối `../jar-to-gba-port/...` hoạt động chính xác.)*

---

## 3. Công Cụ Cần Cài Trên Máy Đích

### A. GBA Toolchain & Butano (Bắt buộc để build `.gba`)
1. Cài **devkitPro** với nhóm gói **`gba-dev`** (cung cấp `devkitARM`, `arm-none-eabi-g++`, `arm-none-eabi-size`, `grit`, `mmutil`, `gbafix`, `gba_rules`).
   - *Lưu ý:* Không dùng gói `gcc-arm-none-eabi` mặc định của Ubuntu/Homebrew thay thế cho `devkitARM` (thiếu `gba_rules`, `gba.specs`, `gbafix`, `grit`, `mmutil`).
   - *Tùy chọn thay thế:* Butano cũng hỗ trợ **Wonderful Toolchain** (`WONDERFUL_TOOLCHAIN`), hoặc chạy build không cần cài devkitARM trên máy host bằng Docker (`devkitpro/devkitarm`) qua cờ `--docker` của `build_and_verify_gba.sh`.
2. Clone thư viện **Butano** (`https://github.com/GValiente/butano`) về một đường dẫn **không chứa dấu cách**.
3. Thiết lập biến môi trường trong `~/.zshrc` hoặc `~/.bashrc` (`BUTANO` phải trỏ tới **thư mục gốc của repo Butano**, nơi chứa `butano/butano.mak`):
   ```bash
   export DEVKITPRO=/opt/devkitpro
   export DEVKITARM=$DEVKITPRO/devkitARM
   export PATH="$DEVKITPRO/tools/bin:$DEVKITARM/bin:$PATH"
   export BUTANO=/duong/dan/toi/butano
   ```

### B. Decompiler, Xử lý Asset, Kiểm thử & Frontend Mobile
- **macOS (Homebrew):**
  ```bash
  brew install openjdk python mgba ffmpeg apktool jadx
  python3 -m pip install pillow
  ```
- **Ubuntu / Debian:**
  ```bash
  sudo apt install openjdk-17-jre python3 python3-pil ffmpeg sox mgba-sdl gdb-multiarch g++ unzip apktool
  # (Hoặc mgba-qt nếu cần giao diện GUI; gói mgba-sdl cài nhị phân tại /usr/games/mgba, đã được install.sh & build_and_verify_gba.sh tự nhận diện)
  # Cài jadx từ bản release GitHub nếu cần phân tích .apk
  # (Tùy chọn cho demake mức WARN: Il2CppDumper, gdre_tools, AssetRipper, ilspycmd)
  ```
*(Mẹo: ngay cả khi chưa cài `devkitARM`, bạn vẫn có thể chạy toàn bộ kiểm thử logic/QA trên host bằng `g++ -std=c++20 -DHOST_QA_TEST` qua `./skills/jar-to-gba-port/scripts/build_and_verify_gba.sh --host-tests <project_dir>`, hoặc build ROM thật qua Docker bằng `--docker`.)*

---

## 4. Cách Dùng Sau Khi Cài

Mở cuộc trò chuyện mới trong thư mục chứa file game và chọn prompt phù hợp:

- **Port game J2ME `.jar`:**
  > `"Port game J2ME .jar trong thư mục này sang GBA ROM (.gba) bằng Butano theo skill jar-to-gba-port"`
- **Đánh giá & demake game 2D `.apk` / `.ipa`:**
  > `"Kiểm tra Feasibility Gate và demake game 2D .apk/.ipa trong thư mục này sang GBA theo skill mobile-2d-to-gba-demake"`
- **Debug / tối ưu bộ nhớ & PPU bản port GBA:**
  > `"Kiểm tra tràn IWRAM/EWRAM/VRAM/OAM, lỗi grit, font tiếng Việt hoặc chạy mGBA cho bản port GBA theo skill gba-port-qa-debug"`
