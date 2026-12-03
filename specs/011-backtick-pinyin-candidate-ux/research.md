# Phase 0 技术调研：反引号引导精确拼音与非破坏性候选交互（011-backtick-pinyin-candidate-ux）

**Branch**: `011-backtick-pinyin-candidate-ux` | **Date**: 2026-12-03

**Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/011-backtick-pinyin-candidate-ux/spec.md)

## 1. 反引号引导分词与英文/拼音彻底隔离

- **Decision**: 在 `FastCorrector::buildLattice()` 中将半角反引号 `` ` ``（ASCII `0x60`）识别为拼音连续串起始标记（若在非空白字符后紧跟出现，视作新词起始分界，保证如 ``today`bu`` 也能切分）；若 token 仅包含孤立 `` ` ``（后无字母）则作为 `Passthrough` 原样透传；以 `` ` `` 开头的字母串仅走拼音精确全拼 + 连打多音节精确切分路径，完全不混入英文候选；不以 `` ` `` 开头的纯字母串仅走英文路径（原词置顶 + `EnglishWordList::queryByPrefix()` 前缀补全候选），不触发任何拼音或汉字检索，且在 `PinyinLattice::toAnnotatedPromptText()` 中恒输出原英文词纯文本。
- **Rationale**:
  - 彻底消除了此前 `hen`/`fan`/`chi`/`want`/`meeting` 等英汉同形词触发拼音噪声的根源；
  - 将 `za`（如 ``I today `bu `za `xiang `chi `fan``）限定在精确拼音路径后，`za` 的同音汉字可直接占据首页前 9 位，不会再被英文前缀词（`zap`）或无关拼音前缀溢出词挤出。
- **Alternatives considered**:
  - 使用成对 `` `...` `` 开关区块：被用户明确否决，因输入过程中单侧反引号忘记闭合会导致后续整段错乱；按单词连续串引导遇到空格/标点自动结束，心智负担最低。
  - 完全禁用英文补全候选：被用户明确否决，因用户练习英文输出时需要候选栏提示完整单词拼写，默认保持英文补全开启。

## 2. 默认关闭邻近键位编辑距离回退与拼音前缀溢出

- **Decision**: 引入轻量配置结构 `FastCorrectorOptions`（默认 `enableProximityFallback = false`、`enableEnglishCandidates = true`），`FastCorrector` 新增带 `options` 参数的重载构造函数（同时保持既有无参/双参默认构造语义）；保留 `editDistanceFallbackCandidates()` 与 `KeyboardProximityMap` 实现避免破坏历史测试能力，但在默认路径下不触发邻近键位编辑距离回退；同时对 `` ` `` 引导的拼音不再执行拼音前缀溢出检索（仅执行精确全拼 `queryExactFullPinyin` + `segmentContiguousPinyin` + `synthesizeMultiSyllableCandidate`）。
- **Rationale**:
  - 与用户定位完全一致：用户有义务准确输入，避免邻近错字与前缀溢出词（如 `zai`/`zao`/`zanwu` 淹没 `` `za ``）污染候选首页及慢流提示词上下文；
  - 保留代码实现与可传参开关，后续如在设置界面开放开关时无需重写算法。
- **Alternatives considered**:
  - 物理删除 `KeyboardProximityMap` 与 `editDistanceFallbackCandidates()`：增加回退或未来复用成本，且现有 `KeyboardProximityToleratesTypo` 等历史逻辑在显式开启时仍可保留；默认关闭最为稳妥。

## 3. 非破坏性手动纠偏与词数组首尾对齐算法

- **Decision**: 在 `SessionController` 中维护两个等长列表 `m_overrideTokens`（拆词后的原文 token 序列，含前导 `` ` ``）与 `m_manualOverrides`（对应词位的手动纠偏结果，未纠偏为空串），同时在 `PinyinLatticeCell` 增加内部字段 `QString manualOverride`（供展示与慢流生成使用，不污染 `cell.candidates` 完整候选池）。当用户在工作台、浮窗或 IMKit 选中第 `N` 项候选时，**不改写原始输入框（或 `m_imeComposingText` 原文）**，而是将选中词形写入对应词位的 `m_manualOverrides[tokenIndex]`。当原始输入文本变化重新构建词数组 `newTokens` 时，执行**首尾相同词对齐**：从前向后匹配 `oldTokens[p] == newTokens[p]`，再从后向前匹配未重叠部分的 `oldTokens[oldEnd] == newTokens[newEnd]`，仅这两个区间的未改词位保留其 `override`，中间发生新增、删除或字符改动（如 `` `za `` $\to$ `` `zai `` 或 `` `z ``）的词位全部置空清除。
- **Rationale**:
  - 采用用户建议的“按空格/标点拆词数组 + 等长纠偏数组”，避免基于纯字符索引（`tokenStart/tokenEnd`）在插删文本后产生偏移计算错误与竞态；
  - 增加“首尾相同词对齐”弥补了纯数组下标在句首或句中插入新词时导致后续已纠偏词位整体错位的缺陷——未改动词保持纠偏、被改词立即清零，行为完全可预期；
  - 保留原文与完整 `cell.candidates`，用户随时可点击其他页或数字键覆盖重选，慢流则直接接收锁定后的确定汉字（不含 `⟦...⟧` 歧义标注与 `` ` `` 符号）。
- **Alternatives considered**:
  - 仅按纯下标比较新旧数组：若用户在第 1 词前新加一个单词，后续所有词的纠偏都会错位套用到错误的词上，因此首尾对齐是最小且必要的保护。
  - 直接按原有方式修改原始输入框内容：违反“选词不改变原始输入”和工作台“调试预览栏”对照需求。

## 4. 三端统一的多页候选状态机与两段式 `Esc`

- **Decision**: 将 `FastCorrector` 单格位候选存储上限（`kTopKCandidates`）放宽至 `90` 条（`PinyinLattice::toAnnotatedPromptText()` 内部已有 `kMaxAnnotatedCandidates = 3` 裁剪逻辑，不受候选总数增大影响）。`SessionController` 统一维护当前页码 `m_candidatePageIndex`（每页固定 9 项）与两段式收起标志 `m_candidatesDismissedByEsc`：
  - 工作台、全局浮窗与 macOS IMKit（`handleImeKeyDown` / `buildImePreeditResponse`）全部消费同一套 `SessionController` 候选分页结果与选词方法，废除 IMKit 原本单独拼接 `m_imeAllCandidates` 的双轨分叉代码；
  - `Esc` 按键：当有效候选数 > 0 且 `!m_candidatesDismissedByEsc` 时，调用 `dismissCandidates()` 置 `m_candidatesDismissedByEsc = true`（候选列表对外立即为空、触发变更信号，但不改动纠偏数组和原文）；仅当候选列表本来为空时再次按 `Esc` 才触发清空输入/关闭浮窗/取消 IMKit 组字；一旦原始文本发生变更或用户通过鼠标/方向键切换到另一个词位（`anchorTokenIndex` 变化），自动复位 `m_candidatesDismissedByEsc = false`；
  - 翻页统一使用 `-`（上一页）与 `=`（下一页），并在存在上一页/下一页时于 QML 候选栏与 Swift `CandidatePanel.swift` 左右两侧展示小三角指示箭头（`◀` / `▶`）。
- **Rationale**:
  - 使“工作台测试逻辑 = 浮窗逻辑 = 系统输入法逻辑”，杜绝此前 IMKit 单独一套候选逻辑导致的表现不一致（例如此前 IMKit 已支持 `-`/`=` 翻页而工作台只有 9 条）；
  - 两段式 `Esc` 使数字 `0`–`9` 与 `-`/`=` 在收起候选栏后即可直接录入正文，无需额外的模式切换键。
- **Alternatives considered**:
  - 保留 `m_imeAllCandidates` 独立分页：会与反引号引导、非破坏性纠偏及英文默认补全形成维护分叉，不符合此前统一核心路径原则。

## 5. 主窗口与浮窗原始输入框纯 ASCII + 禁粘贴实现

- **Decision**: 在 [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) 的 `workbenchInput`（`TextEdit`）与 [FloatingWindow.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/FloatingWindow.qml) 的 `rawInput`（`TextInput`）上统一配置 `inputMethodHints: Qt.ImhLatinOnly` 提示操作系统不激活中文输入法；在 `Keys.onPressed` 中显式拦截 `event.matches(StandardKey.Paste)`（及关闭右键上下文菜单的粘贴动作，对 `TextEdit` 在 `TapHandler`/鼠标右键或自定义空菜单处理）；在 `onTextChanged`/`onTextEdited` 中再加一层可打印 ASCII（`0x20 <= code <= 0x7E` 或允许换行符控制判断，按纯单行/ASCII 过滤非 `0x20`–`0x7E` 字符并原地维护 `cursorPosition`）兜底拦截输入法预编辑或系统级强行注入的中文/全角字符。
- **Rationale**:
  - 仅靠 `Qt.ImhLatinOnly` 在 macOS 部分第三方输入法下可能无法 100% 阻止强行上屏的中文字符，因此“IMH 提示 + 粘贴事件拦截 + ASCII 白名单兜底清洗”三层配合可保证 0 非 ASCII 泄漏且实现极简。
- **Alternatives considered**:
  - 仅使用 QML `RegularExpressionValidator`：Qt Quick 的 `TextEdit` 不支持 `validator` 属性（仅 `TextInput` 支持），且无法独立阻止剪贴板粘贴事件；统一回调清洗可同时覆盖 `TextEdit` 与 `TextInput`。
