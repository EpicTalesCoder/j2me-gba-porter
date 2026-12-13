# Ánh Xạ Bàn Phím Số J2ME (`16+` Phím) -> Tay Cầm GBA (`10` Nút) & L/R Quick-Wheel

Một máy điện thoại J2ME phổ thông có **tối thiểu 19 phím** (`Up/Down/Left/Right`, `FIRE`, `LSK`, `RSK`, `0..9`, `*`, `#`), trong khi Game Boy Advance chỉ có **10 nút vật lý** (`Up/Down/Left/Right`, `A`, `B`, `L`, `R`, `Start`, `Select`). Để giữ nguyên 100% cơ chế gameplay (kỹ năng số `1..9`, menu `#`/`*`, hồi máu, chat nhanh, nhập số) mà không cắt bỏ tính năng, hệ thống input sử dụng `GbaInput` ([GbaInput.hpp](../resources/gba_platform/GbaInput.hpp)) kết hợp **Vòng Chọn Nhanh `L/R Quick-Wheel`** ([GbaQuickWheel.hpp](../resources/gba_engine/GbaQuickWheel.hpp)).

---

## 1. Bảng Ánh Xạ Trực Tiếp (Chế Độ Gameplay & Menu Thường)

Cấu hình mặc định trong `GbaKeyConfig` ([GbaInput.hpp](../resources/gba_platform/GbaInput.hpp)):

| Nút GBA | Mã J2ME Mặc Định (`keyCode`) | Bitmask (`KeyMask`) | Vai Trò Trong Game |
| :--- | :--- | :--- | :--- |
| **D-Pad (Lên/Xuống/Trái/Phải)** | `-1, -2, -3, -4` | `KEY_UP/DOWN/LEFT/RIGHT` | Di chuyển nhân vật, di chuyển con trỏ menu/danh sách. |
| **A** | `-5` (`J2ME_KEY_FIRE`) | `KEY_FIRE` | Tấn công / Tương tác / Xác nhận (`Enter`). |
| **B** | `-7` (`J2ME_KEY_RSK`) | `KEY_RSK` | Hủy / Quay lại / Đóng hộp thoại / Right Softkey. |
| **Select** | `-6` (`J2ME_KEY_LSK`) | `KEY_LSK` | Left Softkey / Mở Menu kỹ năng / Xác nhận hội thoại (tùy biến qua `GbaKeyConfig`). |
| **Start** | `-7` (`J2ME_KEY_RSK`, hoặc `'0'`/`LSK` theo game) | `KEY_RSK` / `KEY_LSK` | Pause / Menu hệ thống / Phím tắt cấu hình qua `GbaKeyConfig::startKey`. |
| **Giữ L** | *(Chuyển vào `GbaQuickWheel`)* | — | Mở **Vòng Chọn Nhanh 8 hướng (`WheelLayoutMode::Radial8`)** cho kỹ năng / phím nóng (`'1'..'8'` hoặc slot tùy biến). |
| **Giữ R** | *(Chuyển vào `GbaQuickWheel`)* | — | Mở **Bảng Phím Số 3×4 Đầy Đủ (`WheelLayoutMode::Keypad3x4`)** gồm 12 phím `'1'..'9'`, `'*'`, `'0'`, `'#'`. |

> **Mã phím gốc phụ thuộc hãng máy:** MIDP chỉ chuẩn hóa `KEY_NUM0..KEY_NUM9 = 48..57`, `KEY_STAR = 42`, `KEY_POUND = 35`. Mã âm `-1..-7` (Up, Down, Left, Right, Fire, LSK, RSK) là quy ước Nokia/Sony Ericsson; Motorola thường dùng softkey `-21/-22` và Siemens/LG có bảng riêng. Trước khi dùng `GbaKeyConfig` mặc định, grep `keyPressed`/`getGameAction` trong `decompiled_java/src_vineflower/` để xác nhận mã thật mà game so sánh.

> **Lưu ý cho game platformer/action dùng phím Lên để Nhảy:** Giữ nguyên D-pad Lên = `-1` như J2ME gốc nếu game không yêu cầu tách riêng nút Nhảy; nếu cần gán phím tắt khác cho `Start`/`Select`, chỉ cần chỉnh `GbaKeyConfig` truyền vào `GbaInput::init(cfg)`.

---

### Game dùng `getGameAction()` hoặc `GameCanvas.getKeyStates()`

`KeyMask` trong [GbaTypes.hpp](../resources/gba_engine/GbaTypes.hpp) (`KEY_0 = 1<<0` … `KEY_RSK = 1<<18`) là bitmask riêng của kit, **không trùng** layout MIDP. Khi game gốc dùng game action, viết một hàm chuyển nhỏ từ `GbaInput` sang hằng MIDP:

| MIDP | Giá trị `Canvas` game action | Bit `GameCanvas.getKeyStates()` | Nguồn từ `GbaInput` |
| :--- | :--- | :--- | :--- |
| `UP` / `UP_PRESSED` | `1` | `1 << 1` (`0x0002`) | `isJ2meKeyHeld(J2ME_KEY_UP)` hoặc phím `'2'` |
| `LEFT` / `LEFT_PRESSED` | `2` | `1 << 2` (`0x0004`) | `J2ME_KEY_LEFT` hoặc `'4'` |
| `RIGHT` / `RIGHT_PRESSED` | `5` | `1 << 5` (`0x0020`) | `J2ME_KEY_RIGHT` hoặc `'6'` |
| `DOWN` / `DOWN_PRESSED` | `6` | `1 << 6` (`0x0040`) | `J2ME_KEY_DOWN` hoặc `'8'` |
| `FIRE` / `FIRE_PRESSED` | `8` | `1 << 8` (`0x0100`) | `J2ME_KEY_FIRE` hoặc `'5'` |
| `GAME_A`..`GAME_D` | `9`..`12` | `1 << 9`..`1 << 12` | Thường là `'1'`, `'3'`, `'7'`, `'9'` (Quick-Wheel) |

`getKeyStates()` trả về trạng thái "đã nhấn từ lần gọi trước hoặc đang giữ" (latched), nên dùng `isJ2meKeyHeld()` OR `justPressedJ2meKey()` cho mỗi bit. `keyRepeated()` chỉ được gọi nếu game bật `hasRepeatEvents()`; auto-repeat của `GbaInput` theo `GbaKeyConfig::repeatDelayFrames` / `repeatRateFrames` (mặc định 14 / 5 frame).

---

## 2. Thiết Kế `L/R Quick-Wheel` Selector (`GbaQuickWheel`)

Thay vì ép tổ hợp phím khó nhớ (`L+Up`, `R+Down` mù thông tin), **giữ `L` hoặc `R`** sẽ bật một lớp phủ trực quan ngay trên màn hình `240x160`:

### A. Cơ Chế Hoạt Động
1. **Kích hoạt (`Hold-to-Open`)**:
   - Khi người chơi **giữ `L`** (`WheelTrigger::LeftShoulder`) hoặc **giữ `R`** (`WheelTrigger::RightShoulder`), `GbaQuickWheel` chuyển sang trạng thái `isOpen() == true`.
   - Trong lúc `GbaQuickWheel` đang mở, **D-pad không di chuyển nhân vật** (`GbaInput` chặn phát `KEY_UP/DOWN/LEFT/RIGHT` xuống game chính) mà dùng để trỏ trên bánh xe 8 hướng hoặc lưới phím 3×4.
2. **Chọn & Kích Hoạt (2 Cách Tiện Dụng)**:
   - **Chọn bằng D-Pad + Thả `L`/`R` (`confirmOnRelease = true`)**: Giữ `L`/`R`, trỏ D-Pad về ô cần chọn, thả `L`/`R` -> `GbaInput` tự phát sự kiện J2ME `pressed` rồi `released` cho mã phím đã chọn.
   - **Chọn bằng D-Pad + Bấm `A` (Confirm-Cast)**: Giữ `L`/`R`, trỏ D-Pad, bấm `A` (`aJustPressed`) để kích hoạt liên tiếp nhiều phím (hữu ích khi nhập mã số hoặc dùng nhiều bình máu) mà không cần đóng bảng. Bấm `B` (`bJustPressed`) trong lúc giữ `L`/`R` sẽ **hủy (`isCancelled()`)** không phát phím nào.
3. **Bố Trí 2 Chế Độ Trên `L` và `R` (`WheelLayoutMode`)**:
   - **Giữ `L` -> `Radial8` (8 ô chiến đấu / phím nóng mặc định `'1'..'8'`, có thể gán lại qua `setRadialSlot()`)**:
     - Gạt D-pad 8 hướng (Lên, Lên-Phải, Phải, Xuống-Phải, Xuống, Xuống-Trái, Trái, Lên-Trái) để chọn nhanh 1 trong 8 kỹ năng/vật phẩm mà không cần nhìn từng ô.
   - **Giữ `R` -> `Keypad3x4` (Lưới 12 phím J2ME chuẩn: `'1'..'9'`, `'*'`, `'0'`, `'#'`)**:
     - Con trỏ khởi đầu tại tâm (`'5'`, index `4`), dùng `upStep`/`downStep`/`leftStep`/`rightStep` (có auto-repeat mượt) để di chuyển qua đầy đủ 12 phím số điện thoại, nhập mật khẩu, số lượng vật phẩm, hoặc phím `*`/`#`.
     - Dùng `getSlotScreenPos(index, outX, outY)` để lấy sẵn tọa độ vẽ lên màn `240x160`.

### B. Ngân Sách PPU Cho `GbaQuickWheel`
- Giao diện Quick-Wheel phải gọn nhẹ để không làm thiếu OAM cho gameplay:
  - Dùng tối đa **8–13 `bn::sprite_ptr`** (1 con trỏ chọn + 8 icon `Radial8` hoặc tối đa 12 ô số `16x16` `4bpp` dùng chung palette/tiles), **hoặc** dùng 1 lớp `bn::regular_bg_ptr` ưu tiên cao nhất (`priority = 0`) kết hợp `bn::blending` bán trong suốt (`50%` alpha phần cứng GBA) để chỉ tốn **1 OAM con trỏ**.
  - Khi đóng Quick-Wheel, ẩn bằng `.set_visible(false)` (hoặc `.reset()` nếu đang ở cảnh nặng) để không rò rỉ OAM.

---

## 3. Chống Kẹt Phím & Chuyển Trạng Thái An Toàn (`GbaInput`)

1. **Khử kẹt phím khi nhả `L`/`R` sớm hoặc chuyển màn hình**:
   - `GbaInput` lưu trạng thái phím J2ME hiện giữ tách biệt với `GbaQuickWheel`. Khi một phím ảo (vd `'2'` hoặc `'#'`) được xác nhận từ Quick-Wheel, `GbaInput` tự phát sự kiện `pressed` và tự nhả `released` ở tick kế tiếp, đảm bảo nhân vật/kỹ năng không bao giờ bị kẹt nút bấm vĩnh viễn.
   - Khi mở/đóng menu Pause hoặc chuyển cảnh map/cutscene, gọi **`GbaInput::clearEventQueue()`** (hoặc `GbaInput::resetAllState()` khi reset màn chơi) để xóa hàng đợi sự kiện `GbaKeyEvent` tồn đọng.
2. **Cập nhật text hướng dẫn điều khiển trong game**:
   - Mọi chuỗi hướng dẫn gốc kiểu `"Bấm phím 1-9, *, # để dùng chiêu"` phải được biên tập lại cho khớp GBA: `"Giữ L/R + D-pad chọn 0-9/*/#, A: Đánh, B: Hủy, Start: Menu"`.
3. **Kiểm thử tự động trên Host (`HOST_QA_TEST`)**:
   - Luôn verify `GbaInput` + `GbaQuickWheel` qua [test_gba_smoke_template.cpp](../resources/qa/test_gba_smoke_template.cpp): giả lập giữ `L`, đẩy D-pad 8 hướng, kiểm tra `D-pad` bị chặn ở tầng di chuyển thường, hủy bằng `B` không phát keycode, và thả `L` phát đúng `keyPressed` -> `keyReleased`.
