#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
《小鹤音形》（Flypy）简体中文 Rime 码表构建脚本

特性与规范：
1. 100% 覆盖 Babel 现有的简体单字与词汇：
   - 单字：`babel/content/dictionaries/8105.dict.yaml` -> `dicts/xiaohe/xiaohe_8105.dict.yaml`
   - 基础词：`babel/content/dictionaries/base.dict.yaml` -> `dicts/xiaohe/xiaohe_base.dict.yaml`
   - 扩展词：`babel/content/dictionaries/ext.dict.yaml`  -> `dicts/xiaohe/xiaohe_ext.dict.yaml`
2. 四码定长规则：
   - 单字全码：`小鹤双拼(2码) + 鹤形辅助码(2码)`，保留主形码及上游合法容错形码。
   - 两字词（AB）：`sp(A) + sp(B)`（4 码）。
   - 三字词（ABC）：`sp(A)[0] + sp(B)[0] + sp(C)`（4 码）。
   - 四字及多字词（ABC…Z）：`sp(A)[0] + sp(B)[0] + sp(C)[0] + sp(Z)[0]`（4 码）。
3. 严格兼容 Babel `RimeDictLoader`：
   - 以 `---` 开头、`...` 结束的 YAML frontmatter（含 `name`、`version`、`sort`）。
   - 数据区每行为三列 TSV：`词条<TAB>四码<TAB>正整数权重`。
"""

from __future__ import annotations

import argparse
from datetime import date
from functools import lru_cache
from pathlib import Path
import time

# ---------------------------------------------------------------------------
# 1. 路径与小鹤双拼映射表
# ---------------------------------------------------------------------------

SCRIPT_DIR = Path(__file__).resolve().parent
XIAOHE_DIR = SCRIPT_DIR.parent
REPO_ROOT = XIAOHE_DIR.parents[1]

SRC_8105_PATH = REPO_ROOT / "babel" / "content" / "dictionaries" / "8105.dict.yaml"
SRC_BASE_PATH = REPO_ROOT / "babel" / "content" / "dictionaries" / "base.dict.yaml"
SRC_EXT_PATH = REPO_ROOT / "babel" / "content" / "dictionaries" / "ext.dict.yaml"
SHAPES_PATH = XIAOHE_DIR / "data" / "xiaohe_shapes.tsv"

OUT_8105_PATH = XIAOHE_DIR / "xiaohe_8105.dict.yaml"
OUT_BASE_PATH = XIAOHE_DIR / "xiaohe_base.dict.yaml"
OUT_EXT_PATH = XIAOHE_DIR / "xiaohe_ext.dict.yaml"

# 小鹤双拼：零声母音节（2 码）
XIAOHE_ZERO_INITIAL: dict[str, str] = {
    "a": "aa",
    "o": "oo",
    "e": "ee",
    "ai": "ai",
    "an": "an",
    "ao": "ao",
    "ei": "ei",
    "en": "en",
    "er": "er",
    "ou": "ou",
    "ang": "ah",
    "eng": "eg",
}

# 小鹤双拼：翘舌声母（其余 b/p/m/f/d/t/n/l/g/k/h/j/q/x/r/z/c/s/y/w 均取首字母）
XIAOHE_INITIALS: dict[str, str] = {
    "zh": "v",
    "ch": "i",
    "sh": "u",
}

# 小鹤双拼：韵母按键映射
XIAOHE_FINALS: dict[str, str] = {
    "a": "a",
    "o": "o",
    "uo": "o",
    "e": "e",
    "i": "i",
    "u": "u",
    "v": "v",
    "ui": "v",
    "iu": "q",
    "ei": "w",
    "uan": "r",
    "ue": "t",
    "ve": "t",
    "un": "y",
    "ie": "p",
    "ong": "s",
    "iong": "s",
    "ai": "d",
    "en": "f",
    "eng": "g",
    "ang": "h",
    "an": "j",
    "uai": "k",
    "ing": "k",
    "uang": "l",
    "iang": "l",
    "ou": "z",
    "ua": "x",
    "ia": "x",
    "ao": "c",
    "in": "b",
    "iao": "n",
    "ian": "m",
}


# ---------------------------------------------------------------------------
# 2. 核心编码函数
# ---------------------------------------------------------------------------

def normalize_pinyin_base(py: str) -> str:
    """规范化无调拼音（小写、去空白、ü->v）。"""
    return py.strip().lower().replace("ü", "v")


@lru_cache(maxsize=None)
def pinyin_to_xiaohe_sp(pinyin_base: str) -> str:
    """将无调汉语拼音单音节转换为 2 位小鹤双拼编码。"""
    py = normalize_pinyin_base(pinyin_base)
    if py in XIAOHE_ZERO_INITIAL:
        return XIAOHE_ZERO_INITIAL[py]

    for digraph, key in XIAOHE_INITIALS.items():
        if py.startswith(digraph):
            final = py[len(digraph):]
            if final not in XIAOHE_FINALS:
                raise ValueError(f"Unsupported final in syllable: {pinyin_base!r}")
            return key + XIAOHE_FINALS[final]

    if not py:
        raise ValueError("Empty syllable")
    init_key = py[0]
    final = py[1:]
    if final not in XIAOHE_FINALS:
        raise ValueError(f"Unsupported final in syllable: {pinyin_base!r}")
    return init_key + XIAOHE_FINALS[final]


def word_to_xiaohe_code(pinyin_bases: list[str]) -> str:
    """按官方小鹤音形词汇四码定长规则生成多字词编码（全双拼声韵组合）。"""
    sps = [pinyin_to_xiaohe_sp(p) for p in pinyin_bases]
    n = len(sps)
    if n == 2:
        return sps[0] + sps[1]
    if n == 3:
        return sps[0][0] + sps[1][0] + sps[2]
    if n >= 4:
        return sps[0][0] + sps[1][0] + sps[2][0] + sps[-1][0]
    raise ValueError(f"Word must have >= 2 syllables, got {n}")


# ---------------------------------------------------------------------------
# 3. 数据加载与 Rime 格式写出
# ---------------------------------------------------------------------------

def load_xiaohe_shapes(path: Path = SHAPES_PATH) -> dict[str, list[str]]:
    """加载单字 2 位鹤形码表（汉字 -> 鹤形码列表，按主码优先）。"""
    shapes: dict[str, list[str]] = {}
    with path.open("r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) != 2:
                continue
            ch, codes_str = parts
            codes = [c.strip() for c in codes_str.split(",") if len(c.strip()) == 2]
            if ch and codes:
                shapes[ch] = codes
    return shapes


def iter_rime_entries(dict_path: Path):
    """流式解析 Rime `.dict.yaml` 中的三列数据行 `(surface, pinyin_col, weight_int)`。"""
    in_data = False
    with dict_path.open("r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.rstrip("\r\n")
            if not in_data:
                if line.strip() == "...":
                    in_data = True
                continue
            stripped = line.strip()
            if not stripped or stripped.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) != 3:
                continue
            surface, py_col, weight_str = parts
            if not surface or not py_col:
                continue
            try:
                weight = int(float(weight_str))
            except ValueError:
                continue
            yield surface, py_col, weight


def write_rime_header(fh, name: str, version: str, description_lines: list[str]) -> None:
    """严格写入符合 Babel RimeDictLoader 规范的 Rime yaml 头（`---` 到 `...`）。"""
    fh.write("# Rime dictionary\n")
    fh.write("# encoding: utf-8\n")
    for desc in description_lines:
        fh.write(f"# {desc}\n")
    fh.write("---\n")
    fh.write(f"name: {name}\n")
    fh.write(f'version: "{version}"\n')
    fh.write("sort: by_weight\n")
    fh.write("...\n")


# ---------------------------------------------------------------------------
# 4. 码表构建任务
# ---------------------------------------------------------------------------

def build_xiaohe_8105(version: str, shapes: dict[str, list[str]]) -> tuple[int, int]:
    """构建单字四码码表 `xiaohe_8105.dict.yaml`，返回 `(写入行数, 覆盖独立汉字数)`。"""
    seen: set[tuple[str, str]] = set()
    written = 0
    covered_chars: set[str] = set()

    with OUT_8105_PATH.open("w", encoding="utf-8") as fh:
        write_rime_header(
            fh,
            name="xiaohe_8105",
            version=version,
            description_lines=[
                "《小鹤音形》（Flypy）简体常用单字四码码表（完整覆盖 8105.dict.yaml）",
                "编码规则：小鹤双拼(2码) + 鹤形辅助码(2码)，保留主形码及合法容错形码。",
                "双拼/词条权重源自 rime-ice (GPLv3)；鹤形码源自 boomker/rime-fast-xhup (LGPL-3.0)。",
            ],
        )

        for ch, py_col, weight in iter_rime_entries(SRC_8105_PATH):
            sp = pinyin_to_xiaohe_sp(py_col)
            sh_list = shapes.get(ch)
            if not sh_list:
                raise KeyError(f"Missing Xiaohe shape for 8105 char: {ch!r}")
            covered_chars.add(ch)
            for idx, sh in enumerate(sh_list):
                code4 = sp + sh
                key = (ch, code4)
                if key in seen:
                    continue
                seen.add(key)
                # 容错形码权重微降，确保主形码排在前面
                w = max(0, weight - idx)
                fh.write(f"{ch}\t{code4}\t{w}\n")
                written += 1

    return written, len(covered_chars)


def build_xiaohe_words(src_path: Path, out_path: Path, dict_name: str, desc: str, version: str) -> tuple[int, int]:
    """构建词汇四码码表（`base` / `ext`），返回 `(写入行数, 跳过行数)`。"""
    seen: set[tuple[str, str]] = set()
    written = 0
    skipped = 0

    with out_path.open("w", encoding="utf-8") as fh:
        write_rime_header(
            fh,
            name=dict_name,
            version=version,
            description_lines=[
                desc,
                "规则：2字词=AB全双拼；3字词=A首+B首+C双拼；4+字词=A首+B首+C首+末字首。",
            ],
        )

        for word, py_col, weight in iter_rime_entries(src_path):
            bases = py_col.split()
            if len(bases) < 2:
                skipped += 1
                continue
            code4 = word_to_xiaohe_code(bases)
            key = (word, code4)
            if key in seen:
                continue
            seen.add(key)
            fh.write(f"{word}\t{code4}\t{weight}\n")
            written += 1

    return written, skipped


def main() -> None:
    parser = argparse.ArgumentParser(description="构建《小鹤音形》简体 Rime 码表")
    parser.add_argument("--version", default=date.today().isoformat(), help="词库版本号")
    args = parser.parse_args()

    t0 = time.perf_counter()
    shapes = load_xiaohe_shapes()

    c8105_rows, c8105_chars = build_xiaohe_8105(args.version, shapes)
    base_rows, base_skip = build_xiaohe_words(
        SRC_BASE_PATH,
        OUT_BASE_PATH,
        "xiaohe_base",
        "《小鹤音形》简体基础词汇四码码表（完整覆盖 base.dict.yaml）",
        args.version,
    )
    ext_rows, ext_skip = build_xiaohe_words(
        SRC_EXT_PATH,
        OUT_EXT_PATH,
        "xiaohe_ext",
        "《小鹤音形》简体扩展多字词汇四码码表（完整覆盖 ext.dict.yaml）",
        args.version,
    )
    elapsed = time.perf_counter() - t0

    print(f"构建完成（耗时 {elapsed:.2f}s）：")
    print(f"  - 单字码表 {OUT_8105_PATH.name}: {c8105_rows} 条（覆盖 {c8105_chars} 个独立汉字）")
    print(f"  - 基础词表 {OUT_BASE_PATH.name}: {base_rows} 条（跳过 {base_skip}）")
    print(f"  - 扩展词表 {OUT_EXT_PATH.name}: {ext_rows} 条（跳过 {ext_skip}）")


if __name__ == "__main__":
    main()
