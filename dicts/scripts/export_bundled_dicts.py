#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
随包精简词库与多方案资产导出脚本（018-multi-scheme-compact-dict）：

1. 从全量白霜拼音 1.0.6（`temp/rime-frost-1.0.6/cn_dicts/`，幂等输入源）导出：
   - `babel/content/dictionaries/8105.dict.yaml`（全量简体 8105 单字表）
   - `babel/content/dictionaries/base.dict.yaml` 与 `ext.dict.yaml`
     （将全量 `base + ext` 合并、跳过缺空格畸形行、按 `(word, py)` 去重后按统一
     7 亿语料权重排序取前 100,000 词，分别回写至对应两表以维持平滑升级覆盖）
2. 从已同步白霜 1.0.6 的 `dicts/` 衍生目录导出至 `babel/content/dictionaries/schemes/`：
   - `xiaohe_shapes.tsv`（仅提取白霜 8105 独立汉字的 2 位鹤形码，约 65 KB）
   - `gwoyeu_radicals_8105.dict.yaml`（国罗+康熙部首 8105 零重码单字表，9,474 条）
   - `gwoyeu_radicals_top30k.dict.yaml`（国罗+康熙部首 `base + ext` 按统一权重降序取 Top 30,000 词）
"""

from __future__ import annotations

import argparse
from datetime import date
from pathlib import Path
import shutil


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_FROST_DIR = REPO_ROOT / "temp" / "rime-frost-1.0.6" / "cn_dicts"
DEFAULT_OUTPUT_DIR = REPO_ROOT / "babel" / "content" / "dictionaries"
DICTS_DIR = REPO_ROOT / "dicts"

XIAOHE_SHAPES_SRC = DICTS_DIR / "xiaohe" / "data" / "xiaohe_shapes.tsv"
GR_8105_SRC = DICTS_DIR / "gwoyeu_radicals" / "gwoyeu_radicals_8105.dict.yaml"
GR_BASE_SRC = DICTS_DIR / "gwoyeu_radicals" / "gwoyeu_radicals_base.dict.yaml"
GR_EXT_SRC = DICTS_DIR / "gwoyeu_radicals" / "gwoyeu_radicals_ext.dict.yaml"


def iter_rime_entries(dict_path: Path):
    """流式读取 Rime `.dict.yaml` 三列数据行 `(surface, code_col, weight_float, weight_raw)`。"""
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
            surface, code_col, weight_str = parts
            if not surface or not code_col:
                continue
            try:
                weight_val = float(weight_str)
            except ValueError:
                continue
            yield surface, " ".join(code_col.split()), weight_val, weight_str.strip()


def write_rime_dict(path: Path, name: str, version: str, comments: list[str], rows: list[tuple[str, str, str]]) -> None:
    """写出严格兼容 `RimeDictLoader` 的 YAML 头与三列 TSV 数据行。"""
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as fh:
        fh.write("# Rime dictionary\n")
        fh.write("# encoding: utf-8\n")
        for c in comments:
            fh.write(f"# {c}\n")
        fh.write("---\n")
        fh.write(f"name: {name}\n")
        fh.write(f'version: "{version}"\n')
        fh.write("sort: by_weight\n")
        fh.write("...\n")
        for surface, code_col, weight_str in rows:
            fh.write(f"{surface}\t{code_col}\t{weight_str}\n")


def export_compact_pinyin(frost_dir: Path, out_dir: Path, top_words: int, version: str) -> tuple[int, int, int]:
    """拷贝 8105 全量单字表，并将 base + ext 按统一语料权重合并去重截取 Top N 词。"""
    src_8105 = frost_dir / "8105.dict.yaml"
    src_base = frost_dir / "base.dict.yaml"
    src_ext = frost_dir / "ext.dict.yaml"
    for p in (src_8105, src_base, src_ext):
        if not p.is_file():
            raise FileNotFoundError(f"未找到全量白霜词库源文件：{p}")

    out_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src_8105, out_dir / "8105.dict.yaml")
    count_8105 = sum(1 for _ in iter_rime_entries(src_8105))

    # 合并 base 与 ext，先跳过上游音节数不匹配条目，再按 (surface, code_col) 去重保留最高权重
    best_by_key: dict[tuple[str, str], tuple[str, str, float, str, str, int]] = {}
    order_seq = 0
    for source_tag, src_path in (("base", src_base), ("ext", src_ext)):
        for surface, code_col, weight_val, weight_str in iter_rime_entries(src_path):
            if len(surface) != len(code_col.split()):
                continue
            key = (surface, code_col)
            prev = best_by_key.get(key)
            if prev is None or weight_val > prev[2]:
                best_by_key[key] = (surface, code_col, weight_val, weight_str, source_tag, order_seq)
            order_seq += 1

    ranked = sorted(best_by_key.values(), key=lambda item: (-item[2], item[5]))
    selected = ranked[:top_words]

    base_rows = [(s, c, ws) for (s, c, _w, ws, tag, _seq) in selected if tag == "base"]
    ext_rows = [(s, c, ws) for (s, c, _w, ws, tag, _seq) in selected if tag == "ext"]

    write_rime_dict(
        out_dir / "base.dict.yaml",
        name="base",
        version=version,
        comments=[
            f"源自 gaboolic/rime-frost（1.0.6，GPLv3）base + ext 按统一 7 亿语料权重排序取 Top {top_words} 中的基础词部分",
            "按原格式保留三列 TSV（词条\\t带空格拼音\\t语料权重），完整原始码表保留于原仓库。",
        ],
        rows=base_rows,
    )
    write_rime_dict(
        out_dir / "ext.dict.yaml",
        name="ext",
        version=version,
        comments=[
            f"源自 gaboolic/rime-frost（1.0.6，GPLv3）base + ext 按统一 7 亿语料权重排序取 Top {top_words} 中的扩展词部分",
            "保留原始 7 亿语料权重梯度，随包与 base.dict.yaml 合计恰好构成 Top 100,000 高频词汇。",
        ],
        rows=ext_rows,
    )
    return count_8105, len(base_rows), len(ext_rows)


def export_xiaohe_8105_shapes(frost_dir: Path, schemes_dir: Path) -> int:
    """仅提取覆盖白霜 8105 全量单字的 2 位鹤形编码至 schemes/xiaohe_shapes.tsv。"""
    frost_chars = {surface for surface, _c, _w, _ws in iter_rime_entries(frost_dir / "8105.dict.yaml")}
    kept_lines: list[str] = []
    covered: set[str] = set()
    with XIAOHE_SHAPES_SRC.open("r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) != 2:
                continue
            ch, shapes = parts
            if ch in frost_chars:
                kept_lines.append(f"{ch}\t{shapes}")
                covered.add(ch)

    missing = frost_chars - covered
    if missing:
        raise RuntimeError(f"xiaohe_shapes.tsv 缺少白霜 8105 单字：{sorted(missing)[:10]}")

    schemes_dir.mkdir(parents=True, exist_ok=True)
    out_path = schemes_dir / "xiaohe_shapes.tsv"
    with out_path.open("w", encoding="utf-8") as fh:
        fh.write("# 小鹤音形简体 8105 单字 2 位鹤形辅助码（字<TAB>主形[ 容错形]）\n")
        fh.write("# 数据来源：boomker/rime-fast-xhup (LGPL-3.0) 经白霜 8105 字表子集筛选。\n")
        for ln in kept_lines:
            fh.write(ln + "\n")
    return len(kept_lines)


def export_gwoyeu_radicals_subset(schemes_dir: Path, top_words: int, version: str) -> tuple[int, int]:
    """拷贝国罗+部首 8105 单字全表并导出白霜统一权重 Top N 高频词汇表。"""
    for p in (GR_8105_SRC, GR_BASE_SRC, GR_EXT_SRC):
        if not p.is_file():
            raise FileNotFoundError(f"未找到国罗+部首源文件：{p}（请先同步 dicts/）")

    schemes_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(GR_8105_SRC, schemes_dir / "gwoyeu_radicals_8105.dict.yaml")
    count_8105 = sum(1 for _ in iter_rime_entries(GR_8105_SRC))

    best_by_key: dict[tuple[str, str], tuple[str, str, float, str, int]] = {}
    order_seq = 0
    for src_path in (GR_BASE_SRC, GR_EXT_SRC):
        for surface, code_col, weight_val, weight_str in iter_rime_entries(src_path):
            key = (surface, code_col)
            prev = best_by_key.get(key)
            if prev is None or weight_val > prev[2]:
                best_by_key[key] = (surface, code_col, weight_val, weight_str, order_seq)
            order_seq += 1

    ranked = sorted(best_by_key.values(), key=lambda item: (-item[2], item[4]))
    top_rows = [(s, c, ws) for (s, c, _w, ws, _seq) in ranked[:top_words]]

    write_rime_dict(
        schemes_dir / "gwoyeu_radicals_top30k.dict.yaml",
        name="gwoyeu_radicals_top30k",
        version=version,
        comments=[
            f"源自 dicts/gwoyeu_radicals/ 按白霜 1.0.6 统一 7 亿语料权重取前 {top_words} 高频词汇",
            "100% 零重码国语罗马字+康熙部首后缀扩展编码，随包与 8105 单字表置于 schemes/ 隔离目录。",
        ],
        rows=top_rows,
    )
    return count_8105, len(top_rows)


def main() -> None:
    parser = argparse.ArgumentParser(description="导出 018 特性随包精简词库与多方案资产")
    parser.add_argument("--frost-dir", type=Path, default=DEFAULT_FROST_DIR, help="全量白霜 cn_dicts 源目录")
    parser.add_argument("--output-dir", type=Path, default=DEFAULT_OUTPUT_DIR, help="随包词库输出根目录")
    parser.add_argument("--top-words", type=int, default=100000, help="全拼随包词汇上限（默认 100000）")
    parser.add_argument("--gr-top-words", type=int, default=30000, help="国罗+部首随包词汇上限（默认 30000）")
    parser.add_argument("--version", default=f"1.0.6-compact-{date.today().isoformat()}", help="输出版本号")
    args = parser.parse_args()

    c8105, cbase, cext = export_compact_pinyin(args.frost_dir, args.output_dir, args.top_words, args.version)
    schemes_dir = args.output_dir / "schemes"
    cxiaohe = export_xiaohe_8105_shapes(args.frost_dir, schemes_dir)
    cgr8105, cgrwords = export_gwoyeu_radicals_subset(schemes_dir, args.gr_top_words, args.version)

    print("随包精简词库导出完成：")
    print(f"  - 全拼 8105.dict.yaml: {c8105} 条")
    print(f"  - 全拼 base.dict.yaml + ext.dict.yaml: {cbase} + {cext} = {cbase + cext} 词")
    print(f"  - schemes/xiaohe_shapes.tsv: {cxiaohe} 字")
    print(f"  - schemes/gwoyeu_radicals_8105.dict.yaml: {cgr8105} 条")
    print(f"  - schemes/gwoyeu_radicals_top30k.dict.yaml: {cgrwords} 条")


if __name__ == "__main__":
    main()
