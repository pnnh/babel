#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""《小鹤音形》编码规则、覆盖率与 Rime 产物完整性单元测试。"""

from __future__ import annotations

from pathlib import Path
import sys
import unittest

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import build_xiaohe_dict as xh  # noqa: E402


class TestXiaoheRules(unittest.TestCase):
    """验证小鹤双拼与小鹤音形四码定长规则。"""

    def test_sp_core_mappings(self) -> None:
        cases = {
            # 零声母
            "a": "aa", "o": "oo", "e": "ee", "ai": "ai", "an": "an", "ao": "ao",
            "ei": "ei", "en": "en", "er": "er", "ou": "ou", "ang": "ah", "eng": "eg",
            # 翘舌声母 zh/ch/sh
            "zhong": "vs", "chong": "is", "shuang": "ul", "zhui": "vv", "chuan": "ir",
            # 撮口呼与 ü 区分
            "ju": "ju", "qu": "qu", "xu": "xu", "yu": "yu",
            "nv": "nv", "lv": "lv", "jue": "jt", "nve": "nt", "lve": "lt",
            "juan": "jr", "jun": "jy", "xiong": "xs", "qiong": "qs",
            # 常见合用韵母
            "shuo": "uo", "guo": "go", "kuai": "kk", "jing": "jk",
            "liang": "ll", "guang": "gl", "hua": "hx", "jia": "jx",
            "pin": "pb", "xiao": "xn", "tian": "tm", "zou": "zz",
        }
        for py, expected in cases.items():
            self.assertEqual(xh.pinyin_to_xiaohe_sp(py), expected, msg=py)

    def test_all_corpus_syllables_produce_valid_2char_sp(self) -> None:
        bases: set[str] = set()
        for src in (xh.SRC_8105_PATH, xh.SRC_BASE_PATH, xh.SRC_EXT_PATH):
            for word, py_col, _ in xh.iter_rime_entries(src):
                syls = py_col.split()
                if len(syls) != len(word):
                    continue
                bases.update(syls)
        self.assertGreaterEqual(len(bases), 400)
        for base in bases:
            sp = xh.pinyin_to_xiaohe_sp(base)
            self.assertEqual(len(sp), 2, msg=f"{base} -> {sp}")
            self.assertTrue(sp.isascii() and sp.islower() and sp.isalpha(), msg=sp)

    def test_word_four_code_rules(self) -> None:
        # 两字词 AB = sp(A) + sp(B)
        self.assertEqual(xh.word_to_xiaohe_code(["shuang", "pin"]), "ulpb")  # 双拼
        self.assertEqual(xh.word_to_xiaohe_code(["zhong", "guo"]), "vsgo")   # 中国
        self.assertEqual(xh.word_to_xiaohe_code(["an", "quan"]), "anqr")     # 安全
        # 三字词 ABC = sp(A)[0] + sp(B)[0] + sp(C)
        self.assertEqual(xh.word_to_xiaohe_code(["shu", "ru", "fa"]), "urfa")       # 输入法
        self.assertEqual(xh.word_to_xiaohe_code(["zhong", "guo", "ren"]), "vgrf")   # 中国人
        # 四字及多字词 ABC..Z = sp(A)[0] + sp(B)[0] + sp(C)[0] + sp(Z)[0]
        self.assertEqual(xh.word_to_xiaohe_code(["xiao", "he", "yin", "xing"]), "xhyx")  # 小鹤音形
        self.assertEqual(xh.word_to_xiaohe_code(["ai", "guo", "zhu", "yi"]), "agvy")    # 爱国主义
        self.assertEqual(
            xh.word_to_xiaohe_code(["zhong", "hua", "ren", "min", "gong", "he", "guo"]),
            "vhrg",
        )  # 中华人民共和国


class TestGeneratedXiaoheDictionaries(unittest.TestCase):
    """验证生成的小鹤音形三份 `.dict.yaml` 兼容 RimeDictLoader 且 100% 覆盖 Babel 词库。"""

    def _load_and_verify_rime_dict(self, path: Path, expected_name: str) -> list[tuple[str, str, int]]:
        self.assertTrue(path.exists(), msg=f"Missing output file: {path}")
        lines = path.read_text(encoding="utf-8").splitlines()
        self.assertIn("---", lines)
        start = lines.index("---")
        self.assertIn("...", lines[start + 1 :])
        end = lines.index("...", start + 1)

        header = "\n".join(lines[start + 1 : end])
        self.assertIn(f"name: {expected_name}", header)

        entries: list[tuple[str, str, int]] = []
        for idx, line in enumerate(lines[end + 1 :], start=end + 2):
            stripped = line.strip()
            if not stripped or stripped.startswith("#"):
                continue
            cols = line.split("\t")
            self.assertEqual(len(cols), 3, msg=f"{path.name}:{idx} invalid cols: {line!r}")
            word, code, wt_str = cols
            self.assertTrue(word)
            self.assertEqual(len(code), 4, msg=f"{path.name}:{idx} code not 4 chars: {line!r}")
            self.assertTrue(code.isascii() and code.islower() and code.isalpha(), msg=line)
            wt = int(wt_str)
            self.assertGreaterEqual(wt, 0)
            entries.append((word, code, wt))
        return entries

    def test_outputs_and_full_babel_coverage(self) -> None:
        e8105 = self._load_and_verify_rime_dict(xh.OUT_8105_PATH, "xiaohe_8105")
        ebase = self._load_and_verify_rime_dict(xh.OUT_BASE_PATH, "xiaohe_base")
        eext = self._load_and_verify_rime_dict(xh.OUT_EXT_PATH, "xiaohe_ext")

        # 单字抽检（双拼 + 鹤形）
        pairs_8105 = {(w, c) for w, c, _ in e8105}
        for pair in [
            ("中", "vsll"), ("国", "goky"), ("小", "xnld"), ("鹤", "hedn"),
            ("拼", "pbfk"), ("音", "yblo"), ("形", "xkkp"), ("鸟", "nnwd"),
            ("女", "nvva"), ("绿", "lvsu"), ("略", "lttk"), ("虐", "ntha"),
        ]:
            self.assertTrue(pair in pairs_8105, msg=f"Missing 8105 pair: {pair}")

        # 词汇抽检
        map_base = {(w, c) for w, c, _ in ebase}
        for pair in [
            ("双拼", "ulpb"), ("中国", "vsgo"), ("输入法", "urfa"),
            ("安全", "anqr"), ("爱国主义", "agvy"), ("中华人民共和国", "vhrg"),
        ]:
            self.assertTrue(pair in map_base, msg=f"Missing base pair: {pair}")

        map_ext = {(w, c) for w, c, _ in eext}
        self.assertTrue(("自己的", "zjde") in map_ext, msg="Missing ext pair: ('自己的', 'zjde')")
        self.assertTrue(("我们的", "wmde") in map_ext, msg="Missing ext pair: ('我们的', 'wmde')")

        # 100% 覆盖 Babel 现有三份词典的全部合法多音节对齐词条表面形式（仅跳过上游缺失空格的已知畸形行 '均订'）
        src_8105_words = {w for w, py, _ in xh.iter_rime_entries(xh.SRC_8105_PATH) if len(w) == len(py.split())}
        src_base_words = {w for w, py, _ in xh.iter_rime_entries(xh.SRC_BASE_PATH) if len(w) == len(py.split())}
        src_ext_words = {w for w, py, _ in xh.iter_rime_entries(xh.SRC_EXT_PATH) if len(w) == len(py.split())}

        self.assertEqual(src_8105_words - {w for w, _, _ in e8105}, set())
        self.assertEqual(src_base_words - {w for w, _, _ in ebase}, set())
        self.assertEqual(src_ext_words - {w for w, _, _ in eext}, set())


if __name__ == "__main__":
    unittest.main()
