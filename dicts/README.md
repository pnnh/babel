# 《国语罗马字》简体中文 Rime 码表

本目录包含基于《国语罗马字拼音法式》（1928 年官方规范）生成的简体中文 Rime `.dict.yaml` 码表及可复现构建脚本。所有 `.dict.yaml` 文件均采用 `---` / `...` 头与三列 TSV 格式（`词条<TAB>国语罗马字<TAB>权重`），与 Babel 现有 `RimeDictLoader` 完全兼容。

## 产物清单

| 文件 | 条目数 | 用途 |
| :--- | :--- | :--- |
| `gwoyeu_8105.dict.yaml` | 9,474 | 简体常用单字码表（源自白霜 `1.0.6` `8105.dict.yaml`，保留多音字与不同声调读音） |
| `gwoyeu_base.dict.yaml` | 365,752 | 简体基础词汇码表（**音节空格分隔**，源自白霜 `1.0.6` `base.dict.yaml`） |
| `gwoyeu_base_joined.dict.yaml` | 365,752 | 简体基础词汇码表（**自动隔音消歧连写版**，33,192 条存在跨界歧义的词自动插入 `'`） |
| `gwoyeu_ext.dict.yaml` | 235,580 | 简体扩展词汇码表（**音节空格分隔**，源自白霜 `1.0.6` `ext.dict.yaml`） |
| `scripts/build_gwoyeu_dict.py` | — | 国语罗马字转换与码表构建脚本 |
| `scripts/test_gwoyeu_dict.py` | — | 规则全量交叉校验与产物完整性单元测试 |

> 说明：随应用附带的现有拼音与英文词库仍保留于 `babel/content/dictionaries/`，未作任何迁移或修改。

## 拼写与特殊规则说明

1. **严格遵循 1928《国语罗马字拼音法式》**：
   - 次浊声母 `m/n/l/r`：基本式表二声（`ma` 麻），一声声母后加 `h`（`mha` 妈、`lha` 拉）。
   - 零声母与撮口呼：二声 `yu / jyu / chyu / shyu`；`in/ing` 二声带声母时写作 `-yn/-yng`（`pyng` 平）、零声母写作 `yin/ying`；上声区分 `ou -> oou`、`ie -> iee`、`uo -> uoo`；去声零声母写作 `woh/yow/yonq/yoh`。
   - 对全语料 414 个无调基音 × 5 种声调（共 2,070 个音节）与 `pypinyin.Style.GWOYEU` 做了交叉核对，修正了 `pypinyin` 本身存在的 62 处偏离官方规范问题（如 `ju2/ou3/uo3/ie3/-in2,-ing2/wo4,you4,yong4`）。
2. **轻声规则**：去掉前置圆点 `.`，轻声音节统一写作无标调基本式（`m/n/l/r` 不加 `h`，如 `我们 -> woo men`、`朋友 -> perng yeou`）。
3. **连读变调**：按国语罗马字传统习惯统一写**本调**（还原 `一/不` 与三声连读变调，如 `不是 -> buh shyh`、`一点儿 -> i deal`、`你好 -> nii hao`）。
4. **儿化韵 `-l` 合音与非儿化词尾区分**：
   - 真儿化词应用 `-l` / `-ll` 合音规则（1,342 条），如 `花儿 -> hual`、`玩儿 -> wal`、`这儿 -> jell`、`那儿 -> nall`、`哪儿 -> naal`、`一点儿 -> i deal`、`事儿 -> shell`、`女孩儿 -> neu harl`。
   - “儿”为实义词素或人名的非儿化“儿”尾词（1,027 条）保留独立音节 `erl`，如 `孩儿 -> hair erl`、`女儿 -> neu erl`、`婴儿 -> ing erl`、`幼儿 -> yow erl`、`新生儿 -> shin sheng erl`。
5. **连写自动隔音消歧（`gwoyeu_base_joined.dict.yaml`）**：
   - 对语料中真实出现的 1,464 个合法 GR 单音节执行前向/后向可达 DP；仅当某音节边界被其他合法音节跨界切分跨越时插入 `'`（避免对 `niihao`、`perngyeou` 等无歧义连写词误插 `'`）。
   - 示例：`西安 -> shi'an`（避免与 `先 -> shian` 混淆）、`方案 -> fang'ann`（避免与 `fan + gann` 混淆）、`天安门 -> tian'anmen`、`婴儿 -> ing'erl`，而 `皮袄 -> pyiao`、`你好 -> niihao` 无需隔音。

## 数据来源与协议

- 词条、简体字表与权重：`gaboolic/rime-frost`（1.0.6，衍生自 `iDvel/rime-ice`，位于 `babel/content/dictionaries/`），GPLv3。
- 声调标注基座：`pypinyin`（内部整合 `mozillazg/pinyin-data` 与 `phrase-pinyin-data`），MIT。

## 复现构建与测试

```bash
# 1. 创建独立环境并安装 pypinyin（无需修改系统 Python）
uv venv /tmp/gwoyeu-venv --python python3
uv pip install --python /tmp/gwoyeu-venv/bin/python pypinyin

# 2. 重新生成全部码表
/tmp/gwoyeu-venv/bin/python dicts/scripts/build_gwoyeu_dict.py

# 3. 运行全量规则与产物校验测试
/tmp/gwoyeu-venv/bin/python -m unittest dicts/scripts/test_gwoyeu_dict.py -v
```
