# Hướng Dẫn Cài Đặt & Chia Sẻ `j2me-gba-porter` (v1.1.0)

Gói này chứa trọn bộ **plugin + 3 skill + 1 strict rule** theo kiến trúc **Modular Frontend -> Shared GBA Backend** để port **1:1 nghiêm ngặt** game **J2ME `.jar`** và demake game **2D Mobile (`.apk` / `.ipa`)** sang **GBA ROM (`.gba`)** chạy trên **Butano + devkitARM** (hoặc Wonderful Toolchain).

### Có gì mới ở `v1.1.0` (Strict 1:1 Fidelity Enforcement)
- Đi kèm quy tắc cứng [`rules/strict-1to1-fidelity.md`](./rules/strict-1to1-fidelity.md) (và manifest `.agents/rules.json` ở cấp repo) chặn triệt để việc bịa thêm nhân vật chọn, tự vẽ/ước lượng map bằng tay, bỏ sót/ghép sai `GameState`, hay để lại `TODO`/`FIXME`/`STUB`/`PLACEHOLDER`.
- Bắt buộc hoàn thành `PORT_AUDIT_MANIFEST.json` trước Phase 3 (theo [`port-audit-manifest-schema.md`](./skills/jar-to-gba-port/references/port-audit-manifest-schema.md)), tùy biến unit test [`test_parity_template.cpp`](./skills/jar-to-gba-port/resources/qa/test_parity_template.cpp), vượt qua cổng tự động [`verify_port_fidelity.py`](./skills/jar-to-gba-port/scripts/verify_port_fidelity.py) `--strict` / [`build_and_verify_gba.sh`](./skills/jar-to-gba-port/scripts/build_and_verify_gba.sh) `--fidelity-gate`, và hoàn thiện `FIDELITY_REPORT.md` kèm chạy kiểm chứng trên mGBA.

---

## 1. Cài Đặt Tự Động (macOS / Linux)

Mở Terminal trong thư mục `j2me-gba-porter/` và chạy 1 trong 4 chế độ sau:

- **Cài trọn bộ Plugin vào Antigravity (Khuyên dùng):**
  ```bash
  ./install.sh
  ```
  *(Chép toàn bộ plugin gồm 3 skill và `rules/strict-1to1-fidelity.md` vào `~/.gemini/config/plugins/j2me-gba-porter`, tự bỏ `.git`, `.agents`, `.DS_Store`, `__pycache__`)*

- **Cài 3 Skill + Strict Rule dùng chung mọi dự án (Global Skills & Rules):**
  ```bash
  ./install.sh --skills
  ```
  *(Chép `jar-to-gba-port`, `gba-port-qa-debug`, `mobile-2d-to-gba-demake` vào `~/.gemini/config/skills/` và chép `rules/strict-1to1-fidelity.md` vào `~/.gemini/config/rules/strict-1to1-fidelity.md`)*

- **Cài riêng cho một thư mục dự án (Team Workspace `.agents/skills/` + `.agents/rules/`):**
  ```bash
  ./install.sh --workspace /duong/dan/toi/project
  ```
  *(Chép cả 3 skill vào `<project>/.agents/skills/` và chép `strict-1to1-fidelity.md` vào `<project>/.agents/rules/strict-1to1-fidelity.md`)*

- **Xuất gói gọn `< 2 MiB` cho Cloud Session (Personal Skills):**
  ```bash
  ./install.sh --cloud-bundle ./cloud-skills
  ```
  *(Xuất 3 thư mục `jar-to-gba-port/`, `gba-port-qa-debug/`, `mobile-2d-to-gba-demake/` đã bỏ 2 file `.jar` decompiler để nhỏ hơn giới hạn `2048 KiB / 100 file` của Antigravity Cloud Personal Skills, đồng thời tự xác minh đủ 4 thành phần fidelity mới — `strict-1to1-fidelity-rules.md`, `port-audit-manifest-schema.md`, `verify_port_fidelity.py`, `test_parity_template.cpp` — trong `jar-to-gba-port`. Khi chạy trên Cloud, `decompile_jar.sh` tự tải lại Vineflower/CFR từ GitHub Releases và kiểm tra SHA-256.)*

> Chạy `./install.sh --dry-run` (hoặc ghép `--dry-run` với `--skills` / `--workspace` / `--cloud-bundle`) để kiểm tra đường dẫn cài đặt và trạng thái toàn bộ công cụ (`arm-none-eabi-g++`, `arm-none-eabi-size`, `grit`, `mmutil`, `gbafix`, `make`, `python3`, `g++`, `java`, `mgba`/`mgba-sdl`/`mgba-qt`, `ffmpeg`/`sox`, `apktool`, `jadx`) cùng biến môi trường `DEVKITPRO`, `DEVKITARM`, `BUTANO` trước khi chép file.

---

## 2. Dùng Trong Cloud Session (Antigravity Remote Agents)

Antigravity Cloud session không tự đồng bộ plugin cài ở `~/.gemini/config/plugins/` trên máy cá nhân. Để chạy trên Cloud:

1. **Cách A — Personal Skills (dùng ở mọi Cloud session trên tài khoản):**
   - Xuất gói gọn bằng `./install.sh --cloud-bundle ./cloud-skills` (mỗi skill `< 1 MiB` và `< 40` file — nhỏ hơn nhiều so với giới hạn `2048 KiB / 100 file` — vẫn chứa đầy đủ bộ quy tắc 1:1 `R0`–`R10`, schema `PORT_AUDIT_MANIFEST.json`, `verify_port_fidelity.py`, và `test_parity_template.cpp`).
   - Mở **Customizations → Skills → `+ Add Skill`** trên Antigravity App / web và upload đủ cả 3 thư mục `jar-to-gba-port`, `gba-port-qa-debug`, `mobile-2d-to-gba-demake`.
2. **Cách B — Repository Skills & Rules (theo dự án GitHub — khuyên dùng để tự bật thêm Rule cứng):**
   - Gắn repo `EpicTalesCoder/j2me-gba-porter` (đã có sẵn `.agents/skills.json` trỏ tới `skills/` và `.agents/rules.json` trỏ tới `rules/`, tự nạp `rules/strict-1to1-fidelity.md` mà không cần nhân bản file) hoặc chạy `./install.sh --workspace <repo-game>` để commit `.agents/skills/` + `.agents/rules/strict-1to1-fidelity.md` vào repo game rồi gắn repo đó trong **Project Settings → Resources → GitHub**.
3. **Môi trường build GBA trên Cloud VM (Project Settings → Environment → Setup script):**
   ```bash
   sudo apt-get update && sudo apt-get install -y python3-pil mgba-sdl gdb-multiarch xvfb
   [ -d "$HOME/butano" ] || git clone --depth 1 https://github.com/GValiente/butano "$HOME/butano"
   docker pull devkitpro/devkitarm:latest
   ```
   *(Sau đó build, chạy test parity và kiểm định 1:1 trên Cloud bằng `BUTANO=$HOME/butano ./skills/jar-to-gba-port/scripts/build_and_verify_gba.sh --docker --with-host-tests --fidelity-gate <project_dir> qa/test_gba_smoke.cpp qa/test_parity.cpp`.)*

---

## 3. Cài Đặt Thủ Công Ở Local (Windows / macOS / Linux)

1. **Cho Antigravity (Full Plugin):** copy nguyên thư mục `j2me-gba-porter/` (bao gồm `skills/` và `rules/strict-1to1-fidelity.md`, không cần `.git` và `.agents`) vào:
   - macOS/Linux: `~/.gemini/config/plugins/j2me-gba-porter/`
   - Windows: `%USERPROFILE%\.gemini\config\plugins\j2me-gba-porter\`
2. **Hoặc cài riêng 3 Skill + Strict Rule (bất kỳ AI Agent hỗ trợ Agent Skills & Rules):**
   - Copy **cả 3** thư mục bên trong `skills/` đặt **cạnh nhau** trong `~/.gemini/config/skills/` hoặc `<project>/.agents/skills/`:
     - `jar-to-gba-port/`
     - `gba-port-qa-debug/`
     - `mobile-2d-to-gba-demake/`
     *(Giữ cạnh nhau để các liên kết tương đối `../jar-to-gba-port/...` hoạt động chính xác.)*
   - Copy `rules/strict-1to1-fidelity.md` vào `~/.gemini/config/rules/strict-1to1-fidelity.md` (toàn cục) hoặc `<project>/.agents/rules/strict-1to1-fidelity.md` (theo dự án).

---

## 4. Công Cụ Cần Cài Trên Máy Đích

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

### B. Decompiler, Fidelity Gate, Xử lý Asset, Kiểm thử & Frontend Mobile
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
*(Mẹo: `verify_port_fidelity.py --strict` chỉ dùng thư viện chuẩn Python 3, không cần cài gói ngoài. Ngay cả khi chưa cài `devkitARM`, bạn vẫn có thể chạy toàn bộ kiểm thử logic/parity trên host bằng `g++ -std=c++20 -DHOST_QA_TEST` và kiểm định fidelity qua `./skills/jar-to-gba-port/scripts/build_and_verify_gba.sh --host-tests --fidelity-gate <project_dir> qa/test_gba_smoke.cpp qa/test_parity.cpp`, hoặc build ROM thật qua Docker bằng `--docker`.)*

---

## 5. Cách Dùng Sau Khi Cài

Mở cuộc trò chuyện mới trong thư mục chứa file game và chọn prompt phù hợp:

- **Port 1:1 game J2ME `.jar`:**
  > `"Port 1:1 game J2ME .jar trong thư mục này sang GBA ROM (.gba) bằng Butano theo skill jar-to-gba-port, bắt buộc lập PORT_AUDIT_MANIFEST.json trước Phase 3 và vượt qua verify_port_fidelity.py --strict"`
- **Đánh giá & demake 1:1 nội dung game 2D `.apk` / `.ipa`:**
  > `"Kiểm tra Feasibility Gate và demake game 2D .apk/.ipa trong thư mục này sang GBA theo skill mobile-2d-to-gba-demake, giữ đúng roster nhân vật, map và GameState gốc"`
- **Kiểm định fidelity & debug bộ nhớ/PPU bản port GBA:**
  > `"Kiểm tra sai lệch map, GameState, số lượng nhân vật bằng verify_port_fidelity.py --strict, kiểm tra tràn IWRAM/EWRAM/VRAM/OAM, lỗi grit, font tiếng Việt và chạy mGBA theo skill gba-port-qa-debug"`

### Lệnh Kiểm Định 1:1 Trực Tiếp Từ Terminal
```bash
# 1. Chạy độc lập cổng kiểm định 1:1 (khóa số nhân vật, map gốc, GameState, 100% class Java, cấm TODO/stub/heap/float, khóa FIDELITY_REPORT.md)
python3 ./skills/jar-to-gba-port/scripts/verify_port_fidelity.py --strict --project-dir <project_dir>

# 2. Chạy trọn luồng build GBA + host smoke/parity tests + fidelity gate + mGBA smoke
./skills/jar-to-gba-port/scripts/build_and_verify_gba.sh --with-host-tests --fidelity-gate <project_dir> qa/test_gba_smoke.cpp qa/test_parity.cpp
```
