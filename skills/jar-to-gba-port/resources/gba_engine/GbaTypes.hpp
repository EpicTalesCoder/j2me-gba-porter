#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// Detect GBA target automatically under devkitARM unless explicitly building host QA tests.
#if !defined(HOST_QA_TEST) && (defined(GBA_TARGET) || defined(__GBA__) || defined(ARM7TDMI))
#ifndef GBA_TARGET
#define GBA_TARGET 1
#endif
#endif

#if defined(GBA_TARGET)
#include "bn_common.h"
#include "bn_fixed.h"
// Thin aliases over Butano's own section macros (bn_hw_common.h) so the section names always match the
// active toolchain (devkitARM uses ".sbss" for EWRAM BSS, Wonderful Toolchain uses a different name).
// GBA_IWRAM_CODE: put it on the declaration AND define the function in a `*.bn_iwram.cpp` file; Butano only
// compiles those files as ARM code for IWRAM (see Butano FAQ "How can I generate ARM code in IWRAM?").
#define GBA_IWRAM_CODE BN_CODE_IWRAM
#define GBA_EWRAM_DATA BN_DATA_EWRAM
#define GBA_EWRAM_BSS  BN_DATA_EWRAM_BSS
#else
#define GBA_IWRAM_CODE
#define GBA_EWRAM_DATA
#define GBA_EWRAM_BSS
#endif

namespace gba_limits {

inline constexpr int kScreenWidth = 240;
inline constexpr int kScreenHeight = 160;
inline constexpr uint32_t kIwramBytes = 32768u;
inline constexpr uint32_t kEwramBytes = 262144u;
inline constexpr uint32_t kBgVramBytes = 65536u;
inline constexpr uint32_t kObjVramBytes = 32768u;
inline constexpr uint32_t kRomBytes = 33554432u;
inline constexpr uint32_t kSramBytes = 32768u;
inline constexpr int kMaxOamSprites = 128;

} // namespace gba_limits

namespace gba_engine {

/// Exact arithmetic right-shift equivalent to Java `v >> shift` (floor division by 2^shift),
/// avoiding C++ negative integer division truncation toward zero (e.g. `-4 / 16 == 0` vs `-4 >> 4 == -1`).
inline constexpr int floorDivPow2(int v, int shift) {
    if (shift <= 0 || shift >= 32) {
        return v;
    }
    const int64_t bias = (1LL << shift) - 1;
    const int64_t vv = static_cast<int64_t>(v);
    return vv >= 0 ? static_cast<int>(vv >> shift)
                   : static_cast<int>(-((-vv + bias) >> shift));
}

inline constexpr int floorDiv16(int v) {
    return floorDivPow2(v, 4);
}

/// 32-bit signed Q20.12 fixed-point value (4096 == 1.0), matching Butano `bn::fixed` precision
/// with zero floating-point instructions on ARM7TDMI.
class FixedQ12 {
public:
    static constexpr int kShift = 12;
    static constexpr int32_t kOne = 1 << kShift;

    constexpr FixedQ12() = default;
    constexpr explicit FixedQ12(int v)
        : raw_(static_cast<int32_t>(static_cast<uint32_t>(v) << kShift)) {}

    static constexpr FixedQ12 fromRaw(int32_t raw) {
        FixedQ12 f;
        f.raw_ = raw;
        return f;
    }

    static constexpr FixedQ12 fromInt(int v) {
        return FixedQ12(v);
    }

    static constexpr FixedQ12 fromRatio(int32_t num, int32_t den) {
        if (den == 0) {
            return FixedQ12(0);
        }
        return fromRaw(static_cast<int32_t>((static_cast<int64_t>(num) * kOne) / den));
    }

    constexpr int32_t raw() const { return raw_; }
    constexpr int toInt() const { return raw_ / kOne; } // truncates toward zero like Java (int) cast
    constexpr int floorInt() const { return floorDivPow2(raw_, kShift); }

    constexpr int roundInt() const {
        // Round half away from zero; computed in 64-bit so INT32_MIN / near-INT32_MAX raw values cannot overflow.
        const int64_t r = raw_;
        const int64_t half = kOne >> 1;
        return static_cast<int>(r >= 0 ? ((r + half) >> kShift) : -((-r + half) >> kShift));
    }

    // Wrap-around like Java `int` (signed overflow is UB in C++).
    constexpr FixedQ12 operator+(FixedQ12 o) const { return fromRaw(wrapAdd(raw_, o.raw_)); }
    constexpr FixedQ12 operator-(FixedQ12 o) const { return fromRaw(wrapSub(raw_, o.raw_)); }
    constexpr FixedQ12 operator-() const { return fromRaw(wrapSub(0, raw_)); }

    constexpr FixedQ12 operator*(FixedQ12 o) const {
        return fromRaw(static_cast<int32_t>((static_cast<int64_t>(raw_) * o.raw_) >> kShift));
    }

    constexpr FixedQ12 operator/(FixedQ12 o) const {
        if (o.raw_ == 0) {
            return FixedQ12(0);
        }
        return fromRaw(static_cast<int32_t>((static_cast<int64_t>(raw_) * kOne) / o.raw_));
    }

    constexpr FixedQ12& operator+=(FixedQ12 o) { *this = *this + o; return *this; }
    constexpr FixedQ12& operator-=(FixedQ12 o) { *this = *this - o; return *this; }
    constexpr FixedQ12& operator*=(FixedQ12 o) { *this = *this * o; return *this; }
    constexpr FixedQ12& operator/=(FixedQ12 o) { *this = *this / o; return *this; }

    constexpr bool operator==(FixedQ12 o) const { return raw_ == o.raw_; }
    constexpr bool operator!=(FixedQ12 o) const { return raw_ != o.raw_; }
    constexpr bool operator<(FixedQ12 o) const { return raw_ < o.raw_; }
    constexpr bool operator<=(FixedQ12 o) const { return raw_ <= o.raw_; }
    constexpr bool operator>(FixedQ12 o) const { return raw_ > o.raw_; }
    constexpr bool operator>=(FixedQ12 o) const { return raw_ >= o.raw_; }

#if defined(GBA_TARGET)
    constexpr bn::fixed toBnFixed() const {
        return bn::fixed::from_data(raw_);
    }

    static constexpr FixedQ12 fromBnFixed(bn::fixed v) {
        return fromRaw(v.data());
    }
#endif

private:
    static constexpr int32_t wrapAdd(int32_t a, int32_t b) {
        return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
    }
    static constexpr int32_t wrapSub(int32_t a, int32_t b) {
        return static_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b));
    }

    int32_t raw_ = 0;
};

/// Integer fixed-point interpolation equivalent to lerpCoordRound without FPU usage.
inline constexpr int lerpCoordRound(int prev, int curr, FixedQ12 alpha, bool valid = true, int snapThreshold = 96) {
    if (!valid || alpha.raw() >= FixedQ12::kOne - 4 || prev == curr) {
        return curr;
    }
    if (alpha.raw() <= 0) {
        return prev;
    }
    const int64_t d = static_cast<int64_t>(curr) - static_cast<int64_t>(prev);
    if (d > snapThreshold || d < -snapThreshold) {
        return curr;
    }
    const int64_t deltaScaled = (d * alpha.raw()) + (d >= 0 ? (FixedQ12::kOne >> 1) : -(FixedQ12::kOne >> 1));
    return prev + static_cast<int>(deltaScaled / FixedQ12::kOne);
}

// J2ME Graphics anchor flags
enum Anchor : int {
    HCENTER  = 1,
    VCENTER  = 2,
    LEFT     = 4,
    RIGHT    = 8,
    TOP      = 16,
    BOTTOM   = 32,
    BASELINE = 64
};

// J2ME Sprite transform constants (0..7)
enum Transform : int {
    TRANS_NONE          = 0,
    TRANS_MIRROR_ROT180 = 1,
    TRANS_MIRROR        = 2,
    TRANS_ROT180        = 3,
    TRANS_MIRROR_ROT270 = 4,
    TRANS_ROT90         = 5,
    TRANS_ROT270        = 6,
    TRANS_MIRROR_ROT90  = 7
};

// J2ME raw Canvas keycodes
enum J2meKeyCode : int32_t {
    J2ME_KEY_NONE  = 0,
    J2ME_KEY_UP    = -1,
    J2ME_KEY_DOWN  = -2,
    J2ME_KEY_LEFT  = -3,
    J2ME_KEY_RIGHT = -4,
    J2ME_KEY_FIRE  = -5,
    J2ME_KEY_LSK   = -6,
    J2ME_KEY_RSK   = -7,
    J2ME_KEY_0     = '0',
    J2ME_KEY_1     = '1',
    J2ME_KEY_2     = '2',
    J2ME_KEY_3     = '3',
    J2ME_KEY_4     = '4',
    J2ME_KEY_5     = '5',
    J2ME_KEY_6     = '6',
    J2ME_KEY_7     = '7',
    J2ME_KEY_8     = '8',
    J2ME_KEY_9     = '9',
    J2ME_KEY_STAR  = '*',
    J2ME_KEY_POUND = '#'
};

// J2ME Game Key Bitmasks
enum KeyMask : int32_t {
    KEY_0     = 1 << 0,
    KEY_1     = 1 << 1,
    KEY_2     = 1 << 2,
    KEY_3     = 1 << 3,
    KEY_4     = 1 << 4,
    KEY_5     = 1 << 5,
    KEY_6     = 1 << 6,
    KEY_7     = 1 << 7,
    KEY_8     = 1 << 8,
    KEY_9     = 1 << 9,
    KEY_STAR  = 1 << 10,
    KEY_POUND = 1 << 11,
    KEY_UP    = 1 << 12,
    KEY_DOWN  = 1 << 13,
    KEY_LEFT  = 1 << 14,
    KEY_RIGHT = 1 << 15,
    KEY_FIRE  = 1 << 16,
    KEY_LSK   = 1 << 17,
    KEY_RSK   = 1 << 18
};

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    constexpr bool empty() const { return w <= 0 || h <= 0; }

    constexpr bool contains(int px, int py) const {
        return !empty() && px >= x && py >= y && px < (x + w) && py < (y + h);
    }

    constexpr bool intersects(const Rect& o) const {
        if (empty() || o.empty()) {
            return false;
        }
        return x < (o.x + o.w) && (x + w) > o.x && y < (o.y + o.h) && (y + h) > o.y;
    }

    constexpr Rect intersected(const Rect& o) const {
        const int nx = x > o.x ? x : o.x;
        const int ny = y > o.y ? y : o.y;
        const int r1 = x + w;
        const int r2 = o.x + o.w;
        const int b1 = y + h;
        const int b2 = o.y + o.h;
        const int nr = r1 < r2 ? r1 : r2;
        const int nb = b1 < b2 ? b1 : b2;
        if (nr <= nx || nb <= ny) {
            return Rect{nx, ny, 0, 0};
        }
        return Rect{nx, ny, nr - nx, nb - ny};
    }
};

/// Fixed-capacity static object pool (zero heap allocation, deterministic O(N) or O(1) index reuse).
template <typename T, size_t Capacity>
class StaticPool {
public:
    static constexpr size_t kInvalidIndex = Capacity;

    constexpr StaticPool() = default;

    void clear() {
        used_.fill(false);
        activeCount_ = 0;
    }

    size_t allocIndex() {
        for (size_t i = 0; i < Capacity; ++i) {
            if (!used_[i]) {
                used_[i] = true;
                items_[i] = T{};
                ++activeCount_;
                if (activeCount_ > peakCount_) {
                    peakCount_ = activeCount_;
                }
                return i;
            }
        }
        return kInvalidIndex;
    }

    T* alloc() {
        const size_t idx = allocIndex();
        return idx < Capacity ? &items_[idx] : nullptr;
    }

    bool freeIndex(size_t idx) {
        if (idx >= Capacity || !used_[idx]) {
            return false;
        }
        used_[idx] = false;
        items_[idx] = T{};
        --activeCount_;
        return true;
    }

    bool free(const T* ptr) {
        if (!ptr) {
            return false;
        }
        const T* base = items_.data();
        if (ptr < base || ptr >= base + Capacity) {
            return false;
        }
        const size_t idx = static_cast<size_t>(ptr - base);
        return freeIndex(idx);
    }

    bool isActive(size_t idx) const {
        return idx < Capacity && used_[idx];
    }

    T* get(size_t idx) {
        return isActive(idx) ? &items_[idx] : nullptr;
    }

    const T* get(size_t idx) const {
        return isActive(idx) ? &items_[idx] : nullptr;
    }

    constexpr size_t capacity() const { return Capacity; }
    size_t activeCount() const { return activeCount_; }
    size_t peakCount() const { return peakCount_; }
    bool full() const { return activeCount_ >= Capacity; }
    bool empty() const { return activeCount_ == 0; }

    template <typename Fn>
    void forEachActive(Fn&& fn) {
        for (size_t i = 0; i < Capacity; ++i) {
            if (used_[i]) {
                fn(i, items_[i]);
            }
        }
    }

    template <typename Fn>
    void forEachActive(Fn&& fn) const {
        for (size_t i = 0; i < Capacity; ++i) {
            if (used_[i]) {
                fn(i, items_[i]);
            }
        }
    }

private:
    std::array<T, Capacity> items_{};
    std::array<bool, Capacity> used_{};
    size_t activeCount_ = 0;
    size_t peakCount_ = 0;
};

/// Fixed-capacity FIFO queue (zero heap allocation).
template <typename T, size_t Capacity>
class StaticQueue {
public:
    constexpr StaticQueue() = default;

    void clear() {
        head_ = 0;
        tail_ = 0;
        count_ = 0;
    }

    bool push(const T& item) {
        if (count_ >= Capacity) {
            return false;
        }
        data_[tail_] = item;
        tail_ = (tail_ + 1) % Capacity;
        ++count_;
        return true;
    }

    bool pop(T& out) {
        if (count_ == 0) {
            return false;
        }
        out = data_[head_];
        head_ = (head_ + 1) % Capacity;
        --count_;
        return true;
    }

    const T* peek(size_t offset = 0) const {
        if (offset >= count_) {
            return nullptr;
        }
        return &data_[(head_ + offset) % Capacity];
    }

    size_t size() const { return count_; }
    constexpr size_t capacity() const { return Capacity; }
    bool empty() const { return count_ == 0; }
    bool full() const { return count_ >= Capacity; }

private:
    std::array<T, Capacity> data_{};
    size_t head_ = 0;
    size_t tail_ = 0;
    size_t count_ = 0;
};

/// Fixed-capacity UTF-16 string buffer replacing std::u16string with zero heap allocation.
template <size_t MaxChars>
struct FixedU16String {
    std::array<char16_t, MaxChars + 1> buf{};
    uint16_t len = 0;

    void clear() {
        len = 0;
        buf[0] = u'\0';
    }

    bool pushBack(char16_t ch) {
        if (len >= MaxChars) {
            return false;
        }
        buf[len++] = ch;
        buf[len] = u'\0';
        return true;
    }

    const char16_t* data() const { return buf.data(); }
    char16_t* data() { return buf.data(); }
    size_t size() const { return len; }
    constexpr size_t capacity() const { return MaxChars; }
    bool empty() const { return len == 0; }

    char16_t operator[](size_t idx) const { return idx < len ? buf[idx] : u'\0'; }

    bool equalsAscii(const char* ascii) const {
        if (!ascii) {
            return false;
        }
        size_t i = 0;
        while (ascii[i] != '\0') {
            if (i >= len || buf[i] != static_cast<char16_t>(static_cast<uint8_t>(ascii[i]))) {
                return false;
            }
            ++i;
        }
        return i == len;
    }
};

/// Freestanding C-string helpers (Butano links with -nodefaultlibs, omitting libc strlen/strcmp).
/// Runtime branch uses volatile byte loads so GCC -O2 (-ftree-loop-distribute-patterns) cannot rewrite the loop
/// back into a libc strlen()/strcmp() call.
inline constexpr size_t cstrLen(const char* s) {
    if (!s) {
        return 0;
    }
    size_t n = 0;
    if (std::is_constant_evaluated()) {
        while (s[n] != '\0') {
            ++n;
        }
    } else {
        const volatile char* p = s;
        while (p[n] != '\0') {
            ++n;
        }
    }
    return n;
}

inline constexpr bool cstrEquals(const char* a, const char* b) {
    if (!a || !b) {
        return false;
    }
    size_t i = 0;
    if (std::is_constant_evaluated()) {
        while (a[i] != '\0' && b[i] != '\0') {
            if (a[i] != b[i]) {
                return false;
            }
            ++i;
        }
        return a[i] == b[i];
    }
    const volatile char* pa = a;
    const volatile char* pb = b;
    while (true) {
        const char ca = pa[i];
        const char cb = pb[i];
        if (ca != cb) {
            return false;
        }
        if (ca == '\0') {
            return true;
        }
        ++i;
    }
}

/// Replacement character emitted for malformed UTF-8 / Modified UTF-8 input (same as Java's String decoder).
/// GbaBitmapFont has no glyph for it and falls back to '?' when drawing.
inline constexpr char16_t kUnicodeReplacementChar = u'\uFFFD';
inline constexpr uint32_t kUtf8Invalid = 0xFFFFFFFFu;

/// Strict UTF-8 decoder for one codepoint starting at data[pos] (Unicode 15 Table 3-7 well-formed sequences).
/// Rejects overlong forms (C0/C1, E0 80..9F, F0 80..8F), UTF-16 surrogates (ED A0..BF) and > U+10FFFF (F4 90+, F5..FF).
/// On error returns kUtf8Invalid and advances `pos` past the maximal ill-formed subpart (at least 1 byte, never
/// past a byte that could start the next sequence), so callers emit exactly one U+FFFD per bad subpart.
inline uint32_t decodeUtf8Codepoint(const uint8_t* data, size_t byteLen, size_t& pos) {
    if (!data || pos >= byteLen) {
        pos = byteLen;
        return kUtf8Invalid;
    }
    const uint32_t b0 = data[pos];
    if (b0 < 0x80u) {
        ++pos;
        return b0;
    }
    size_t need = 0;
    uint32_t cp = 0;
    uint32_t lo = 0x80u;
    uint32_t hi = 0xBFu;
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        need = 1;
        cp = b0 & 0x1Fu;
    } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
        need = 2;
        cp = b0 & 0x0Fu;
        if (b0 == 0xE0u) {
            lo = 0xA0u;
        } else if (b0 == 0xEDu) {
            hi = 0x9Fu;
        }
    } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
        need = 3;
        cp = b0 & 0x07u;
        if (b0 == 0xF0u) {
            lo = 0x90u;
        } else if (b0 == 0xF4u) {
            hi = 0x8Fu;
        }
    } else {
        ++pos; // stray continuation byte, C0/C1 or F5..FF
        return kUtf8Invalid;
    }
    size_t i = pos + 1;
    for (size_t k = 0; k < need; ++k, ++i) {
        if (i >= byteLen) {
            pos = byteLen; // truncated sequence at end of buffer
            return kUtf8Invalid;
        }
        const uint32_t b = data[i];
        if (b < lo || b > hi) {
            pos = i; // do not swallow the offending byte: it may start a valid sequence
            return kUtf8Invalid;
        }
        cp = (cp << 6) | (b & 0x3Fu);
        lo = 0x80u;
        hi = 0xBFu;
    }
    pos = i;
    return cp;
}

/// Decodes Java Modified UTF-8 bytes (DataInputStream.readUTF payload) into a fixed UTF-16 buffer.
/// Returns number of char16_t units written. Supplementary characters arrive as two 3-byte surrogates (CESU-8)
/// and are passed through unchanged; U+0000 is encoded as C0 80. Malformed bytes (where Java would throw
/// UTFDataFormatException) become U+FFFD.
inline size_t decodeModifiedUtf8(const uint8_t* data, size_t byteLen, char16_t* out, size_t outCap) {
    if (!data || !out || outCap == 0) {
        return 0;
    }
    size_t i = 0;
    size_t outLen = 0;
    while (i < byteLen && outLen < outCap) {
        const uint32_t b0 = data[i];
        if ((b0 & 0x80u) == 0) {
            out[outLen++] = static_cast<char16_t>(b0);
            ++i;
        } else if ((b0 & 0xE0u) == 0xC0u) {
            if (i + 1 >= byteLen || (data[i + 1] & 0xC0u) != 0x80u) {
                out[outLen++] = kUnicodeReplacementChar;
                ++i;
                continue;
            }
            const uint32_t b1 = data[i + 1];
            out[outLen++] = static_cast<char16_t>(((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu));
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u) {
            if (i + 2 >= byteLen || (data[i + 1] & 0xC0u) != 0x80u || (data[i + 2] & 0xC0u) != 0x80u) {
                out[outLen++] = kUnicodeReplacementChar;
                ++i;
                continue;
            }
            const uint32_t b1 = data[i + 1];
            const uint32_t b2 = data[i + 2];
            out[outLen++] = static_cast<char16_t>(((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu));
            i += 3;
        } else {
            // Stray continuation byte or 4-byte lead (never valid in Modified UTF-8)
            out[outLen++] = kUnicodeReplacementChar;
            ++i;
        }
    }
    return outLen;
}

/// Big-endian J2ME stream reader operating strictly on caller-owned/ROM memory (zero heap allocation).
class ByteReader {
public:
    ByteReader() = default;
    ByteReader(const uint8_t* data, size_t size)
        : data_(data), size_(data ? size : 0), pos_(0) {}

    template <size_t N>
    explicit ByteReader(const std::array<uint8_t, N>& buf)
        : data_(buf.data()), size_(buf.size()), pos_(0) {}

    bool eof() const { return pos_ >= size_; }
    size_t remaining() const { return pos_ < size_ ? size_ - pos_ : 0; }
    size_t pos() const { return pos_; }
    void setPos(size_t p) { pos_ = p <= size_ ? p : size_; }
    void skip(size_t n) { pos_ = (n <= remaining()) ? (pos_ + n) : size_; }

    int8_t readByte() {
        if (pos_ >= size_) {
            return 0;
        }
        return static_cast<int8_t>(data_[pos_++]);
    }

    uint8_t readUByte() {
        if (pos_ >= size_) {
            return 0;
        }
        return data_[pos_++];
    }

    bool readBoolean() {
        return readUByte() != 0;
    }

    int16_t readShort() {
        if (remaining() < 2) {
            pos_ = size_;
            return 0;
        }
        const uint16_t v = static_cast<uint16_t>((static_cast<uint16_t>(data_[pos_]) << 8) | data_[pos_ + 1]);
        pos_ += 2;
        return static_cast<int16_t>(v);
    }

    uint16_t readUShort() {
        return static_cast<uint16_t>(readShort());
    }

    int32_t readInt() {
        if (remaining() < 4) {
            pos_ = size_;
            return 0;
        }
        const uint32_t v = (static_cast<uint32_t>(data_[pos_]) << 24) |
                           (static_cast<uint32_t>(data_[pos_ + 1]) << 16) |
                           (static_cast<uint32_t>(data_[pos_ + 2]) << 8) |
                           static_cast<uint32_t>(data_[pos_ + 3]);
        pos_ += 4;
        return static_cast<int32_t>(v);
    }

    int64_t readLong() {
        const uint64_t hi = static_cast<uint32_t>(readInt());
        const uint64_t lo = static_cast<uint32_t>(readInt());
        return static_cast<int64_t>((hi << 32) | lo);
    }

    size_t readUTF(char16_t* dst, size_t dstCap) {
        uint16_t len = readUShort();
        if (len > remaining()) {
            len = static_cast<uint16_t>(remaining());
        }
        const size_t n = len > 0 ? decodeModifiedUtf8(data_ + pos_, len, dst, dstCap) : 0;
        pos_ += len;
        return n;
    }

    template <size_t MaxChars>
    FixedU16String<MaxChars> readUTF() {
        FixedU16String<MaxChars> s;
        s.len = static_cast<uint16_t>(readUTF(s.buf.data(), MaxChars));
        s.buf[s.len] = u'\0';
        return s;
    }

    size_t readBytes(uint8_t* dst, size_t len) {
        if (!dst || len == 0) {
            return 0;
        }
        const size_t avail = remaining();
        const size_t n = len < avail ? len : avail;
        for (size_t i = 0; i < n; ++i) {
            dst[i] = data_[pos_ + i];
        }
        pos_ += n;
        return n;
    }

    /// Reads dim1, dim2, then dim1*dim2 big-endian shorts into a caller-owned flat buffer.
    /// Consumes all table shorts even if dstCapacity is smaller, returning actual element count read into dst.
    size_t readFlatShortTable(int16_t* dst, size_t dstCapacity, int16_t& outRows, int16_t& outCols) {
        outRows = readShort();
        outCols = readShort();
        if (outRows <= 0 || outCols <= 0) {
            return 0;
        }
        const size_t total = static_cast<size_t>(outRows) * static_cast<size_t>(outCols);
        size_t written = 0;
        for (size_t i = 0; i < total; ++i) {
            if (remaining() < 2) {
                // Truncated/corrupt table: stop instead of spinning up to 32767*32767 iterations.
                pos_ = size_;
                break;
            }
            const int16_t val = readShort();
            if (dst && written < dstCapacity) {
                dst[written++] = val;
            }
        }
        return written;
    }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t pos_ = 0;
};

/// Big-endian stream writer into a caller-provided fixed byte buffer (zero heap allocation).
class ByteWriterView {
public:
    ByteWriterView(uint8_t* buf, size_t capacity)
        : buf_(buf), cap_(buf ? capacity : 0), pos_(0) {}

    bool overflow() const { return overflow_; }
    size_t size() const { return pos_; }
    size_t capacity() const { return cap_; }
    void reset() { pos_ = 0; overflow_ = false; }

    void writeByte(int8_t v) { writeUByte(static_cast<uint8_t>(v)); }

    void writeUByte(uint8_t v) {
        if (!buf_ || pos_ >= cap_) {
            overflow_ = true;
            return;
        }
        buf_[pos_++] = v;
    }

    void writeBoolean(bool v) { writeUByte(v ? 1 : 0); }

    void writeShort(int16_t v) {
        const uint16_t u = static_cast<uint16_t>(v);
        writeUByte(static_cast<uint8_t>((u >> 8) & 0xFFu));
        writeUByte(static_cast<uint8_t>(u & 0xFFu));
    }

    void writeInt(int32_t v) {
        const uint32_t u = static_cast<uint32_t>(v);
        writeUByte(static_cast<uint8_t>((u >> 24) & 0xFFu));
        writeUByte(static_cast<uint8_t>((u >> 16) & 0xFFu));
        writeUByte(static_cast<uint8_t>((u >> 8) & 0xFFu));
        writeUByte(static_cast<uint8_t>(u & 0xFFu));
    }

    void writeLong(int64_t v) {
        const uint64_t u = static_cast<uint64_t>(v);
        writeInt(static_cast<int32_t>(u >> 32));
        writeInt(static_cast<int32_t>(u & 0xFFFFFFFFULL));
    }

    void writeBytes(const uint8_t* src, size_t len) {
        if (!src && len > 0) {
            overflow_ = true;
            return;
        }
        for (size_t i = 0; i < len; ++i) {
            writeUByte(src[i]);
        }
    }

    void writeUTF(const char16_t* u16, size_t u16Len) {
        if (!u16 && u16Len > 0) {
            overflow_ = true;
            return;
        }
        // Compute Modified UTF-8 byte count first
        size_t utfLen = 0;
        for (size_t i = 0; i < u16Len; ++i) {
            const uint16_t c = static_cast<uint16_t>(u16[i]);
            if (c >= 0x0001u && c <= 0x007Fu) {
                utfLen += 1;
            } else if (c <= 0x07FFu) {
                utfLen += 2;
            } else {
                utfLen += 3;
            }
        }
        if (utfLen > 65535u) {
            overflow_ = true;
            return;
        }
        writeShort(static_cast<int16_t>(utfLen));
        for (size_t i = 0; i < u16Len; ++i) {
            const uint16_t c = static_cast<uint16_t>(u16[i]);
            if (c >= 0x0001u && c <= 0x007Fu) {
                writeUByte(static_cast<uint8_t>(c));
            } else if (c <= 0x07FFu) {
                writeUByte(static_cast<uint8_t>(0xC0u | ((c >> 6) & 0x1Fu)));
                writeUByte(static_cast<uint8_t>(0x80u | (c & 0x3Fu)));
            } else {
                writeUByte(static_cast<uint8_t>(0xE0u | ((c >> 12) & 0x0Fu)));
                writeUByte(static_cast<uint8_t>(0x80u | ((c >> 6) & 0x3Fu)));
                writeUByte(static_cast<uint8_t>(0x80u | (c & 0x3Fu)));
            }
        }
    }

private:
    uint8_t* buf_ = nullptr;
    size_t cap_ = 0;
    size_t pos_ = 0;
    bool overflow_ = false;
};

} // namespace gba_engine
