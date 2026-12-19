#!/usr/bin/env python3
"""Machine-enforced 1:1 Fidelity Gate for J2ME / 2D Mobile -> GBA (Butano) ports.

Validates PORT_AUDIT_MANIFEST.json, C++ source parity against decompiled Java / raw
assets, anti-shortcut / forbidden GBA runtime patterns, and FIDELITY_REPORT.md sign-off.

Zero external dependencies (Python 3 stdlib only).

Exit codes:
  0  All fidelity checks passed
  1  One or more fidelity violations found
  2  CLI / usage error
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any


VALID_SOURCE_TYPES = {"j2me_jar", "apk_2d", "ipa_2d"}
VALID_JAVA_STATUSES = {"ported", "merged_into", "platform_replaced", "stripped_sms_drm"}
VALID_ASSET_KINDS = {
    "map",
    "sprite",
    "bg",
    "audio",
    "strings",
    "data",
    "table",
    "manifest",
    "other",
}
VALID_ASSET_STATUSES = {"parsed_at_runtime", "converted_offline", "stripped_unused"}
CPP_SOURCE_EXTS = {".h", ".hpp", ".hh", ".c", ".cc", ".cpp", ".cxx", ".inc"}
FAKE_RAW_ASSET_VALUES = {
    "none",
    "null",
    "n/a",
    "na",
    "hardcoded",
    "inline",
    "manual",
    "todo",
    "tbd",
    "stub",
    "placeholder",
    "dummy",
    "fake",
}

SHORTCUT_MARKER_PATTERNS: list[tuple[str, re.Pattern[str]]] = [
    ("TODO", re.compile(r"\bTODO\b", re.IGNORECASE)),
    ("FIXME", re.compile(r"\bFIXME\b", re.IGNORECASE)),
    ("XXX", re.compile(r"\bXXX\b", re.IGNORECASE)),
    ("HACK", re.compile(r"\bHACK\b", re.IGNORECASE)),
    ("PLACEHOLDER", re.compile(r"\bPLACEHOLDER\b", re.IGNORECASE)),
    ("STUB", re.compile(r"\bSTUB\b", re.IGNORECASE)),
    ("NOT IMPLEMENTED", re.compile(r"\bNOT\s+IMPLEMENTED\b", re.IGNORECASE)),
    ("SIMPLIFIED", re.compile(r"\bSIMPLIFIED\b", re.IGNORECASE)),
    ("DUMMY_MAP", re.compile(r"\bDUMMY_MAP\b", re.IGNORECASE)),
    ("FAKE_CHAR", re.compile(r"\bFAKE_CHAR\b", re.IGNORECASE)),
    ("MOCK_*", re.compile(r"\bMOCK_[A-Za-z0-9_]*", re.IGNORECASE)),
]

# Forbidden GBA runtime patterns scanned on comment/string-stripped non-HOST_QA_TEST code.
FORBIDDEN_GBA_PATTERNS: list[tuple[str, re.Pattern[str]]] = [
    ("std::vector (heap)", re.compile(r"\bstd\s*::\s*vector\b")),
    ("std::string (heap)", re.compile(r"\bstd\s*::\s*string\b")),
    ("std::map (heap)", re.compile(r"\bstd\s*::\s*map\b")),
    ("std::unordered_map (heap)", re.compile(r"\bstd\s*::\s*unordered_map\b")),
    ("std::list (heap)", re.compile(r"\bstd\s*::\s*list\b")),
    ("std::deque (heap)", re.compile(r"\bstd\s*::\s*deque\b")),
    ("std::shared_ptr (heap)", re.compile(r"\bstd\s*::\s*shared_ptr\b")),
    ("std::unique_ptr (heap)", re.compile(r"\bstd\s*::\s*unique_ptr\b")),
    ("malloc() (heap)", re.compile(r"(?<![.\w>])\bmalloc\s*\(")),
    ("calloc() (heap)", re.compile(r"(?<![.\w>])\bcalloc\s*\(")),
    ("realloc() (heap)", re.compile(r"(?<![.\w>])\brealloc\s*\(")),
    # Match C/std free(ptr), excluding member calls (pool.free / pool->free) and method declarations (bool free(...))
    (
        "free() (heap)",
        re.compile(
            r"(?<!\.)(?<!->)(?<![A-Za-z0-9_:])(?:(?:std\s*)?::\s*)?(?<![A-Za-z0-9_])free\s*\("
        ),
    ),
    # Match heap `new`, excluding placement new `new (addr) T(...)` while still catching `new (std::nothrow) T`
    (
        "operator new (heap)",
        re.compile(r"\bnew\b(?!\s*\(\s*(?!std\s*::\s*nothrow\b)[^)]+\))"),
    ),
    ("delete (heap)", re.compile(r"\bdelete\b")),
    ("throw (exceptions disabled)", re.compile(r"\bthrow\b")),
    ("try (exceptions disabled)", re.compile(r"\btry\b")),
    ("catch (exceptions disabled)", re.compile(r"\bcatch\b")),
    ("dynamic_cast (RTTI disabled)", re.compile(r"\bdynamic_cast\b")),
    ("typeid (RTTI disabled)", re.compile(r"\btypeid\b")),
    ("float (no GBA FPU)", re.compile(r"\bfloat\b")),
    ("double (no GBA FPU)", re.compile(r"\bdouble\b")),
]

# Heuristic to avoid flagging `bool free(const T* ptr)` method declarations (e.g. StaticPool::free).
FREE_METHOD_DECL_RE = re.compile(
    r"\b(?:bool|void|int|size_t|uint\d+_t|int\d+_t|auto|inline|virtual|static)\s+free\s*\("
)


@dataclass
class CheckResult:
    check_id: str
    title: str
    rules: list[str]
    errors: list[str] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)
    stats: dict[str, Any] = field(default_factory=dict)

    @property
    def status(self) -> str:
        if self.errors:
            return "FAIL"
        if self.warnings:
            return "WARN"
        return "PASS"

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.check_id,
            "title": self.title,
            "rules": self.rules,
            "status": self.status,
            "errors": self.errors,
            "warnings": self.warnings,
            "stats": self.stats,
        }


@dataclass
class PreprocessedCppFile:
    rel_path: str
    raw_lines: list[str]
    code_lines: list[str]  # comments & literal interiors stripped, 1:1 line count
    host_only_mask: list[bool]  # True for lines inside HOST_QA_TEST / !GBA_TARGET blocks


def is_strict_int(val: Any) -> bool:
    return isinstance(val, int) and not isinstance(val, bool)


def is_non_empty_str(val: Any) -> bool:
    return isinstance(val, str) and len(val.strip()) > 0


def normalize_rel_path(raw: str) -> str:
    p = raw.strip().replace("\\", "/")
    while p.startswith("./"):
        p = p[2:]
    p = p.lstrip("/")
    for prefix in ("decompiled_java/raw_assets/", "raw_assets/", "demake_assets/"):
        if p.startswith(prefix):
            p = p[len(prefix) :]
            break
    return p


def strip_cpp_comments_and_literals(source: str) -> list[str]:
    """Strip C/C++ comments and string/char literal bodies while preserving exact line numbers."""
    n = len(source)
    i = 0
    out: list[str] = []
    mode = "NORMAL"
    raw_end = ""

    while i < n:
        ch = source[i]
        nxt = source[i + 1] if i + 1 < n else ""

        if mode == "NORMAL":
            if ch == "/" and nxt == "/":
                out.append("  ")
                i += 2
                mode = "LINE_COMMENT"
                continue
            if ch == "/" and nxt == "*":
                out.append("  ")
                i += 2
                mode = "BLOCK_COMMENT"
                continue
            # C++ raw string literal: [u8|u|U|L]?R"delim(...)delim"
            if ch == "R" and nxt == '"':
                prev = source[i - 1] if i > 0 else " "
                if not (prev.isalnum() or prev == "_"):
                    paren_pos = source.find("(", i + 2)
                    if paren_pos != -1 and paren_pos - (i + 2) <= 16:
                        delim = source[i + 2 : paren_pos]
                        if not any(c in delim for c in " \t\r\n()\\"):
                            raw_end = ")" + delim + '"'
                            out.append('""')
                            i = paren_pos + 1
                            mode = "RAW_STRING"
                            continue
            if ch == '"':
                out.append('"')
                i += 1
                mode = "STRING"
                continue
            if ch == "'":
                # C++14 digit separator (1'000, 0xFF'AA, 0b1010'0101), not char literal (case'a':, u8'x').
                hex_digits = "0123456789abcdefABCDEF"
                is_num_sep = False
                if nxt in hex_digits:
                    j = i
                    while j > 0 and source[j - 1] in (hex_digits + "'"):
                        j -= 1
                    if j < i:
                        if j >= 2 and source[j - 2 : j] in ("0x", "0X"):
                            prev_tok = source[j - 3] if j >= 3 else ""
                            is_num_sep = not (prev_tok.isalnum() or prev_tok == "_")
                        else:
                            prev_tok = source[j - 1] if j > 0 else ""
                            is_hex_frac = (
                                j >= 1
                                and source[j - 1] == "."
                                and re.search(r"(?<![A-Za-z0-9_])0[xX][0-9a-fA-F']*$", source[: j - 1]) is not None
                            )
                            is_num_sep = is_hex_frac or (
                                source[j].isdigit()
                                and (
                                    not (prev_tok.isalnum() or prev_tok == "_")
                                    or re.search(r"(?<![A-Za-z0-9_])0[xX][0-9a-fA-F'.]*[pP][+-]?$", source[:j]) is not None
                                )
                            )
                if is_num_sep:
                    out.append("'")
                    i += 1
                    continue
                out.append("'")
                i += 1
                mode = "CHAR"
                continue
            out.append(ch)
            i += 1
        elif mode == "LINE_COMMENT":
            if ch == "\n":
                out.append("\n")
                mode = "NORMAL"
            else:
                out.append(" ")
            i += 1
        elif mode == "BLOCK_COMMENT":
            if ch == "*" and nxt == "/":
                out.append("  ")
                i += 2
                mode = "NORMAL"
            elif ch == "\n":
                out.append("\n")
                i += 1
            else:
                out.append(" ")
                i += 1
        elif mode == "STRING":
            if ch == "\\" and i + 1 < n:
                if nxt == "\n":
                    out.append(" \n")
                else:
                    out.append("  ")
                i += 2
            elif ch == '"':
                out.append('"')
                i += 1
                mode = "NORMAL"
            elif ch == "\n":
                out.append("\n")
                i += 1
                mode = "NORMAL"
            else:
                out.append(" ")
                i += 1
        elif mode == "CHAR":
            if ch == "\\" and i + 1 < n:
                if nxt == "\n":
                    out.append(" \n")
                else:
                    out.append("  ")
                i += 2
            elif ch == "'":
                out.append("'")
                i += 1
                mode = "NORMAL"
            elif ch == "\n":
                out.append("\n")
                i += 1
                mode = "NORMAL"
            else:
                out.append(" ")
                i += 1
        elif mode == "RAW_STRING":
            if source.startswith(raw_end, i):
                i += len(raw_end)
                mode = "NORMAL"
            elif ch == "\n":
                out.append("\n")
                i += 1
            else:
                i += 1

    stripped = "".join(out)
    return stripped.splitlines()


_HOST_POS_EXPR_RE = re.compile(
    r"^\s*(?:!\s*defined\s*\(\s*GBA_TARGET\s*\)|!\s*defined\s+GBA_TARGET|defined\s*\(\s*HOST_QA_TEST\s*\)|defined\s+HOST_QA_TEST)\s*$"
)
_GBA_POS_EXPR_RE = re.compile(
    r"^\s*(?:!\s*defined\s*\(\s*HOST_QA_TEST\s*\)|!\s*defined\s+HOST_QA_TEST|defined\s*\(\s*GBA_TARGET\s*\)|defined\s+GBA_TARGET)\s*$"
)


def _strip_outer_parens(expr: str) -> str:
    s = expr.strip()
    while s.startswith("(") and s.endswith(")"):
        depth = 0
        wraps = True
        for i, ch in enumerate(s):
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
                if depth == 0 and i < len(s) - 1:
                    wraps = False
                    break
        if depth != 0 or not wraps:
            break
        s = s[1:-1].strip()
    return s


def classify_pp_guard(directive: str, expr: str) -> tuple[str, bool]:
    """Classify a preprocessor #if/#ifdef/#ifndef/#elif/#elifdef/#elifndef guard as HOST_POS, GBA_POS, or OTHER."""
    if directive in ("ifdef", "elifdef"):
        tok = expr.strip().split()[0] if expr.strip() else ""
        if tok == "HOST_QA_TEST":
            return ("HOST_POS", True)
        if tok == "GBA_TARGET":
            return ("GBA_POS", False)
        return ("OTHER", False)
    if directive in ("ifndef", "elifndef"):
        tok = expr.strip().split()[0] if expr.strip() else ""
        if tok == "HOST_QA_TEST":
            return ("GBA_POS", False)
        if tok == "GBA_TARGET":
            return ("HOST_POS", True)
        return ("OTHER", False)

    # #if / #elif: only standalone guards are safe to classify; compound expressions stay OTHER (scanned).
    clean = _strip_outer_parens(expr)
    if _GBA_POS_EXPR_RE.match(clean):
        return ("GBA_POS", False)
    if _HOST_POS_EXPR_RE.match(clean):
        return ("HOST_POS", True)
    return ("OTHER", False)


def compute_host_only_mask(code_lines: list[str]) -> list[bool]:
    """Track #if/#ifdef/#ifndef/#elif/#elifdef/#elifndef/#else/#endif blocks for HOST_QA_TEST / !GBA_TARGET."""
    stack: list[tuple[str, bool]] = []
    mask: list[bool] = []
    pp_re = re.compile(r"^\s*#\s*(if|ifdef|ifndef|elif|elifdef|elifndef|else|endif)\b(.*)$")

    for line in code_lines:
        m = pp_re.match(line)
        if m:
            directive, rest = m.group(1), m.group(2)
            if directive in ("if", "ifdef", "ifndef"):
                stack.append(classify_pp_guard(directive, rest))
            elif directive in ("elif", "elifdef", "elifndef"):
                if stack:
                    stack[-1] = classify_pp_guard(directive, rest)
            elif directive == "else":
                if stack:
                    kind, active = stack[-1]
                    if kind == "HOST_POS":
                        stack[-1] = (kind, False)
                    elif kind == "GBA_POS":
                        stack[-1] = (kind, True)
                    else:
                        stack[-1] = (kind, active)
            elif directive == "endif":
                if stack:
                    stack.pop()
            mask.append(any(frame[1] for frame in stack))
        else:
            mask.append(any(frame[1] for frame in stack))
    return mask


def collect_cpp_files(project_dir: Path) -> list[PreprocessedCppFile]:
    """Collect and preprocess all C/C++ source/header files under src/ (and include/ if present)."""
    results: list[PreprocessedCppFile] = []
    search_dirs: list[Path] = []
    for sub in ("src", "include"):
        candidate = project_dir / sub
        if candidate.is_dir():
            search_dirs.append(candidate)

    seen: set[Path] = set()
    for root_dir in search_dirs:
        for dirpath, dirnames, filenames in os.walk(root_dir):
            dirnames.sort()
            for fname in sorted(filenames):
                fpath = Path(dirpath) / fname
                if fpath.suffix.lower() not in CPP_SOURCE_EXTS:
                    continue
                resolved = fpath.resolve()
                if resolved in seen:
                    continue
                seen.add(resolved)
                try:
                    content = fpath.read_text(encoding="utf-8", errors="replace")
                except OSError:
                    continue
                raw_lines = content.splitlines()
                code_lines = strip_cpp_comments_and_literals(content)
                # Pad if trailing newline differs slightly
                while len(code_lines) < len(raw_lines):
                    code_lines.append("")
                host_mask = compute_host_only_mask(code_lines)
                rel = fpath.relative_to(project_dir).as_posix()
                results.append(
                    PreprocessedCppFile(
                        rel_path=rel,
                        raw_lines=raw_lines,
                        code_lines=code_lines,
                        host_only_mask=host_mask,
                    )
                )
    return results


def find_raw_assets_roots(project_dir: Path) -> list[Path]:
    roots: list[Path] = []
    for rel in ("decompiled_java/raw_assets", "demake_assets"):
        p = project_dir / rel
        if p.is_dir():
            roots.append(p)
    return roots


def parse_cpp_int_literal(token: str) -> int:
    return int(token, 16) if token.lower().startswith("0x") else int(token, 10)


def check_1_manifest_schema(
    manifest_path: Path, strict: bool
) -> tuple[CheckResult, dict[str, Any] | None]:
    res = CheckResult(
        check_id="check_1_manifest_schema",
        title="Manifest Schema & Internal Integrity",
        rules=["R1", "R5", "R7", "R9"],
    )
    if not manifest_path.is_file():
        res.errors.append(
            f"Missing audit manifest: {manifest_path} (MUST be created before Phase 3 coding)."
        )
        return res, None

    try:
        raw_text = manifest_path.read_text(encoding="utf-8")
        data = json.loads(raw_text)
    except (OSError, json.JSONDecodeError) as exc:
        res.errors.append(f"Invalid JSON in {manifest_path}: {exc}")
        return res, None

    if not isinstance(data, dict):
        res.errors.append("Manifest root must be a JSON object.")
        return res, None

    if data.get("schema_version") != "1.0":
        res.errors.append(
            f"schema_version must be '1.0' (got {data.get('schema_version')!r})."
        )

    if not is_non_empty_str(data.get("game_title")):
        res.errors.append("game_title must be a non-empty string.")

    src_type = data.get("source_type")
    if src_type not in VALID_SOURCE_TYPES:
        res.errors.append(
            f"source_type must be one of {sorted(VALID_SOURCE_TYPES)} (got {src_type!r})."
        )

    if not is_non_empty_str(data.get("source_file")):
        res.errors.append("source_file must be a non-empty string.")

    orig_res = data.get("original_resolution")
    if not isinstance(orig_res, dict):
        res.errors.append("original_resolution must be an object {'width': int>0, 'height': int>0}.")
    else:
        w, h = orig_res.get("width"), orig_res.get("height")
        if not is_strict_int(w) or w <= 0 or not is_strict_int(h) or h <= 0:
            res.errors.append(
                f"original_resolution must have positive integer width & height (got {orig_res!r})."
            )

    tick_ms = data.get("tick_ms")
    if not is_strict_int(tick_ms) or tick_ms <= 0:
        res.errors.append(f"tick_ms must be a positive integer (got {tick_ms!r}).")

    # formulas_and_mechanics validation
    formulas = data.get("formulas_and_mechanics")
    if formulas is None:
        msg = "Missing 'formulas_and_mechanics' array in manifest."
        if strict:
            res.errors.append(msg)
        else:
            res.warnings.append(msg)
    elif not isinstance(formulas, list):
        res.errors.append("'formulas_and_mechanics' must be an array.")
    else:
        if len(formulas) == 0:
            msg = "formulas_and_mechanics is empty (record core gameplay/math formulas and verify golden vectors)."
            if strict:
                res.errors.append(msg)
            else:
                res.warnings.append(msg)
        unverified = 0
        for idx, entry in enumerate(formulas):
            if not isinstance(entry, dict):
                res.errors.append(f"formulas_and_mechanics[{idx}] must be an object.")
                continue
            for req_k in ("name", "java_ref", "cpp_ref"):
                if not is_non_empty_str(entry.get(req_k)):
                    res.errors.append(
                        f"formulas_and_mechanics[{idx}].{req_k} must be a non-empty string."
                    )
            vv = entry.get("verified_vectors")
            if not isinstance(vv, bool):
                res.errors.append(
                    f"formulas_and_mechanics[{idx}].verified_vectors must be a boolean."
                )
            elif not vv:
                unverified += 1
                msg = (
                    f"Formula '{entry.get('name', idx)}' has verified_vectors=false "
                    "(golden vector test not yet verified)."
                )
                if strict:
                    res.errors.append(msg)
                else:
                    res.warnings.append(msg)
        res.stats["formulas_count"] = len(formulas)
        res.stats["formulas_unverified"] = unverified

    # save_schema validation
    save_schema = data.get("save_schema")
    if save_schema is None:
        msg = "Missing 'save_schema' object in manifest."
        if strict:
            res.errors.append(msg)
        else:
            res.warnings.append(msg)
    elif not isinstance(save_schema, dict):
        res.errors.append("'save_schema' must be an object.")
    else:
        rs = save_schema.get("record_stores")
        if not isinstance(rs, list) or any(not is_non_empty_str(x) for x in rs):
            res.errors.append("save_schema.record_stores must be a list of non-empty strings.")
        slots = save_schema.get("sram_slots")
        if not is_strict_int(slots) or slots < 0 or slots > 4:
            res.errors.append(f"save_schema.sram_slots must be an integer in 0..4 (got {slots!r}).")
        magic = save_schema.get("magic")
        if is_strict_int(slots) and slots > 0:
            if not isinstance(magic, str) or len(magic) != 4:
                res.errors.append(
                    f"save_schema.magic must be a 4-char string (e.g. 'JGB1') when sram_slots > 0 (got {magic!r})."
                )
        fields = save_schema.get("fields")
        if not isinstance(fields, list):
            res.errors.append("save_schema.fields must be an array.")
        else:
            for idx, fitem in enumerate(fields):
                if is_non_empty_str(fitem):
                    continue
                if isinstance(fitem, dict) and is_non_empty_str(fitem.get("name")) and is_non_empty_str(fitem.get("type")):
                    continue
                res.errors.append(
                    f"save_schema.fields[{idx}] must be a non-empty string or object with 'name' and 'type'."
                )

    # hardware_deviations validation (may be empty [])
    hw_devs = data.get("hardware_deviations")
    if hw_devs is None:
        msg = "Missing 'hardware_deviations' array in manifest (use [] if none)."
        if strict:
            res.errors.append(msg)
        else:
            res.warnings.append(msg)
    elif not isinstance(hw_devs, list):
        res.errors.append("'hardware_deviations' must be an array.")
    else:
        for idx, dev in enumerate(hw_devs):
            if not isinstance(dev, dict):
                res.errors.append(f"hardware_deviations[{idx}] must be an object.")
                continue
            for req_k in ("area", "original", "gba_adaptation", "justification"):
                if not is_non_empty_str(dev.get(req_k)):
                    res.errors.append(
                        f"hardware_deviations[{idx}].{req_k} must be a non-empty string."
                    )
        res.stats["hardware_deviations_count"] = len(hw_devs)

    res.stats["game_title"] = data.get("game_title")
    res.stats["source_type"] = src_type
    return res, data


def check_2_playable_characters(
    manifest: dict[str, Any], cpp_files: list[PreprocessedCppFile], strict: bool
) -> CheckResult:
    res = CheckResult(
        check_id="check_2_playable_characters",
        title="Playable Character Roster Parity",
        rules=["R2"],
    )
    pc = manifest.get("playable_characters")
    if not isinstance(pc, dict):
        res.errors.append("Missing or invalid 'playable_characters' object in manifest.")
        return res

    exact_count = pc.get("exact_count")
    if not is_strict_int(exact_count) or exact_count < 1:
        res.errors.append(
            f"playable_characters.exact_count must be an integer >= 1 (got {exact_count!r})."
        )
        return res

    if not is_non_empty_str(pc.get("source_evidence")):
        res.errors.append(
            "playable_characters.source_evidence must cite exact decompiled file:line proving exact_count."
        )

    entries = pc.get("entries")
    if not isinstance(entries, list):
        res.errors.append("playable_characters.entries must be an array.")
        return res

    if len(entries) != exact_count:
        res.errors.append(
            f"playable_characters.entries has {len(entries)} item(s), "
            f"but exact_count is {exact_count} (roster mismatch!)."
        )

    seen_ids: set[int] = set()
    seen_names: set[str] = set()
    for idx, entry in enumerate(entries):
        if not isinstance(entry, dict):
            res.errors.append(f"playable_characters.entries[{idx}] must be an object.")
            continue
        cid = entry.get("id")
        if not is_strict_int(cid):
            res.errors.append(f"playable_characters.entries[{idx}].id must be an integer.")
        elif cid in seen_ids:
            res.errors.append(f"Duplicate playable_characters id: {cid}.")
        else:
            seen_ids.add(cid)

        name = entry.get("name")
        if not is_non_empty_str(name):
            res.errors.append(f"playable_characters.entries[{idx}].name must be a non-empty string.")
        else:
            norm_name = name.strip().lower()
            if norm_name in seen_names:
                res.errors.append(f"Duplicate playable_characters name: {name!r}.")
            else:
                seen_names.add(norm_name)

        for req_k in ("java_ref", "cpp_ref"):
            if not is_non_empty_str(entry.get(req_k)):
                res.errors.append(
                    f"playable_characters.entries[{idx}].{req_k} must be a non-empty string."
                )

    res.stats["exact_count"] = exact_count
    res.stats["entries_count"] = len(entries)

    cpp_symbol = pc.get("cpp_count_symbol")
    if not is_non_empty_str(cpp_symbol):
        msg = (
            "playable_characters.cpp_count_symbol is not set; set it (e.g. 'kPlayableCharacterCount') "
            "to machine-verify C++ roster count against exact_count."
        )
        if strict:
            res.errors.append(msg)
        else:
            res.warnings.append(msg)
        return res

    sym = cpp_symbol.strip()
    leaf = sym.split("::")[-1].strip()
    if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", leaf):
        res.errors.append(f"playable_characters.cpp_count_symbol is not a valid C++ identifier: {sym!r}.")
        return res

    escaped_leaf = re.escape(leaf)
    escaped_full = re.escape(sym)
    sym_use_re = re.compile(rf"\b(?:{escaped_full}|{escaped_leaf})\b")

    # Numeric definition patterns:
    # 1) #define SYM 2  /  #define SYM (2u)
    macro_re = re.compile(
        rf"^\s*#\s*define\s+{escaped_leaf}\s+\(?\s*(0[xX][0-9a-fA-F]+|\d+)(?:[uUlLzZ]*)\s*\)?(?:\s|$)"
    )
    # 2) constexpr/const ... SYM = 2;  or SYM{2};  or SYM(2);  or static_cast<...>(2);
    const_re = re.compile(
        rf"\b(?:constexpr|const|constinit)\b[^;=\n]*\b{escaped_leaf}\s*"
        rf"(?:=\s*(?:static_cast\s*<[^>]+>\s*)?\(?\s*(0[xX][0-9a-fA-F]+|\d+)(?:[uUlLzZ]*)\s*\)?"
        rf"|\{{\s*(0[xX][0-9a-fA-F]+|\d+)(?:[uUlLzZ]*)\s*\}}"
        rf"|\(\s*(0[xX][0-9a-fA-F]+|\d+)(?:[uUlLzZ]*)\s*\))\s*;"
    )
    # 3) Enumerator inside enum: SYM = 2, or SYM = 2 }
    enum_re = re.compile(
        rf"(?:^|[\{{,\s])\b{escaped_leaf}\s*=\s*\(?\s*(0[xX][0-9a-fA-F]+|\d+)(?:[uUlLzZ]*)\s*\)?\s*(?:,|\}}|$)"
    )

    found_any = False
    numeric_defs: list[tuple[str, int, int]] = []
    for cf in cpp_files:
        for idx, line in enumerate(cf.code_lines):
            if cf.host_only_mask[idx]:
                continue
            if not sym_use_re.search(line):
                continue
            found_any = True

            m = macro_re.search(line)
            if m:
                numeric_defs.append((cf.rel_path, idx + 1, parse_cpp_int_literal(m.group(1))))
                continue
            m = const_re.search(line)
            if m:
                lit = m.group(1) or m.group(2) or m.group(3)
                numeric_defs.append((cf.rel_path, idx + 1, parse_cpp_int_literal(lit)))
                continue
            m = enum_re.search(line)
            if m:
                numeric_defs.append((cf.rel_path, idx + 1, parse_cpp_int_literal(m.group(1))))

    res.stats["cpp_count_symbol"] = sym
    res.stats["cpp_numeric_definitions"] = [
        {"file": f, "line": ln, "value": v} for f, ln, v in numeric_defs
    ]

    if not found_any:
        res.errors.append(
            f"C++ playable character count symbol '{sym}' was NOT found in src/ "
            "(define e.g. `static constexpr int kPlayableCharacterCount = ...;`)."
        )
    else:
        for fpath, lineno, val in numeric_defs:
            if val != exact_count:
                res.errors.append(
                    f"Playable character count MISMATCH: C++ symbol '{sym}' is {val} at "
                    f"{fpath}:{lineno}, but manifest exact_count is {exact_count}! "
                    "(Do NOT invent extra playable characters or drop original ones.)"
                )
        if not numeric_defs and strict:
            res.errors.append(
                f"C++ symbol '{sym}' was referenced in src/ but no literal numeric definition "
                "(`constexpr`/`const`/`#define`/enum) was parsed; define it as a literal constant."
            )

    return res


def check_3_game_states(
    manifest: dict[str, Any], cpp_files: list[PreprocessedCppFile], strict: bool = False
) -> CheckResult:
    res = CheckResult(
        check_id="check_3_game_states",
        title="Game State Machine Parity",
        rules=["R4"],
    )
    gs = manifest.get("game_states")
    if not isinstance(gs, dict):
        res.errors.append("Missing or invalid 'game_states' object in manifest.")
        return res

    exact_count = gs.get("exact_count")
    if not is_strict_int(exact_count) or exact_count < 1:
        res.errors.append(f"game_states.exact_count must be an integer >= 1 (got {exact_count!r}).")
        return res

    if not is_non_empty_str(gs.get("source_evidence")):
        res.errors.append("game_states.source_evidence must cite decompiled state machine file:line.")

    entries = gs.get("entries")
    if not isinstance(entries, list):
        res.errors.append("game_states.entries must be an array.")
        return res

    if len(entries) != exact_count:
        res.errors.append(
            f"game_states.entries has {len(entries)} item(s), but exact_count is {exact_count}."
        )

    seen_ids: set[int] = set()
    seen_names: set[str] = set()
    seen_enums: set[str] = set()
    declared_targets: set[str] = set()
    cpp_enums_to_verify: list[tuple[str, str]] = []

    for idx, entry in enumerate(entries):
        if not isinstance(entry, dict):
            res.errors.append(f"game_states.entries[{idx}] must be an object.")
            continue

        sid = entry.get("id")
        if not is_strict_int(sid):
            res.errors.append(f"game_states.entries[{idx}].id must be an integer.")
        elif sid in seen_ids:
            res.errors.append(f"Duplicate game_states id: {sid}.")
        else:
            seen_ids.add(sid)

        name = entry.get("name")
        if not is_non_empty_str(name):
            res.errors.append(f"game_states.entries[{idx}].name must be a non-empty string.")
        else:
            norm = name.strip().lower()
            if norm in seen_names:
                res.errors.append(f"Duplicate game_states name: {name!r}.")
            else:
                seen_names.add(norm)
            declared_targets.add(name.strip())

        if not is_non_empty_str(entry.get("java_ref")):
            res.errors.append(f"game_states.entries[{idx}].java_ref must be a non-empty string.")

        cpp_enum = entry.get("cpp_enum")
        if not is_non_empty_str(cpp_enum):
            res.errors.append(f"game_states.entries[{idx}].cpp_enum must be a non-empty string.")
        else:
            ce = cpp_enum.strip()
            if ce in seen_enums:
                res.errors.append(f"Duplicate game_states cpp_enum: {ce!r}.")
            else:
                seen_enums.add(ce)
                cpp_enums_to_verify.append((name.strip() if is_non_empty_str(name) else str(idx), ce))
            declared_targets.add(ce)

        # Support canonical `terminal` and fallback alias `is_terminal`
        is_term = bool(entry.get("terminal", entry.get("is_terminal", False)))
        transitions = entry.get("transitions")
        if not isinstance(transitions, list):
            res.errors.append(f"game_states.entries[{idx}].transitions must be an array of strings.")
        else:
            if not is_term and len(transitions) == 0:
                res.errors.append(
                    f"Non-terminal game state '{name}' has empty transitions[] "
                    "(set '\"terminal\": true' only for genuine terminal states)."
                )
            for t_idx, target in enumerate(transitions):
                if not is_non_empty_str(target):
                    res.errors.append(
                        f"game_states.entries[{idx}].transitions[{t_idx}] must be a non-empty string."
                    )

    # Error under --strict (warn otherwise) if identifier-like transition targets don't match any declared state
    ident_re = re.compile(r"^[A-Za-z_][A-Za-z0-9_:]*$")
    for entry in entries:
        if not isinstance(entry, dict) or not isinstance(entry.get("transitions"), list):
            continue
        for target in entry["transitions"]:
            if isinstance(target, str):
                t = target.strip()
                if t and ident_re.match(t) and t not in declared_targets:
                    msg = (
                        f"State '{entry.get('name')}' lists transition target '{t}' which is not "
                        "in game_states.entries (check spelling or missing state)."
                    )
                    if strict:
                        res.errors.append(msg)
                    else:
                        res.warnings.append(msg)

    # Build combined non-host code corpus for fast enum lookup
    non_host_corpus = "\n".join(
        line
        for cf in cpp_files
        for idx, line in enumerate(cf.code_lines)
        if not cf.host_only_mask[idx]
    )

    missing_enums = 0
    for state_name, ce in cpp_enums_to_verify:
        # Match e.g. `GameState::Title` allowing optional whitespace around `::`
        parts = [re.escape(p.strip()) for p in ce.split("::") if p.strip()]
        pattern = r"\b" + r"\s*::\s*".join(parts) + r"\b"
        if not re.search(pattern, non_host_corpus):
            missing_enums += 1
            res.errors.append(
                f"Game state '{state_name}' declares cpp_enum '{ce}', but '{ce}' was NOT found "
                "in src/ (missing state handler or skipped state!)."
            )

    res.stats["exact_count"] = exact_count
    res.stats["entries_count"] = len(entries)
    res.stats["missing_cpp_enums"] = missing_enums
    return res


def check_4_maps(
    manifest: dict[str, Any], project_dir: Path, strict: bool
) -> CheckResult:
    res = CheckResult(
        check_id="check_4_maps",
        title="Map / Level Parity & Raw Asset Provenance",
        rules=["R3"],
    )
    maps = manifest.get("maps")
    if not isinstance(maps, dict):
        res.errors.append("Missing or invalid 'maps' object in manifest.")
        return res

    exact_count = maps.get("exact_count")
    if not is_strict_int(exact_count) or exact_count < 1:
        res.errors.append(f"maps.exact_count must be an integer >= 1 (got {exact_count!r}).")
        return res

    for req_k in ("source_evidence", "parser_java_ref", "parser_cpp_ref"):
        if not is_non_empty_str(maps.get(req_k)):
            res.errors.append(f"maps.{req_k} must be a non-empty string.")

    # Verify parser_cpp_ref file exists if it begins with a project-relative src/ or include/ path
    p_cpp = maps.get("parser_cpp_ref")
    if is_non_empty_str(p_cpp):
        first_tok = p_cpp.strip().split()[0]
        file_part = first_tok.split("::")[0].split(":")[0]
        if (file_part.startswith("src/") or file_part.startswith("include/")) and Path(
            file_part
        ).suffix.lower() in CPP_SOURCE_EXTS:
            if not (project_dir / file_part).is_file():
                msg = f"maps.parser_cpp_ref points to missing file: {file_part}"
                if strict:
                    res.errors.append(msg)
                else:
                    res.warnings.append(msg)

    entries = maps.get("entries")
    if not isinstance(entries, list):
        res.errors.append("maps.entries must be an array.")
        return res

    if len(entries) != exact_count:
        res.errors.append(
            f"maps.entries has {len(entries)} item(s), but exact_count is {exact_count}."
        )

    raw_roots = find_raw_assets_roots(project_dir)
    seen_ids: set[int] = set()
    missing_raw_assets = 0

    for idx, entry in enumerate(entries):
        if not isinstance(entry, dict):
            res.errors.append(f"maps.entries[{idx}] must be an object.")
            continue

        mid = entry.get("id")
        if not is_strict_int(mid):
            res.errors.append(f"maps.entries[{idx}].id must be an integer.")
        elif mid in seen_ids:
            res.errors.append(f"Duplicate maps id: {mid}.")
        else:
            seen_ids.add(mid)

        mname = entry.get("name")
        if not is_non_empty_str(mname):
            res.errors.append(f"maps.entries[{idx}].name must be a non-empty string.")

        w = entry.get("width")
        h = entry.get("height")
        if not is_strict_int(w) or w <= 0:
            res.errors.append(f"maps.entries[{idx}].width must be an integer > 0 (got {w!r}).")
        if not is_strict_int(h) or h <= 0:
            res.errors.append(f"maps.entries[{idx}].height must be an integer > 0 (got {h!r}).")

        for opt_k in ("spawn_count", "warp_count"):
            if opt_k not in entry:
                msg = f"maps.entries[{idx}].{opt_k} is missing (expected integer >= 0)."
                if strict:
                    res.errors.append(msg)
                else:
                    res.warnings.append(msg)
            elif not is_strict_int(entry[opt_k]) or entry[opt_k] < 0:
                res.errors.append(
                    f"maps.entries[{idx}].{opt_k} must be an integer >= 0 (got {entry[opt_k]!r})."
                )

        raw_asset = entry.get("raw_asset")
        if not is_non_empty_str(raw_asset):
            res.errors.append(
                f"maps.entries[{idx}].raw_asset must be a non-empty path to an extracted original map file."
            )
            continue

        if raw_asset.strip().lower() in FAKE_RAW_ASSET_VALUES:
            res.errors.append(
                f"Map '{mname}' (id={mid}) has forbidden fake raw_asset '{raw_asset}' "
                "(hand-coded/placeholder maps are strictly prohibited!)."
            )
            continue

        if raw_roots:
            rel_asset = normalize_rel_path(raw_asset)
            found = False
            for root in raw_roots:
                try:
                    candidate = (root / rel_asset).resolve()
                    root_resolved = root.resolve()
                    if candidate.is_file() and (
                        candidate == root_resolved or root_resolved in candidate.parents
                    ):
                        found = True
                        break
                except OSError:
                    continue
            if not found:
                missing_raw_assets += 1
                roots_desc = ", ".join(r.relative_to(project_dir).as_posix() for r in raw_roots)
                res.errors.append(
                    f"Map '{mname}' (id={mid}) references raw_asset '{raw_asset}' which does NOT "
                    f"exist under [{roots_desc}] (maps must be parsed from REAL extracted assets!)."
                )

    res.stats["exact_count"] = exact_count
    res.stats["entries_count"] = len(entries)
    res.stats["raw_assets_roots_checked"] = [
        r.relative_to(project_dir).as_posix() for r in raw_roots
    ]
    res.stats["missing_raw_assets"] = missing_raw_assets
    return res


def check_5_java_class_accounting(
    manifest: dict[str, Any], project_dir: Path, skip_decompiled: bool, strict: bool
) -> CheckResult:
    res = CheckResult(
        check_id="check_5_java_class_accounting",
        title="100% Java Class Accounting",
        rules=["R1"],
    )
    inv = manifest.get("java_class_inventory")
    if not isinstance(inv, list):
        res.errors.append("Missing or invalid 'java_class_inventory' array in manifest.")
        return res

    if manifest.get("source_type") == "j2me_jar" and len(inv) == 0:
        res.errors.append("java_class_inventory must not be empty for source_type='j2me_jar'.")

    seen_classes: set[str] = set()
    inv_fqcn: set[str] = set()
    inv_simple: set[str] = set()

    for idx, entry in enumerate(inv):
        if not isinstance(entry, dict):
            res.errors.append(f"java_class_inventory[{idx}] must be an object.")
            continue
        cname = entry.get("class_name")
        if not is_non_empty_str(cname):
            res.errors.append(f"java_class_inventory[{idx}].class_name must be a non-empty string.")
        else:
            norm = cname.strip()
            if norm.endswith(".java"):
                norm = norm[:-5]
            norm = norm.replace("\\", "/").replace("/", ".").strip(".")
            if norm in seen_classes:
                res.errors.append(f"Duplicate java_class_inventory class_name: {cname!r}.")
            else:
                seen_classes.add(norm)
            inv_fqcn.add(norm)
            if "." not in norm:
                inv_simple.add(norm)

        status = entry.get("status")
        if status not in VALID_JAVA_STATUSES:
            res.errors.append(
                f"java_class_inventory[{idx}].status must be one of "
                f"{sorted(VALID_JAVA_STATUSES)} (got {status!r})."
            )
        if not is_non_empty_str(entry.get("target")):
            res.errors.append(f"java_class_inventory[{idx}].target must be a non-empty string.")
        if not is_non_empty_str(entry.get("notes")):
            res.errors.append(f"java_class_inventory[{idx}].notes must be a non-empty string.")

    res.stats["inventory_entries"] = len(inv)

    if skip_decompiled:
        res.stats["decompiled_check_skipped"] = True
        return res

    # Prefer src_vineflower (preserves exact obfuscated case); fall back to src_cfr.
    scan_root: Path | None = None
    java_files: list[Path] = []
    for sub in ("decompiled_java/src_vineflower", "decompiled_java/src_cfr"):
        cand = project_dir / sub
        if cand.is_dir():
            found = sorted(cand.rglob("*.java"))
            if found:
                scan_root = cand
                java_files = found
                break

    if scan_root is None:
        res.stats["decompiled_source_dir"] = None
        return res

    res.stats["decompiled_source_dir"] = scan_root.relative_to(project_dir).as_posix()
    res.stats["decompiled_java_files"] = len(java_files)

    # Count how many decompiled files share each simple stem so unqualified names aren't ambiguous
    simple_counts: dict[str, int] = {}
    parsed_files: list[tuple[str, str, str]] = []
    for jf in java_files:
        rel = jf.relative_to(scan_root).as_posix()
        fqcn = rel[:-5].replace("/", ".")
        simple = jf.stem
        simple_counts[simple] = simple_counts.get(simple, 0) + 1
        parsed_files.append((rel, fqcn, simple))

    unaccounted = 0
    for rel, fqcn, simple in parsed_files:
        if fqcn in inv_fqcn:
            continue
        if simple in inv_simple:
            if simple_counts[simple] > 1:
                msg = (
                    f"Ambiguous unqualified class_name '{simple}' in java_class_inventory matches "
                    f"multiple packages (including '{fqcn}'); use canonical FQCN '{fqcn}'."
                )
                if strict:
                    res.errors.append(msg)
                else:
                    res.warnings.append(msg)
            continue
        unaccounted += 1
        res.errors.append(
            f"Unaccounted decompiled Java class '{fqcn}' ({rel}): MUST appear in "
            "java_class_inventory with valid status/target/notes (zero silently skipped classes!)."
        )

    res.stats["unaccounted_java_classes"] = unaccounted
    return res


def check_6_binary_assets(
    manifest: dict[str, Any], project_dir: Path, strict: bool
) -> CheckResult:
    res = CheckResult(
        check_id="check_6_binary_assets",
        title="Binary Asset Accounting",
        rules=["R1", "R3"],
    )
    inv = manifest.get("binary_assets_inventory")
    if not isinstance(inv, list) or len(inv) == 0:
        res.errors.append(
            "binary_assets_inventory must be a non-empty array accounting for extracted game assets."
        )
        return res

    seen_paths: set[str] = set()
    active_paths: list[str] = []

    for idx, entry in enumerate(inv):
        if not isinstance(entry, dict):
            res.errors.append(f"binary_assets_inventory[{idx}] must be an object.")
            continue
        rp = entry.get("raw_path")
        if not is_non_empty_str(rp):
            res.errors.append(f"binary_assets_inventory[{idx}].raw_path must be a non-empty string.")
        else:
            norm = normalize_rel_path(rp)
            if norm in seen_paths:
                res.errors.append(f"Duplicate binary_assets_inventory raw_path: {rp!r}.")
            else:
                seen_paths.add(norm)
            if entry.get("status") != "stripped_unused":
                active_paths.append(norm)

        kind = entry.get("kind")
        if kind not in VALID_ASSET_KINDS:
            res.errors.append(
                f"binary_assets_inventory[{idx}].kind must be one of "
                f"{sorted(VALID_ASSET_KINDS)} (got {kind!r})."
            )

        status = entry.get("status")
        if status not in VALID_ASSET_STATUSES:
            res.errors.append(
                f"binary_assets_inventory[{idx}].status must be one of "
                f"{sorted(VALID_ASSET_STATUSES)} (got {status!r})."
            )

        if not is_non_empty_str(entry.get("consumer")):
            res.errors.append(f"binary_assets_inventory[{idx}].consumer must be a non-empty string.")

    res.stats["inventory_entries"] = len(inv)

    raw_roots = find_raw_assets_roots(project_dir)
    if not raw_roots:
        return res

    # Verify non-stripped inventory entries exist on disk under raw_assets
    for norm in active_paths:
        exists = any((root / norm).is_file() for root in raw_roots)
        if not exists:
            msg = (
                f"binary_assets_inventory lists active asset '{norm}' which does not exist "
                "under raw_assets/ (verify path or mark stripped_unused)."
            )
            if strict:
                res.errors.append(msg)
            else:
                res.warnings.append(msg)

    # Scan for unaccounted raw asset files (all extensions except .class bytecode and META-INF/ metadata)
    unaccounted_files = 0
    for root in raw_roots:
        for dirpath, dirnames, filenames in os.walk(root):
            dirnames.sort()
            for fname in sorted(filenames):
                fpath = Path(dirpath) / fname
                rel = fpath.relative_to(root).as_posix()
                if rel.startswith("META-INF/") or fpath.suffix.lower() == ".class":
                    continue
                if rel not in seen_paths:
                    unaccounted_files += 1
                    msg = (
                        f"Unaccounted resource file in raw assets: '{rel}' "
                        "(add to binary_assets_inventory with kind/status/consumer)."
                    )
                    if strict:
                        res.errors.append(msg)
                    else:
                        res.warnings.append(msg)

    res.stats["unaccounted_binary_files"] = unaccounted_files
    return res


def check_7_anti_shortcut_and_gba_patterns(
    project_dir: Path, cpp_files: list[PreprocessedCppFile], strict: bool
) -> CheckResult:
    res = CheckResult(
        check_id="check_7_anti_shortcut_and_gba_patterns",
        title="Anti-Shortcut & Forbidden GBA Runtime Pattern Scan",
        rules=["R0", "R9"],
    )
    src_dir = project_dir / "src"
    if not src_dir.is_dir():
        res.errors.append(f"Missing src/ directory in {project_dir}.")
        return res

    if not cpp_files:
        res.errors.append(f"No C/C++ source or header files found under {src_dir}.")
        return res

    shortcut_hits = 0
    forbidden_hits = 0

    for cf in cpp_files:
        # 1) Shortcut markers across comments AND code (raw_lines)
        for idx, raw_line in enumerate(cf.raw_lines):
            for label, pat in SHORTCUT_MARKER_PATTERNS:
                if pat.search(raw_line):
                    shortcut_hits += 1
                    snippet = raw_line.strip()
                    if len(snippet) > 90:
                        snippet = snippet[:87] + "..."
                    msg = f"Banned shortcut marker [{label}] at {cf.rel_path}:{idx + 1}: {snippet}"
                    if strict:
                        res.errors.append(msg)
                    else:
                        res.warnings.append(msg)

        # 2) Forbidden GBA runtime patterns in non-HOST_QA_TEST code (comments & string bodies stripped)
        pp_skip_re = re.compile(
            r"^\s*#\s*(?:include|pragma|if|ifdef|ifndef|elif|else|endif|error|warning|line|undef)\b"
        )
        for idx, code_line in enumerate(cf.code_lines):
            if cf.host_only_mask[idx]:
                continue
            stripped = code_line.strip()
            if not stripped or pp_skip_re.match(stripped):
                continue
            for label, pat in FORBIDDEN_GBA_PATTERNS:
                target_line = (
                    re.sub(r"=\s*delete\b", "", code_line) if label == "delete (heap)" else code_line
                )
                if not pat.search(target_line):
                    continue
                if label == "free() (heap)" and FREE_METHOD_DECL_RE.search(code_line):
                    continue
                forbidden_hits += 1
                snippet = cf.raw_lines[idx].strip() if idx < len(cf.raw_lines) else stripped
                if len(snippet) > 90:
                    snippet = snippet[:87] + "..."
                res.errors.append(
                    f"Forbidden GBA runtime pattern [{label}] at {cf.rel_path}:{idx + 1}: {snippet}"
                )

    res.stats["files_scanned"] = len(cpp_files)
    res.stats["shortcut_marker_hits"] = shortcut_hits
    res.stats["forbidden_gba_pattern_hits"] = forbidden_hits
    return res


def check_8_fidelity_report(project_dir: Path, strict: bool) -> CheckResult:
    res = CheckResult(
        check_id="check_8_fidelity_report",
        title="FIDELITY_REPORT.md Sign-Off",
        rules=["R10"],
    )
    report_path = project_dir / "FIDELITY_REPORT.md"
    if not report_path.is_file():
        res.errors.append(
            f"Missing {report_path} (complete FIDELITY_REPORT.md with verified parity & mGBA checks)."
        )
        return res

    try:
        text = report_path.read_text(encoding="utf-8", errors="replace")
    except OSError as exc:
        res.errors.append(f"Failed to read {report_path}: {exc}")
        return res

    if not text.strip():
        res.errors.append("FIDELITY_REPORT.md is empty.")
        return res

    unchecked_re = re.compile(r"^\s*[-*+]\s*\[\s\]\s*(.*)$")
    checked_re = re.compile(r"^\s*[-*+]\s*\[[xX]\]\s*(.*)$")
    fence_re = re.compile(r"^\s*(```|~~~)")

    in_fence = False
    unchecked_items: list[tuple[int, str]] = []
    checked_count = 0

    for lineno, line in enumerate(text.splitlines(), start=1):
        if fence_re.match(line):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        m_un = unchecked_re.match(line)
        if m_un:
            unchecked_items.append((lineno, m_un.group(1).strip()))
        elif checked_re.match(line):
            checked_count += 1

    res.stats["checked_boxes"] = checked_count
    res.stats["unchecked_boxes"] = len(unchecked_items)

    if unchecked_items:
        for lineno, desc in unchecked_items:
            msg = f"Unchecked checklist item in FIDELITY_REPORT.md:{lineno}: - [ ] {desc}"
            if strict:
                res.errors.append(msg)
            else:
                res.warnings.append(msg)

    if strict and checked_count == 0:
        res.errors.append(
            "FIDELITY_REPORT.md contains zero completed '- [x]' verification checkboxes."
        )

    return res


NON_UI_STATE_RE = re.compile(
    r"^(?:playing|gameplay|ingame|world|overworld|field|stage|battle|combat|init|boot|dead|endloop)$",
    re.IGNORECASE,
)
DRAW_CALL_RE = re.compile(r"\b((?:draw|render)[A-Z][A-Za-z0-9_]*)\s*\(")
CASE_LABEL_RE = re.compile(r"\bcase\s+([A-Za-z_][A-Za-z0-9_:]*)\s*:(?!:)")
CALL_PREFIX_TOKEN_RE = re.compile(r"(?:[(!=,&|?:+\-*/.~;{})[%<^]|->|\b(?:do|return|else|co_return))$")
EXPR_CONT_END_RE = re.compile(r"(?:[=,+(\[<%^&|*\-/?]|\b(?:do|return|else|co_return))$")
QUALIFIED_PREFIX_RE = re.compile(r"(?:[A-Za-z_][A-Za-z0-9_]*\s*::\s*)+$")


def _norm_ident(text: str) -> str:
    return re.sub(r"[^a-z0-9]", "", text.lower())


def _split_ident_tokens(text: str) -> list[str]:
    spaced = re.sub(r"([A-Z]+)([A-Z][a-z])", r"\1_\2", text)
    spaced = re.sub(r"([a-z0-9])([A-Z])", r"\1_\2", spaced)
    spaced = re.sub(r"(?<=[A-Za-z])(?=[0-9])|(?<=[0-9])(?=[A-Za-z])", "_", spaced)
    return [tok for tok in re.split(r"[^A-Za-z0-9]+", spaced.lower()) if tok]


def _do_while_close_tail(line: str) -> str | None:
    m = re.match(r"^\s*\}\s*while\s*\(", line)
    if not m:
        return None
    bal = 0
    for i in range(m.end() - 1, len(line)):
        ch = line[i]
        if ch == "(":
            bal += 1
        elif ch == ")":
            bal -= 1
            if bal == 0:
                rest = line[i + 1 :].lstrip()
                return rest[1:].strip() if rest.startswith(";") else None
    return None


def _contains_token_seq(haystack: list[str], needle: list[str]) -> bool:
    if not needle:
        return False
    joined = "".join(needle)
    if joined in haystack:
        return True
    n = len(needle)
    return any(haystack[i : i + n] == needle for i in range(len(haystack) - n + 1))


def _is_ui_state(entry: dict[str, Any]) -> bool:
    explicit = entry.get("is_ui")
    if isinstance(explicit, bool):
        return explicit
    name = str(entry.get("name", "")).strip()
    if not name:
        return False
    return NON_UI_STATE_RE.match(_norm_ident(name)) is None


_DECL_HEADER_PREFIX = (
    r"^(?:\[\[[^\]]*\]\]\s*)*"
    r"(?:template\s*<[^;{}]*>\s*)?"
    r"(?!\s*(?:return|else|case|co_return|throw|delete|new)\b)"
    r"(?:(?:static|inline|extern|virtual|constexpr|consteval|friend|const|volatile|"
    r"unsigned|signed|short|long|struct|class|enum|typename)\s+)*"
    r"(?:::\s*)?[A-Za-z_][A-Za-z0-9_:]*\s*(?:<[^;=()]*(?:\([^;=()]*\)[^;=()]*)*>)?"
    r"(?:\s*::\s*[A-Za-z_][A-Za-z0-9_]*\s*(?:<[^;=()]*(?:\([^;=()]*\)[^;=()]*)*>)?)*"
)
PTR_DECL_PREFIX_RE = re.compile(
    _DECL_HEADER_PREFIX
    + r"(?:\s+(?:const|volatile|unsigned|signed|short|long|int|char))*"
    r"(?:\s*[*&]+(?:\s*(?:const|volatile)\b)*)+$"
)
TEMPLATE_PREFIX_RE = re.compile(_DECL_HEADER_PREFIX + r"\s*$")
TRAILING_ATTR_RE = re.compile(r"(?:\s*\[\[[^\]]*\]\])+$")
DEFAULT_LABEL_RE = re.compile(r"\bdefault\s*:(?!:)")
IF_OPEN_RE = re.compile(r"\b(?:if(?:\s+constexpr)?|while|for)\s*\(")
ELSE_END_RE = re.compile(r"\belse\s*$")
LABEL_OR_ACCESS_RE = re.compile(
    r"(?:^|[{;])\s*(?:case\b(?:[^?:]|::)*:(?!:)|default\s*:|(?:public|private|protected)\s*:|[A-Za-z_][A-Za-z0-9_]*\s*:)\s*$"
)
PP_BRANCH_RE = re.compile(r"^#\s*(if|ifdef|ifndef|else|elif|elifdef|elifndef|endif)\b(.*)$")


def _is_template_return_prefix(target: str) -> bool:
    angle = 0
    paren = 0
    i = len(target) - 1
    while i >= 0:
        ch = target[i]
        if ch == ")":
            paren += 1
        elif ch == "(":
            paren -= 1
            if paren < 0:
                return False
        elif paren == 0:
            if ch == ">":
                angle += 1
            elif ch == "<":
                angle -= 1
                if angle == 0:
                    return TEMPLATE_PREFIX_RE.match(target[:i].strip()) is not None
        i -= 1
    return False


def _is_call_site(line: str, match_start: int, prev_expr_cont: bool = False) -> bool:
    prefix = line[:match_start].strip()
    if not prefix:
        return True
    target = QUALIFIED_PREFIX_RE.sub("", prefix).strip() if prefix.endswith("::") else prefix
    if not target:
        return True
    target = TRAILING_ATTR_RE.sub("", target).strip()
    if not target:
        return True
    if not prev_expr_cont and PTR_DECL_PREFIX_RE.match(target):
        return False
    if CALL_PREFIX_TOKEN_RE.search(target) is not None:
        return True
    if target.endswith(">"):
        return prev_expr_cont or not _is_template_return_prefix(target)
    return False


def check_9_ui_screen_separation(
    manifest: dict[str, Any], cpp_files: list[PreprocessedCppFile], strict: bool
) -> CheckResult:
    """Prevent collapsing unrelated UI states into one bare fallback renderer."""
    res = CheckResult(
        check_id="check_9_ui_screen_separation",
        title="UI Screen & Overlay Renderer Separation",
        rules=["R4", "R10"],
    )
    gs = manifest.get("game_states")
    entries = gs.get("entries") if isinstance(gs, dict) else None
    if not isinstance(entries, list):
        return res

    ui_entries: list[tuple[str, str, str]] = []
    for e in entries:
        if not isinstance(e, dict):
            continue
        name = str(e.get("name", "")).strip()
        ce = str(e.get("cpp_enum", "")).strip()
        if name and ce and _is_ui_state(e):
            raw_group = e.get("ui_group")
            group_key = _norm_ident(str(raw_group)) if is_non_empty_str(raw_group) else _norm_ident(name)
            ui_entries.append((name, ce, group_key))

    if not ui_entries:
        return res

    approved_merges: set[str] = set()
    for dev in manifest.get("hardware_deviations") or []:
        if isinstance(dev, dict) and dev.get("user_approved") is True:
            for nm in dev.get("merged_ui_states") or []:
                approved_merges.add(_norm_ident(str(nm)))

    enum_to_name = {re.sub(r"\s+", "", ce): nm for nm, ce, _grp in ui_entries}
    name_to_group = {nm: grp for nm, _ce, grp in ui_entries}
    state_draw_calls: dict[str, set[str]] = {}

    for cf in cpp_files:
        # Walk lines tracking fallthrough `case <enum>:` labels, brace depth, and preprocessor branches.
        active_cases: list[str] = []
        saw_stmt = False
        case_brace_depth = 0
        case_body_depth = 0
        pending_unbraced_cond = False
        if_paren_depth = 0
        cond_stack: list[dict[str, Any]] = []

        def _reset_case_state() -> None:
            nonlocal active_cases, saw_stmt, case_brace_depth, case_body_depth
            nonlocal pending_unbraced_cond, if_paren_depth
            active_cases = []
            saw_stmt = False
            case_brace_depth = 0
            case_body_depth = 0
            pending_unbraced_cond = False
            if_paren_depth = 0

        def _restore_frame(frame: dict[str, Any]) -> None:
            nonlocal active_cases, saw_stmt, case_brace_depth, case_body_depth
            nonlocal pending_unbraced_cond, if_paren_depth
            active_cases = list(frame["cases"])
            saw_stmt = frame["saw_stmt"]
            case_brace_depth = frame["brace"]
            case_body_depth = frame["body"]
            pending_unbraced_cond = frame["pending"]
            if_paren_depth = frame["paren"]

        for idx, line in enumerate(cf.code_lines):
            if cf.host_only_mask[idx]:
                continue
            stripped_line = line.strip()
            if stripped_line.startswith("#") and (active_cases or cond_stack):
                m_pp = PP_BRANCH_RE.match(stripped_line)
                if m_pp:
                    dir_kw = m_pp.group(1)
                    if dir_kw in ("if", "ifdef", "ifndef"):
                        gba_only = classify_pp_guard(dir_kw, m_pp.group(2))[0] == "GBA_POS"
                        cond_stack.append(
                            {
                                "active": bool(active_cases),
                                "cases": list(active_cases),
                                "saw_stmt": saw_stmt,
                                "brace": case_brace_depth,
                                "body": case_body_depth,
                                "pending": pending_unbraced_cond,
                                "paren": if_paren_depth,
                                "gba_branch": gba_only,
                                "gba_exited": False,
                                "saw_else": False,
                                "cur_exited": False,
                                "all_exited": True,
                            }
                        )
                    elif dir_kw in ("else", "elif", "elifdef", "elifndef") and cond_stack:
                        frame = cond_stack[-1]
                        if frame["gba_branch"] and frame["cur_exited"]:
                            frame["gba_exited"] = True
                        frame["all_exited"] = frame["all_exited"] and frame["cur_exited"]
                        frame["cur_exited"] = False
                        if dir_kw == "else":
                            frame["saw_else"] = True
                            frame["gba_branch"] = False
                        else:
                            frame["gba_branch"] = classify_pp_guard(dir_kw, m_pp.group(2))[0] == "GBA_POS"
                        if frame["active"]:
                            _restore_frame(frame)
                    elif dir_kw == "endif" and cond_stack:
                        frame = cond_stack.pop()
                        frame["all_exited"] = frame["all_exited"] and frame["cur_exited"]
                        if frame["active"]:
                            if (
                                (frame["saw_else"] and frame["all_exited"])
                                or frame["gba_exited"]
                                or (frame["gba_branch"] and frame["cur_exited"])
                            ):
                                _reset_case_state()
                                if cond_stack:
                                    cond_stack[-1]["cur_exited"] = True
                            elif not active_cases:
                                _restore_frame(frame)
                continue

            at_case_top = not active_cases or case_brace_depth <= case_body_depth
            case_matches = list(CASE_LABEL_RE.finditer(line))
            if case_matches and at_case_top:
                if saw_stmt:
                    _reset_case_state()
                    cond_stack.clear()
                for m in case_matches:
                    norm_c = re.sub(r"\s+", "", m.group(1))
                    if norm_c in enum_to_name:
                        active_cases.append(enum_to_name[norm_c])
                after_case = line[case_matches[-1].end() :]
                case_body_depth = 1 if after_case.lstrip().startswith("{") else 0
                case_brace_depth = after_case.count("{") - after_case.count("}")
            elif at_case_top and DEFAULT_LABEL_RE.search(line) and active_cases and saw_stmt:
                _reset_case_state()
                cond_stack.clear()
            elif active_cases:
                case_brace_depth += line.count("{") - line.count("}")
            if active_cases:
                calls = DRAW_CALL_RE.findall(line)
                if calls:
                    for st in active_cases:
                        state_draw_calls.setdefault(st, set()).update(calls)
                    saw_stmt = True
                elif not case_matches and stripped_line and not stripped_line.startswith(("}", "{")):
                    saw_stmt = True
                dw_tail = _do_while_close_tail(stripped_line)
                cond_src = dw_tail if dw_tail is not None else stripped_line
                has_cond_header = IF_OPEN_RE.search(cond_src) is not None
                was_in_if_cond = if_paren_depth > 0
                is_cond_guarded = (
                    was_in_if_cond
                    or pending_unbraced_cond
                    or has_cond_header
                    or re.search(r"\belse\b", cond_src) is not None
                )
                exited_case = case_brace_depth < case_body_depth
                top_level_exit = (
                    case_brace_depth == case_body_depth
                    and re.search(r"\b(?:break|return)\b[^;]*;", line)
                    and not is_cond_guarded
                )
                if exited_case or top_level_exit:
                    _reset_case_state()
                    if cond_stack:
                        cond_stack[-1]["cur_exited"] = True
                elif stripped_line:
                    cond_line = TRAILING_ATTR_RE.sub("", cond_src).strip()
                    if was_in_if_cond:
                        if_paren_depth += stripped_line.count("(") - stripped_line.count(")")
                        if if_paren_depth <= 0:
                            if_paren_depth = 0
                            pending_unbraced_cond = cond_line.endswith(")")
                    elif cond_line:
                        if_matches = list(IF_OPEN_RE.finditer(cond_src))
                        if if_matches:
                            tail = cond_src[if_matches[-1].start() :]
                            bal = tail.count("(") - tail.count(")")
                            if bal > 0:
                                if_paren_depth = bal
                                pending_unbraced_cond = False
                            else:
                                pending_unbraced_cond = cond_line.endswith(")") or ELSE_END_RE.search(cond_line) is not None
                        else:
                            pending_unbraced_cond = ELSE_END_RE.search(cond_line) is not None
                    elif dw_tail is not None:
                        pending_unbraced_cond = False

    fn_to_states: dict[str, list[str]] = {}
    missing_dispatch: list[str] = []
    for name, ce, _grp in ui_entries:
        calls = state_draw_calls.get(name, set())
        if not calls:
            missing_dispatch.append(f"{name} ({ce})")
            continue
        sig = "+".join(sorted(calls))
        fn_to_states.setdefault(sig, []).append(name)

    for miss in missing_dispatch:
        msg = f"UI state '{miss}' has no dedicated `case` -> `draw*()`/`render*()` dispatch in src/ (merged into default fallback?)."
        if strict:
            res.errors.append(msg)
        else:
            res.warnings.append(msg)

    for sig, names in sorted(fn_to_states.items()):
        if len(names) < 2:
            continue
        groups = {name_to_group[n] for n in names}
        unapproved = [n for n in names if _norm_ident(n) not in approved_merges]
        if len(groups) > 1 and len(unapproved) >= 2:
            msg = (
                f"Unrelated UI states {names} share the same renderer [{sig}] "
                "(give each distinct screen/overlay its own draw/render function, set matching ui_group, "
                "or add user_approved merged_ui_states)."
            )
            if strict:
                res.errors.append(msg)
            else:
                res.warnings.append(msg)

    res.stats["ui_states_checked"] = len(ui_entries)
    res.stats["renderer_groups"] = fn_to_states
    return res


def check_10_runtime_asset_consumption(
    manifest: dict[str, Any], project_dir: Path, cpp_files: list[PreprocessedCppFile], strict: bool
) -> CheckResult:
    """Catch offline-only binaries embedded in ROM (e.g. data/p.bin) and dead parsed_at_runtime accessors."""
    res = CheckResult(
        check_id="check_10_runtime_asset_consumption",
        title="Runtime Asset Consumption & Dead ROM Binary Scan",
        rules=["R1", "R3"],
    )
    inv = manifest.get("binary_assets_inventory")
    if not isinstance(inv, list):
        return res

    include_corpus = "\n".join(
        cf.raw_lines[idx]
        for cf in cpp_files
        for idx, line in enumerate(cf.code_lines)
        if not cf.host_only_mask[idx] and re.match(r"^\s*#\s*include\b", line)
    )
    data_dir = project_dir / "data"
    dead_offline = 0
    dead_runtime = 0

    for entry in inv:
        if not isinstance(entry, dict):
            continue
        rp = str(entry.get("raw_path", "")).strip()
        norm_p = Path(normalize_rel_path(rp))
        stem = norm_p.stem
        ext = norm_p.suffix.lstrip(".").lower()
        status = str(entry.get("status", "")).strip()
        if status == "converted_offline" and stem and re.match(r"^[A-Za-z0-9_]+$", stem):
            candidates: list[str] = []
            if ext and re.match(r"^[A-Za-z0-9_]+$", ext):
                candidates.append(f"{stem}_{ext}")
            if ext in ("", "bin"):
                candidates.append(stem)
            matched_bin = next((c for c in candidates if (data_dir / f"{c}.bin").is_file()), None)
            matched_inc = next(
                (
                    c
                    for c in candidates
                    if re.search(rf'^\s*#\s*include\s*"{re.escape(c)}_bin\.h"', include_corpus, re.MULTILINE)
                ),
                None,
            )
            if matched_bin or matched_inc:
                dead_offline += 1
                hit = matched_bin or matched_inc
                msg = (
                    f"Offline-only asset '{rp}' (status=converted_offline) is still embedded in ROM "
                    f"(data/{hit}.bin={bool(matched_bin)}, include={bool(matched_inc)})."
                )
                if strict:
                    res.errors.append(msg)
                else:
                    res.warnings.append(msg)

        if status == "parsed_at_runtime":
            raw_sym = entry.get("runtime_symbol")
            rt_sym = raw_sym.strip() if is_non_empty_str(raw_sym) else ""
            if rt_sym:
                leaf = rt_sym.split("::")[-1].strip()
                if leaf and re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", leaf):
                    call_hits = 0
                    call_re = re.compile(rf"\b{re.escape(leaf)}\s*\(")
                    for cf in cpp_files:
                        prev_expr_cont = False
                        ternary_depth = 0
                        cont_stack: list[tuple[bool, int]] = []
                        for idx, line in enumerate(cf.code_lines):
                            if cf.host_only_mask[idx]:
                                continue
                            stripped = line.strip()
                            if stripped.startswith("#"):
                                m_pp = PP_BRANCH_RE.match(stripped)
                                if m_pp:
                                    dir_kw = m_pp.group(1)
                                    if dir_kw in ("if", "ifdef", "ifndef"):
                                        cont_stack.append((prev_expr_cont, ternary_depth))
                                    elif dir_kw in ("else", "elif", "elifdef", "elifndef") and cont_stack:
                                        prev_expr_cont, ternary_depth = cont_stack[-1]
                                    elif dir_kw == "endif" and cont_stack:
                                        cont_stack.pop()
                                continue
                            for m in call_re.finditer(line):
                                if _is_call_site(line, m.start(), prev_expr_cont=prev_expr_cont):
                                    call_hits += 1
                            if stripped:
                                ends_single_colon = stripped.endswith(":") and not stripped.endswith("::")
                                if ";" in stripped or "{" in stripped or "}" in stripped:
                                    ternary_depth = 0
                                seg = re.split(r"[;{}]", stripped)[-1]
                                body = seg[:-1] if (ends_single_colon and seg.endswith(":")) else seg
                                q_cnt = body.count("?")
                                c_cnt = len(re.findall(r"(?<!:):(?!:)", body))
                                open_before_colon = max(0, ternary_depth + q_cnt - c_cnt)
                                if ends_single_colon:
                                    if open_before_colon > 0:
                                        prev_expr_cont = True
                                        ternary_depth = open_before_colon - 1
                                    else:
                                        prev_expr_cont = LABEL_OR_ACCESS_RE.search(stripped) is None
                                        ternary_depth = 0
                                else:
                                    ternary_depth = open_before_colon
                                    prev_expr_cont = EXPR_CONT_END_RE.search(stripped) is not None
                    if call_hits == 0:
                        dead_runtime += 1
                        msg = (
                            f"Runtime asset '{rp}' accessor '{rt_sym}()' has 0 call sites in src/ "
                            "(dead embedded ROM data!)."
                        )
                        if strict:
                            res.errors.append(msg)
                        else:
                            res.warnings.append(msg)

    res.stats["dead_offline_embeds"] = dead_offline
    res.stats["dead_runtime_accessors"] = dead_runtime
    return res


def check_11_screenshot_coverage(
    manifest: dict[str, Any], project_dir: Path, strict: bool
) -> CheckResult:
    """Require real PNG screenshots covering every distinct UI GameState."""
    res = CheckResult(
        check_id="check_11_screenshot_coverage",
        title="Per-State mGBA Screenshot Coverage",
        rules=["R10"],
    )
    shot_dir = project_dir / "qa" / "screenshots"
    if not shot_dir.is_dir():
        msg = f"Missing screenshot directory: {shot_dir} (capture all UI screens on real mGBA)."
        if strict:
            res.errors.append(msg)
        else:
            res.warnings.append(msg)
        return res

    pngs = sorted(p.name for p in shot_dir.glob("*.png") if p.is_file() and p.stat().st_size > 100)
    png_tokens = [_split_ident_tokens(Path(n).stem) for n in pngs]
    res.stats["screenshot_count"] = len(pngs)

    gs = manifest.get("game_states")
    entries = gs.get("entries") if isinstance(gs, dict) else None
    if not isinstance(entries, list):
        return res

    missing: list[str] = []
    for e in entries:
        if not isinstance(e, dict):
            continue
        name = str(e.get("name", "")).strip()
        if not name or not _is_ui_state(e):
            continue
        raw_override = e.get("screenshot")
        override = raw_override.strip() if is_non_empty_str(raw_override) else ""
        if override:
            shot_root = shot_dir.resolve()
            cand = (shot_dir / override).resolve()
            ok = (
                cand.is_relative_to(shot_root)
                and cand.is_file()
                and cand.suffix.lower() == ".png"
                and cand.stat().st_size > 100
            )
        else:
            target_toks = _split_ident_tokens(name)
            short_name = re.sub(r"^(?:Menu|Overlay)_?", "", name, flags=re.IGNORECASE)
            short_toks = _split_ident_tokens(short_name)
            use_short = len("".join(short_toks)) >= 4
            ok = any(
                _contains_token_seq(toks, target_toks) or (use_short and _contains_token_seq(toks, short_toks))
                for toks in png_tokens
            )
        if not ok:
            missing.append(name)

    res.stats["missing_ui_screenshots"] = missing
    if missing:
        msg = (
            f"Missing mGBA screenshots in qa/screenshots/ for {len(missing)} UI state(s): "
            + ", ".join(missing)
        )
        if strict:
            res.errors.append(msg)
        else:
            res.warnings.append(msg)
    return res


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="verify_port_fidelity.py",
        description=(
            "Machine-enforced 1:1 fidelity gate for J2ME / 2D mobile -> GBA (Butano) ports. "
            "Validates PORT_AUDIT_MANIFEST.json, character/state/map/class/asset parity, "
            "UI screen separation, runtime asset usage, screenshot coverage, "
            "forbidden GBA/shortcut patterns in src/, and FIDELITY_REPORT.md sign-off."
        ),
    )
    parser.add_argument(
        "--project-dir",
        default=".",
        help="Path to the ported GBA project root directory (default: current directory).",
    )
    parser.add_argument(
        "--manifest",
        default=None,
        help="Explicit path to PORT_AUDIT_MANIFEST.json (default: <project-dir>/PORT_AUDIT_MANIFEST.json).",
    )
    parser.add_argument(
        "--strict",
        action="store_true",
        help="Strict release-gate mode: fail on shortcut markers, unchecked FIDELITY_REPORT boxes, "
        "unaccounted binary assets, merged UI renderers, dead ROM binaries, missing UI screenshots, "
        "and unverified formula vectors.",
    )
    parser.add_argument(
        "--skip-decompiled-check",
        action="store_true",
        help="Skip scanning decompiled_java/src_vineflower or src_cfr for .java class accounting.",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Output machine-readable JSON report to stdout.",
    )
    return parser


def print_human_report(
    project_dir: Path,
    manifest_path: Path,
    strict: bool,
    checks: list[CheckResult],
    passed: bool,
) -> None:
    mode_label = "STRICT" if strict else "STANDARD"
    print(f"=== GBA 1:1 Port Fidelity Gate ({mode_label}) ===")
    print(f"Project  : {project_dir}")
    print(f"Manifest : {manifest_path}")
    print("")

    total_errors = 0
    total_warnings = 0
    for c in checks:
        total_errors += len(c.errors)
        total_warnings += len(c.warnings)
        rules_str = ",".join(c.rules)
        print(f"[{c.status:<4}] {c.title} ({rules_str})")
        for err in c.errors:
            print(f"  [ERROR] {err}")
        for warn in c.warnings:
            print(f"  [WARN]  {warn}")

    print("")
    verdict = "PASSED" if passed else "FAILED"
    print(
        f"Fidelity Gate {verdict}: "
        f"{sum(1 for c in checks if c.status == 'PASS')}/{len(checks)} passed, "
        f"{total_errors} error(s), {total_warnings} warning(s)."
    )


def main(argv: list[str] | None = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    project_dir = Path(args.project_dir).resolve()
    if not project_dir.is_dir():
        print(f"[ERROR] --project-dir is not an existing directory: {args.project_dir}", file=sys.stderr)
        return 2

    manifest_path = (
        Path(args.manifest).resolve()
        if args.manifest is not None
        else (project_dir / "PORT_AUDIT_MANIFEST.json")
    )

    cpp_files = collect_cpp_files(project_dir)

    checks: list[CheckResult] = []
    c1, manifest = check_1_manifest_schema(manifest_path, strict=args.strict)
    checks.append(c1)

    if manifest is not None:
        checks.append(check_2_playable_characters(manifest, cpp_files, strict=args.strict))
        checks.append(check_3_game_states(manifest, cpp_files, strict=args.strict))
        checks.append(check_4_maps(manifest, project_dir, strict=args.strict))
        checks.append(
            check_5_java_class_accounting(
                manifest, project_dir, skip_decompiled=args.skip_decompiled_check, strict=args.strict
            )
        )
        checks.append(check_6_binary_assets(manifest, project_dir, strict=args.strict))
    else:
        for cid, title, rules in (
            ("check_2_playable_characters", "Playable Character Roster Parity", ["R2"]),
            ("check_3_game_states", "Game State Machine Parity", ["R4"]),
            ("check_4_maps", "Map / Level Parity & Raw Asset Provenance", ["R3"]),
            ("check_5_java_class_accounting", "100% Java Class Accounting", ["R1"]),
            ("check_6_binary_assets", "Binary Asset Accounting", ["R1", "R3"]),
        ):
            skipped = CheckResult(check_id=cid, title=title, rules=rules)
            skipped.errors.append("Skipped because PORT_AUDIT_MANIFEST.json could not be loaded.")
            checks.append(skipped)

    checks.append(check_7_anti_shortcut_and_gba_patterns(project_dir, cpp_files, strict=args.strict))
    checks.append(check_8_fidelity_report(project_dir, strict=args.strict))
    if manifest is not None:
        checks.append(check_9_ui_screen_separation(manifest, cpp_files, strict=args.strict))
        checks.append(check_10_runtime_asset_consumption(manifest, project_dir, cpp_files, strict=args.strict))
        checks.append(check_11_screenshot_coverage(manifest, project_dir, strict=args.strict))

    total_errors = sum(len(c.errors) for c in checks)
    total_warnings = sum(len(c.warnings) for c in checks)
    passed = total_errors == 0
    exit_code = 0 if passed else 1

    if args.json:
        payload = {
            "schema_version": "1.0",
            "project_dir": str(project_dir),
            "manifest_path": str(manifest_path),
            "strict": bool(args.strict),
            "passed": passed,
            "exit_code": exit_code,
            "summary": {
                "checks_total": len(checks),
                "checks_passed": sum(1 for c in checks if c.status == "PASS"),
                "checks_warned": sum(1 for c in checks if c.status == "WARN"),
                "checks_failed": sum(1 for c in checks if c.status == "FAIL"),
                "total_errors": total_errors,
                "total_warnings": total_warnings,
            },
            "checks": [c.to_dict() for c in checks],
        }
        print(json.dumps(payload, indent=2))
    else:
        print_human_report(project_dir, manifest_path, args.strict, checks, passed)

    return exit_code


if __name__ == "__main__":
    raise SystemExit(main())
