#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""《国语罗马字 + 康熙部首英文风格静音后缀》扩展码表完整性与零重码测试。"""

from __future__ import annotations

from collections import defaultdict
from pathlib import Path
import sys
import unittest

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import build_gwoyeu_radicals as gr_rad  # noqa: E402


class TestKangxiSuffixDesign(unittest.TestCase):
    """校验 214 康熙部首助记后缀映射表的硬性声韵与拼写约束。"""

    def test_all_214_radicals_valid_and_unique(self) -> None:
        rad_suffixes = gr_rad.load_radical_suffixes()
        self.assertEqual(set(rad_suffixes.keys()), set(range(1, 215)))

        seen_suffixes: set[str] = set()
        for rad_id, (_glyph, _note, suf) in rad_suffixes.items():
            self.assertTrue(1 <= len(suf) <= 3, msg=f"rad #{rad_id} suffix={suf!r}")
            self.assertEqual(set(suf) & gr_rad.VOWELS, set(), msg=f"rad #{rad_id} contains vowel: {suf!r}")
            self.assertIn(suf[0], gr_rad.ALLOWED_FIRST_CONSONANTS, msg=f"rad #{rad_id} bad start: {suf!r}")
            self.assertTrue(set(suf) <= gr_rad.ALLOWED_SUFFIX_CHARS, msg=f"rad #{rad_id} bad char: {suf!r}")
            self.assertNotIn(suf, seen_suffixes, msg=f"duplicate suffix {suf!r}")
            seen_suffixes.add(suf)


class TestGeneratedGwoyeuRadicalsDictionaries(unittest.TestCase):
    """校验单字 100% 零重码、原生唯一保真、词汇完整覆盖与 RimeDictLoader 兼容性。"""

    def _read_rime_dict(self, path: Path, expected_name: str) -> list[tuple[str, str, int]]:
        self.assertTrue(path.exists(), msg=f"Missing file: {path}")
        lines = path.read_text(encoding="utf-8").splitlines()
        self.assertIn("---", lines)
        start = lines.index("---")
        self.assertIn("...", lines[start + 1 :])
        end = lines.index("...", start + 1)

        header = "\n".join(lines[start + 1 : end])
        self.assertIn(f"name: {expected_name}", header)

        rows: list[tuple[str, str, int]] = []
        for idx, line in enumerate(lines[end + 1 :], start=end + 2):
            stripped = line.strip()
            if not stripped or stripped.startswith("#"):
                continue
            cols = line.split("\t")
            self.assertEqual(len(cols), 3, msg=f"{path.name}:{idx} bad cols: {line!r}")
            word, code, wt_str = cols
            self.assertTrue(word and code)
            wt = int(wt_str)
            self.assertGreaterEqual(wt, 0)
            rows.append((word, code, wt))
        return rows

    def test_single_char_100_percent_unique_and_constraints(self) -> None:
        src_rows = list(gr_rad.iter_rime_entries(gr_rad.SRC_GR_8105_PATH))
        ext_rows = self._read_rime_dict(gr_rad.OUT_8105_PATH, "gwoyeu_radicals_8105")
        self.assertEqual(len(ext_rows), len(src_rows))

        # 统计原生 GR 唯一字
        gr_counts: dict[str, int] = defaultdict(int)
        for _ch, orig_gr, _wt in src_rows:
            gr_counts[orig_gr] += 1

        # 校验全局 100% 零重码：每个扩展编码只映射 1 个汉字
        code_to_chars: dict[str, set[str]] = defaultdict(set)
        for (src_ch, orig_gr, _), (ext_ch, ext_code, _) in zip(src_rows, ext_rows):
            self.assertEqual(src_ch, ext_ch)
            code_to_chars[ext_code].add(ext_ch)

            if gr_counts[orig_gr] == 1:
                # 原生唯一 GR 拼写免加任何后缀
                self.assertEqual(ext_code, orig_gr, msg=f"Native unique {src_ch} ({orig_gr}) modified to {ext_code}")
            else:
                self.assertTrue(ext_code.startswith(orig_gr), msg=f"{src_ch}: {ext_code} does not start with {orig_gr}")
                suf = ext_code[len(orig_gr) :]
                self.assertTrue(1 <= len(suf) <= 4, msg=f"{src_ch}: bad suffix len {suf!r}")
                self.assertIn(suf[0], gr_rad.ALLOWED_FIRST_CONSONANTS, msg=f"{src_ch}: bad suffix start {suf!r}")
                self.assertEqual(set(suf) & gr_rad.VOWELS, set(), msg=f"{src_ch}: vowel in suffix {suf!r}")

        collisions = {code: chars for code, chars in code_to_chars.items() if len(chars) > 1}
        self.assertEqual(collisions, {}, msg=f"Single-char collisions remain: {len(collisions)}")

    def test_words_tables_full_coverage_and_format(self) -> None:
        for src_path, out_path, dict_name in [
            (gr_rad.SRC_GR_BASE_PATH, gr_rad.OUT_BASE_PATH, "gwoyeu_radicals_base"),
            (gr_rad.SRC_GR_EXT_PATH, gr_rad.OUT_EXT_PATH, "gwoyeu_radicals_ext"),
        ]:
            src_rows = list(gr_rad.iter_rime_entries(src_path))
            ext_rows = self._read_rime_dict(out_path, dict_name)
            self.assertEqual(len(ext_rows), len(src_rows))

            src_words = {w for w, _, _ in src_rows}
            ext_words = {w for w, _, _ in ext_rows}
            self.assertEqual(src_words, ext_words)

            for word, ext_col, _wt in ext_rows:
                syls = ext_col.split(" ")
                self.assertTrue(all(s.isascii() and s.islower() and s.isalpha() for s in syls), msg=f"{word}: {ext_col!r}")


if __name__ == "__main__":
    unittest.main()
