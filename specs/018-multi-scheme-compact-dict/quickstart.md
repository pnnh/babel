# 快速验证手册：`018-multi-scheme-compact-dict`

**Branch**: `018-multi-scheme-compact-dict` | **Date**: 2026-12-04 | **Plan**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/plan.md)

---

## 一、生成随包精简词库与辅助方案资产

```bash
# 从 dicts/ 与白霜全量数据源导出随包精简词库（8105 + Top 10 万词）与 schemes/ 资产：
python3 dicts/scripts/export_bundled_dicts.py

# 核对生成条目规模：
# - babel/content/dictionaries/8105.dict.yaml: 8,529 条
# - babel/content/dictionaries/base.dict.yaml + ext.dict.yaml: 合计恰好 100,000 词汇（>92% 语料权重）
# - babel/content/dictionaries/schemes/xiaohe_shapes.tsv: 8,139 字（~65 KB）
# - babel/content/dictionaries/schemes/gwoyeu_radicals_8105.dict.yaml: 9,474 条
# - babel/content/dictionaries/schemes/gwoyeu_radicals_top30k.dict.yaml: 30,000 条
```

---

## 二、清理本机旧索引并编译验证

```bash
# 1. 清理本机旧版全量词库缓存（严禁删除 user_lexicon.sqlite3）
rm -f "$HOME/Library/Application Support/Babel/dictionary.sqlite3"*
rm -f "$HOME/Library/Application Support/Babel/dictionaries/.bundled-dict-version"

# 2. 清理签名阻断日志并重新配置/构建（因新增 schemes/ Qt 资源文件必须重跑 cmake configure）
rm -f build/macos/babel/Debug/Babel.app/Contents/MacOS/latest.log
cmake build/macos && cmake --build build/macos --parallel 8

# 3. 运行全量 CTest 回归套件
ctest --test-dir build/macos -C Debug --output-on-failure

# 4. 重点运行词库、小鹤音形、多方案排序/直出与性能单元测试
ctest --test-dir build/macos -C Debug \
  -R 'RimeDictLoaderTest|XiaoheEncoderTest|FastCorrectorTest|FastCorrectorRealDictionaryPerformanceTest|SessionControllerTest' -V
```

---

## 三、端到端验证核查点（对齐 `SC-001`–`SC-005`）

1. **随包规模与查询延迟（`SC-001`）**：
   - `FastCorrectorRealDictionaryPerformanceTest` 验证全拼加载规模约 `10.85 万` 条（`105,000–112,000`），预热后单次 `buildLattice()` `< 5 ms`。
2. **小鹤音形动态派生与零词表冗余（`SC-002`）**：
   - `babel/content/dictionaries/schemes/` 内不存在小鹤词汇表文件；
   - `XiaoheEncoderTest` 验证 `8105` 单字及 `Top 3 万` 高频词规则（如 `中 -> vsll`、`中国 -> vsgo`、`输入法 -> urfa`、`中华人民共和国 -> vhrg`），且第 3 万名外低频词不进小鹤索引。
3. **国罗+部首覆盖与无损升级（`SC-003`）**：
   - `RimeDictLoaderTest` 验证 `rime-frost-1.0.6-compact-100k` 升级清理重建、保留 `pinyin_syllables` 列以及 `user_lexicon.sqlite3` / `common-english-words.txt` / 用户自放 `.dict.yaml` 100% 无损保留。
4. **开关隔离、优先级与英文防护（`SC-004`）**：
   - 默认配置仅开启全拼，无小鹤/国罗候选噪点；
   - 同时开启全方案时，`code`/`data`/`for`/`get` 首位必为英文原词且**绝不**被自动转为汉字；
   - `zhao`（全拼“找/着” vs 小鹤“藏獒”）严格全拼在先、小鹤在后。
5. **非英文零歧义分隔符自动直出（`SC-005`）**：
   - 开启国罗+部首后输入 `"jey "`：敲空格前预览保持 `"jey"`，敲空格结束该词元后快流预览自动直出 `"这"`；按退格删掉空格退回 `"jey"`，立即还原为原始字母 `"jey"`。
   - 在设置面板手动关闭“无歧义编码自动转写”开关后，输入 `"jey "` 恢复仅保留原文并等待手动选词。
