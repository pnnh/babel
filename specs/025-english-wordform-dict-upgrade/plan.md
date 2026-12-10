# Implementation Plan: 英文表层词形词表扩容与真实词频权重支持（方案 A+C）

**Branch**: `025-english-wordform-dict-upgrade` | **Date**: 2026-12-10 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/025-english-wordform-dict-upgrade/spec.md)

**Input**: Feature specification from `/specs/025-english-wordform-dict-upgrade/spec.md`

---

## Summary

按用户选定的「方案 A + C」升级 Babel 快流英文词表与加载解析机制：
1. **词表构建升级（方案 A）**：编写离线可复现脚本 [build_english_wordforms.py](file:///Users/Larry/Projects/pnnh/babel/dicts/scripts/build_english_wordforms.py)，基于开源 `wordfreq` 真实多源英语表层词形（Wordforms）与 Zipf 词频，叠加精选 IT/职场高频词白名单及原 `dicts/COCA60000.txt` 兜底并集，生成 `100,000–120,000` 条干净纯小写 `[a-z]+` 词形，更新 [common-english-words.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/common-english-words.txt) 并新增许可声明 [NOTICE-english-wordfreq.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/NOTICE-english-wordfreq.txt)。
2. **权重解析与排序升级（方案 C）**：升级 [EnglishWordList.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/EnglishWordList.h) 与 [EnglishWordList.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/EnglishWordList.cpp) 解析 `word<TAB>weight` 真实词频权重（跳 `#` 注释与空行、支持容错降级与同名取高权重排序），同时 100% 向后兼容纯单列格式。
3. **版本哨兵热更新**：将 `common-english-words.txt` 与 `NOTICE-english-wordfreq.txt` 纳入 [babel/CMakeLists.txt](file:///Users/Larry/Projects/pnnh/babel/babel/CMakeLists.txt) 与 [babel/main.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/main.cpp) 的 `deployBundledDictionariesIfNeeded()` 同步列表，升级 [DictionaryPaths.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionaryPaths.h) 中的 `kBundledDictionaryVersion`，确保升级用户无感热更新。

---

## Technical Context

**Language/Version**: C++20（核心加载与前缀索引）、Python 3.12（仅离线词表构建脚本，通过 `uv run --with wordfreq` 运行）
**Primary Dependencies**: C++ 标准库（`<fstream>`、`<unordered_map>`、`<algorithm>`、`<cmath>`）、Qt6（`Core`/`QFile` 资源部署）、GoogleTest；构建脚本离线依赖 `wordfreq`（Apache-2.0 / CC-BY-SA 4.0）
**Storage**: 静态随包文本资产 `babel/content/dictionaries/common-english-words.txt`（< 2.2 MB），首次/升级启动覆盖拷贝至应用数据目录，不修改数据库结构
**Testing**: GoogleTest / CTest（`EnglishWordListTest`、`FastCorrectorTest`、`FastCorrectorRealDictionaryPerformanceTest` 及全量回归测试）
**Target Platform**: macOS / Windows / Linux（纯标准库 C++ 与纯文本词表，全平台通用）
**Project Type**: 跨平台桌面输入法快流词典升级
**Performance Goals**: 10–12 万词形加载构建耗时 < 150ms；`queryByPrefix` 保持亚毫秒级；`FastCorrectorRealDictionaryPerformanceTest` 全部预算通过
**Constraints**: C++ 运行时不增加第三方库或网络请求；不破坏既有单列 `common-english-words.txt` 格式兼容与已有测试断言；绝不触碰用户 `user_lexicon.sqlite3` 与自定义 `.dict.yaml`
**Scale/Scope**: 1 个新建离线 Python 脚本、1 个词表替换 + 1 个开源许可声明、3–4 个 C++ 源文件/头文件及对应单元测试

---

## Constitution Check

*GATE: 对照 `.specify/memory/constitution.md` (v2.0.0) 原则 I–VI 与《判定程序》(a)–(e) 逐项核查：*

- **原则 I（显式需求是唯一授权范围）**: ✅ PASS。仅围绕用户明确批准的「方案 A + C」开展：表层词形扩容至 10–12 万 + IT 词汇增补 + COCA 兜底并集 + `word<TAB>weight` 权重解析 + 随包热更新同步。`Out of Scope` 已严格排除中文词库改动、快流策略 A 变更、慢流/UI 调整。
- **原则 II（未决策不得默认，Assumption 不得充当决策）**: ✅ PASS。仅依据现有 `FastCorrector.cpp` 权重归一化数值量级与既有 `deployBundledDictionariesIfNeeded` 哨兵模式延续实现。
- **原则 III（推荐不是批准）**: ✅ PASS。已由用户显式回复“选择方案A+C，开启新的小feature实现”。
- **原则 IV（内部细节低摩擦，外部行为高控制）**: ✅ PASS。按《判定程序》(a)–(e) 检查：
  - 纯内部工程细节（不改变公共契约与既有产品语义，由 Agent 自主记录并实施）：
    - 内部结构体 `WordEntry` 与共享辅助建表方法 `buildIndexFromEntries`；
    - Zipf 到整数权重映射公式 $\max(1, \text{round}(10^{\text{zipf} - 2.0}))$；
    - 新版 `kBundledDictionaryVersion` 字符串具体取值 `"rime-frost-1.0.6-gwoyeu-aux-100k-en-120k"`；
    - 非法权重行的降级处理与单字母噪声白名单（保留 `a` / `i`）。
- **原则 V（最小必要修改与实施边界）**: ✅ PASS。不修改任何既有测试断言（`EnglishWordListTest` 全为增量新用例与真实词表抽检断言），不触碰中文词典与 UI。
- **原则 VI（预授权质量基线不得发明产品语义）**: ✅ PASS。为新版 `loadFromFile()` 补充空行/注释行/非法数字/负数/NaN/混合格式容错解析与单元测试。
- **语言与文档规范**: ✅ PASS。所有 Spec Kit 文档全部采用简体中文，技术标识符保持英文。

---

## Project Structure

### Documentation (this feature)

```text
specs/025-english-wordform-dict-upgrade/
├── spec.md              # 需求规格说明（简体中文）
├── checklists/
│   └── requirements.md  # 需求质量检查清单
├── research.md          # Phase 0 现状实测与方案设计调研
├── data-model.md        # Phase 1 词表格式、权重模型与版本哨兵契约
├── quickstart.md        # 离线构建、测试与手工验收指引
├── plan.md              # 本实现计划文件
└── tasks.md             # 待后续 /speckit-tasks 生成
```

### Source Code Impact (规划精确触碰清单)

```text
dicts/scripts/
└── build_english_wordforms.py           # 新增：离线构建 10-12 万真实表层词形（wordfreq + IT 词 + COCA60000 兜底）

babel/content/dictionaries/
├── common-english-words.txt             # 更新：10-12 万真实表层词形（word<TAB>weight 格式）
└── NOTICE-english-wordfreq.txt          # 新增：wordfreq 开源数据（CC-BY-SA 4.0）许可致谢

babel/CMakeLists.txt                     # RESOURCES 增补 NOTICE-english-wordfreq.txt
babel/main.cpp                           # deployBundledDictionariesIfNeeded() 纳入英文词表与许可文件同步，修正日志总数
babel/src/fastpath/
├── DictionaryPaths.h                    # 递增 kBundledDictionaryVersion 版本哨兵
├── EnglishWordList.h                    # 注释同步更新支持 word<TAB>weight；内部结构微调（如需）
└── EnglishWordList.cpp                  # 实现 # 注释过滤、word<TAB>weight 解析、单列向后兼容、权重降序稳定排序建 Trie

tests/fastpath/
└── EnglishWordListTest.cpp              # 新增两列真实权重解析/排序/注释/容错单测 + 随包新版词表规模与覆盖率验证
```

**Structure Decision**: 延续项目既有的 `dicts/scripts/` 离线生成 + `babel/content/dictionaries/` 静态资产随包嵌入 + `babel/src/fastpath/` 纯 C++ 高速解析分层，最小侵入零运行时额外依赖。

---

## Complexity Tracking

> 无宪法原则违规需要审批；全部设计与文件变更严格限定在词表与 `EnglishWordList` 作用域内。
