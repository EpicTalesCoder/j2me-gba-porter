# Kiến Trúc Ánh Xạ J2ME / Java `.JAR` -> GBA C++ (`Butano`)

## 1. Kỷ Luật Trình Biên Dịch & Bộ Nhớ (Bắt Buộc)
- Biên dịch bằng **`arm-none-eabi-g++` của devkitARM** qua `Makefile` ([Makefile.butano.tmpl](../resources/Makefile.butano.tmpl)) — Butano tự thêm `-std=c++23 -fno-rtti -fno-exceptions -mthumb -O2` cùng bộ cảnh báo nghiêm (`-Wall -Wextra -Wpedantic -Wshadow -Wuseless-cast`...). Mã của kit viết theo chuẩn C++20 để cũng biên dịch được trên host bằng `g++ -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror -DHOST_QA_TEST`. **Không dùng gói `gcc-arm-none-eabi` của Ubuntu/Homebrew** thay cho devkitARM (thiếu `gba_rules`, `gba.specs`, `gbafix`).
- **Tuyệt đối không cấp phát heap (`Zero Heap Allocation`)**: Cấm `new`, `delete`, `malloc`, `free`, `std::vector`, `std::string`, `std::map`, RTTI (`dynamic_cast`, `typeid`) và `try/catch/throw`. Thay bằng `StaticPool<T, Capacity>` ([GbaTypes.hpp](../resources/gba_engine/GbaTypes.hpp)), `bn::vector<T, N>`, `bn::string<N>`, `std::array`, và tag `enum`/`int kind()` thay cho `instanceof`.
- **Không phụ thuộc Desktop SDL2 hay libnx**: Lớp platform chạy trực tiếp trên **Butano** (`bn::core`, `bn::regular_bg_ptr`, `bn::sprite_ptr`, `bn::keypad`, `bn::sram`, `bn::music_item`, `bn::sound_item`). Phần gọi Butano nằm sau `#if defined(GBA_TARGET)` (Makefile đặt `-DGBA_TARGET=1`), phần logic thuần biên dịch được với `-DHOST_QA_TEST` để unit test trên PC.
- **Phân vùng RAM / ROM tường minh**: Bảng hằng (`GbaFontGlyphs.inc`, bảng tọa độ, map tĩnh) khai báo `constexpr` / `const` để nằm trong **ROM** (`0` byte RAM). Mảng trạng thái lớn đặt vào **256 KB EWRAM** (`BN_DATA_EWRAM` / `BN_DATA_EWRAM_BSS`, alias host-safe `GBA_EWRAM_DATA` / `GBA_EWRAM_BSS`). Hàm thật sự nóng đặt vào **32 KB IWRAM** bằng `BN_CODE_IWRAM` (alias `GBA_IWRAM_CODE`) **và** đặt phần định nghĩa trong file `*.bn_iwram.cpp` để Butano biên dịch thành mã ARM (`-marm -mlong-calls`).

## 2. Bảng Ánh Xạ Thành Phần J2ME Gốc -> Butano & Phần Cứng GBA

| Java / J2ME Gốc | Lớp Butano / Phần Cứng GBA | File Trong `resources/` | Ghi Chú Port Quan Trọng |
| :--- | :--- | :--- | :--- |
| `javax.microedition.midlet.MIDlet` (`startApp`/`pauseApp`/`destroyApp`) | `GbaPlatform::init()` (gọi `bn::core::init()`) + vòng lặp `while(true) { GbaPlatform::beginFrame(); tick(); GbaPlatform::endFrame(); }` (`endFrame()` gọi `bn::core::update()`) | `gba_platform/GbaPlatform.*` | Loại bỏ `notifyDestroyed()` / `platformRequest()` (SMS/URL). Khởi tạo `GbaDisplay`, `GbaInput`, `GbaAudio`, `GbaSave`, `GbaBitmapFont` trước vòng lặp game. GBA không có "thoát ứng dụng": màn hình Exit quay về Title. |
| `javax.microedition.lcdui.Canvas` / `javax.microedition.lcdui.game.GameCanvas` | PPU **Mode 0** (`240x160`, 4 Regular BG + 128 OAM sprite), VBlank ~59.73 Hz | `gba_platform/GbaDisplay.*` | 3 chế độ khung nhìn cho màn gốc (`128x160`, `176x208`, `240x320`): `ViewportMode::Crop`, `PanCamera`, `Fit` (qua `GbaDisplay::initPreset(J2meResolutionPreset::Res240x320, mode)`). `paint()` + `repaint()/serviceRepaints()` thành cập nhật sprite/BG mỗi frame; `GameCanvas.flushGraphics()` không cần (Butano tự commit ở `bn::core::update()`). Theo dõi tải CPU bằng `GbaDisplay::updateCpuBudget()` (`bn::core::last_cpu_usage()`). |
| `javax.microedition.lcdui.Graphics` | `bn::regular_bg_ptr` + `bn::sprite_ptr` + `bn::sprite_animate_action` | `gba_engine/GbaGraphics.*` | **Không vẽ pixel bằng CPU trên Mode 3/4** (quá chậm ở 16.78 MHz). `drawImage`/`drawRegion`: hằng anchor giữ nguyên giá trị J2ME (`HCENTER=1`, `VCENTER=2`, `LEFT=4`, `RIGHT=8`, `TOP=16`, `BOTTOM=32`, `BASELINE=64`, enum `Anchor` trong `GbaTypes.hpp`). `GbaGraphics::decomposeTransform()` xử lý đủ 8 `Sprite.TRANS_*`: `0..3` bằng lật ngang/dọc phần cứng (`0` affine matrix), `4..7` bằng affine sprite (tối đa 32 matrix, theo dõi vượt ngưỡng qua `spritesDroppedAffine()`; nên nướng sẵn frame xoay nếu nhiều sprite xoay 90°/270°). `translate`/`setClip` -> tọa độ camera `bn::camera_ptr` & `bn::rect_window` / ẩn sprite ngoài `240x160`. |
| `javax.microedition.lcdui.Image` | `bn::sprite_item` / `bn::regular_bg_item` (4bpp/8bpp do `grit` tạo) | `prepare_gba_assets.py` | PNG gốc (kể cả `.mid` ngụy trang hoặc mất header) được lượng tử hóa offline thành `.bmp` + `.json` (`15` màu + trong suốt cho 4bpp hoặc `255` + trong suốt cho 8bpp, index `0` trong suốt). Script tự pad sprite đơn lên `bn::sprite_shape_size` hợp lệ gần nhất, pad `regular_bg` lên bội số `256x256` (dùng `--sprite-frame GLOB=WxH` cho sprite sheet nhiều frame). `Image.createImage(w,h)` + vẽ off-screen không có tương đương rẻ: dựng sẵn thành tile lúc build. |
| `javax.microedition.lcdui.game.TiledLayer` / `Sprite` / `LayerManager` | Tilemap phần cứng `bn::regular_bg_map_ptr` + OAM `bn::sprite_ptr` | `gba_engine/GbaGraphics.*` | Cuộn bằng thanh ghi phần cứng (`BGxHOFS`/`BGxVOFS`, `set_position()` của BG) gần như `0%` CPU. `Sprite.collidesWith` -> AABB/`Rect::intersects` (không có va chạm pixel phần cứng). Giới hạn `128` OAM, `32 KB` OBJ VRAM và ~1210 chu kỳ render OBJ mỗi scanline. |
| `javax.microedition.lcdui.Font` / `BitmapFont` | Sprite atlas `4bpp` `8x16` (mặc định, `lineHeight = 12`) hoặc `8x8` pre-baked (`bn::sprite_items::vn_font`) | `gba_engine/GbaBitmapFont.*` + `gen_vn_font_gba.py` | **Cấm rasterize `.ttf` lúc chạy.** Dùng `gen_vn_font_gba.py` nướng trước 229 glyph (ASCII + tiếng Việt NFC) từ `ui.ttf` ra `vn_font.bmp` + `vn_font.json` (`"type": "sprite"`) kèm bảng tra cứu `GbaFontGlyphs.inc` (`constexpr` trong ROM); đăng ký bằng `registerGlyphTable(...)` + `setTileSize(...)`. `Font.stringWidth()` -> `GbaBitmapFont::stringWidth()`. Xem [vietnamese-bitmap-font-gba.md](./vietnamese-bitmap-font-gba.md). |
| Bàn phím số (`Canvas.keyPressed/keyReleased/keyRepeated(int keyCode)`, `getGameAction()`) | `bn::keypad` (D-pad, A, B, L, R, Start, Select) + **L/R Quick-Wheel** | `gba_platform/GbaInput.*` + `gba_engine/GbaQuickWheel.*` | `KEY_NUM0..KEY_NUM9 = 48..57`, `KEY_STAR = 42`, `KEY_POUND = 35` (chuẩn MIDP). Mã âm `-1..-7` là quy ước Nokia/Sony Ericsson (Up/Down/Left/Right/Fire/LSK/RSK) — kiểm tra lại trong mã decompile vì Motorola/Siemens dùng mã khác (vd softkey `-21/-22`). Mặc định: D-pad `-1..-4`, `A` `-5`, `B` `-7`, `Select` `-6`, `Start` `-7` (đổi qua `GbaKeyConfig::startKey`); giữ `L` -> **Radial8**, giữ `R` -> **Keypad3x4**. Xem [keypad-to-gba-mapping.md](./keypad-to-gba-mapping.md). |
| `java.io.DataInputStream` / `ByteArrayInputStream` / `getResourceAsStream` | `ByteReader` trên `const uint8_t*` trong ROM; `GbaPlatform::registerRomAssetTable()` + `findRomAsset(path, data, size)` thay `getResourceAsStream` | `gba_engine/GbaTypes.hpp`, `gba_platform/GbaPlatform.*` | Đọc **big-endian** + **Modified UTF-8** (`readUTF`) trực tiếp từ ROM, không copy. File dữ liệu gốc đưa vào ROM qua thư mục `DATA` của Makefile (`*.bin` -> header `<name>_bin.h`). Dùng `floorDivPow2`/`floorDiv16` để tái tạo `>>` số âm của Java, và `FixedQ12` / `bn::fixed` thay `float`/`double`. |
| `java.lang.String` (UTF-16) | `FixedU16String<N>` / buffer `char16_t` tĩnh | `gba_engine/GbaTypes.hpp` + `GbaBitmapFont.*` | Không cấp phát `std::u16string` trên heap. Giải mã Modified UTF-8 -> `char16_t` vào `FixedU16String<N>` cố định trên stack/EWRAM. |
| `javax.microedition.rms.RecordStore` | **32 KB SRAM** qua `bn::sram` | `gba_platform/GbaSave.*` | SRAM chia 4 slot × 8 KB; `GbaSave::saveRecord(recordId, data, size)` / `loadRecord(...)` với `recordId` **1..4** (giống RecordStore, ID bắt đầu từ 1) -> slot `0..3`, payload ≤ 8176 B. Mỗi slot có header 16 B: magic `"JGB1"` + version + CRC16-CCITT + kích thước + CRC32, nên SRAM chưa format (flash cart không xóa về 0) hoặc hỏng sẽ bị từ chối. SRAM có bus 8-bit: không đọc/ghi trực tiếp bằng con trỏ 16/32-bit. |
| `java.lang.Thread` / `Timer` / `System.currentTimeMillis()` | Vòng lặp đơn luồng theo VBlank (`bn::core::update()`); `GbaPlatform::getTicksMs()` / `getGameTicksMs()` | `gba_platform/GbaPlatform.*` | GBA không có OS đa luồng. Tách logic bất đồng bộ/loader thành state machine theo tick; dùng bộ tích lũy bước cố định quy đổi `frameDelayMs` gốc về nhịp VBlank ~59.73 Hz (`~16.74 ms/frame`). `Thread.sleep()` -> bỏ, chờ frame kế tiếp. |
| `javax.microedition.media.Player` / `Manager.createPlayer` (`.mid`/`.amr`/`.wav`) | **Maxmod**: `bn::music_item` cho module `.mod`/`.xm`/`.s3m`/`.it`, `bn::sound_item` cho `.wav` PCM mono không nén | `gba_platform/GbaAudio.*` + `prepare_gba_assets.py` | Chuyển offline MIDI -> module (khuyên dùng, nhỏ gọn) hoặc WAV mono 8-bit; `.amr` phải chuyển thủ công. Giới hạn số kênh SFX đồng thời để tránh nghẽn CPU. |
| SMS / HTTP (`Connector.open`, `MessageConnection`) | Gỡ bỏ hoàn toàn (Offline Free-Grant) | — | Cắt bỏ mọi cổng kích hoạt SMS, kiểm tra trial `Midlet.a`, chuỗi `"vnđ"`, hoặc kết nối mạng; chuyển thành nhận miễn phí hoặc bỏ qua an toàn. |

## 3. Vòng Đời State & Thứ Tự Dọn Dẹp An Toàn Trên GBA
1. **Giải phóng tài nguyên VRAM/OAM trước khi nạp màn mới**: Trong Butano, `bn::regular_bg_ptr`, `bn::sprite_ptr`, `bn::sprite_tiles_ptr`, `bn::bg_palette_ptr` quản lý bộ nhớ phần cứng theo RAII (thường bọc trong `bn::optional`). Khi chuyển map hoặc quay về Title, **phải `.reset()` toàn bộ sprite thực thể, hạt, glyph chữ và BG cũ trước** khi tạo map mới để không vượt **64 KB BG VRAM / 32 KB OBJ VRAM / 128 OAM**.
2. **Đặt lại `StaticPool` theo đúng thứ tự phụ thuộc**: Xóa các view/HUD đang giữ index hoặc con trỏ vào entity pool trước khi `pool.clear()`, tránh con trỏ treo hoặc index lỗi thời.
3. **Đồng bộ `GbaInput` & `GbaQuickWheel` khi chuyển state**: Gọi `GbaInput::clearEventQueue()` khi bật/tắt Pause hoặc chuyển cảnh (hoặc `GbaInput::resetAllState()` khi reset màn chơi) để phím `A`/`B`/`LSK` không xuyên qua màn hình mới.
4. **Kiểm tra đủ 100% opcode & state**: Giữ nguyên toàn bộ `case <state>:` và opcode cutscene `O()` (`true` chỉ khi chuyển map) từ mã nguồn Java đã decompile (đối chiếu cả Vineflower và CFR). Xem bộ quy tắc đầy đủ tại [strict-1to1-fidelity-rules.md](./strict-1to1-fidelity-rules.md) (`R0`–`R10`) và schema kiểm kê [port-audit-manifest-schema.md](./port-audit-manifest-schema.md).

---

## 4. Blueprint 1:1 — Bộ Nạp Map / Level Nhị Phân (Cấm Hard-Code Map Giả)

**Quy tắc sắt (`R3`):** Khi game gốc đọc map từ file nhị phân (`.map`, `.dat`, `.bin`, `.lvl`, `.pak`...) trong `decompiled_java/raw_assets/`, **tuyệt đối cấm tự viết tay mảng tile mô phỏng hoặc giản lược trong C++**. Hãy nhúng nguyên vẹn dữ liệu nhị phân gốc vào ROM rồi port bộ phân tích (parser) từng byte một:

1. **Nhúng blob gốc vào ROM (`0` byte RAM)**:
   - Cách A (Makefile `DATA`): Đặt file `*.bin` vào thư mục `data/` và khai báo `DATA := data` trong `Makefile` -> Butano tự sinh header `<ten>_bin.h` (`<ten>_bin`, `<ten>_bin_size` nằm ở ROM).
   - Cách B (ROM Asset Table chuẩn J2ME): Sinh mảng `constexpr uint8_t` (hoặc trỏ thẳng tới `<ten>_bin`) và đăng ký bằng `gba_platform::GbaPlatform::registerRomAssetTable(...)` với đúng đường dẫn J2ME gốc (vd `"/map/0.dat"`) để `GbaPlatform::findRomAsset(...)` thay thế 1:1 cho `getResourceAsStream(...)`.
2. **Giữ đúng kiểu đọc có dấu / không dấu & endianness**:
   - `DataInputStream.readByte()` -> `r.readByte()` (`int8_t`), `readUnsignedByte()` / `(b & 0xFF)` -> `r.readUByte()` (`uint8_t`).
   - `readShort()` / `readUnsignedShort()` / `readInt()` / `readUTF()` -> dùng đúng phương thức big-endian tương ứng của `gba_engine::ByteReader`.
   - Nếu bản gốc có giải nén RLE/LZ hoặc bảng thuộc tính tile/layer (BG, mid, FG, overhead), giải mã vào mảng tĩnh trong **256 KB EWRAM** (`GBA_EWRAM_BSS`) theo đúng thứ tự layer; chuyển đổi tọa độ cuộn âm bằng `gba_engine::floorDiv16()` / `floorDivPow2()`.
   - Kiểm tra `r.remaining() == 0` (hoặc đúng trailer kỳ vọng) ở cuối parser và chạy test cho **100% map ID** trong `qa/test_parity.cpp`.

```cpp
#include "gba_engine/GbaTypes.hpp"
#include "gba_platform/GbaPlatform.hpp"
#include <array>
#include <cstdint>

struct MapWarp {
    uint16_t srcTileX = 0, srcTileY = 0;
    uint8_t targetMapId = 0;
    uint16_t dstTileX = 0, dstTileY = 0;
};

struct MapSpawn {
    uint16_t entityTypeId = 0;
    int16_t x = 0, y = 0;
    uint8_t flags = 0;
};

struct LoadedMap {
    static constexpr size_t kMaxTiles = 64 * 64;
    static constexpr size_t kMaxWarps = 16;
    static constexpr size_t kMaxSpawns = 64;

    uint16_t width = 0, height = 0;
    uint8_t tileSize = 16;
    std::array<uint16_t, kMaxTiles> bgTiles{};
    std::array<uint16_t, kMaxTiles> fgTiles{};
    std::array<uint8_t, kMaxTiles> collisionMask{}; // Giữ đúng bitmask va chạm của bản gốc
    std::array<MapWarp, kMaxWarps> warps{};
    uint8_t warpCount = 0;
    std::array<MapSpawn, kMaxSpawns> spawns{};
    uint8_t spawnCount = 0;
};

// Dữ liệu map giải mã đặt vào EWRAM (không tốn 32 KB IWRAM, không dùng heap)
GBA_EWRAM_BSS LoadedMap gActiveMap;

bool loadOriginalMapBinary(const char* rawAssetPath, LoadedMap& out, uint8_t totalMapCount) {
    const uint8_t* raw = nullptr;
    size_t size = 0;
    if (!gba_platform::GbaPlatform::findRomAsset(rawAssetPath, raw, size)) {
        return false;
    }
    gba_engine::ByteReader r(raw, size);

    // Ví dụ theo đúng thứ tự đọc trong Java MapLoader.load(DataInputStream):
    out.width = r.readUShort();
    out.height = r.readUShort();
    out.tileSize = r.readUByte();
    const size_t tileCount = static_cast<size_t>(out.width) * out.height;
    if (out.width == 0 || out.height == 0 || tileCount > LoadedMap::kMaxTiles) {
        return false;
    }
    // 1) Giải mã layer BG / FG (hoặc vòng lặp RLE khớp từng byte bản gốc)
    for (size_t i = 0; i < tileCount; ++i) {
        out.bgTiles[i] = r.readUByte();       // Khớp readUnsignedByte()
    }
    for (size_t i = 0; i < tileCount; ++i) {
        out.fgTiles[i] = r.readUByte();
    }
    for (size_t i = 0; i < tileCount; ++i) {
        out.collisionMask[i] = r.readUByte(); // Khớp bitmask tile gốc
    }
    // 2) Cổng chuyển map (warps) & điểm spawn thực thể
    out.warpCount = r.readUByte();
    if (out.warpCount > LoadedMap::kMaxWarps) {
        return false;
    }
    for (uint8_t i = 0; i < out.warpCount; ++i) {
        out.warps[i].srcTileX = r.readUShort();
        out.warps[i].srcTileY = r.readUShort();
        out.warps[i].targetMapId = r.readUByte();
        out.warps[i].dstTileX = r.readUShort();
        out.warps[i].dstTileY = r.readUShort();
        if (out.warps[i].targetMapId >= totalMapCount) {
            return false;
        }
    }
    out.spawnCount = r.readUByte();
    if (out.spawnCount > LoadedMap::kMaxSpawns) {
        return false;
    }
    for (uint8_t i = 0; i < out.spawnCount; ++i) {
        out.spawns[i].entityTypeId = r.readUShort();
        out.spawns[i].x = r.readShort();      // Có dấu: khớp readShort()
        out.spawns[i].y = r.readShort();
        out.spawns[i].flags = r.readUByte();
    }
    // Bắt buộc tiêu thụ sạch stream gốc, không bỏ sót dữ liệu đuôi
    return r.remaining() == 0;
}
```

---

## 5. Blueprint 1:1 — Máy Trạng Thái (Game State Machine) & Chuyển Cảnh

**Quy tắc sắt (`R4`):** Mọi trạng thái màn hình trong `enum class GameState` và bảng chuyển trạng thái phải khớp **1:1** với hằng state và `switch (gameState)` trong mã nguồn Java gốc (đã kiểm kê trong `PORT_AUDIT_MANIFEST.json`). Không gộp state, không bỏ sót state, không tự chế màn hình mới.

```cpp
#include "gba_platform/GbaInput.hpp"
#include <cstdint>

// Khớp 1:1 với hằng state trong Java (vd GameCanvas.java)
enum class GameState : uint8_t {
    Splash      = 0, // Java: GameCanvas.ST_SPLASH = 0
    Title       = 1, // Java: GameCanvas.ST_TITLE = 1
    CharSelect  = 2, // Java: GameCanvas.ST_CHAR_SELECT = 2
    Playing     = 3, // Java: GameCanvas.ST_PLAYING = 3
    PauseMenu   = 4, // Java: GameCanvas.ST_PAUSE = 4
    Dialog      = 5, // Java: GameCanvas.ST_DIALOG = 5
    Battle      = 6, // Java: GameCanvas.ST_BATTLE = 6
    GameOver    = 7, // Java: GameCanvas.ST_GAME_OVER = 7
    Victory     = 8, // Java: GameCanvas.ST_VICTORY = 8
    Count
};

class GameStateMachine {
public:
    GameState current() const { return current_; }
    GameState previous() const { return previous_; }
    bool cameraSnapPending() const { return cameraSnapPending_; }

    // Bảng chuyển trạng thái hợp lệ trích 1:1 từ các nhánh switch trong Java
    static constexpr bool isLegalTransition(GameState from, GameState to) {
        if (from == to) {
            return false;
        }
        switch (from) {
            case GameState::Splash:     return to == GameState::Title;
            case GameState::Title:      return to == GameState::CharSelect || to == GameState::Playing;
            case GameState::CharSelect: return to == GameState::Playing || to == GameState::Title;
            case GameState::Playing:    return to == GameState::PauseMenu || to == GameState::Dialog ||
                                               to == GameState::Battle || to == GameState::GameOver ||
                                               to == GameState::Victory || to == GameState::Title;
            case GameState::PauseMenu:  return to == GameState::Playing || to == GameState::Title;
            case GameState::Dialog:     return to == GameState::Playing || to == GameState::Battle ||
                                               to == GameState::Victory;
            case GameState::Battle:     return to == GameState::Playing || to == GameState::GameOver ||
                                               to == GameState::Victory;
            case GameState::GameOver:   return to == GameState::Title || to == GameState::Playing;
            case GameState::Victory:    return to == GameState::Title;
            case GameState::Count:      return false;
        }
        return false;
    }

    bool transitionTo(GameState next) {
        if (!isLegalTransition(current_, next)) {
            return false;
        }
        onExit(current_);

        // Dọn hàng đợi phím & Quick-Wheel để phím nhấn cũ không xuyên sang màn mới
        gba_platform::GbaInput::clearEventQueue();
        gba_platform::GbaInput::quickWheel().reset();

        // Giải phóng OAM/BG màn cũ theo RAII trước khi cấp phát màn mới
        releaseScreenVisuals(current_, next);
        cameraSnapPending_ = true; // Tắt nội suy camera cho frame đầu của state mới

        previous_ = current_;
        current_ = next;
        stateTicks_ = 0;

        onEnter(current_);
        return true;
    }

private:
    void onExit(GameState state);
    void onEnter(GameState state);
    void releaseScreenVisuals(GameState from, GameState to);

    GameState current_ = GameState::Splash;
    GameState previous_ = GameState::Splash;
    uint32_t stateTicks_ = 0;
    bool cameraSnapPending_ = true;
};
```

- **Thứ tự bắt buộc trong `transitionTo(next)`**: `onExit(current_)` -> `GbaInput::clearEventQueue()` -> `GbaInput::quickWheel().reset()` -> giải phóng toàn bộ `bn::optional<bn::sprite_ptr>` / `bn::optional<bn::regular_bg_ptr>` không còn dùng -> đặt `cameraSnapPending_ = true` -> cập nhật `current_` -> `onEnter(next)`.
- Khi quay về `Title` hoặc tải lại save, dùng `GbaInput::resetAllState()` và `.clear()` mọi `StaticPool` sau khi xóa HUD/view tham chiếu vào pool.

---

## 6. Blueprint 1:1 — Danh Sách Nhân Vật Chơi Được & Màn Chọn Nhân Vật

**Quy tắc sắt (`R2`):** Số lượng nhân vật chơi được, tên, chỉ số khởi đầu, kỹ năng/trang bị ban đầu và chỉ số sprite/animation **phải khớp tuyệt đối với mã nguồn Java gốc**. Tuyệt đối cấm bịa thêm nhân vật thứ 3, thứ 4 khi bản gốc chỉ có 2 nhân vật (và nếu bản gốc chỉ có 1 nhân vật cố định, tuyệt đối cấm tạo thêm màn chọn nhân vật).

```cpp
#include <array>
#include <cstdint>

// Khai báo hằng đúng tên `playable_characters.cpp_count_symbol` trong PORT_AUDIT_MANIFEST.json
// để verify_port_fidelity.py --strict kiểm tra tự động khớp 100% với exact_count trong mã Java gốc.
inline constexpr int kPlayableCharacterCount = 2; // Ví dụ: game gốc chỉ có ĐÚNG 2 nhân vật

struct CharacterDef {
    uint8_t id;
    const char16_t* name; // Trích nguyên văn từ bảng chuỗi Java gốc (UTF-16 NFC)
    int16_t baseHp;
    int16_t baseMp;
    int16_t baseAtk;
    int16_t baseDef;
    int16_t baseSpd;
    uint16_t spriteItemId;
    uint16_t portraitTileId;
    uint16_t startSkillId;
};

// Nằm hoàn toàn trong ROM (0 byte RAM); kích thước khóa cứng theo kPlayableCharacterCount
inline constexpr std::array<CharacterDef, kPlayableCharacterCount> kCharacters = {{
    {0, u"Kiếm Sĩ", 120, 40, 18, 12, 10, 0, 0, 1}, // Java: HeroData.HEROES[0]
    {1, u"Pháp Sư",  90, 80, 12,  8, 13, 1, 1, 2}, // Java: HeroData.HEROES[1]
}};

static_assert(static_cast<int>(kCharacters.size()) == kPlayableCharacterCount,
              "Character table size must match decompiled Java roster count");

class CharacterSelectMenu {
public:
    void reset() { cursor_ = 0; }

    // Con trỏ chỉ quay vòng đúng trong [0, kPlayableCharacterCount - 1]
    void moveLeft() {
        cursor_ = (cursor_ + kPlayableCharacterCount - 1) % kPlayableCharacterCount;
    }

    void moveRight() {
        cursor_ = (cursor_ + 1) % kPlayableCharacterCount;
    }

    int selectedIndex() const { return cursor_; }

    const CharacterDef& selected() const {
        const int idx = (cursor_ >= 0 && cursor_ < kPlayableCharacterCount) ? cursor_ : 0;
        return kCharacters[static_cast<size_t>(idx)];
    }

private:
    int cursor_ = 0;
};
```

- Khi render màn chọn nhân vật, vòng lặp vẽ card/avatar **chỉ chạy `for (int i = 0; i < kPlayableCharacterCount; ++i)`**; không bao giờ hard-code số `3` hay `4` trong UI, layout hay mảng save.
- Mọi thao tác đọc `selectedHeroId` từ SRAM (`GbaSave`) đều phải kiểm tra `if (heroId >= kPlayableCharacterCount) return false;` trước khi lập chỉ mục vào `kCharacters`.

