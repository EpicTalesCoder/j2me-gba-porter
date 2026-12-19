#!/usr/bin/env python3
"""Regression tests for the ponytail-audit fixes in j2me-gba-porter."""

from __future__ import annotations

import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
import zipfile
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[1]
SCRIPTS_DIR = REPO_ROOT / "skills" / "jar-to-gba-port" / "scripts"
RESOURCES_DIR = REPO_ROOT / "skills" / "jar-to-gba-port" / "resources"

sys.path.insert(0, str(SCRIPTS_DIR))
sys.path.insert(0, str(RESOURCES_DIR))

import prepare_gba_assets as prep  # noqa: E402
import verify_port_fidelity as vpf  # noqa: E402


def _make_base_manifest() -> dict:
    return {
        "schema_version": "1.0",
        "game_title": "Test Game",
        "source_type": "j2me_jar",
        "source_file": "test.jar",
        "original_resolution": {"width": 176, "height": 208},
        "tick_ms": 50,
        "playable_characters": {
            "exact_count": 2,
            "source_evidence": "Game.java:L10",
            "cpp_count_symbol": "kPlayableCharacterCount",
            "entries": [
                {"id": 0, "name": "HeroA", "java_ref": "Game.java:L11", "cpp_ref": "src/game.cpp:kChars[0]"},
                {"id": 1, "name": "HeroB", "java_ref": "Game.java:L12", "cpp_ref": "src/game.cpp:kChars[1]"},
            ],
        },
        "game_states": {
            "exact_count": 3,
            "source_evidence": "Game.java:L20",
            "entries": [
                {
                    "id": 0,
                    "name": "MainMenu",
                    "java_ref": "Game.java:L21",
                    "cpp_enum": "GameState::MainMenu",
                    "transitions": ["Playing"],
                },
                {
                    "id": 1,
                    "name": "Playing",
                    "java_ref": "Game.java:L22",
                    "cpp_enum": "GameState::Playing",
                    "transitions": ["LevelCleared", "MainMenu"],
                },
                {
                    "id": 2,
                    "name": "LevelCleared",
                    "java_ref": "Game.java:L23",
                    "cpp_enum": "GameState::LevelCleared",
                    "transitions": ["MainMenu"],
                },
            ],
        },
        "maps": {
            "exact_count": 1,
            "source_evidence": "Map.java:L1",
            "parser_java_ref": "Map.java:loadMap",
            "parser_cpp_ref": "src/game.cpp:loadMap",
            "entries": [
                {
                    "id": 0,
                    "name": "Stage1",
                    "raw_asset": "maps/m0.blm",
                    "width": 16,
                    "height": 16,
                    "spawn_count": 1,
                    "warp_count": 0,
                }
            ],
        },
        "java_class_inventory": [
            {"class_name": "Game", "status": "ported", "target": "src/game.cpp", "notes": "main"}
        ],
        "binary_assets_inventory": [
            {
                "raw_path": "maps/m0.blm",
                "kind": "map",
                "status": "parsed_at_runtime",
                "consumer": "loadMap",
                "runtime_symbol": "loadMap",
            }
        ],
        "formulas_and_mechanics": [
            {
                "name": "damage",
                "java_ref": "Game.java:L50",
                "cpp_ref": "src/game.cpp:damage",
                "verified_vectors": True,
            }
        ],
        "save_schema": {
            "record_stores": ["rs"],
            "sram_slots": 1,
            "magic": "JGB1",
            "fields": [{"name": "score", "type": "int32"}],
        },
        "hardware_deviations": [],
    }


def _write_project(root: Path, manifest: dict, src_files: dict[str, str], raw_files: dict[str, bytes] | None = None,
                   data_files: dict[str, bytes] | None = None, screenshots: list[str] | None = None) -> None:
    (root / "src").mkdir(parents=True, exist_ok=True)
    for rel, content in src_files.items():
        p = root / "src" / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(content, encoding="utf-8")
    raw_root = root / "decompiled_java" / "raw_assets"
    raw_root.mkdir(parents=True, exist_ok=True)
    for rel, blob in (raw_files or {"maps/m0.blm": b"\x01\x02"}).items():
        p = raw_root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(blob)
    if data_files:
        data_root = root / "data"
        data_root.mkdir(parents=True, exist_ok=True)
        for rel, blob in data_files.items():
            (data_root / rel).write_bytes(blob)
    if screenshots is not None:
        shot_dir = root / "qa" / "screenshots"
        shot_dir.mkdir(parents=True, exist_ok=True)
        for name in screenshots:
            (shot_dir / name).write_bytes(b"\x89PNG\r\n\x1a\n" + b"0" * 160)
    (root / "PORT_AUDIT_MANIFEST.json").write_text(json.dumps(manifest), encoding="utf-8")
    (root / "FIDELITY_REPORT.md").write_text("# Report\n- [x] Verified\n", encoding="utf-8")


def _write_wav_with_list_chunk(path: Path, rate: int = 16000) -> None:
    pcm = bytes([128 + (i % 16) for i in range(64)])
    fmt = struct.pack("<HHIIHH", 1, 1, rate, rate, 1, 8)
    info = b"INFO" + b"INAM" + struct.pack("<I", 4) + b"abc\x00"
    chunks = (
        b"fmt " + struct.pack("<I", len(fmt)) + fmt
        + b"data" + struct.pack("<I", len(pcm)) + pcm
        + b"LIST" + struct.pack("<I", len(info)) + info
    )
    path.write_bytes(b"RIFF" + struct.pack("<I", 4 + len(chunks)) + b"WAVE" + chunks)


class VerifyPortFidelityTests(unittest.TestCase):
    def test_digit_separator_and_char_literal_stripping(self) -> None:
        code = (
            "int x = 1'000; int h = 0xFF'AA; int b = 0b1010'0101; "
            "auto f1 = 0x1p1'0; auto f2 = 0x1.0p+1'0; auto f3 = 0x1.ab'cdp2; auto f4 = 0x.ab'cdp2; "
            "char c = u8'a'; switch(c){case'a': float y = 1.0f; break; case'0': void* p = malloc(4); break;}\n"
        )
        stripped = vpf.strip_cpp_comments_and_literals(code)[0]
        self.assertIn("0x1p1'0", stripped)
        self.assertIn("0x1.0p+1'0", stripped)
        self.assertIn("0x1.ab'cdp2", stripped)
        self.assertIn("0x.ab'cdp2", stripped)
        self.assertIn("float y", stripped)
        self.assertIn("malloc(4)", stripped)
        self.assertNotIn("'a'", stripped)
        self.assertNotIn("'0'", stripped)

    def test_check_7_catches_delete_try_catch_typeid_allows_eq_delete(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = (
                "struct Foo { Foo(const Foo&) = delete; };\n"
                "void bad(Foo* f) { delete f; try { (void)typeid(*f); } catch (...) {} }\n"
            )
            _write_project(root, _make_base_manifest(), {"game.cpp": src})
            cpp = vpf.collect_cpp_files(root)
            res = vpf.check_7_anti_shortcut_and_gba_patterns(root, cpp, strict=True)
            joined = "\n".join(res.errors)
            self.assertIn("delete (heap)", joined)
            self.assertIn("try", joined)
            self.assertIn("catch", joined)
            self.assertIn("typeid", joined)
            self.assertNotIn("line 1", joined.lower())
            self.assertFalse(any(":1:" in e for e in res.errors))

    def test_check_6_catches_arbitrary_raw_asset_extensions(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write_project(
                root,
                _make_base_manifest(),
                {"game.cpp": ""},
                raw_files={"maps/m0.blm": b"\x01", "maps/extra.blm": b"\x02", "META-INF/MANIFEST.MF": b"M"},
            )
            res = vpf.check_6_binary_assets(_make_base_manifest(), root, strict=True)
            self.assertTrue(any("maps/extra.blm" in e for e in res.errors))
            self.assertFalse(any("META-INF/" in e for e in res.errors))

    def test_checks_1_2_3_strict_errors(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["formulas_and_mechanics"] = []
            m["game_states"]["entries"][0]["transitions"] = ["NonExistentState"]
            _write_project(root, m, {"game.cpp": "extern const int kPlayableCharacterCount;\n"})
            c1, parsed = vpf.check_1_manifest_schema(root / "PORT_AUDIT_MANIFEST.json", strict=True)
            assert parsed is not None
            self.assertTrue(any("formulas_and_mechanics is empty" in e for e in c1.errors))
            cpp = vpf.collect_cpp_files(root)
            c2 = vpf.check_2_playable_characters(parsed, cpp, strict=True)
            self.assertTrue(any("integer literal" in e or "literal" in e.lower() for e in c2.errors))
            c3 = vpf.check_3_game_states(parsed, cpp, strict=True)
            self.assertTrue(any("NonExistentState" in e for e in c3.errors))

    def test_check_9_and_11_generic_ui_states_and_render_prefix(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            src = """
inline constexpr int kPlayableCharacterCount = 2;
void drawMenu();
void renderCleared();
void step(GameState s, bool ok) {
    switch (s) {
        case GameState::MainMenu:
            if (!ok) return;
            drawMenu();
            break;
        case GameState::LevelCleared:
            renderCleared();
            break;
        default:
            break;
    }
}
"""
            _write_project(root, m, {"game.cpp": src}, screenshots=["01_main_menu.png"])
            cpp = vpf.collect_cpp_files(root)
            c9 = vpf.check_9_ui_screen_separation(m, cpp, strict=True)
            self.assertEqual(c9.errors, [])
            c11 = vpf.check_11_screenshot_coverage(m, root, strict=True)
            self.assertEqual(c11.stats["missing_ui_screenshots"], ["LevelCleared"])

            # Shared renderer without ui_group fails; matching ui_group passes; is_ui=False skips screenshot.
            src_shared = src.replace("renderCleared();", "drawMenu();")
            (root / "src" / "game.cpp").write_text(src_shared, encoding="utf-8")
            cpp_shared = vpf.collect_cpp_files(root)
            c9_fail = vpf.check_9_ui_screen_separation(m, cpp_shared, strict=True)
            self.assertTrue(c9_fail.errors)
            m["game_states"]["entries"][0]["ui_group"] = "menu"
            m["game_states"]["entries"][2]["ui_group"] = "menu"
            c9_grp = vpf.check_9_ui_screen_separation(m, cpp_shared, strict=True)
            self.assertEqual(c9_grp.errors, [])
            m["game_states"]["entries"][2]["is_ui"] = False
            c11_skip = vpf.check_11_screenshot_coverage(m, root, strict=True)
            self.assertEqual(c11_skip.errors, [])

            # Multi-line braced early return inside a case must not drop subsequent draw/render calls.
            src_braced = src.replace(
                "if (!ok) return;\n            drawMenu();",
                "if (!ok) {\n                return;\n            }\n            drawMenu();",
            )
            (root / "src" / "game.cpp").write_text(src_braced, encoding="utf-8")
            m["game_states"]["entries"][2]["is_ui"] = True
            del m["game_states"]["entries"][0]["ui_group"]
            del m["game_states"]["entries"][2]["ui_group"]
            c9_braced = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(c9_braced.errors, [])

            # Allman-braced case above default: must not absorb default's drawFallback() call.
            src_allman = """
inline constexpr int kPlayableCharacterCount = 2;
void step(GameState s) {
    switch (s) {
        case GameState::MainMenu:
        {
            drawMenu();
            break;
        }
        case GameState::LevelCleared:
            drawMenu();
            break;
        default:
            drawFallback();
            break;
    }
}
"""
            (root / "src" / "game.cpp").write_text(src_allman, encoding="utf-8")
            c9_allman = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
            self.assertTrue(any("drawMenu" in e for e in c9_allman.errors), c9_allman.errors)

            # Nested switch (with inner default:/case) inside a UI case must not reset the outer case.
            src_nested = """
inline constexpr int kPlayableCharacterCount = 2;
void step(GameState s, int sub) {
    switch (s) {
        case GameState::MainMenu:
            switch (sub) {
                case 0:
                    drawSub();
                    break;
                default:
                    drawOther();
                    break;
            }
            drawMenu();
            break;
        case GameState::LevelCleared:
            renderCleared();
            break;
        default:
            break;
    }
}
"""
            (root / "src" / "game.cpp").write_text(src_nested, encoding="utf-8")
            c9_nested = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(c9_nested.errors, [], c9_nested.errors)

            # Two-line unbraced early-return guard must not drop the following draw/render call.
            src_unbraced = src.replace(
                "if (!ok) return;\n            drawMenu();",
                "if (!ok)\n                return;\n            drawMenu();",
            )
            (root / "src" / "game.cpp").write_text(src_unbraced, encoding="utf-8")
            c9_unbraced = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(c9_unbraced.errors, [], c9_unbraced.errors)

            # Multi-line wrapped unbraced if (...) condition followed by return; must keep case alive.
            src_wrapped = src.replace(
                "if (!ok) return;\n            drawMenu();",
                "if (!ok &&\n                ready)\n                return;\n            drawMenu();",
            )
            (root / "src" / "game.cpp").write_text(src_wrapped, encoding="utf-8")
            c9_wrapped = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(c9_wrapped.errors, [], c9_wrapped.errors)

            # [[likely]] / [[unlikely]] before a next-line unbraced return must keep the case alive.
            for attr_guard in (
                "if (ok) [[likely]]\n                return;\n            drawMenu();",
                "if (!ok &&\n                ready) [[unlikely]]\n                return;\n            drawMenu();",
                "if (ok)\n                [[likely]]\n                return;\n            drawMenu();",
                "if (int x = 1; x > 0)\n                return;\n            drawMenu();",
                "if constexpr (true)\n                return;\n            drawMenu();",
                "if constexpr (true) return;\n            drawMenu();",
                "if (!ok)\n#ifdef DEBUG\n                return;\n#endif\n            drawMenu();",
                "if (!ok)\n#ifdef DEBUG\n                logAndReturn();\n#else\n                return;\n#endif\n            drawMenu();",
            ):
                src_attr = src.replace("if (!ok) return;\n            drawMenu();", attr_guard)
                (root / "src" / "game.cpp").write_text(src_attr, encoding="utf-8")
                c9_attr = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
                self.assertEqual(c9_attr.errors, [], attr_guard)

            # Explicit screenshot: null must fall back to auto-matching instead of looking for 'None'.
            m["game_states"]["entries"][0]["screenshot"] = None
            c11_null = vpf.check_11_screenshot_coverage(m, root, strict=True)
            self.assertEqual(c11_null.stats["missing_ui_screenshots"], ["LevelCleared"])

            # Explicit screenshot override must reject empty PNGs, non-PNG files, and traversal paths.
            shot_dir = root / "qa" / "screenshots"
            (shot_dir / "empty.png").write_bytes(b"")
            (shot_dir / "notes.txt").write_bytes(b"x" * 200)
            outside = root / "qa" / "outside.png"
            outside.write_bytes(b"\x89PNG\r\n\x1a\n" + b"0" * 160)
            for bad_name in ("empty.png", "notes.txt", "../outside.png"):
                m["game_states"]["entries"][2]["screenshot"] = bad_name
                c11_bad = vpf.check_11_screenshot_coverage(m, root, strict=True)
                self.assertEqual(c11_bad.stats["missing_ui_screenshots"], ["LevelCleared"], bad_name)

    def test_check_10_offline_embed_and_call_sites(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["binary_assets_inventory"].extend([
                {"raw_path": "maps/bg.png", "kind": "bg", "status": "converted_offline", "consumer": "graphics/bg"},
                {"raw_path": "data/p.bin", "kind": "data", "status": "converted_offline", "consumer": "graphics/p"},
                {"raw_path": "data/k0", "kind": "data", "status": "parsed_at_runtime", "consumer": "k", "runtime_symbol": "keyframe"},
                {"raw_path": "data/null_sym.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "n", "runtime_symbol": None},
            ])
            # data/bg.bin must NOT collide with converted_offline maps/bg.png; data/p.bin MUST flag.
            src = (
                "bool loadMap(int id);\n"
                "bool Loader::loadMap(int id) { return id == 0; }\n"
                "void caller(bool ok) { if (ok) loadMap(0); }\n"
                "unsigned char* keyframe();\n"
                "const char* const* keyframe();\n"
                "const char* const* Loader::keyframe();\n"
                "struct Data* const* keyframe();\n"
                "ns::Type<A, B>* const& keyframe();\n"
                "[[nodiscard]] const char* keyframe();\n"
                "const char* [[gnu::unused]] keyframe();\n"
                "template<typename T> T* keyframe();\n"
                "bn::span<const uint8_t>::iterator* keyframe();\n"
                "const Outer<int>::Inner* keyframe();\n"
                "typename Foo<T>::Bar* keyframe();\n"
                "::ns::Type* keyframe();\n"
                "::Foo* Loader::keyframe();\n"
                "std::array<int, sizeof(int)>* keyframe();\n"
                "const std::pair<int, int>* Loader::keyframe();\n"
            )
            _write_project(root, m, {"game.cpp": src}, data_files={"bg.bin": b"\x00", "p.bin": b"\x00"})
            cpp = vpf.collect_cpp_files(root)
            c10 = vpf.check_10_runtime_asset_consumption(m, root, cpp, strict=True)
            joined = "\n".join(c10.errors)
            self.assertNotIn("maps/bg.png", joined)
            self.assertIn("data/p.bin", joined)
            self.assertNotIn("loadMap", joined)
            self.assertIn("keyframe", joined)
            self.assertNotIn("None()", joined)

            # Wrapped multiplication and comparison continuation lines MUST count as calls.
            for snippet in (
                "int f(int base, int stride) { return base +\n    stride * keyframe(); }\nvoid c() { loadMap(0); }\n",
                "int f(int stride) { return\n    stride * keyframe(); }\nvoid c() { loadMap(0); }\n",
                "int f(int base, int stride) { return base +\n#ifdef EXTRA\n    stride * keyframe();\n#endif\n    0; }\nvoid c() { loadMap(0); }\n",
                "bool f(int a, int b, int c) { bool ok =\n    a < b && c > keyframe(); return ok; }\nvoid d() { loadMap(0); }\n",
            ):
                (root / "src" / "game.cpp").write_text(snippet, encoding="utf-8")
                c10_wrap = vpf.check_10_runtime_asset_consumption(m, root, vpf.collect_cpp_files(root), strict=True)
                wrap_joined = "\n".join(c10_wrap.errors)
                self.assertNotIn("keyframe", wrap_joined, snippet)
                self.assertNotIn("loadMap", wrap_joined, snippet)

            # Active #include "p_bin.h" must fail without data/p.bin; commented-out include must pass.
            (root / "data" / "p.bin").unlink()
            (root / "src" / "game.cpp").write_text(
                '#include "p_bin.h"\n// #include "bg_png_bin.h"\nvoid caller() { loadMap(0); }\n',
                encoding="utf-8",
            )
            c10_inc = vpf.check_10_runtime_asset_consumption(m, root, vpf.collect_cpp_files(root), strict=True)
            inc_joined = "\n".join(c10_inc.errors)
            self.assertIn("data/p.bin", inc_joined)
            self.assertIn("include=True", inc_joined)
            self.assertNotIn("maps/bg.png", inc_joined)

            # Calls after <, [, %, ^, >, >>, co_return, comparisons, and attributes vs template decls.
            for call_line, col in (
                ("for (int i = 0; i < keyframe(); ++i) {", "for (int i = 0; i < "),
                ("return data[keyframe()];", "return data["),
                ("return a % keyframe();", "return a % "),
                ("return a ^ keyframe();", "return a ^ "),
                ("co_return keyframe();", "co_return "),
                ("if (x > keyframe())", "if (x > "),
                ("if ((a < b) > keyframe())", "if ((a < b) > "),
                ("if (a < b & c > keyframe())", "if (a < b & c > "),
                ("if (a < b | c > keyframe())", "if (a < b | c > "),
                ("if (a < b ^ c > keyframe())", "if (a < b ^ c > "),
                ("foo(a < b, c > keyframe());", "foo(a < b, c > "),
                ("return a < b && c > keyframe();", "return a < b && c > "),
                ("return a << 1 > keyframe();", "return a << 1 > "),
                ("return x >> keyframe();", "return x >> "),
                ("[[likely]] return x * keyframe();", "[[likely]] return x * "),
                ("[[likely]] keyframe();", "[[likely]] "),
                ("if (ok) [[likely]] keyframe();", "if (ok) [[likely]] "),
                ("if (ok) [[unlikely]] Loader::keyframe();", "if (ok) [[unlikely]] Loader::"),
            ):
                self.assertTrue(vpf._is_call_site(call_line, len(col)), call_line)
            for decl_line, col in (
                ("bn::span<const uint8_t> keyframe();", "bn::span<const uint8_t> "),
                ("std::vector<std::pair<int, int>> keyframe();", "std::vector<std::pair<int, int>> "),
                ("std::function<void(int)> keyframe();", "std::function<void(int)> "),
                ("Foo<int&&> keyframe();", "Foo<int&&> "),
                ("Foo<sizeof(int) == 4> keyframe();", "Foo<sizeof(int) == 4> "),
                ("template<typename T, bool B = (sizeof(T) > 4)> Foo<T> keyframe();", "template<typename T, bool B = (sizeof(T) > 4)> Foo<T> "),
                ("[[nodiscard]] int keyframe();", "[[nodiscard]] int "),
            ):
                self.assertFalse(vpf._is_call_site(decl_line, len(col)), decl_line)

            # Declaration-only loadMap with no call site MUST fail.
            (root / "src" / "game.cpp").write_text("bool loadMap(int id);\n", encoding="utf-8")
            c10_dead = vpf.check_10_runtime_asset_consumption(m, root, vpf.collect_cpp_files(root), strict=True)
            self.assertTrue(any("loadMap" in e for e in c10_dead.errors))


class AssetAndFontToolTests(unittest.TestCase):
    def test_sprite_sheet_scaling_preserves_all_frames(self) -> None:
        from PIL import Image

        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            sheet = Image.new("RGBA", (30, 10), (0, 0, 0, 0))
            sheet.paste((255, 0, 0, 255), (0, 0, 10, 10))
            sheet.paste((0, 255, 0, 255), (10, 0, 20, 10))
            sheet.paste((0, 0, 255, 255), (20, 0, 30, 10))
            bmp = t / "s.bmp"
            meta_p = t / "s.json"
            cw, ch, kind, _ = prep.convert_image_to_gba(
                sheet, bmp, meta_p, asset_type="sprite", bpp=4, scale=0.75, crop_max=None, frame=(10, 10), dither=False
            )
            self.assertEqual(kind, "sprite")
            meta = json.loads(meta_p.read_text(encoding="utf-8"))
            self.assertEqual(meta["height"], 8)
            self.assertEqual((cw, ch), (8, 24))

            # auto classification must inspect scaled dimensions, not original dimensions.
            icon_80 = Image.new("RGBA", (80, 80), (255, 0, 0, 255))
            _, _, kind_down, _ = prep.convert_image_to_gba(
                icon_80, t / "down.bmp", t / "down.json", asset_type="auto", bpp=4, scale=0.5, crop_max=None, frame=None, dither=False
            )
            self.assertEqual(kind_down, "sprite")
            spr_48 = Image.new("RGBA", (48, 48), (0, 255, 0, 255))
            _, _, kind_up, _ = prep.convert_image_to_gba(
                spr_48, t / "up.bmp", t / "up.json", asset_type="auto", bpp=4, scale=1.5, crop_max=None, frame=None, dither=False
            )
            self.assertEqual(kind_up, "regular_bg")

    def test_wav_python_strips_metadata_and_prefers_external(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            src = t / "in.wav"
            dst = t / "out.wav"
            _write_wav_with_list_chunk(src, 16000)
            status = prep.convert_wav_python(src, dst, 16000)
            self.assertEqual(status, "copied-clean")
            self.assertNotIn(b"LIST", dst.read_bytes())
            with wave.open(str(dst), "rb") as wf:
                self.assertEqual((wf.getnchannels(), wf.getsampwidth(), wf.getframerate()), (1, 1, 16000))

            with mock.patch.object(prep, "convert_with_external", return_value="converted-ffmpeg") as mocked:
                got = prep.convert_audio_file(src, dst, 16000, midi_to_wav=False)
                self.assertEqual(got, "converted-ffmpeg")
                mocked.assert_called_once()

            if shutil.which("ffmpeg"):
                in_place = t / "inplace.wav"
                _write_wav_with_list_chunk(in_place, 16000)
                in_place.chmod(0o644)
                status_ip = prep.convert_with_external(in_place, in_place, 16000)
                self.assertEqual(status_ip, "converted-ffmpeg")
                self.assertNotIn(b"LIST", in_place.read_bytes())
                self.assertEqual(in_place.stat().st_mode & 0o777, 0o644)

                empty_wav = t / "empty.wav"
                with wave.open(str(empty_wav), "wb") as wf:
                    wf.setnchannels(1)
                    wf.setsampwidth(1)
                    wf.setframerate(16000)
                    wf.writeframes(b"")
                with self.assertRaises(ValueError):
                    prep.convert_with_external(empty_wav, t / "empty_out.wav", 16000)
                self.assertFalse((t / "empty_out.wav").exists())

    def test_gen_vn_font_extra_chars_and_both_compile_modes(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            proj = Path(tmp)
            res = subprocess.run(
                [sys.executable, str(RESOURCES_DIR / "gen_vn_font_gba.py"), "--project-dir", str(proj), "--extra-chars", "–´"],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(res.returncode, 0, res.stderr + res.stdout)
            inc = proj / "src" / "gba_engine" / "GbaFontGlyphs.inc"
            text = inc.read_text(encoding="utf-8")
            self.assertIn("0x2013u", text)
            self.assertIn("0x00B4u", text)

            # Copy kit headers so non-standalone mode compiles against GbaBitmapFont.hpp.
            shutil.copytree(RESOURCES_DIR / "gba_engine", proj / "src" / "gba_engine", dirs_exist_ok=True)
            shutil.copytree(RESOURCES_DIR / "gba_platform", proj / "src" / "gba_platform", dirs_exist_ok=True)
            standalone_cpp = proj / "standalone.cpp"
            standalone_cpp.write_text('#define GBA_FONT_GLYPHS_STANDALONE\n#include "gba_engine/GbaFontGlyphs.inc"\nint main(){return findGbaFontGlyph(u\'A\')!=nullptr?0:1;}\n', encoding="utf-8")
            integrated_cpp = proj / "integrated.cpp"
            integrated_cpp.write_text('#include "gba_engine/GbaBitmapFont.hpp"\n#include "gba_engine/GbaFontGlyphs.inc"\nint main(){return findGbaFontGlyph(0x00C0)!=nullptr?0:1;}\n', encoding="utf-8")

            integrated_srcs = [
                str(proj / "src" / "gba_engine" / "GbaBitmapFont.cpp"),
                str(proj / "src" / "gba_engine" / "GbaGraphics.cpp"),
                str(proj / "src" / "gba_platform" / "GbaPlatform.cpp"),
            ]
            for src_cpp, extra in ((standalone_cpp, []), (integrated_cpp, integrated_srcs)):
                out_bin = proj / src_cpp.stem
                cmd = ["g++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-DHOST_QA_TEST", f"-I{proj / 'src'}", str(src_cpp), *extra, "-o", str(out_bin)]
                cp = subprocess.run(cmd, capture_output=True, text=True)
                self.assertEqual(cp.returncode, 0, cp.stderr)
                rp = subprocess.run([str(out_bin)], capture_output=True, text=True)
                self.assertEqual(rp.returncode, 0)

    def test_decompile_jar_fails_closed_without_sha_tool(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            fake_bin = t / "bin"
            fake_bin.mkdir()
            for tool in ("bash", "dirname", "basename", "mkdir", "mktemp", "rm", "mv", "pwd", "unzip", "java", "awk"):
                found = shutil.which(tool)
                if found:
                    (fake_bin / tool).symlink_to(found)
            # Fake curl writes dummy jar content without providing sha256sum or shasum.
            curl_stub = fake_bin / "curl"
            curl_stub.write_text("#!/usr/bin/env bash\nwhile [ $# -gt 0 ]; do if [ \"$1\" = \"-o\" ]; then printf 'x' > \"$2\"; exit 0; fi; shift; done\nexit 1\n", encoding="utf-8")
            curl_stub.chmod(0o755)
            jar = t / "dummy.jar"
            jar.write_bytes(b"PK\x05\x06" + b"\x00" * 18)
            env = {
                "PATH": str(fake_bin),
                "HOME": str(t / "home"),
                "XDG_CACHE_HOME": str(t / "cache"),
            }
            scripts_tmp = t / "scripts"
            scripts_tmp.mkdir()
            script_copy = scripts_tmp / "decompile_jar.sh"
            shutil.copy2(SCRIPTS_DIR / "decompile_jar.sh", script_copy)
            res = subprocess.run(
                [str(fake_bin / "bash"), str(script_copy), str(jar), str(t / "out")],
                env=env,
                capture_output=True,
                text=True,
            )
            self.assertEqual(res.returncode, 1)
            self.assertIn("Neither sha256sum nor shasum", res.stderr)

    def test_check_rom_hygiene_nm_failure_and_conversion_symbols(self) -> None:
        script = (SCRIPTS_DIR / "build_and_verify_gba.sh").read_text(encoding="utf-8")
        start = script.index("check_rom_hygiene() {")
        end = script.index("\nif [ \"$MODE\" = \"check_only\" ]", start)
        func_src = script[start:end]
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            elf = t / "game.elf"
            elf.write_bytes(b"ELF")
            # 1) nm exits non-zero -> must warn, NOT print PASSED.
            harness_fail = (
                "set -euo pipefail\n"
                "tc_run() { bash -c \"$1\"; }\n"
                + func_src
                + f'\ncheck_rom_hygiene "{elf}" ""\n'
            )
            fake_bin = t / "bin"
            fake_bin.mkdir()
            nm_fail = fake_bin / "arm-none-eabi-nm"
            nm_fail.write_text("#!/usr/bin/env bash\necho 'bad elf' >&2\nexit 1\n", encoding="utf-8")
            nm_fail.chmod(0o755)
            env = {**dict(PATH=f"{fake_bin}:/usr/bin:/bin")}
            r1 = subprocess.run(["bash", "-c", harness_fail], env=env, capture_output=True, text=True)
            self.assertEqual(r1.returncode, 0)
            self.assertIn("unavailable or failed", r1.stderr)
            self.assertNotIn("PASSED", r1.stdout)

            # 2) Standard soft-float helpers emitted by nm -> must FAIL with exit 1.
            for sym in ("__aeabi_i2f", "__aeabi_frsub", "__aeabi_cfcmpeq", "__aeabi_fneg", "__aeabi_h2f"):
                nm_fail.write_text(f"#!/usr/bin/env bash\necho '08001234 T {sym}'\n", encoding="utf-8")
                nm_fail.chmod(0o755)
                r2 = subprocess.run(["bash", "-c", harness_fail], env=env, capture_output=True, text=True)
                self.assertEqual(r2.returncode, 1, sym)
                self.assertIn(sym, r2.stderr)

            # 3) Integer/memory EABI helpers -> must PASS cleanly.
            nm_fail.write_text("#!/usr/bin/env bash\nprintf '08001234 T __aeabi_idiv\\n08001240 T __aeabi_memcpy\\n'\n", encoding="utf-8")
            nm_fail.chmod(0o755)
            r3 = subprocess.run(["bash", "-c", harness_fail], env=env, capture_output=True, text=True)
            self.assertEqual(r3.returncode, 0, r3.stderr)
            self.assertIn("Soft-float check PASSED", r3.stdout)

    def test_decompile_jar_cached_sha_mismatch_and_java_lt_17(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            jar = t / "dummy.jar"
            jar.write_bytes(b"PK\x05\x06" + b"\x00" * 18)
            cache = t / "cache" / "j2me-gba-porter" / "decompilers"
            cache.mkdir(parents=True)
            vf_cached = cache / "vineflower-1.12.0.jar"
            vf_cached.write_bytes(b"corrupted-vf")
            cfr_cached = cache / "cfr-0.152.jar"
            cfr_cached.write_bytes(b"corrupted-cfr")
            scripts_tmp = t / "scripts"
            scripts_tmp.mkdir()
            script_copy = scripts_tmp / "decompile_jar.sh"
            shutil.copy2(SCRIPTS_DIR / "decompile_jar.sh", script_copy)
            env = {
                "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
                "HOME": str(t / "home"),
                "XDG_CACHE_HOME": str(t / "cache"),
            }
            # Tampered cached JAR must be discarded and fail in --offline mode.
            res = subprocess.run(
                ["bash", str(script_copy), "--offline", str(jar), str(t / "out1")],
                env=env,
                capture_output=True,
                text=True,
            )
            self.assertEqual(res.returncode, 1)
            self.assertIn("SHA-256 mismatch on cached", res.stderr)
            self.assertFalse(vf_cached.exists())

            # Java < 17 must skip Vineflower resolution completely and only require CFR.
            fake_bin = t / "fakebin"
            fake_bin.mkdir()
            java_stub = fake_bin / "java"
            java_stub.write_text('#!/usr/bin/env bash\necho \'openjdk version "11.0.22" 2024-01-16\' >&2\nexit 0\n', encoding="utf-8")
            java_stub.chmod(0o755)
            local_dec = t / "dec"
            local_dec.mkdir()
            (local_dec / "cfr-0.152.jar").write_bytes(b"fake-cfr")
            env_j11 = {
                **env,
                "PATH": f"{fake_bin}:{env['PATH']}",
                "J2ME_GBA_DECOMPILERS_DIR": str(local_dec),
            }
            res2 = subprocess.run(
                ["bash", str(script_copy), "--offline", str(jar), str(t / "out2")],
                env=env_j11,
                capture_output=True,
                text=True,
            )
            self.assertIn("Skipping Vineflower", res2.stderr)
            self.assertNotIn("Missing vineflower", res2.stderr)

    def test_prepare_assets_dry_run_non_png_and_inspect_xapk_totals(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            raw = t / "raw"
            raw.mkdir()
            prep.write_indexed_bmp(raw / "title.bmp", 240, 320, bytes(240 * 320), [(255, 0, 255), (10, 20, 30)], 4)
            out_dry = subprocess.run(
                [sys.executable, str(RESOURCES_DIR / "prepare_gba_assets.py"), "--raw-dir", str(raw), "--project-dir", str(t), "--dry-run"],
                capture_output=True,
                text=True,
            )
            self.assertEqual(out_dry.returncode, 0, out_dry.stderr)
            self.assertNotIn("(sprite,", out_dry.stdout)

            # Nested .apk inside .xapk must not double-count total_files or total_bytes.
            inner = t / "base.apk"
            with zipfile.ZipFile(inner, "w", compression=zipfile.ZIP_STORED) as z:
                z.writestr("AndroidManifest.xml", b"x" * 1000)
                z.writestr("classes.dex", b"y" * (1024 * 1024))
            outer = t / "game.xapk"
            with zipfile.ZipFile(outer, "w", compression=zipfile.ZIP_STORED) as z:
                z.write(inner, "base.apk")
            inspect_sh = REPO_ROOT / "skills" / "mobile-2d-to-gba-demake" / "scripts" / "inspect_mobile_pkg.sh"
            out_insp = subprocess.run(["bash", str(inspect_sh), str(outer)], capture_output=True, text=True)
            self.assertEqual(out_insp.returncode, 0, out_insp.stderr)
            self.assertIn("Total Files:      2 (1.00 MB uncompressed)", out_insp.stdout)


class Round10AndAuditRegressionTests(unittest.TestCase):
    def test_compound_pp_guards_and_elifdef_mask(self) -> None:
        self.assertEqual(
            vpf.compute_host_only_mask(["#if !defined(GBA_TARGET) && 0", "float x = 1;", "#endif"]),
            [False, False, False],
        )
        self.assertEqual(
            vpf.compute_host_only_mask(["#if defined(HOST_QA_TEST) || defined(GBA_TARGET)", "float x = 1;", "#endif"]),
            [False, False, False],
        )
        self.assertEqual(
            vpf.compute_host_only_mask(["#ifdef OTHER", "int a;", "#elifdef HOST_QA_TEST", "float b;", "#else", "float c;", "#endif"]),
            [False, False, True, True, False, False, False],
        )
        self.assertEqual(
            vpf.compute_host_only_mask(["#if (defined(HOST_QA_TEST))", "float b;", "#else", "int c;", "#endif"]),
            [True, True, False, False, False],
        )

    def test_check_9_pp_branches_elifdef_while_for_do_while(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["game_states"] = {
                "exact_count": 6,
                "source_evidence": "UI:1",
                "entries": [
                    {"id": 0, "name": "MenuA", "java_ref": "A:1", "cpp_enum": "GameState::MenuA", "transitions": ["MenuB"]},
                    {"id": 1, "name": "MenuB", "java_ref": "B:1", "cpp_enum": "GameState::MenuB", "transitions": ["MenuC"]},
                    {"id": 2, "name": "MenuC", "java_ref": "C:1", "cpp_enum": "GameState::MenuC", "transitions": ["MenuD"]},
                    {"id": 3, "name": "MenuD", "java_ref": "D:1", "cpp_enum": "GameState::MenuD", "transitions": ["MenuE"]},
                    {"id": 4, "name": "MenuE", "java_ref": "E:1", "cpp_enum": "GameState::MenuE", "transitions": ["MenuF"]},
                    {"id": 5, "name": "MenuF", "java_ref": "F:1", "cpp_enum": "GameState::MenuF", "transitions": [], "terminal": True},
                ],
            }
            src = """
            void render(GameState s) {
                switch (s) {
                    case GameState::MenuA:
#ifdef SKIP
                        return;
#else
                        drawMenuA();
#endif
                        break;
                    case GameState::MenuB:
#ifdef DEBUG
                        drawDebugB();
                        break;
#else
                        drawMenuB();
                        break;
#endif
                    case GameState::MenuC:
                        if (!ok)
#ifdef A
                            log();
#elifdef B
                            return;
#else
                            return;
#endif
                        drawMenuC();
                        break;
                    case GameState::MenuD:
                        while (cond())
                            return;
                        drawMenuD();
                        break;
                    case GameState::MenuE:
                        for (int i = 0; i < 3; ++i)
                            break;
                        drawMenuE();
                        break;
                    case GameState::MenuF:
                        do {
                            drawMenuF();
                        } while (cond());
                        break;
                        drawWrongF();
                }
            }
            """
            _write_project(root, m, {"ui.cpp": src})
            c9 = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(c9.errors, [], c9.errors)
            self.assertNotIn("drawWrongF", str(c9.stats["renderer_groups"]))

    def test_check_10_cont_stack_and_do_prefix(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["binary_assets_inventory"] = [
                {"raw_path": "k0.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "keyframe"},
                {"raw_path": "k1.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "loadTable"},
                {"raw_path": "k2.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "stepItem"},
            ]
            src = """
            int f(int base, int stride) {
                do loadTable(); while (false);
                do
                    stride * stepItem();
                while (false);
                return base +
#ifdef EXTRA
                    stride * other();
#else
                    stride * keyframe();
#endif
            }
            """
            _write_project(root, m, {"anim.cpp": src})
            c10 = vpf.check_10_runtime_asset_consumption(m, root, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(c10.errors, [], c10.errors)

    def test_check_11_token_boundary_matching(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["game_states"] = {
                "exact_count": 3,
                "source_evidence": "UI:1",
                "entries": [
                    {"id": 0, "name": "MenuPlay", "java_ref": "P:1", "cpp_enum": "GameState::MenuPlay", "transitions": ["MenuHelp"]},
                    {"id": 1, "name": "MenuHelp", "java_ref": "H:1", "cpp_enum": "GameState::MenuHelp", "transitions": ["MainMenu"]},
                    {"id": 2, "name": "MainMenu", "java_ref": "M:1", "cpp_enum": "GameState::MainMenu", "transitions": [], "terminal": True},
                ],
            }
            _write_project(root, m, {"ui.cpp": ""}, screenshots=["gameplay.png", "help_overlay.png", "01_main_menu.png"])
            c11 = vpf.check_11_screenshot_coverage(m, root, strict=True)
            self.assertEqual(c11.stats["missing_ui_screenshots"], ["MenuPlay"])

    def test_round11_gba_only_exit_acronyms_ternary_and_while_without_semi(self) -> None:
        # 1) check_9 must NOT resurrect exited MenuA across #ifndef HOST_QA_TEST / #else (host_only) / #endif
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["game_states"] = {
                "exact_count": 3,
                "source_evidence": "UI:1",
                "entries": [
                    {"id": 0, "name": "MenuA", "java_ref": "A:1", "cpp_enum": "GameState::MenuA", "transitions": ["MenuB"]},
                    {"id": 1, "name": "MenuB", "java_ref": "B:1", "cpp_enum": "GameState::MenuB", "transitions": ["MenuC"]},
                    {"id": 2, "name": "MenuC", "java_ref": "C:1", "cpp_enum": "GameState::MenuC", "transitions": [], "terminal": True},
                ],
            }
            src = """
            void render(GameState s) {
                switch (s) {
                    case GameState::MenuA:
                        drawMenuA();
#ifndef HOST_QA_TEST
                        return;
#else
                        return;
#endif
                    case GameState::MenuB:
                        drawMenuB();
                        break;
                    case GameState::MenuC:
                        if (a) { prep(); } while (cond())
                            return;
                        drawMenuC();
                        break;
                }
            }
            """
            _write_project(root, m, {"ui.cpp": src})
            c9 = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(c9.errors, [], c9.errors)
            self.assertEqual(c9.stats["renderer_groups"].get("drawMenuA"), ["MenuA"])
            self.assertEqual(c9.stats["renderer_groups"].get("drawMenuB"), ["MenuB"])
            self.assertEqual(c9.stats["renderer_groups"].get("drawMenuC"), ["MenuC"])

        # 2) check_11 handles acronyms and letter/digit splits without false positives
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["game_states"] = {
                "exact_count": 5,
                "source_evidence": "UI:1",
                "entries": [
                    {"id": 0, "name": "HUDMenu", "java_ref": "H:1", "cpp_enum": "GameState::HUDMenu", "transitions": ["UIHelp"]},
                    {"id": 1, "name": "UIHelp", "java_ref": "U:1", "cpp_enum": "GameState::UIHelp", "transitions": ["MenuWin2"]},
                    {"id": 2, "name": "MenuWin2", "java_ref": "W:1", "cpp_enum": "GameState::MenuWin2", "transitions": ["MenuMode2D"]},
                    {"id": 3, "name": "MenuMode2D", "java_ref": "M:1", "cpp_enum": "GameState::MenuMode2D", "transitions": ["MenuWin3"]},
                    {"id": 4, "name": "MenuWin3", "java_ref": "W3:1", "cpp_enum": "GameState::MenuWin3", "transitions": [], "terminal": True},
                ],
            }
            _write_project(
                root, m, {"ui.cpp": ""},
                screenshots=["hud_menu.png", "ui_help.png", "win_2.png", "mode2d.png", "03_win_30.png"],
            )
            c11 = vpf.check_11_screenshot_coverage(m, root, strict=True)
            self.assertEqual(c11.stats["missing_ui_screenshots"], ["MenuWin3"])

        # 3) check_10 treats ternary trailing ':' as continuation (while ignoring labels / access specifiers)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["binary_assets_inventory"] = [
                {"raw_path": "k0.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "keyframe"},
                {"raw_path": "k1.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "deadDecl"},
            ]
            src = """
            class Foo {
            public:
                int* deadDecl();
                int f(bool c, int stride) {
                    return c ? 0 :
                        stride * keyframe();
                }
            };
            """
            _write_project(root, m, {"anim.cpp": src})
            c10 = vpf.check_10_runtime_asset_consumption(m, root, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(len(c10.errors), 1, c10.errors)
            self.assertIn("deadDecl", c10.errors[0])

    def test_round12_love_gba_elif_inline_labels_ternary_dw_tail_and_build_dedup(self) -> None:
        # 1) Nested .love inside .zip must stay classified as LOVE2D / PASS_2D_READABLE
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            love = t / "game.love"
            with zipfile.ZipFile(love, "w", compression=zipfile.ZIP_STORED) as z:
                z.writestr("main.lua", b"function love.draw() end\n")
                z.writestr("conf.lua", b"function love.conf(t) end\n")
                z.writestr("hero.png", b"\x89PNG\r\n\x1a\n")
            outer = t / "bundle.zip"
            with zipfile.ZipFile(outer, "w", compression=zipfile.ZIP_STORED) as z:
                z.write(love, "game.love")
            inspect_sh = REPO_ROOT / "skills" / "mobile-2d-to-gba-demake" / "scripts" / "inspect_mobile_pkg.sh"
            out = subprocess.run(["bash", str(inspect_sh), str(outer)], capture_output=True, text=True)
            self.assertEqual(out.returncode, 0, out.stderr)
            self.assertIn("LOVE2D / Lua", out.stdout)
            self.assertIn("PASS_2D_READABLE", out.stdout)

        # 2) check_9: GBA_POS exit + #elif must NOT resurrect case; do-while close + trailing `if (x)` must keep guard
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["game_states"] = {
                "exact_count": 2,
                "source_evidence": "UI:1",
                "entries": [
                    {"id": 0, "name": "MenuA", "java_ref": "A:1", "cpp_enum": "GameState::MenuA", "transitions": ["MenuB"]},
                    {"id": 1, "name": "MenuB", "java_ref": "B:1", "cpp_enum": "GameState::MenuB", "transitions": [], "terminal": True},
                ],
            }
            src = """
            void render(GameState s) {
                switch (s) {
                    case GameState::MenuA:
#ifdef GBA_TARGET
                        drawMenuA();
                        return;
#elif defined(OTHER)
                        foo();
#endif
                        drawWrongA();
                        break;
                    case GameState::MenuB:
                        do { step(); } while (cond()); if (x)
                            return;
                        drawMenuB();
                        break;
                }
            }
            """
            _write_project(root, m, {"ui.cpp": src})
            c9 = vpf.check_9_ui_screen_separation(m, vpf.collect_cpp_files(root), strict=True)
            self.assertEqual(c9.errors, [], c9.errors)
            self.assertEqual(c9.stats["renderer_groups"].get("drawMenuA"), ["MenuA"])
            self.assertEqual(c9.stats["renderer_groups"].get("drawMenuB"), ["MenuB"])

        # 3) check_10: inline labels/access specifiers must NOT mask dead decl; single-ident ternary arm must count
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            m = _make_base_manifest()
            m["binary_assets_inventory"] = [
                {"raw_path": "k0.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "keyframe"},
                {"raw_path": "k1.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "deadPub"},
                {"raw_path": "k2.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "deadCase"},
                {"raw_path": "k3.bin", "kind": "data", "status": "parsed_at_runtime", "consumer": "Anim", "runtime_symbol": "deadLbl"},
            ]
            src = """
            class Foo { public:
                int* deadPub();
            };
            int f(int x, bool flag, int alpha, int stride) {
                switch (x) { case 1:
                    int* deadCase();
                    break;
                }
                if (1) { lbl:
                    int* deadLbl();
                }
                return flag ?
                    alpha :
                    stride * keyframe();
            }
            """
            _write_project(root, m, {"anim.cpp": src})
            c10 = vpf.check_10_runtime_asset_consumption(m, root, vpf.collect_cpp_files(root), strict=True)
            err_text = "\n".join(c10.errors)
            self.assertEqual(len(c10.errors), 3, err_text)
            for dead in ("deadPub", "deadCase", "deadLbl"):
                self.assertIn(dead, err_text)
            self.assertNotIn("keyframe", err_text)

        # 4) build_and_verify_gba.sh: append_unique_src resists CDPATH and deduplicates symlinks; BUTANO_FILTER_ARGS ignores relative LIBBUTANO
        script = (SCRIPTS_DIR / "build_and_verify_gba.sh").read_text(encoding="utf-8")
        helper_start = script.index("    local support_srcs=()")
        helper_end = script.index("    local inc_flags=(-I. -Isrc)", helper_start)
        dedup_src = script[helper_start:helper_end]
        filt_start = script.index('LIBBUTANO_RAW="$(makefile_var LIBBUTANO)"')
        filt_end = script.index('if [ -n "$PROJECT_WARNINGS" ]; then', filt_start)
        filt_src = script[filt_start:filt_end]
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            cdroot = t / "cdroot"
            (cdroot / "gba_engine").mkdir(parents=True)
            proj = t / "proj"
            (proj / "src" / "gba_engine").mkdir(parents=True)
            (proj / "src" / "gba_engine" / "foo.cpp").write_text("int x;\n", encoding="utf-8")
            (proj / "gba_engine").symlink_to(proj / "src" / "gba_engine")
            build_log = t / "build.log"
            build_log.write_text("../butano/include/bn_foo.h:10:5: warning: ignorable\nsrc/game.cpp:3:1: warning: real\n", encoding="utf-8")
            harness = (
                "set -euo pipefail\n"
                f"cd '{proj}'\n"
                "EXTRA_SUPPORT_SRCS=()\n"
                f"export CDPATH='{cdroot}'\n"
                "run_dedup() {\n"
                + dedup_src
                + 'printf "COUNT=%d\\n" "${#support_srcs[@]}"\n'
                + "}\nrun_dedup\n"
                + 'makefile_var() { echo "../butano/butano"; }\n'
                + f'BUTANO_ROOT="/resolved/butano"\nBUILD_LOG="{build_log}"\n'
                + filt_src
                + 'printf "WARN=%s\\n" "$PROJECT_WARNINGS"\n'
            )
            res = subprocess.run(["bash", "-c", harness], capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertIn("COUNT=1", res.stdout)
            self.assertIn("src/game.cpp:3:1: warning: real", res.stdout)
            self.assertNotIn("ignorable", res.stdout)


if __name__ == "__main__":
    unittest.main()
