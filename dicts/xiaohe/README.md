# 《小鹤音形》（Flypy）简体中文 Rime 码表

本目录包含严格兼容 Babel 现有 `RimeDictLoader` 的简体中文**小鹤音形四码定长** `.dict.yaml` 码表及离线可复现构建脚本，**100% 覆盖** Babel 现有的 `8105.dict.yaml`、`base.dict.yaml` 与 `ext.dict.yaml` 全部单字与词汇。

## 目录结构

| 文件 | 条目数 | 覆盖范围与说明 |
| :--- | :--- | :--- |
| `xiaohe_8105.dict.yaml` | 9,110 | 简体常用单字四码码表（`双拼2码 + 鹤形2码`，100% 覆盖白霜 `8105.dict.yaml` 全部 8,139 个独立汉字，含主形码及合法容错形码） |
| `xiaohe_base.dict.yaml` | 365,695 | 简体基础词汇四码码表（100% 覆盖白霜 `base.dict.yaml` 全部汉字词条） |
| `xiaohe_ext.dict.yaml` | 234,921 | 简体扩展多字词汇四码码表（100% 覆盖白霜 `ext.dict.yaml` 全部词条） |
| `data/xiaohe_shapes.tsv` | 40,493 字 | 单字 2 位鹤形辅助码离线源表 |
| `scripts/build_xiaohe_dict.py` | — | 小鹤音形编码转换与 `.dict.yaml` 生成脚本（零第三方依赖） |
| `scripts/test_xiaohe_dict.py` | — | 双拼全音节校验、四码规则、100% 覆盖率与 `RimeDictLoader` 格式测试 |

> 说明：现有 `babel/content/dictionaries/` 词库与 `dicts/gwoyeu_*.dict.yaml` 码表均保持原样未修改。

## 编码规则

1. **小鹤双拼（2 码）**：
   - 翘舌声母：`zh→v, ch→i, sh→u`，其余声母保持首字母。
   - 零声母：`a→aa, o→oo, e→ee, ai→ai, an→an, ao→ao, ei→ei, en→en, er→er, ou→ou, ang→ah, eng→eg`。
   - 韵母：`a→a, o/uo→o, e→e, i→i, u→u, v/ui→v, iu→q, ei→w, uan→r, ue/ve→t, un→y, ie→p, ong/iong→s, ai→d, en→f, eng→g, ang→h, an→j, uai/ing→k, uang/iang→l, ou→z, ua/ia→x, ao→c, in→b, iao→n, ian→m`（保留 `ju/qu/xu/yu` 韵母为 `u`，`nv/lv` 为 `v`）。
2. **单字全码（4 码：`双拼 + 鹤形`）**：
   - 如 `中 → vsll`、`国 → goky`、`小 → xnld`、`鹤 → hedn`、`拼 → pbfk`、`音 → yblo`、`形 → xkkp`、`鸟 → nnwd`（支持新版 2025 鹤形 `wd` 与容错 `wa`）。
3. **词汇四码定长（纯双拼声韵组合）**：
   - 两字词（AB）：`sp(A) + sp(B)`（如 `双拼 → ulpb`、`中国 → vsgo`、`安全 → anqr`）。
   - 三字词（ABC）：`sp(A)[0] + sp(B)[0] + sp(C)`（如 `输入法 → urfa`）。
   - 四字及多字词（ABC…Z）：`sp(A)[0] + sp(B)[0] + sp(C)[0] + sp(Z)[0]`（如 `小鹤音形 → xhyx`、`中华人民共和国 → vhrg`）。

## 数据来源与协议

- 汉字/词汇集、简体读音与权重：`gaboolic/rime-frost`（1.0.6，衍生自 `iDvel/rime-ice`，`babel/content/dictionaries/8105.dict.yaml`、`base.dict.yaml`、`ext.dict.yaml`），GPLv3。
- 单字鹤形辅助码：`boomker/rime-fast-xhup`（`flypy_chars.dict.yaml` + `flypy_chars_ext.dict.yaml`，涵盖 40,491 字，对齐 `8105` 达到 99.98% 覆盖），LGPL-3.0；另依小鹤三叠/部件规则补齐上游未收录的 2 个极生僻字 `芔 (cc)`、`𫪘 (kr)`，使 Babel `8105` 覆盖率达到 100%。

## 复现构建与测试

```bash
# 重新构建三份码表（纯 Python 标准库）
python3 dicts/xiaohe/scripts/build_xiaohe_dict.py

# 运行全量规则、覆盖率与格式测试
python3 -m unittest dicts/xiaohe/scripts/test_xiaohe_dict.py -v
```
