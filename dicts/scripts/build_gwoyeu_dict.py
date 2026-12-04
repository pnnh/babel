#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
《国语罗马字》简体中文 Rime 码表构建脚本（方案 A）

功能概览：
1. 实现《国语罗马字拼音法式》（1928 年官方规范）完整的汉语拼音带调转国语罗马字转换器，
   修复 pypinyin 内置 Style.GWOYEU 的若干已知偏差（如 yu2/ju2/ou3/wo4/you4/yong4/-in2/-ing2/ie3/uo3）。
2. 遵循用户确认的规则：
   - 轻声（5 声）：去掉前置圆点 `.`，统一输出无标调基本式（次浊声母 m/n/l/r 不加 h）。
   - 连读变调：按国语罗马字传统习惯还原「一 / 不 / 三声连读」的本调。
   - 儿化韵：仅对真正的儿化词应用标准 `-l` 合音规则（如 花儿->hual、这儿->jell、一点儿->i deal），
     非儿化“儿”尾词（如 孩儿、女儿、婴儿、胎儿、孤儿、少儿等）及人名地名保留独立音节 `erl`。
   - 格式：输出与 Babel `RimeDictLoader` 完全兼容的 Rime `.dict.yaml`（`---` / `...` + 三列 TSV），仅覆盖简体中文。
3. 生成三份码表：
   - dicts/gwoyeu_8105.dict.yaml：单字码表（基于 babel/content/dictionaries/8105.dict.yaml）
   - dicts/gwoyeu_base.dict.yaml：词汇码表（音节空格分隔，基于 babel/content/dictionaries/base.dict.yaml）
   - dicts/gwoyeu_base_joined.dict.yaml：连写形态码表（通过 DP 自动在歧义边界插入隔音符号 `'`，如 西安->shi'an）
"""

from __future__ import annotations

import argparse
from datetime import date
from functools import lru_cache
from pathlib import Path
import re
import time
from typing import Iterable

from pypinyin import Style, pinyin as pypinyin_phrase

# ---------------------------------------------------------------------------
# 1. 常量与路径定义
# ---------------------------------------------------------------------------

REPO_ROOT = Path(__file__).resolve().parents[2]
SRC_8105_PATH = REPO_ROOT / "babel" / "content" / "dictionaries" / "8105.dict.yaml"
SRC_BASE_PATH = REPO_ROOT / "babel" / "content" / "dictionaries" / "base.dict.yaml"
SRC_EXT_PATH = REPO_ROOT / "babel" / "content" / "dictionaries" / "ext.dict.yaml"

OUT_DIR = REPO_ROOT / "dicts"
OUT_8105_PATH = OUT_DIR / "gwoyeu_8105.dict.yaml"
OUT_BASE_PATH = OUT_DIR / "gwoyeu_base.dict.yaml"
OUT_EXT_PATH = OUT_DIR / "gwoyeu_ext.dict.yaml"
OUT_JOINED_PATH = OUT_DIR / "gwoyeu_base_joined.dict.yaml"

# 合法汉语拼音声母（按长度降序，用于切分音节）
PINYIN_INITIALS = (
    "zh", "ch", "sh",
    "b", "p", "m", "f",
    "d", "t", "n", "l",
    "g", "k", "h",
    "j", "q", "x",
    "r", "z", "c", "s",
    "y", "w",
)

# 声母映射到国语罗马字（GR）
INITIAL_TO_GR = {
    "zh": "j",
    "z": "tz",
    "c": "ts",
    "q": "ch",
    "x": "sh",
}

# 次浊声母：基本式表示第二声，第一声加 h
SONORANT_INITIALS = frozenset({"m", "n", "l", "r"})

# 空韵母（舌尖元音）声母集合
APICAL_INITIALS = frozenset({"zh", "ch", "sh", "r", "z", "c", "s"})

# 零声母 y-/w- 还原为 GR 底层韵母
ZERO_INITIAL_FINALS = {
    "yi": "i", "ya": "ia", "ye": "ie", "yao": "iau", "you": "iou",
    "yan": "ian", "yin": "in", "yang": "iang", "ying": "ing", "yong": "iong",
    "yu": "iu", "yue": "iue", "yuan": "iuan", "yun": "iun",
    "yo": "io",
    "wu": "u", "wa": "ua", "wo": "uo", "wai": "uai", "wei": "uei",
    "wan": "uan", "wen": "uen", "wang": "uang", "weng": "ueng",
}

# 常见简体中文汉字区间检查（排除标点、字母、数字等非纯汉字词条）
_HAN_RE = re.compile(r"^[\u3400-\u4dbf\u4e00-\u9fff\uf900-\ufaff]+$")

# ---------------------------------------------------------------------------
# 2. 非儿化“儿”尾词 vs 真儿化词判定表
# ---------------------------------------------------------------------------

# 明确的“实义非儿化”整词或词尾（“儿”表示儿童/孩子/人名/动物泛称中的独立音节 erl）
NON_ERHUA_EXACT = frozenset({
    "孩儿", "小儿", "女儿", "婴儿", "幼儿", "少儿", "胎儿", "孤儿", "宠儿",
    "骄儿", "弃儿", "男儿", "健儿", "妻儿", "爱儿", "育儿", "托儿", "产儿",
    "雏儿", "乳儿", "弱儿", "病儿", "残儿", "贫儿", "农儿", "渔儿", "船儿",
    "模特儿", "容祖儿", "婉儿", "灵儿", "安儿", "巧儿", "莲儿", "杏儿",
    "弄潮儿", "宁馨儿", "幸运儿", "新生儿", "早产儿", "足月儿", "混血儿",
    "独生儿", "遗腹儿", "双生儿", "连体儿", "试管儿", "弃婴",
})

# 明确表示“未成年人/患者/胎儿/人称/子女”的后缀，不进行儿化合音
NON_ERHUA_SUFFIXES = (
    "女儿", "男儿", "婴儿", "幼儿", "胎儿", "少儿", "孤儿", "患儿", "产儿",
    "宠儿", "骄儿", "弃儿", "健儿", "小儿", "育儿", "妻儿", "托儿", "生儿",
    "血儿", "龄儿", "体儿", "特儿", "潮儿", "馨儿", "运儿", "腹儿",
)

# 高频确定真儿化词尾（包含口语中几乎必儿化的高频两字后缀与指示代词/时间词/名词）
TRUE_ERHUA_SUFFIXES = (
    "这儿", "那儿", "哪儿", "今儿", "明儿", "昨儿",
    "点儿", "会儿", "块儿", "劲儿", "味儿", "事儿", "头儿", "伙儿",
    "门儿", "份儿", "半儿", "下儿", "趟儿", "阵儿", "回儿", "圈儿",
    "边儿", "面儿", "旁儿", "底儿", "顶儿", "尖儿", "盖儿", "把儿",
    "活儿", "干儿", "馅儿", "仁儿", "芽儿", "叶儿", "枝儿", "花儿",
    "果儿", "瓣儿", "粒儿", "滴儿", "片儿", "条儿", "根儿", "丝儿",
    "串儿", "堆儿", "拨儿", "个儿", "样儿", "法儿", "招儿", "谱儿",
    "道儿", "路儿", "弯儿", "岔儿", "空儿", "缝儿", "眼儿", "孔儿",
    "口儿", "嘴儿", "脸儿", "手儿", "脚儿", "腿儿", "腰儿", "背儿",
    "心儿", "胆儿", "气儿", "声儿", "影儿", "信儿", "名儿", "字儿",
    "词儿", "句儿", "曲儿", "歌儿", "画儿", "图儿", "音儿", "调儿",
    "桌儿", "椅儿", "凳儿", "床儿", "柜儿", "盒儿", "瓶儿", "罐儿",
    "碗儿", "盘儿", "勺儿", "筷儿", "刀儿", "针儿", "线儿", "绳儿",
    "带儿", "扣儿", "兜儿", "袋儿", "包儿", "帽儿", "鞋儿", "袜儿",
    "袖儿", "领儿", "裙儿", "裤儿", "盆儿", "窝儿", "摊儿", "院儿",
    "杆儿", "板儿", "桩儿", "块儿", "碴儿", "茬儿", "毛儿", "皮儿",
    "肚儿", "们儿", "意儿", "角儿", "地儿", "玩儿", "伴儿",
    "男孩儿", "女孩儿", "小孩儿", "老头儿", "玩意儿",
)

# 对独立成词但属于口语高频儿化的补充白名单（避免误伤 孩儿）
TRUE_ERHUA_EXACT = frozenset({
    "花儿", "玩儿", "这儿", "那儿", "哪儿", "今儿", "明儿", "昨儿",
    "一点儿", "有点儿", "半点儿", "一会儿", "不一会儿", "一块儿",
    "事儿", "门儿", "头儿", "劲儿", "味儿", "活儿", "字儿", "词儿",
    "画儿", "曲儿", "份儿", "块儿", "根儿", "边儿", "角儿", "伴儿",
    "小孩儿", "男孩儿", "女孩儿", "老头儿", "哥们儿", "大伙儿",
    "入伙儿", "得分儿", "人儿",
})


# ---------------------------------------------------------------------------
# 3. 汉语拼音 -> 国语罗马字核心转换函数
# ---------------------------------------------------------------------------

def normalize_pinyin_base(py: str) -> str:
    """将 rime-ice 风格的音节统一规范（如 ü -> v，去掉空白并转小写）。"""
    return py.strip().lower().replace("ü", "v")


def split_tone3(syllable_tone3: str) -> tuple[str, int]:
    """拆分带数字声调拼音，如 'hao3' -> ('hao', 3)；无数字视作 5（轻声）。"""
    s = normalize_pinyin_base(syllable_tone3)
    if s and s[-1].isdigit():
        tone = int(s[-1])
        base = s[:-1]
    else:
        tone = 5
        base = s
    if tone < 1 or tone > 5:
        tone = 5
    return base, tone


def _split_initial_final(base: str) -> tuple[str, str]:
    """将无调汉语拼音拆分为 (gr_initial, gr_basic_final)。

    返回值中：
    - gr_initial: 空字符串 "" 表示零声母，其余为 GR 声母
    - gr_basic_final: GR 第一式底层韵母（含 y 表示舌尖元音、el 表示 er）
    """
    if base in ("er", "r"):
        return "", "el"

    if base in ZERO_INITIAL_FINALS:
        return "", ZERO_INITIAL_FINALS[base]

    initial = ""
    rest = base
    for cand in PINYIN_INITIALS:
        if cand in ("y", "w"):
            continue
        if base.startswith(cand):
            initial = cand
            rest = base[len(cand):]
            break

    # 纯元音开头的零声母（如 a, ai, an, ang, ao, o, ou, e, ei, en, eng）
    if initial == "":
        return "", rest.replace("ao", "au")

    gr_init = INITIAL_TO_GR.get(initial, initial)

    # 舌尖元音：zh/ch/sh/r/z/c/s + i -> 韵母记为 y
    if initial in APICAL_INITIALS and rest == "i":
        return gr_init, "y"

    # 先还原标准拼写缩写（j/q/x 后的 un 为撮口呼 iun，不属于 uen，必须排除）
    if rest == "iu":
        rest = "iou"
    elif rest == "ui":
        rest = "uei"
    elif rest == "un" and initial not in ("j", "q", "x"):
        rest = "uen"
    elif initial in ("j", "q", "x"):
        if rest.startswith("u"):
            rest = "i" + rest  # ju -> iu, jue -> iue, juan -> iuan, jun -> iun
        elif rest.startswith("v"):
            rest = "iu" + rest[1:]
    elif initial in ("n", "l"):
        if rest.startswith("v"):
            rest = "iu" + rest[1:]  # nv -> iu, nve -> iue, lv -> iu, lve -> iue
        elif rest == "ue":
            rest = "iue"  # 兼容 nue/lue 写法

    rest = rest.replace("ao", "au")
    return gr_init, rest


def _apply_tone_to_gr(gr_init: str, gr_final: str, tone: int) -> str:
    """根据《国语罗马字拼音法式》将 (GR声母, GR基本韵母, 声调1-5) 转为 GR 拼写。"""
    # 特殊音节 er / el
    if gr_init == "" and gr_final == "el":
        return {1: "el", 2: "erl", 3: "eel", 4: "ell", 5: "el"}[tone]

    is_zero = (gr_init == "")
    is_sonorant = (gr_init in SONORANT_INITIALS)

    # 轻声（5 声）：按用户要求去掉 `.`，输出无标调基本式
    # 注意次浊声母 m/n/l/r 的无标调基本式不加 h（即 men/le/ma），其余声母与 1 声基本式一致
    if tone == 5:
        return gr_init + gr_final

    # 第一声（阴平）
    if tone == 1:
        if is_sonorant:
            return gr_init + "h" + gr_final
        return gr_init + gr_final

    # 第二声（阳平）
    if tone == 2:
        if is_sonorant:
            # 次浊声母第二声用基本式（不加 r，不改 y/w）
            return gr_init + gr_final
        if gr_final == "i":
            return gr_init + "yi"
        if gr_final == "u":
            return gr_init + "wu"
        if gr_final == "iu":
            return gr_init + "yu"
        if gr_final in ("in", "ing"):
            if is_zero:
                return "y" + gr_final  # yin, ying
            return gr_init + "y" + gr_final[1:]  # pyn, pyng, chyn, shyng
        if gr_final.startswith("i"):
            return gr_init + "y" + gr_final[1:]
        if gr_final.startswith("u"):
            return gr_init + "w" + gr_final[1:]
        # 开口呼 / 复合韵母 / 舌尖元音：鼻音尾前加 r，开尾/复合元音尾后加 r
        if gr_final.endswith("ng"):
            return gr_init + gr_final[:-2] + "rng"
        if gr_final.endswith("n"):
            return gr_init + gr_final[:-1] + "rn"
        return gr_init + gr_final + "r"

    # 第三声（上声）
    if tone == 3:
        if gr_final == "y":
            return gr_init + "yy"
        if gr_final == "i":
            return ("y" if is_zero else gr_init) + "ii"
        if gr_final == "u":
            return ("w" if is_zero else gr_init) + "uu"
        if gr_final == "iu":
            return ("y" if is_zero else gr_init) + "eu"
        if gr_final in ("in", "ing"):
            return ("y" if is_zero else gr_init) + "i" + gr_final  # yiin, yiing, biin, jiing
        if gr_final == "ie":
            return ("y" if is_zero else gr_init) + ("ee" if is_zero else "iee")
        if gr_final == "uo":
            return ("w" if is_zero else gr_init) + ("oo" if is_zero else "uoo")
        if gr_final.startswith("i"):
            return ("y" if is_zero else gr_init) + "e" + gr_final[1:]  # yeau, jeou, sheue, jeong
        if gr_final.startswith("u"):
            return ("w" if is_zero else gr_init) + "o" + gr_final[1:]  # woan, goei, shoai, joen
        # 无介音韵母：ai->ae, au->ao, ou->oou, 其余双写首元音
        if gr_final == "ai":
            return gr_init + "ae"
        if gr_final == "au":
            return gr_init + "ao"
        if gr_final == "ou":
            return gr_init + "oou"
        return gr_init + gr_final[0] + gr_final  # aa, oo, ee, eei, aan, een, aang, eeng, oong

    # 第四声（去声）
    if tone == 4:
        # 先按统一规则变韵尾
        if gr_final.endswith(("i", "u")) and gr_final not in ("i", "u", "iu"):
            # ai->ay, ei->ey, au->aw, ou->ow, iau->iaw, iou->iow, uai->uay, uei->uey
            if gr_final.endswith("i"):
                t4_final = gr_final[:-1] + "y"
            else:
                t4_final = gr_final[:-1] + "w"
        elif gr_final.endswith("ng"):
            t4_final = gr_final[:-2] + "nq"
        elif gr_final.endswith("n"):
            t4_final = gr_final + "n"
        else:
            # 单元音 / 复元音末尾加 h：a->ah, i->ih, u->uh, iu->iuh, ie->ieh, uo->uoh, iue->iueh, y->yh
            t4_final = gr_final + "h"

        if is_zero:
            if t4_final in ("ih", "inn", "inq"):
                return "y" + t4_final  # yih, yinn, yinq
            if t4_final.startswith("i"):
                return "y" + t4_final[1:]
            if t4_final == "uh":
                return "w" + t4_final  # wuh
            if t4_final.startswith("u"):
                return "w" + t4_final[1:]
        return gr_init + t4_final

    raise ValueError(f"Unsupported tone: {tone}")


@lru_cache(maxsize=None)
def pinyin_tone3_to_gwoyeu(syllable_tone3: str) -> str:
    """将带数字声调的汉语拼音单音节（如 'ma1', 'lv2', 'ou3'）转为标准国语罗马字。"""
    base, tone = split_tone3(syllable_tone3)
    gr_init, gr_final = _split_initial_final(base)
    return _apply_tone_to_gr(gr_init, gr_final, tone)


# ---------------------------------------------------------------------------
# 4. 儿化 `-l` 合音规则
# ---------------------------------------------------------------------------

@lru_cache(maxsize=None)
def apply_erhua_gwoyeu(prev_tone3: str) -> str:
    """按照赵元任《国语罗马字》儿化合音规则，将前字带调拼音与儿化 `-l` 合并为单个 GR 音节。"""
    base, tone = split_tone3(prev_tone3)
    gr_init, gr_final = _split_initial_final(base)

    # 1) 后鼻音 `-ng` 直接追加 -l（去声 -nq + l -> -nql）
    if gr_final.endswith("ng"):
        return _apply_tone_to_gr(gr_init, gr_final, tone) + "l"

    # 2) 舌尖元音 `y`（zhi/chi/shi/ri/zi/ci/si）儿化变为 -el/-erl/-eel/-ell
    if gr_final == "y":
        return _apply_erhua_from_final(gr_init, "e", tone)

    # 3) 高元音 `i`, `iu` 或鼻音韵母 `in`, `iun`：在 i / iu 后添 e 并加 -l
    if gr_final in ("i", "in"):
        return _apply_erhua_from_final(gr_init, "ie", tone)
    if gr_final in ("iu", "iun"):
        return _apply_erhua_from_final(gr_init, "iue", tone)

    # 4) 闭口/复韵母去韵尾 (-i, -n) 后加 -l（保留主元音与介音结构）
    if gr_final in ("ai", "an"):
        stem = "a"
    elif gr_final in ("ei", "en"):
        stem = "e"
    elif gr_final in ("iai", "ian"):
        stem = "ia"
    elif gr_final in ("uai", "uan"):
        stem = "ua"
    elif gr_final in ("uei", "uen"):
        stem = "ue"
    elif gr_final == "iuan":
        stem = "iua"
    else:
        stem = gr_final

    # 5) 含 `-u` 韵尾 (`au, ou, iau, iou`) 直接在四式末尾加 `-l`
    if stem in ("au", "ou", "iau", "iou"):
        return _apply_tone_to_gr(gr_init, stem, tone) + "l"

    # 6) 其余开尾音节 (`a, o, e, ia, io, ie, u, ua, uo, iue, ue, iua`)
    return _apply_erhua_from_final(gr_init, stem, tone)


def _apply_erhua_from_final(gr_init: str, stem: str, tone: int) -> str:
    """对去除 -i/-n 韵尾或补齐介音的词干 `stem` 施加四声变化并附加儿化 `-l / -ll`。"""
    # 先按开尾音节计算 1/2/3/5 式，再加上 -l；去声 4 式先算 4 式（末尾 -h 替换为 -ll）
    if tone == 4:
        t4 = _apply_tone_to_gr(gr_init, stem, 4)
        if t4.endswith("h"):
            return t4[:-1] + "ll"
        return t4 + "l"
    # 处理 `ue`（来自 uei/uen 脱尾，相当于 uo/ue 类介音韵母）
    if stem == "ue":
        if tone == 5:
            return gr_init + "ue" + "l"
        if tone == 1:
            return (gr_init + "h" if gr_init in SONORANT_INITIALS else gr_init) + "uel"
        if tone == 2:
            if gr_init in SONORANT_INITIALS:
                return gr_init + "uel"
            return gr_init + "wel"
        if tone == 3:
            return ("w" if gr_init == "" else gr_init) + "oel"
    if stem == "iua":
        if tone == 5:
            return gr_init + "iual"
        if tone == 1:
            return (gr_init + "h" if gr_init in SONORANT_INITIALS else gr_init) + "iual"
        if tone == 2:
            return gr_init + ("iual" if gr_init in SONORANT_INITIALS else "yual")
        if tone == 3:
            return ("y" if gr_init == "" else gr_init) + "eual"
    return _apply_tone_to_gr(gr_init, stem, tone) + "l"


def is_erhua_word(word: str, rime_syllables: list[str], py_tone3: list[str]) -> bool:
    """判断词尾带“儿”的词条是否应执行 `-l` 儿化合音。"""
    if len(word) < 2 or not word.endswith("儿"):
        return False
    if rime_syllables[-1] != "er":
        return False
    if word in NON_ERHUA_EXACT or word.endswith(NON_ERHUA_SUFFIXES):
        return False
    if word in TRUE_ERHUA_EXACT or word.endswith(TRUE_ERHUA_SUFFIXES):
        return True
    # 若 pypinyin 显式将其注为轻声 er5，则视为真儿化
    if py_tone3 and py_tone3[-1] == "er5":
        return True
    return False


# ---------------------------------------------------------------------------
# 5. 全量音节表生成与词典读取/消歧辅助
# ---------------------------------------------------------------------------

def build_valid_gr_syllables(base_syllables: Iterable[str]) -> set[str]:
    """根据语料出现的无调拼音集合，生成全量合法国语罗马字音节集合（含 1-5 声与儿化音节）。"""
    valid: set[str] = set()
    for base in base_syllables:
        b = normalize_pinyin_base(base)
        for t in (1, 2, 3, 4, 5):
            t3 = f"{b}{t}"
            valid.add(pinyin_tone3_to_gwoyeu(t3))
            if b not in ("er", "r"):
                valid.add(apply_erhua_gwoyeu(t3))
    return valid


def iter_rime_entries(dict_path: Path):
    """流式读取 Rime `.dict.yaml` 中的三列数据行 `(surface, pinyin_col, weight_int)`。"""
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


def restore_etymological_tone(ch: str, tone3: str) -> str:
    """将词条中因连读变调产生的『一 / 不』声调还原为国语罗马字传统的本调。"""
    if ch == "一" and tone3 in ("yi2", "yi4"):
        return "yi1"
    if ch == "不" and tone3 == "bu2":
        return "bu4"
    return tone3


def _resolve_char_tone3_candidates(ch: str, target_base: str, heteronyms_cache: dict[str, list[str]]) -> list[str]:
    """查询单字 `ch` 与无调拼音 `target_base` 匹配的所有带调拼音列表。"""
    target_norm = normalize_pinyin_base(target_base)
    if ch not in heteronyms_cache:
        raw_list = pypinyin_phrase(ch, style=Style.TONE3, heteronym=True, neutral_tone_with_five=True)[0]
        # 去重保序
        seen: set[str] = set()
        deduped: list[str] = []
        for item in raw_list:
            norm = normalize_pinyin_base(item)
            if norm not in seen:
                seen.add(norm)
                deduped.append(norm)
        heteronyms_cache[ch] = deduped

    matches = [t3 for t3 in heteronyms_cache[ch] if split_tone3(t3)[0] == target_norm]
    return matches


def resolve_word_tone3(
    word: str,
    rime_bases: list[str],
    heteronyms_cache: dict[str, list[str]],
) -> list[str] | None:
    """结合 pypinyin 语境注音与 rime-ice 无调拼音列，解析每个字的带调拼音（本调）。"""
    if len(word) != len(rime_bases):
        return None

    # 语境注音一次得到整词带调序列
    contextual = pypinyin_phrase(word, style=Style.TONE3, heteronym=False, neutral_tone_with_five=True)
    if len(contextual) != len(word):
        return None

    resolved: list[str] = []
    for ch, target_base, ctx_list in zip(word, rime_bases, contextual):
        target_norm = normalize_pinyin_base(target_base)
        ctx_t3 = restore_etymological_tone(ch, normalize_pinyin_base(ctx_list[0]))
        ctx_base, _ = split_tone3(ctx_t3)
        if ctx_base == target_norm:
            resolved.append(ctx_t3)
            continue

        # 若 pypinyin 语境注音与 rime-ice 无调基音不一致，回退从该字的多音读音里选第一个匹配项
        cands = _resolve_char_tone3_candidates(ch, target_norm, heteronyms_cache)
        if cands:
            resolved.append(restore_etymological_tone(ch, cands[0]))
        else:
            # 极少数生僻读音仅有无调形式，保守退回轻声基本式
            resolved.append(f"{target_norm}5")

    return resolved


# ---------------------------------------------------------------------------
# 6. 连写形态自动隔音消歧算法（基于动态规划）
# ---------------------------------------------------------------------------

def format_joined_with_apostrophe(
    syllables: list[str],
    valid_syllables: set[str],
    max_len: int,
) -> tuple[str, bool]:
    """将多音节国语罗马字转为连写形态；仅当音节边界存在跨界切分歧义时插入隔音符号 `'`。

    原理：设连写串为 G，真实音节边界为 b_1 < b_2 < ... < b_{k-1}。
    一个边界 b_m 需要隔音符号，当且仅当存在某个跨越 b_m 的合法音节 G[i:j]（i < b_m < j），
    且前缀 G[0:i] 与后缀 G[j:N] 均可被切分为合法音节序列（即存在至少一种真实跨界歧义切分）。
    单音节内部自身的再拆分（如 hao -> ha+o、nii -> ni+i）不跨越音节边界，不触发无谓隔音。
    返回 `(joined_str, used_apostrophe)`。
    """
    k = len(syllables)
    if k <= 1:
        return "".join(syllables), False

    joined = "".join(syllables)
    n = len(joined)

    # 前向/后向可达 DP：can_prefix[i] 表示 joined[:i] 可合法切分，can_suffix[j] 表示 joined[j:] 可合法切分
    can_prefix = [False] * (n + 1)
    can_prefix[0] = True
    for i in range(1, n + 1):
        start = 0 if i <= max_len else i - max_len
        for j in range(start, i):
            if can_prefix[j] and joined[j:i] in valid_syllables:
                can_prefix[i] = True
                break

    can_suffix = [False] * (n + 1)
    can_suffix[n] = True
    for i in range(n - 1, -1, -1):
        end_limit = n if i + max_len > n else i + max_len
        for j in range(i + 1, end_limit + 1):
            if can_suffix[j] and joined[i:j] in valid_syllables:
                can_suffix[i] = True
                break

    # 计算每个音节边界偏移点，判断是否被任何可达合法音节跨越
    parts: list[str] = []
    used_apos = False
    offset = 0
    for idx, syl in enumerate(syllables):
        parts.append(syl)
        offset += len(syl)
        if idx < k - 1:
            min_i = 0 if offset - max_len + 1 < 0 else offset - max_len + 1
            straddled = False
            for i in range(min_i, offset):
                if not can_prefix[i]:
                    continue
                max_j = n if i + max_len > n else i + max_len
                for j in range(offset + 1, max_j + 1):
                    if can_suffix[j] and joined[i:j] in valid_syllables:
                        straddled = True
                        break
                if straddled:
                    break
            if straddled:
                parts.append("'")
                used_apos = True

    return "".join(parts), used_apos


# ---------------------------------------------------------------------------
# 7. 主构建流程
# ---------------------------------------------------------------------------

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


def build_8105(version: str, heteronyms_cache: dict[str, list[str]]) -> tuple[int, set[str]]:
    """构建单字表 dicts/gwoyeu_8105.dict.yaml，并返回写入条目数及实际出现的 GR 单音节集合。"""
    seen_pairs: set[tuple[str, str]] = set()
    rows: list[tuple[str, str, int]] = []
    actual_gr_syllables: set[str] = set()

    for ch, py_col, weight in iter_rime_entries(SRC_8105_PATH):
        if len(ch) != 1 or not _HAN_RE.match(ch):
            continue
        base = normalize_pinyin_base(py_col)
        cands = _resolve_char_tone3_candidates(ch, base, heteronyms_cache)
        if not cands:
            cands = [f"{base}5"]
        # 去掉连读变调仅保留纯单字声调读音
        for idx, t3 in enumerate(cands):
            gr = pinyin_tone3_to_gwoyeu(t3)
            actual_gr_syllables.add(gr)
            key = (ch, gr)
            if key in seen_pairs:
                continue
            seen_pairs.add(key)
            # 若同一拼音对应多个声调（如 好 hǎo/hào），保持原权重或微弱递减保序
            w = max(1, weight - idx)
            rows.append((ch, gr, w))

    with OUT_8105_PATH.open("w", encoding="utf-8") as fh:
        write_rime_header(
            fh,
            name="gwoyeu_8105",
            version=version,
            description_lines=[
                "《国语罗马字》简体常用单字码表（基于 8105.dict.yaml）",
                "声调编码于拼写字母中；轻声采用基本式（无圆点 `.`）。",
            ],
        )
        for ch, gr, w in rows:
            fh.write(f"{ch}\t{gr}\t{w}\n")

    return len(rows), actual_gr_syllables


def _convert_phrase_table(
    src_path: Path,
    out_spaced_path: Path,
    dict_name: str,
    description_lines: list[str],
    version: str,
    actual_gr_syllables: set[str],
    heteronyms_cache: dict[str, list[str]],
) -> tuple[list[tuple[str, list[str], int]], dict[str, int]]:
    """通用词汇表转换器：执行本调/轻声/儿化规则并写出空格分隔版 Rime 码表。"""
    stats = {
        "total_words": 0,
        "erhua_merged": 0,
        "non_erhua_kept": 0,
    }
    spaced_entries: list[tuple[str, list[str], int]] = []
    seen_spaced: set[tuple[str, str]] = set()

    with out_spaced_path.open("w", encoding="utf-8") as fh_spaced:
        write_rime_header(
            fh_spaced,
            name=dict_name,
            version=version,
            description_lines=description_lines,
        )

        for word, py_col, weight in iter_rime_entries(src_path):
            if not _HAN_RE.match(word):
                continue
            rime_bases = [normalize_pinyin_base(b) for b in py_col.split()]
            if len(rime_bases) != len(word):
                continue

            tone3_list = resolve_word_tone3(word, rime_bases, heteronyms_cache)
            if not tone3_list:
                continue

            if is_erhua_word(word, rime_bases, tone3_list):
                gr_syllables = [pinyin_tone3_to_gwoyeu(t) for t in tone3_list[:-2]]
                gr_syllables.append(apply_erhua_gwoyeu(tone3_list[-2]))
                stats["erhua_merged"] += 1
            else:
                if word.endswith("儿") and len(word) >= 2 and rime_bases[-1] == "er":
                    stats["non_erhua_kept"] += 1
                gr_syllables = [pinyin_tone3_to_gwoyeu(t) for t in tone3_list]

            spaced_str = " ".join(gr_syllables)
            if (word, spaced_str) in seen_spaced:
                continue
            seen_spaced.add((word, spaced_str))
            fh_spaced.write(f"{word}\t{spaced_str}\t{weight}\n")

            actual_gr_syllables.update(gr_syllables)
            spaced_entries.append((word, gr_syllables, weight))
            stats["total_words"] += 1

    return spaced_entries, stats


def build_base_and_joined(version: str, gr_syllables_seed: set[str], heteronyms_cache: dict[str, list[str]]) -> dict[str, int]:
    """构建基础词汇空格分词表与连写自动隔音消歧表，返回统计信息。"""
    actual_gr_syllables: set[str] = set(gr_syllables_seed)
    spaced_entries, stats = _convert_phrase_table(
        SRC_BASE_PATH,
        OUT_BASE_PATH,
        "gwoyeu_base",
        [
            "《国语罗马字》简体常用词汇码表（音节空格分隔版，基于白霜 1.0.6 base.dict.yaml）",
            "规则：本调拼写；轻声去 `.` 用基本式；真儿化 `-l` 合音（非儿化词尾保留 erl）。",
        ],
        version,
        actual_gr_syllables,
        heteronyms_cache,
    )
    stats["apostrophe_words"] = 0

    # 基于真实出现的 GR 音节集执行跨界可达 DP 隔音消歧并写出连写版
    max_gr_len = max(len(s) for s in actual_gr_syllables)
    seen_joined: set[tuple[str, str]] = set()

    with OUT_JOINED_PATH.open("w", encoding="utf-8") as fh_joined:
        write_rime_header(
            fh_joined,
            name="gwoyeu_base_joined",
            version=version,
            description_lines=[
                "《国语罗马字》简体常用词汇码表（自动隔音消歧连写版，基于白霜 1.0.6 base.dict.yaml）",
                "规则：仅当连续拼写存在切分歧义时，在最小必要边界自动插入隔音符号 `'`（如 西安 -> shi'an）。",
            ],
        )

        for word, gr_syllables, weight in spaced_entries:
            joined_str, used_apos = format_joined_with_apostrophe(
                gr_syllables, actual_gr_syllables, max_gr_len
            )
            if used_apos:
                stats["apostrophe_words"] += 1
            if (word, joined_str) not in seen_joined:
                seen_joined.add((word, joined_str))
                fh_joined.write(f"{word}\t{joined_str}\t{weight}\n")

    stats["valid_gr_syllables"] = len(actual_gr_syllables)
    return stats


def build_ext(version: str, gr_syllables_seed: set[str], heteronyms_cache: dict[str, list[str]]) -> dict[str, int]:
    """构建扩展词汇空格分词表 gwoyeu_ext.dict.yaml，返回统计信息。"""
    actual_gr_syllables: set[str] = set(gr_syllables_seed)
    _, stats = _convert_phrase_table(
        SRC_EXT_PATH,
        OUT_EXT_PATH,
        "gwoyeu_ext",
        [
            "《国语罗马字》简体扩展词汇码表（音节空格分隔版，基于白霜 1.0.6 ext.dict.yaml）",
            "规则：本调拼写；轻声去 `.` 用基本式；真儿化 `-l` 合音（非儿化词尾保留 erl）。",
        ],
        version,
        actual_gr_syllables,
        heteronyms_cache,
    )
    return stats


def main() -> None:
    parser = argparse.ArgumentParser(description="构建《国语罗马字》简体 Rime 码表")
    parser.add_argument("--version", default=date.today().isoformat(), help="词库版本号")
    args = parser.parse_args()

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    t0 = time.perf_counter()
    heteronyms_cache: dict[str, list[str]] = {}

    count_8105, gr_seed = build_8105(args.version, heteronyms_cache)
    stats = build_base_and_joined(args.version, gr_seed, heteronyms_cache)
    ext_stats = build_ext(args.version, gr_seed, heteronyms_cache)
    elapsed = time.perf_counter() - t0

    print(f"构建完成（耗时 {elapsed:.2f}s）：")
    print(f"  - 单字码表 {OUT_8105_PATH.name}: {count_8105} 条")
    print(f"  - 词汇码表 {OUT_BASE_PATH.name}: {stats['total_words']} 条")
    print(f"  - 连写码表 {OUT_JOINED_PATH.name}: {stats['total_words']} 条（自动插入隔音符 `'` {stats['apostrophe_words']} 条）")
    print(f"  - 扩展码表 {OUT_EXT_PATH.name}: {ext_stats['total_words']} 条")
    print(f"  - 儿化处理：`-l` 合音 {stats['erhua_merged'] + ext_stats['erhua_merged']} 条，非儿化保留 `erl` {stats['non_erhua_kept'] + ext_stats['non_erhua_kept']} 条")
    print(f"  - 合法 GR 单音节总数：{stats['valid_gr_syllables']} 个")


if __name__ == "__main__":
    main()
