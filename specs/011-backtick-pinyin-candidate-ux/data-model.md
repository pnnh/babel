# Data Model: 反引号引导精确拼音与非破坏性候选交互（011-backtick-pinyin-candidate-ux）

**Branch**: `011-backtick-pinyin-candidate-ux` | **Date**: 2026-12-03

**Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/011-backtick-pinyin-candidate-ux/spec.md) | **Research**: [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/011-backtick-pinyin-candidate-ux/research.md)

## 1. 快流配置与格位实体增量

### 1.1 `FastCorrectorOptions`（`babel/src/fastpath/FastCorrector.h`）

控制快流候选生成策略的只读配置项（默认值按 Feature 011 需求固定）：

| 字段 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `enableProximityFallback` | `bool` | `false` | 是否启用邻近键位编辑距离回退纠偏；默认关闭（仅当显式构造开启时生效） |
| `enableEnglishCandidates` | `bool` | `true` | 是否为不带 `` ` `` 的普通英文词默认生成英文前缀拼写补全候选；默认开启 |

### 1.2 `PinyinLatticeCell` 增量字段（`babel/src/fastpath/PinyinLattice.h`）

在既有 `PinyinLatticeCell`（`tokenIndex`、`tokenStart`、`tokenEnd`、`originalToken`、`candidates`）上新增两个字段：

| 字段 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `isPinyinGuided` | `bool` | `false` | 该格位原始 `originalToken` 是否以 `` ` `` 引导且后接合法 ASCII 字母；`false` 表示普通英文/标点/孤立反引号 |
| `manualOverride` | `QString` | `""` | 用户通过数字键/点击显式选定的手动纠偏词形；空串表示未人工锁定，非空时在调试预览、快流输出与慢流输入中覆盖该格位 |

**校验与渲染规则**：
- `PinyinLattice::toDisplayText()`：若 `cell.manualOverride` 非空，直接输出 `cell.manualOverride`；否则若 `cell.isPinyinGuided` 为 true，输出 `candidates.front().surfaceForm`（若为无命中且未去除反引号的兜底情况按约定去掉或保留清晰可读形式）；否则输出英文/标点原词（遵循相邻英文插空格规则）。
- `PinyinLattice::toAnnotatedPromptText()`：
  1. 若 `cell.manualOverride` 非空：直接输出 `cell.manualOverride`（跳过 `⟦...⟧` 歧义标注与权重，剥离 `` ` ``）。
  2. 若 `!cell.isPinyinGuided`（普通英文单词/符号/孤立 `` ` ``）：直接按原始英文 token 输出纯文本，不附带英文补全候选列表也不产生汉语歧义括号，彻底杜绝慢流受英文候选项干扰。
  3. 若 `cell.isPinyinGuided` 且未手动纠偏：沿用 `selectAnnotatedCandidates(cell)`（Top-3 + 绝对权重 >= `0.05` + 相对主候选 >= `0.40` + 跳过不等长前缀联想候选），单候选坍缩输出纯中文，多候选输出 `⟦去掉反引号的拼音:候选1 权重1|...⟧`（供慢流结合上下文消歧）。

---

## 2. 原始输入词数组与手动纠偏数组（`SessionController`）

### 2.1 状态字段

| 字段 | 类型 | 初始值 | 说明 |
|------|------|--------|------|
| `m_overrideTokens` | `std::vector<QString>` | `{}` | 由最近一次 `submitKeystrokes()` 构建得到的词元 `originalToken` 序列（与 `m_normalizedCandidate.lattice.cells` 逐一对应） |
| `m_manualOverrides` | `std::vector<QString>` | `{}` | 与 `m_overrideTokens` 等长的手动纠偏数组；第 `i` 项非空表示第 `i` 个词位的选定文本 |
| `m_debugPreviewText` | `QString` | `""` | 工作台专用“调试预览”结果（将原始输入每个词位按 `m_manualOverrides[i]` 替换并保留原始空白间隔生成） |

### 2.2 首尾相同词对齐与清除规则

设上一次提交后的词数组为 `oldTokens`（长度 $M$，对应纠偏 `oldOverrides`），本次最新输入的词数组为 `newTokens`（长度 $N$）：

1. 若 `newTokens` 为空（清空输入）：`newOverrides` 置为空。
2. 若 `oldTokens` 为空：`newOverrides` 初始化为长度 $N$ 的空串数组。
3. 否则执行双端精确对齐：
   - **前缀指针** $p$：从 $0$ 递增，当 $p < \min(M, N)$ 且 `oldTokens[p] == newTokens[p]` 时，$p++$，保留 `newOverrides[p] = oldOverrides[p]`。
   - **后缀指针**：令 $k = 0$，当 $M - 1 - k \ge p$、$N - 1 - k \ge p$ 且 `oldTokens[M - 1 - k] == newTokens[N - 1 - k]` 时，$k++$，保留 `newOverrides[N - 1 - k] = oldOverrides[M - 1 - k]`。
   - **中间改动区间** $[p, N - k)$：对应全部新增、删除或被编辑过的词位，`newOverrides[i]` 一律置空（清除旧纠偏）。

> **特殊说明**：当用户对已纠偏的词 `i` 插入或删除任意字符（例如将 `` `za `` 改为 `` `zai `` 或 `` `z ``）时，该词不再满足前后相等条件，必定落入 $[p, N - k)$ 区间，从而保证其纠偏记录立刻被清除；同时前后未变词位的纠偏下标随词位自然平移，不发生错位。

### 2.3 调试预览拼装规则

根据 `rawText` 与每个 `cell` 的 `[cell.tokenStart, cell.tokenEnd)` 偏移段拼装 `m_debugPreviewText`：
- 保留各 `cell` 之间的原始空白符（如空格、换行）；
- 对第 `i` 个 `cell`：若 `m_manualOverrides[i]` 非空则拼接 `m_manualOverrides[i]`，否则拼接 `cell.originalToken`（即 `rawText` 原片段）。

---

## 3. 候选分页状态与两段式 `Esc` 状态机

### 3.1 分页与隐藏状态字段（`SessionController`）

| 字段 | 类型 | 初始值 | 说明 |
|------|------|--------|------|
| `m_candidatePageIndex` | `int` | `0` | 当前页码（0-based）；每次选词或 `rawText` / `currentTokenIndex` 变化时重置为 `0` |
| `m_candidatesDismissedByEsc` | `bool` | `false` | 用户是否通过按 `Esc` 收起了当前锚定词的候选栏 |
| `m_lastCandidateText` | `QString` | `""` | 上次计算候选时的原始输入文本，用于判断文本是否发生变动 |
| `m_lastAnchorTokenIndex` | `int` | `-1` | 上次锚定的词位下标，用于判断光标是否切换到另一词位 |

### 3.2 两段式 `Esc` 与自动恢复流转

- **常态展示**：当存在有效候选（非空，且非仅有孤立非词典 Passthrough）且 `!m_candidatesDismissedByEsc` 时，向三端暴露当前页切片 `[page * 9, min((page + 1) * 9, total))` 及翻页指示标志 `hasPrev = (page > 0)`、`hasNext = (page + 1 < totalPages)`。
- **第一段 `Esc`**：`currentCandidates()` 非空时，调用 `dismissCandidates()` 置 `m_candidatesDismissedByEsc = true` 并发射变更信号；此时候选栏为空，`1`–`9` 与 `-`/`=` 自动放行作为正文字符输入。
- **第二段 `Esc`**：`currentCandidates()` 已为空时再次按 `Esc`：
  - 主窗口测试台：清空输入框文本并重置会话（含纠偏数组与预览）；
  - 全局浮窗：触发 `cancel()` 隐藏浮窗并重置会话；
  - 系统输入法（IMKit）：触发 `resetImeSession()` 取消当前组字并隐藏面板。
- **按需恢复**：每当 `rawText` 发生编辑改动，或光标从 `m_lastAnchorTokenIndex` 移动到另一不同的 `currentTokenIndex` 时，自动复位 `m_candidatesDismissedByEsc = false` 并归零 `m_candidatePageIndex = 0`。

---

## 4. IMKit 与共享会话映射

macOS 系统输入法（IMKit）后端不再另建独立候选检索数组 `m_imeAllCandidates`：
- `syncImeComposingPipeline()` 在向 `submitKeystrokes(qBuffer, cursorPos)` 投递 `m_imeComposingText` 后，直接通过 `SessionController` 当前的激活格位与分页状态生成 `KeyDownResponsePayload`；
- 在 `m_imeComposingText` 为空时，`handleImeKeyDown` 放开接纳 `` ` ``（`0x60`）以及英文字母 `A`–`Z`/`a`–`z` 启动组字会话；
- 在组字会话中按下数字 `1`–`9` 选词时，内部调用统一的选词纠偏逻辑更新 `m_manualOverrides`，保留 `m_imeComposingText` 原文不变（按需更新 `previewText` 与 `markedText`），不清空 `m_imeComposingText`。
