# 《国语罗马字 + 康熙部首静音后缀》零重码扩展码表

本目录在不改动根目录 `dicts/gwoyeu_*.dict.yaml` 的前提下，为简体《国语罗马字》补充了一套**英语化不发音辅音义符后缀**（基于 Unicode 官方 214 康熙部首），在保持国语罗马字原有四声拼写体系不变的同时，实现了**单字与 54.2 万常用词 100.00% 零重码**，且严格兼容 Babel 现有 `RimeDictLoader`。

## 文件清单

| 文件 | 条目数 | 说明 |
| :--- | :--- | :--- |
| `gwoyeu_radicals_8105.dict.yaml` | 9,474 | 简体常用单字零重码扩展码表（源自白霜 `1.0.6` `dicts/gwoyeu_8105.dict.yaml`，100% 零重码） |
| `gwoyeu_radicals_base.dict.yaml` | 365,752 | 简体基础词汇扩展码表（源自白霜 `1.0.6` `dicts/gwoyeu_base.dict.yaml`，100% 零重码） |
| `gwoyeu_radicals_ext.dict.yaml` | 235,580 | 简体扩展词汇扩展码表（源自白霜 `1.0.6` `dicts/gwoyeu_ext.dict.yaml`，100% 零重码） |
| `data/kangxi_214_suffixes.tsv` | 214 部首 | 完整 214 康熙部首 1–3 字母英语/拼音助记纯辅音后缀映射表 |
| `data/char_kangxi_radical.tsv` | 8,548 字 | Unicode Unihan `kRSUnicode` 离线汉字-康熙部首映射表（含 `〇 -> #31 囗` 及白霜全量汉字） |
| `scripts/build_gwoyeu_radicals.py` | — | 零第三方依赖的单字/词汇扩展构建脚本 |
| `scripts/test_gwoyeu_radicals.py` | — | 后缀声韵约束、单字 100% 零重码、词汇全覆盖与 `RimeDictLoader` 格式单元测试 |

## 设计规则

1. **声韵绝对隔离（不破坏国语罗马字发音）**：
   - 国语罗马字音节只以 `{a, e, g, h, i, l, n, o, q, r, u, w, y}` 结尾，永不以 `{b, c, d, f, j, k, m, p, s, t, v, x, z}` 收尾。
   - 因此全部 214 个部首后缀**禁用元音 `{a, e, i, o, u, y, w}`**，且**首字母严格取自上述 13 个永不收尾辅音**，确保后缀视觉上如英语词尾静音辅音簇，绝不与调号冲突。
2. **原生唯一字免后缀**：
   - 原 `gwoyeu_8105.dict.yaml` 中已无重码的 **200** 条单字读音（如 `覅 → fiaw`、`氽 → toen`、`拽 → joai`、`犴 → arn`）保持纯正原生拼写，不加任何后缀。
3. **1–3 字母英文/拼音助记部首后缀（覆盖 8,154 条高频领头字）**：
   - Top 13 超高频部首分配 1 字母助记：`氵→s`、`口→k`、`艹→c`、`木→m`、`扌→d`、`亻→p`、`钅→j`、`心→x`、`土→t`、`女→v`、`火→f`、`竹→b`、`辶→z`。
   - 常用部首优先分配英文/拼音助记 2–3 字母辅音簇：`讠→sp`(speech)、`石→st`(stone)、`山→mt`(mount)、`日→sn`(sun)、`月→mn`(moon)、`肉→fl`(flesh)、`糸→sk`(silk)、`虫→bg`(bug)、`鱼→fs`(fish)、`鸟→bd`(bird)、`足→ft`(foot)、`门→dr`(door)、`田→fld`(field)、`马→sd`(steed)、`雨→sm`(storm)、`鬼→ph`(phantom) 等（详见 `data/kangxi_214_suffixes.tsv`）。
4. **残余重码仅追加 1 位末形/笔画消歧辅音**：
   - 同音同部首组内词频最高字保留简洁的 `国罗 + 部首后缀`；其余 **1,352** 条重码字仅追加 1 位末形/笔画辅音（总后缀 2–4 字母），确保单字全表 **9,706 / 9,706（100.00%）** 零重码。
   - 例如原 83 字大重码组 `yih`：`意→yihx`、`亿→yihp`、`易→yihsn`、`义→yihcd`、`议→yihsp`、`艺→yihc`、`翼→yihpl`、`益→yihds`。
5. **词汇规则**：
   - 沿用 `gwoyeu_base.dict.yaml` 全部 542,154 词，由带后缀单字以空格拼接；1,342 条儿化合音词末音节附加实义前字的部首后缀（如 `花儿 → hualc`、`玩儿 → waljd`、`一点儿 → ifst dealf`）。
   - 词汇零重码率由原纯国语罗马字的 **91.37%**（495,384 / 542,154）提升至 **100.00%**（542,154 / 542,154）。

## 数据来源与复现

- 基础国罗单字/词汇与权重：`dicts/gwoyeu_8105.dict.yaml`、`dicts/gwoyeu_base.dict.yaml`
- 康熙部首归属：Unicode Unihan `Unihan_IRGSources.txt` (`kRSUnicode`，Unicode License)
- 末形消歧优先参照：`dicts/xiaohe/data/xiaohe_shapes.tsv` (LGPL-3.0)

```bash
# 重新生成（纯 Python 标准库，约 2 秒完成）
python3 dicts/gwoyeu_radicals/scripts/build_gwoyeu_radicals.py

# 运行单元测试
python3 -m unittest dicts/gwoyeu_radicals/scripts/test_gwoyeu_radicals.py -v
```
