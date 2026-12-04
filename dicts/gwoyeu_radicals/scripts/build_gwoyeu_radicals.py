#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
《国语罗马字 + 康熙部首英文风格静音后缀》扩展码表构建脚本

核心特性：
1. 保持根目录 `dicts/gwoyeu_*.dict.yaml` 完整不变，在 `dicts/gwoyeu_radicals/` 输出扩展码表：
   - `gwoyeu_radicals_8105.dict.yaml`：单字扩展码表（100% 零重码）
   - `gwoyeu_radicals_base.dict.yaml`：词汇扩展码表（542,154 词，由带后缀单字空格拼接）
2. 编码规则：
   - 原生唯一保真：若某纯国语罗马字拼写在 `gwoyeu_8105` 中仅对应 1 个汉字，保留原生拼写，不加任何后缀。
   - 义符静音后缀：其余汉字附加 1–3 字母全辅音康熙部首后缀（禁用 a/e/i/o/u/y/w，首字母严格属于
     `{b, c, d, f, j, k, m, p, s, t, v, x, z}`，英文/拼音助记优先）。
   - 残余零重码消歧：对于同音同部首的残余重码组（约 14%），权重最高的领头字保持纯部首后缀，
     其余重码字追加 1 位末形/笔画消歧辅音（优先参考小鹤末形字母并映射为合法辅音），总后缀长度严格为 1–4 字母。
   - 严格兼容 Babel `RimeDictLoader`（`---` / `...` 头 + 三列 TSV）。
"""

from __future__ import annotations

import argparse
from collections import Counter, defaultdict
from datetime import date
from pathlib import Path
import time

# ---------------------------------------------------------------------------
# 1. 路径与全局常量
# ---------------------------------------------------------------------------

SCRIPT_DIR = Path(__file__).resolve().parent
RADICALS_DIR = SCRIPT_DIR.parent
DICTS_DIR = RADICALS_DIR.parent
REPO_ROOT = DICTS_DIR.parent

SRC_GR_8105_PATH = DICTS_DIR / "gwoyeu_8105.dict.yaml"
SRC_GR_BASE_PATH = DICTS_DIR / "gwoyeu_base.dict.yaml"
SRC_GR_EXT_PATH = DICTS_DIR / "gwoyeu_ext.dict.yaml"

RADICAL_MAP_PATH = RADICALS_DIR / "data" / "char_kangxi_radical.tsv"
SUFFIX_MAP_PATH = RADICALS_DIR / "data" / "kangxi_214_suffixes.tsv"
XIAOHE_SHAPES_PATH = DICTS_DIR / "xiaohe" / "data" / "xiaohe_shapes.tsv"

OUT_8105_PATH = RADICALS_DIR / "gwoyeu_radicals_8105.dict.yaml"
OUT_BASE_PATH = RADICALS_DIR / "gwoyeu_radicals_base.dict.yaml"
OUT_EXT_PATH = RADICALS_DIR / "gwoyeu_radicals_ext.dict.yaml"

VOWELS = frozenset("aeiouyw")
ALLOWED_FIRST_CONSONANTS = frozenset("bcdfjkmpstvxz")
ALLOWED_SUFFIX_CHARS = frozenset("bcdfghjklmnpqrstvxz")

# 元音键位（小鹤末形可能落在 a/e/i/o/u/y/w）映射到视觉顺眼的辅音消歧符
XIAOHE_LAST_TO_CONSONANT: dict[str, str] = {
    "a": "t",
    "e": "s",
    "i": "k",
    "o": "p",
    "u": "f",
    "w": "v",
    "y": "z",
}

# 消歧辅音回退优先序（优先常见英语词尾感辅音）
DISAMBIGUATION_FALLBACK_ORDER = (
    "t", "s", "k", "p", "d", "c", "n", "l", "r", "f",
    "m", "b", "h", "g", "v", "x", "z", "j", "q",
)


# ---------------------------------------------------------------------------
# 2. 数据加载辅助函数
# ---------------------------------------------------------------------------

def iter_rime_entries(dict_path: Path):
    """流式读取 Rime `.dict.yaml` 中的三列数据行 `(surface, code_col, weight_int)`。"""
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
                weight = int(float(weight_str))
            except ValueError:
                continue
            yield surface, code_col, weight


def load_char_radicals(path: Path = RADICAL_MAP_PATH) -> dict[str, int]:
    """读取汉字 -> 康熙部首编号 (1..214)。"""
    res: dict[str, int] = {}
    with path.open("r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) >= 2:
                res[parts[0]] = int(parts[1])
    return res


def load_radical_suffixes(path: Path = SUFFIX_MAP_PATH) -> dict[int, tuple[str, str, str]]:
    """读取部首编号 -> (部首字形, 助记说明, 辅音后缀)。"""
    res: dict[int, tuple[str, str, str]] = {}
    with path.open("r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) == 4:
                rad_id, glyph, note, suf = parts
                res[int(rad_id)] = (glyph, note, suf)
    return res


def load_xiaohe_last_letters(path: Path = XIAOHE_SHAPES_PATH) -> dict[str, str]:
    """读取汉字 -> 小鹤主形码第 2 位（末部件/末笔画代号，作为消歧首选字母）。"""
    res: dict[str, str] = {}
    if not path.exists():
        return res
    with path.open("r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) == 2 and parts[1]:
                first_shape = parts[1].split(",", 1)[0].strip()
                if len(first_shape) == 2:
                    ch2 = first_shape[1]
                    res[parts[0]] = XIAOHE_LAST_TO_CONSONANT.get(ch2, ch2)
    return res


def write_rime_header(fh, name: str, version: str, description_lines: list[str]) -> None:
    """严格写入符合 Babel `RimeDictLoader` 规范的 Rime yaml 头（`---` 到 `...`）。"""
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
# 3. 消歧编码分配器
# ---------------------------------------------------------------------------

def _pick_disambig_consonant(
    base_code: str,
    preferred_char: str | None,
    used_codes: dict[str, str],
) -> str:
    """为同音同部首重码字挑选 1 位不碰撞且尽量不连续重复尾字母的辅音。"""
    candidates: list[str] = []
    if preferred_char and preferred_char in ALLOWED_SUFFIX_CHARS:
        candidates.append(preferred_char)
    for c in DISAMBIGUATION_FALLBACK_ORDER:
        if c not in candidates:
            candidates.append(c)

    # 先尝试不与 base_code 末字母相同、以保持更佳英语感拼写的候选
    last_ch = base_code[-1]
    for pass_no in (0, 1):
        for c in candidates:
            if pass_no == 0 and c == last_ch:
                continue
            cand = base_code + c
            if cand not in used_codes:
                return c

    raise RuntimeError(f"Exhausted 19 disambiguation consonants for {base_code!r}")


def build_single_char_table(
    version: str,
    char_radicals: dict[str, int],
    rad_suffixes: dict[int, tuple[str, str, str]],
    xiaohe_last: dict[str, str],
) -> tuple[dict[tuple[str, str], str], dict[str, str], dict[str, str], dict[str, int]]:
    """构建 `gwoyeu_radicals_8105.dict.yaml` 并返回映射与统计信息。"""
    rows_8105 = list(iter_rime_entries(SRC_GR_8105_PATH))
    gr_chars: dict[str, set[str]] = defaultdict(set)
    for ch, gr, _ in rows_8105:
        gr_chars[gr].add(ch)

    used_codes: dict[str, str] = {}  # ext_code -> ch（保证全局严格 1-to-1 无重码）
    pair_to_code: dict[tuple[str, str], str] = {}
    pair_to_suffix: dict[tuple[str, str], str] = {}

    stats = {
        "total_entries": len(rows_8105),
        "native_unique": 0,
        "radical_only": 0,
        "radical_plus_disambig": 0,
    }

    # Pass 0：纯国语罗马字已经唯一对应单个汉字 -> 免加后缀
    ambiguous_buckets: dict[tuple[str, int], list[tuple[str, int]]] = defaultdict(list)
    for ch, gr, weight in rows_8105:
        if len(gr_chars[gr]) == 1:
            used_codes[gr] = ch
            pair_to_code[(ch, gr)] = gr
            pair_to_suffix[(ch, gr)] = ""
            stats["native_unique"] += 1
        else:
            rad_id = char_radicals[ch]
            ambiguous_buckets[(gr, rad_id)].append((ch, weight))

    # Pass 1：每个 (gr, rad_id) 桶中权重最高者保留简洁的 `gr + rad_suffix`
    remaining_for_pass2: list[tuple[str, int, str, int, str]] = []
    for (gr, rad_id), items in sorted(ambiguous_buckets.items()):
        # 按权重降序，同权重按 Unicode 序确定性排序
        items_sorted = sorted(items, key=lambda x: (-x[1], ord(x[0])))
        rad_suf = rad_suffixes[rad_id][2]

        leader_ch, _ = items_sorted[0]
        leader_code = gr + rad_suf
        if leader_code in used_codes and used_codes[leader_code] != leader_ch:
            # 理论极罕见碰撞防御：若意外被占则入 Pass 2
            for ch, wt in items_sorted:
                remaining_for_pass2.append((gr, rad_id, rad_suf, wt, ch))
            continue

        used_codes[leader_code] = leader_ch
        pair_to_code[(leader_ch, gr)] = leader_code
        pair_to_suffix[(leader_ch, gr)] = rad_suf
        stats["radical_only"] += 1

        for ch, wt in items_sorted[1:]:
            remaining_for_pass2.append((gr, rad_id, rad_suf, wt, ch))

    # Pass 2：组内其余重码字追加 1 位消歧辅音（保证全局无重码且总后缀 <= 4 字母）
    remaining_for_pass2.sort(key=lambda x: (x[0], x[1], -x[3], ord(x[4])))
    for gr, _rad_id, rad_suf, _wt, ch in remaining_for_pass2:
        base_code = gr + rad_suf
        d_char = _pick_disambig_consonant(base_code, xiaohe_last.get(ch), used_codes)
        full_code = base_code + d_char
        full_suf = rad_suf + d_char
        used_codes[full_code] = ch
        pair_to_code[(ch, gr)] = full_code
        pair_to_suffix[(ch, gr)] = full_suf
        stats["radical_plus_disambig"] += 1

    # 按源表原有顺序输出，保持权重排序体验一致
    with OUT_8105_PATH.open("w", encoding="utf-8") as fh:
        write_rime_header(
            fh,
            name="gwoyeu_radicals_8105",
            version=version,
            description_lines=[
                "《国语罗马字 + 康熙部首静音后缀》简体常用单字零重码码表（基于 gwoyeu_8105.dict.yaml）",
                "规则：原生无重码单字保留纯国罗拼写；其余单字附加 1-3 字母康熙部首助记辅音后缀；",
                "同音同部首残余重码字额外追加 1 位末形/笔画消歧辅音，实现单字 100% 零重码。",
            ],
        )
        for ch, gr, weight in rows_8105:
            ext_code = pair_to_code[(ch, gr)]
            fh.write(f"{ch}\t{ext_code}\t{weight}\n")

    return pair_to_code, pair_to_suffix, used_codes, stats


def build_words_table(
    version: str,
    src_path: Path,
    out_path: Path,
    dict_name: str,
    description_lines: list[str],
    pair_to_code: dict[tuple[str, str], str],
    pair_to_suffix: dict[tuple[str, str], str],
    used_codes: dict[str, str],
    char_radicals: dict[str, int],
    rad_suffixes: dict[int, tuple[str, str, str]],
    xiaohe_last: dict[str, str],
) -> dict[str, int]:
    """基于国罗词汇表构建零重码/部首后缀扩展词汇码表，并统计消重码改善情况。"""
    # 记录单个汉字曾分配过的后缀（用于儿化末音节或轻声回退时复用一致部首后缀）
    char_default_suffix: dict[str, str] = {}
    for (ch, _gr), suf in pair_to_suffix.items():
        if suf and ch not in char_default_suffix:
            char_default_suffix[ch] = suf

    def resolve_fallback_char_code(ch: str, gr_syl: str) -> tuple[str, str]:
        """处理词条中少量未在 gwoyeu_8105 出现的 `(汉字, 音节)` 读音（如轻声或生僻字）。"""
        key = (ch, gr_syl)
        if key in pair_to_code:
            return pair_to_code[key], pair_to_suffix[key]

        rad_id = char_radicals.get(ch)
        if rad_id is None:
            raise KeyError(f"Missing Kangxi radical for fallback char {ch!r} ({gr_syl})")
        rad_suf = rad_suffixes[rad_id][2]
        cand = gr_syl + rad_suf
        if cand in used_codes and used_codes[cand] != ch:
            d_char = _pick_disambig_consonant(cand, xiaohe_last.get(ch), used_codes)
            cand = cand + d_char
            suf = rad_suf + d_char
        else:
            suf = rad_suf

        used_codes[cand] = ch
        pair_to_code[key] = cand
        pair_to_suffix[key] = suf
        char_default_suffix.setdefault(ch, suf)
        return cand, suf

    code_counts_before: Counter[str] = Counter()
    code_counts_after: Counter[str] = Counter()
    stats = {
        "total_words": 0,
        "fallback_char_pairs": 0,
        "erhua_words": 0,
    }

    before_fallback = len(pair_to_code)
    seen_rows: set[tuple[str, str]] = set()

    with out_path.open("w", encoding="utf-8") as fh:
        write_rime_header(
            fh,
            name=dict_name,
            version=version,
            description_lines=description_lines,
        )

        for word, gr_col, weight in iter_rime_entries(src_path):
            gr_syls = gr_col.split()
            code_counts_before[gr_col] += 1

            if len(word) == len(gr_syls):
                ext_syls = [resolve_fallback_char_code(ch, sy)[0] for ch, sy in zip(word, gr_syls)]
            elif word.endswith("儿") and len(gr_syls) == len(word) - 1:
                # 儿化合音词（如 花儿=hual）：前字正常扩展，末位儿化音节附加倒数第 2 字的部首后缀
                stats["erhua_words"] += 1
                ext_syls = [resolve_fallback_char_code(ch, sy)[0] for ch, sy in zip(word[:-2], gr_syls[:-1])]
                stem_ch = word[-2]
                stem_rad_suf = char_default_suffix.get(stem_ch)
                if not stem_rad_suf:
                    rad_id = char_radicals[stem_ch]
                    stem_rad_suf = rad_suffixes[rad_id][2]
                ext_syls.append(gr_syls[-1] + stem_rad_suf)
            else:
                raise ValueError(f"Unexpected syllable mismatch in {src_path.name}: {word!r} -> {gr_col!r}")

            ext_col = " ".join(ext_syls)
            if (word, ext_col) in seen_rows:
                continue
            seen_rows.add((word, ext_col))
            fh.write(f"{word}\t{ext_col}\t{weight}\n")
            code_counts_after[ext_col] += 1
            stats["total_words"] += 1

    stats["fallback_char_pairs"] = len(pair_to_code) - before_fallback
    stats["before_unique_codes"] = len(code_counts_before)
    stats["before_zero_collision_words"] = sum(1 for c in code_counts_before.values() if c == 1)
    stats["after_unique_codes"] = len(code_counts_after)
    stats["after_zero_collision_words"] = sum(1 for c in code_counts_after.values() if c == 1)
    return stats


def main() -> None:
    parser = argparse.ArgumentParser(description="构建《国语罗马字 + 康熙部首静音后缀》简体 Rime 码表")
    parser.add_argument("--version", default=date.today().isoformat(), help="词库版本号")
    args = parser.parse_args()

    t0 = time.perf_counter()
    char_radicals = load_char_radicals()
    rad_suffixes = load_radical_suffixes()
    xiaohe_last = load_xiaohe_last_letters()

    pair_to_code, pair_to_suffix, used_codes, s8105 = build_single_char_table(
        args.version, char_radicals, rad_suffixes, xiaohe_last
    )
    sbase = build_words_table(
        args.version,
        SRC_GR_BASE_PATH,
        OUT_BASE_PATH,
        "gwoyeu_radicals_base",
        [
            "《国语罗马字 + 康熙部首静音后缀》简体基础词汇码表（基于 gwoyeu_base.dict.yaml）",
            "规则：由带部首/消歧后缀的扩展单字以空格拼接；儿化合音词末音节沿用实义前字的部首后缀。",
        ],
        pair_to_code,
        pair_to_suffix,
        used_codes,
        char_radicals,
        rad_suffixes,
        xiaohe_last,
    )
    sext = build_words_table(
        args.version,
        SRC_GR_EXT_PATH,
        OUT_EXT_PATH,
        "gwoyeu_radicals_ext",
        [
            "《国语罗马字 + 康熙部首静音后缀》简体扩展词汇码表（基于 gwoyeu_ext.dict.yaml）",
            "规则：由带部首/消歧后缀的扩展单字以空格拼接；儿化合音词末音节沿用实义前字的部首后缀。",
        ],
        pair_to_code,
        pair_to_suffix,
        used_codes,
        char_radicals,
        rad_suffixes,
        xiaohe_last,
    )
    elapsed = time.perf_counter() - t0

    print(f"构建完成（耗时 {elapsed:.2f}s）：")
    print(
        f"  - 单字码表 {OUT_8105_PATH.name}: {s8105['total_entries']} 条"
        f"（原生无后缀 {s8105['native_unique']} + 仅部首后缀 {s8105['radical_only']} + 部首+1位消歧 {s8105['radical_plus_disambig']}）"
    )
    print(f"  - 基础词汇 {OUT_BASE_PATH.name}: {sbase['total_words']} 条（含儿化 {sbase['erhua_words']} 条，补充词汇读音 {sbase['fallback_char_pairs']} 项）")
    print(
        f"    零重码：{sbase['before_zero_collision_words']}/{sbase['total_words']}"
        f" ({sbase['before_zero_collision_words']*100/sbase['total_words']:.2f}%) -> "
        f"{sbase['after_zero_collision_words']}/{sbase['total_words']}"
        f" ({sbase['after_zero_collision_words']*100/sbase['total_words']:.2f}%)"
    )
    print(f"  - 扩展词汇 {OUT_EXT_PATH.name}: {sext['total_words']} 条（含儿化 {sext['erhua_words']} 条，补充词汇读音 {sext['fallback_char_pairs']} 项）")
    print(
        f"    零重码：{sext['before_zero_collision_words']}/{sext['total_words']}"
        f" ({sext['before_zero_collision_words']*100/sext['total_words']:.2f}%) -> "
        f"{sext['after_zero_collision_words']}/{sext['total_words']}"
        f" ({sext['after_zero_collision_words']*100/sext['total_words']:.2f}%)"
    )


if __name__ == "__main__":
    main()
