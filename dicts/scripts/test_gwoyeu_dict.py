#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""《国语罗马字》转换规则与生成码表完整性测试。"""

from __future__ import annotations

from pathlib import Path
import sys
import unittest

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from pypinyin.style.gwoyeu import converter as pypinyin_gw  # noqa: E402

import build_gwoyeu_dict as gw  # noqa: E402


class TestGwoyeuConversionRules(unittest.TestCase):
    """测试单音节、特例声韵、轻声、本调、儿化与隔音规则。"""

    def test_sonorant_initials_m_n_l_r(self) -> None:
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ma1"), "mha")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ma2"), "ma")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ma3"), "maa")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ma4"), "mah")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ma5"), "ma")

        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("la1"), "lha")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("la2"), "la")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("na1"), "nha")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("na2"), "na")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ren1"), "rhen")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ren2"), "ren")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("men2"), "men")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("men5"), "men")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("le5"), "le")

    def test_zero_initial_syllables(self) -> None:
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yi1"), "i")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yi2"), "yi")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yi3"), "yii")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yi4"), "yih")

        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("wu1"), "u")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("wu2"), "wu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("wu3"), "wuu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("wu4"), "wuh")

        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yu1"), "iu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yu2"), "yu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yu3"), "yeu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yu4"), "yuh")

        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("you4"), "yow")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("wo4"), "woh")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yong4"), "yonq")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("yin4"), "yinn")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ying4"), "yinq")

    def test_special_initials_and_finals(self) -> None:
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("zhi1"), "jy")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("zhi2"), "jyr")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("zhi3"), "jyy")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("zhi4"), "jyh")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("zi1"), "tzy")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ci2"), "tsyr")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("si4"), "syh")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("er2"), "erl")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("er4"), "ell")

        # 修正 pypinyin 的几处已知偏差
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ju1"), "jiu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ju2"), "jyu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("qu1"), "chiu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("xu1"), "shiu")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("jun2"), "jyun")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ou3"), "oou")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("zou3"), "tzoou")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("guo3"), "guoo")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("jie3"), "jiee")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("ping2"), "pyng")
        self.assertEqual(gw.pinyin_tone3_to_gwoyeu("qin2"), "chyn")

    def test_cross_check_all_corpus_syllables_against_pypinyin(self) -> None:
        """全量核对语料 414 基音 × 5 声调，确认与 pypinyin 的差异仅限于已知官方规范修正。"""
        bases: set[str] = set()
        for path in (gw.SRC_8105_PATH, gw.SRC_BASE_PATH):
            for _, py_col, _ in gw.iter_rime_entries(path):
                for b in py_col.split():
                    bases.add(gw.normalize_pinyin_base(b))

        known_pypinyin_bugs = {
            "ju2": "jiwu", "qu2": "chiwu", "xu2": "shiwu", "yu2": "iwu",
            "wo4": "wuoh", "yo4": "yioh", "yong4": "yionq", "you4": "yiow",
        }
        for b in sorted(bases):
            for tone in (1, 2, 3, 4, 5):
                t3 = f"{b}{tone}"
                ours = gw.pinyin_tone3_to_gwoyeu(t3)
                theirs = pypinyin_gw.to_gwoyeu(t3)
                if ours == theirs:
                    continue
                if t3 in known_pypinyin_bugs:
                    self.assertEqual(theirs, known_pypinyin_bugs[t3])
                    continue
                # ie3: pypinyin 错省略 i (bee/jee)
                if b.endswith("ie") and tone == 3 and not b.startswith("y"):
                    self.assertTrue(ours.endswith("iee"), msg=t3)
                    continue
                # -in2 / -ing2: pypinyin 错保留 y+i (pyin/pying)
                if (b.endswith("in") or b.endswith("ing")) and tone == 2 and b[0] not in ("y", "m", "n", "l"):
                    self.assertIn("y", ours)
                    self.assertNotIn("yi", ours)
                    continue
                # ou3 / uo3: pypinyin 错塌缩为 oo
                if (b.endswith("ou") or (b.endswith("uo") and not b.startswith("w"))) and tone == 3:
                    self.assertTrue(ours.endswith(("oou", "uoo")), msg=t3)
                    continue
                self.fail(f"Unexpected diff vs pypinyin: {t3} -> ours={ours}, pypinyin={theirs}")

    def test_etymological_tones_and_neutral_tones(self) -> None:
        cache: dict[str, list[str]] = {}
        cases = {
            ("朋友", "peng you"): "perng yeou",
            ("时候", "shi hou"): "shyr how",
            ("我们", "wo men"): "woo men",
            ("你好", "ni hao"): "nii hao",
            ("不是", "bu shi"): "buh shyh",
            ("一般", "yi ban"): "i ban",
            ("银行", "yin hang"): "yin harng",
            ("长城", "chang cheng"): "charng cherng",
        }
        for (word, py_col), expected in cases.items():
            t3_list = gw.resolve_word_tone3(word, py_col.split(), cache)
            self.assertIsNotNone(t3_list)
            gr = " ".join(gw.pinyin_tone3_to_gwoyeu(t) for t in t3_list)
            self.assertEqual(gr, expected, msg=word)

    def test_erhua_and_non_erhua_distinction(self) -> None:
        cache: dict[str, list[str]] = {}

        def convert_word(word: str, py_col: str) -> str:
            bases = py_col.split()
            t3_list = gw.resolve_word_tone3(word, bases, cache)
            assert t3_list is not None
            if gw.is_erhua_word(word, [gw.normalize_pinyin_base(b) for b in bases], t3_list):
                sylls = [gw.pinyin_tone3_to_gwoyeu(t) for t in t3_list[:-2]]
                sylls.append(gw.apply_erhua_gwoyeu(t3_list[-2]))
                return " ".join(sylls)
            return " ".join(gw.pinyin_tone3_to_gwoyeu(t) for t in t3_list)

        # 真儿化词（-l 合音）
        self.assertEqual(convert_word("花儿", "hua er"), "hual")
        self.assertEqual(convert_word("玩儿", "wan er"), "wal")
        self.assertEqual(convert_word("这儿", "zhe er"), "jell")
        self.assertEqual(convert_word("那儿", "na er"), "nall")
        self.assertEqual(convert_word("哪儿", "na er"), "naal")
        self.assertEqual(convert_word("一点儿", "yi dian er"), "i deal")
        self.assertEqual(convert_word("事儿", "shi er"), "shell")
        self.assertEqual(convert_word("女孩儿", "nv hai er"), "neu harl")

        # 非儿化“儿”尾词及实义词（保留独立 erl）
        self.assertEqual(convert_word("孩儿", "hai er"), "hair erl")
        self.assertEqual(convert_word("女儿", "nv er"), "neu erl")
        self.assertEqual(convert_word("婴儿", "ying er"), "ing erl")
        self.assertEqual(convert_word("幼儿", "you er"), "yow erl")
        self.assertEqual(convert_word("新生儿", "xin sheng er"), "shin sheng erl")
        self.assertEqual(convert_word("儿童", "er tong"), "erl torng")

    def test_joined_apostrophe_disambiguation(self) -> None:
        bases = {"xi", "an", "xian", "fang", "fan", "gan", "pi", "ao", "ren", "ni", "hao"}
        valid = gw.build_valid_gr_syllables(bases)
        max_len = max(len(s) for s in valid)

        self.assertEqual(gw.format_joined_with_apostrophe(["shian"], valid, max_len), ("shian", False))
        self.assertEqual(gw.format_joined_with_apostrophe(["shi", "an"], valid, max_len), ("shi'an", True))
        self.assertEqual(gw.format_joined_with_apostrophe(["fang", "ann"], valid, max_len), ("fang'ann", True))
        self.assertEqual(gw.format_joined_with_apostrophe(["pyi", "ao"], valid, max_len), ("pyiao", False))
        self.assertEqual(gw.format_joined_with_apostrophe(["nii", "hao"], valid, max_len), ("niihao", False))


class TestGeneratedDictionaries(unittest.TestCase):
    """校验生成后的三份 .dict.yaml 码表是否严格符合 Babel RimeDictLoader 规范。"""

    def _assert_valid_rime_dict(self, path: Path, expected_name: str, min_entries: int) -> list[tuple[str, str, int]]:
        self.assertTrue(path.exists(), msg=f"Missing generated file: {path}")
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
            self.assertEqual(len(cols), 3, msg=f"{path.name}:{idx} invalid column count: {line!r}")
            word, gr, weight_str = cols
            self.assertTrue(word, msg=f"{path.name}:{idx} empty word")
            self.assertTrue(gr, msg=f"{path.name}:{idx} empty code")
            weight = int(weight_str)
            self.assertGreaterEqual(weight, 0)
            entries.append((word, gr, weight))

        self.assertGreaterEqual(len(entries), min_entries)
        return entries

    def test_generated_files_integrity(self) -> None:
        e8105 = self._assert_valid_rime_dict(gw.OUT_8105_PATH, "gwoyeu_8105", min_entries=8000)
        ebase = self._assert_valid_rime_dict(gw.OUT_BASE_PATH, "gwoyeu_base", min_entries=350000)
        ejoin = self._assert_valid_rime_dict(gw.OUT_JOINED_PATH, "gwoyeu_base_joined", min_entries=350000)
        eext = self._assert_valid_rime_dict(gw.OUT_EXT_PATH, "gwoyeu_ext", min_entries=200000)

        self.assertEqual(len(ebase), len(ejoin))
        self.assertGreater(len(eext), 200000)

        map_8105 = {(w, g) for w, g, _ in e8105}
        self.assertIn(("先", "shian"), map_8105)
        self.assertIn(("妈", "mha"), map_8105)
        self.assertIn(("麻", "ma"), map_8105)

        map_spaced = {w: g for w, g, _ in ebase}
        map_joined = {w: g for w, g, _ in ejoin}
        self.assertEqual(map_spaced.get("西安"), "shi an")
        self.assertEqual(map_joined.get("西安"), "shi'an")
        self.assertEqual(map_joined.get("方案"), "fang'ann")
        self.assertEqual(map_joined.get("天安门"), "tian'anmen")
        self.assertEqual(map_joined.get("皮袄"), "pyiao")
        self.assertEqual(map_joined.get("你好"), "niihao")
        self.assertEqual(map_joined.get("朋友"), "perngyeou")
        self.assertEqual(map_spaced.get("花儿"), "hual")
        self.assertEqual(map_joined.get("花儿"), "hual")
        self.assertEqual(map_spaced.get("玩儿"), "wal")
        self.assertEqual(map_spaced.get("孩儿"), "hair erl")
        self.assertEqual(map_joined.get("孩儿"), "hairerl")
        self.assertEqual(map_spaced.get("女儿"), "neu erl")


if __name__ == "__main__":
    unittest.main()
