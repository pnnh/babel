# 技术调研与架构决策：`013-unified-prefix-candidate-ux`

**Branch**: `013-unified-prefix-candidate-ux` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md)

本文件记录 `/speckit-plan` Phase 0 对既有代码库与交互路径的审计结论，以及将 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md) 落地到 C++ 核心引擎、QML 工作台与 macOS IMKit 前端的全部技术选型。

---

## 1. 移除反引号引导、免空格快捷分隔符、多音节连打合成、简拼与邻近容错

- **Decision**:
  - 彻底删除 `babel/src/fastpath/KeyboardProximityMap.{h,cpp}`。
  - 从 `PinyinTrie` 中移除 `m_abbrevRoot`、`queryByAbbrev()` 与 `queryExactAbbrev()` 及其单字首字母简拼树构建路径。
  - 从 `FastCorrector` 中移除 `validPinyinSyllables()`、`validPinyinPrefixes()`、`segmentContiguousPinyin()`、`segmentRawPinyin()`、`synthesizeMultiSyllableCandidate()`、`editDistanceFallbackCandidates()`、`weightedEditDistance()`、`m_entriesByPinyinLength`、`queryImePinyin()` 及 `FastCorrectorOptions::enableProximityFallback`。
  - 修改 `FastCorrector::buildLattice()`：移除前导反引号 `` ` `` 特殊引导分词分支；同时将反引号 `` ` `` 纳入 `FastCorrector::isWordBoundaryDelimiter()` 标点集合，使其按普通标点或非字母分隔符独立切分。
- **Rationale**:
  - 全局符号检索审计确认：`KeyboardProximityMap` 仅在 `FastCorrector.cpp` 的编辑距离回退路径中被调用；`queryImePinyin()` 在全部业务源码中零调用（仅 `tests/ipc/IpcProtocolTest.cpp` 存在旧单测）；`m_abbrevRoot` 与 `synthesizeMultiSyllableCandidate()` 仅服务于已被产品策略废弃的简拼/连打切分。
  - 彻底移除而非保留隐藏开关，可直接消除端上隐式猜测来源，并简化 `FastCorrector` 的结构与内存占用（不再构建简拼 Trie 与按全拼长度分桶索引）。
- **Alternatives considered**:
  - 保留 `enableProximityFallback = false` 与 `queryImePinyin()` 仅做运行时屏蔽：已否决。用户已明确指令将邻近容错从“默认关闭”改为“彻底移除”，并明确去掉连打切分合成。

---

## 2. 统一渐进前缀匹配（`minLen >= 2`、`maxOverreach = 6`）在双 Trie 中的实现与性能保障

- **Decision**:
  - `PinyinTrie::TrieMatch` 新增 `std::string matchedPinyin` 字段，遍历全拼前缀树时累计路径字符并写入命中的完整拼音串，供外层格式化展示 `<完整拼音> <目标汉字>`。
  - `PinyinTrie` 新增公开常量 `kDefaultPrefixOverreach = 6`；`collectCandidates()` 严格约束 `depthBelowPrefix <= maxOverreach`，且允许调用方按所需单字/词组数量上限分别采集或传入充足候选池预算，确保长度 `>= 2` 的高频短前缀（如 `"he"`、`"zh"`）在真实 Rime 全量词库（数十万词条）下的整次 `buildLattice()` 延迟依然满足 `<15ms` 目标。
  - `EnglishWordList::queryByPrefix()` 新增 `std::size_t maxOverreach = kDefaultMaxPrefixOverreach`（默认 `6`）参数；当存在有效溢出深度上限时，不再直接切片可能混入超长高频词的 `topIndices` 缓存，而是改用限深子树遍历 `collectSubtreeWords(nodeIdx, depth, maxOverreach, outIndices)` 后按既定词频下标排序并截断。
- **Rationale**:
  - `EnglishWordList` 现有 `topIndices` 缓存在建树阶段按词频顺序无差别写入前 16 条，未受目标词长约束。若输入 `"mu"` 时直接读取 `topIndices` 后过滤，会因前 16 条多为超长词而漏掉 `"music"`、`"mutual"` 等长度 `<= 8` 的合法合规高频词。在 6 层以内的有限深子树下收集节点，节点数量天然受限，实测复杂度可维持在微秒至毫秒级，100% 保证 `len(word) <= len(prefix) + 6` 且无损召回高频词。
- **Alternatives considered**:
  - 扩大 `kCachedTopLimit` 后做后置过滤：无法根治任意深度子树中长词挤占缓存槽位的问题，已否决。

---

## 3. 拼音单字与拼音词组的判定方式

- **Decision**:
  - 在 `babel/src/fastpath/` 内部通过纯 C++ UTF-8 码点计数辅助函数 `countUtf8CodePoints(const std::string &utf8)` 区分拼音结果类别：码点数 `== 1` 判定为拼音单字（`ExactPinyinChar` / `PrefixPinyinChar`），`>= 2` 判定为拼音词组（`ExactPinyinWord` / `PrefixPinyinWord`）。
- **Rationale**:
  - CJK 基本区汉字在 UTF-8 中占 3 字节，扩展 B–I 区汉字在 UTF-8 中占 4 字节（在 UTF-16 下会占 2 个 `QChar`）。按 UTF-8 首字节计数（统计 `(static_cast<unsigned char>(ch) & 0xC0) != 0x80` 的字节个数）零外部依赖、O(n) 时间复杂度且对包括 BMP 与补充平面在内的全部 Unicode 汉字严格准确。
- **Alternatives considered**:
  - 按 `surfaceForm.size() <= 3` 字节数或 `QString::size() == 1` 判断：对 4 字节生僻扩展汉字会误判为词组，已否决。

---

## 4. 方案 B 六层排序与第 1 页跨类配额算法

- **Decision**:
  - 统一检索候选流按方案 B 六层顺序组织：
    1. `ExactEnglish`（精确英文）
    2. `ExactPinyinChar`（精确拼音单字）
    3. `ExactPinyinWord`（精确拼音词组）
    4. `PrefixEnglish`（`maxOverreach <= 6` 英文前缀）
    5. `PrefixPinyinChar`（`maxOverreach <= 6` 拼音单字前缀）
    6. `PrefixPinyinWord`（`maxOverreach <= 6` 拼音词组前缀）
  - 单格位候选池总数上限保留 `kTopKCandidates = 90`（每页 9 项，最多 10 页），并在跨层合成前按 `surfaceForm`（或英文小写形态与目标汉字）完成合理去重，同源同拼写层内保持词频降序。
  - **首页 9 槽位配额与让渡算法**：
    - 第 1 层至第 3 层精确匹配全量置顶排列，优先占据第 1 页前部槽位；
    - 当精确匹配不足 9 项（剩余 `rem = 9 - exactCount`）时，面向后三类前缀（`PrefixEnglish`、`PrefixPinyinChar`、`PrefixPinyinWord`）分配第 1 轮首页基础配额上限（每类 `3` 条），按 `PrefixEnglish -> PrefixPinyinChar -> PrefixPinyinWord` 顺序各自取用至多 `min(3, 剩余可用槽位)`；
    - 若一轮后首页仍有空槽（例如某一前缀类别不足 3 条或为 0），则继续按上述三类顺序把未入首页的前缀剩余条目顺延补满第 1 页共 9 项；
    - 从第 2 页（第 10 个槽位）起至 `kTopKCandidates`（90 条）上限，按 `PrefixEnglish` 剩余全量 -> `PrefixPinyinChar` 剩余全量 -> `PrefixPinyinWord` 剩余全量依次顺序展开，避免第 2 页之后再强行交错导致用户翻页预期混乱。
- **Rationale**:
  - 既满足 `spec.md` `FR-005`（严格方案 B 六层优先级，精确必在前缀之前）、`FR-006`（首页不被单一前缀类挤占），又通过空槽顺延机制避免首页因某类别缺失而出现空白缺位。
- **Alternatives considered**:
  - 全局直接顺次拼接六层：短前缀输入（如 `"he"`）下 `PrefixEnglish` 会立即填满前 9 项，导致拼音单字前缀与词组前缀在第一页彻底不可见，违背 `FR-006`，已否决。

---

## 5. 策略 A 默认保留原样与展示/上屏文本分离

- **Decision**:
  - `CandidateEntry` 区分展示与上屏两个字段：`displayText`（英文为原单词；拼音单字与词组均格式化为 `<matchedPinyin> <surfaceForm>`，如 `hei 黑`、`heqi 和气`）与 `surfaceForm`（纯目标写入文本，如 `hello`、`黑`、`和气`）。
  - `PinyinLattice::toDisplayText()` 与 `PinyinLattice::toAnnotatedPromptText()` 统一收口执行策略 A：
    - 当 `cell.manualOverride` 非空时，输出 `cell.manualOverride`；
    - 当 `cell.manualOverride` 为空时，无论候选列表中包含多少条英文或拼音候选，一律输出 `cell.originalToken`（保留用户原始大小写），不再自动采取 `candidates.front().surfaceForm`，亦不再输出 `⟦...⟧` 歧义标注或 `surfaceForm(rawToken)` 标记。
  - `SessionController::selectCandidate(int number)` 根据当前页码定位候选条目，写入纯目标文本 `cell->candidates[candIdx].surfaceForm` 至 `m_manualOverrides[tokenIdx]`；随后立即置 `m_candidatesDismissedByEsc = true` 并刷新预览与信号，实现选词后立即收起当前词候选栏（满足 `spec.md` 边界情况及 `FR-009`），直至用户继续键入字符或移动光标至另一词元。
- **Rationale**:
  - 彻底贯彻用户确定的策略 A（“消歧必须用户主动按下数字键选择，否则视为原始英文文本”），且确保传递给慢流小模型的文本干净无噪声；选词后收起候选栏防止在连续打空格后误触发相邻数字输入。
- **Alternatives considered**:
  - `toAnnotatedPromptText()` 继续把多候选送进慢流模型：此前需求及本次策略 A 已确认端上小模型不应承担前缀/同音多候选消歧负担，故同步收敛，已否决。

---

## 6. 零命中中性提醒与双端一致传输

- **Decision**:
  - `PinyinLatticeCell` 新增 `bool isZeroHitAlphabetic = false`。在 `FastCorrector::buildLatticeCell()` 中：仅当词元为纯 ASCII 字母串（`looksLikeLatin(token)`）且六层检索均无任何命中项时，置 `isZeroHitAlphabetic = true` 且保持 `candidates` 为空；非字母词元（数字、标点、空白、已有中文等）恒置 `isZeroHitAlphabetic = false` 且保留单条 `Source::Passthrough` 候选。
  - `SessionController` 新增只读属性 `Q_PROPERTY(QString candidateHintText READ candidateHintText NOTIFY currentCandidatesChanged)`：当 `!m_candidatesDismissedByEsc`、锚定格位存在且 `isZeroHitAlphabetic == true` 时，返回中性提醒文案 `"词表暂无匹配项，可继续输入或按空格拆分"`，否则返回空字符串。
  - `SessionController::activeCandidateCell()` 保持仅在存在至少 1 条可按 `1–9` 选择的合法候选时返回非空指针；因此零命中状态下 `currentCandidates()` 恒为空列表，数字键 `1–9` 绝不会触发误选词上屏。`dismissCandidates()` 同时支持收起有效候选栏或零命中中性提醒，保证两段式 `Esc` 在提示出现时同样生效。
  - IPC 协议 `KeyDownResponsePayload`（C++）与 `KeyDownResult`（Swift）新增可选字符串字段 `candidateHint`（无提示时为空串）；`SessionController::handleImeKeyDown()` 空组字态判定移除 `` ` `` 引导条件，统一由 ASCII 字母 `a-z`/`A-Z` 开启组字会话，并在组字内按上述统一规则同步支持输入、选词、翻页、两段式 `Esc` 与零命中提示。
  - `babel/content/Main.qml` 与 `macos/BabelInputMethod/CandidatePanel.swift` 在 `candidates` 为空且 `candidateHint` 非空时展示该中性提醒文案（不渲染编号、不可点击或数字选中）。
- **Rationale**:
  - 复用 `SessionController` 作为单一事实来源，通过极简只读属性与 1 个 IPC 字符串字段向两套前端同步零命中提示，既不污染可点击候选数组 `candidates`，又能保障主窗口工作台与 macOS IMKit 视觉及快捷键行为 100% 对齐。
- **Alternatives considered**:
  - 将提示文字混入 `candidates` 首项并在前端通过前缀魔法字符串识别拦截：容易在边界条件下被下标 `1` 误选中写入文本，违背 `spec.md` `FR-008`/`SC-004`，已否决。

---

## 7. 内部顺带修复项（依据宪章原则 IV 记录）

- **Decision**: 在同步修改 [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) 更新输入提示语与绑定 `candidateHintText` 时，一并清理第 139 行 `012-remove-floating-window` 遗留的失效条件 `&& !floatingWindow.visible`，将其修正为 `if (!updatingFromController && mainWindow.visible)`。
- **Rationale**: 早期浮窗对象已在 `012` 删除，保留 `!floatingWindow.visible` 会使工作台内鼠标或键盘移动光标时抛出 QML `ReferenceError`，导致无法按预期重新锚定词元。此修补属于同一受影响文件内的极小内部完整性修正，不扩展产品需求范围。
- **Alternatives considered**: 忽略该预存遗留引用将导致测试工作台光标移动验证失败，不可接受。
