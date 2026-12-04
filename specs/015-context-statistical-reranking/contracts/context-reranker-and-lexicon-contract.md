# 上下文重排与持久化记忆接口契约：`015-context-statistical-reranking`

**Branch**: `015-context-statistical-reranking` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/spec.md)

---

## 一、`IContextReranker` 与选项 B 跨类浮升契约

### 1.1 同步执行与零跳变约定

1. 重排逻辑 MUST 在 `SessionController::submitKeystrokes()` 内、`alignAndApplyManualOverrides(lattice)` 完成后同步执行（仅作用于有效锚定格位 `lattice.currentTokenIndex`）。
2. 不允许因后台线程延迟而修改已展示的 `currentCandidates` 或 IPC `candidates` 顺序。
3. 严禁修改 `CandidateEntry::surfaceForm`、`displayText` 或策略 A 原文保留逻辑；重排只调整 `cell.candidates` 的排列先后并同步重算 `normalizedWeight`。

### 1.2 排序与浮升语义

1. **冷启动早退**：若当前候选集无任何有效统计信号（用户一元 = 0、用户二元 = 0、静态先验 = 0），MUST 保持 `013` 方案 B 与首页 3:3:3 跨类配额逐元素不变。
2. **选项 B 跨类浮升**：满足 `b >= 0.8 || s >= 1.0 || u >= 1.8` 的候选按以下键降序提取至最多 `3` 项置顶于列表最前列：
   - 第一排序键：是否存在二元上下文命中（`b > 0 || s > 0` 优先于仅一元命中）；
   - 第二排序键：`contextScore` 降序；
   - 第三排序键：原始方案 B 下标升序（保证确定性稳定排序）。
3. **非浮升候选**：保留原方案 B 各自 `CandidateEntry::Source` 所在区段顺序，同区段内若有非零 `contextScore` 则按 `contextScore` 降序、同分保持原相对顺序，维护第 2 页及后续翻页连续性。

---

## 二、`UserLexiconStore` 持久化与静态表契约

### 2.1 可选静态二元表 `static-bigrams.tsv` 格式

- 文件位置：`DictionaryPaths::conventionalStaticBigramsFilePath()`（`<AppData>/dictionaries/static-bigrams.tsv`）。
- 格式规范：UTF-8 纯文本，每行 `\t` 分隔三列：`<前驱词元>\t<目标词元>\t<正实数权重>`。
- 容错原则：
  - 空行、`#` 开头注释行、列数不足 3、权重 `<= 0` 或非数值均静默跳过；
  - 文件不存在、无读权限或内容全错时，静态表视为空，不影响任何运行流程。

### 2.2 数据过滤与降级保证

- 仅当目标词元有效（非空、非空白、非纯标点、非纯数字）时记录统计。
- 打开、建表或写入 SQLite 异常时 MUST 捕获或记录 `spdlog::warn`，保持 `m_persistenceAvailable = false`，继续在内存中提供当前会话重排或降级静态排序，严禁崩溃或弹窗阻塞。

---

## 三、QML ↔ C++（`SessionController` ↔ `SettingsPanel.qml`）接口增量

| 成员 | 类型 | 签名 / 语义 |
|------|------|-------------|
| `userLexiconEntryCount` | **新增只读 `Q_PROPERTY`** | `int userLexiconEntryCount() const`（绑定信号 `NOTIFY userLexiconChanged`） |
| `clearUserLexiconMemory()` | **新增 `Q_INVOKABLE` 槽** | 清空 `UserLexiconStore` 全量用户记忆，触发 `userLexiconChanged()` 并重算当前活跃输入格位候选（若非空） |
| `userLexiconChanged()` | **新增信号** | 在成功选词写入记忆、或调用 `clearUserLexiconMemory()` 清空记忆后发出 |

### `SettingsPanel.qml` 控件约定

- 在“学习提示气泡（默认开启）”开关之后增加一行“个人选词记忆：已学习 `<userLexiconEntryCount>` 条”文本与“清空记忆”按钮；点击“清空记忆”调用 `SessionController.clearUserLexiconMemory()`。

---

## 四、零退化与无需改动接口范围

- `FastCorrector` 分词/方案 B 基线检索、`PinyinLattice`、`slowpath/`、`ipc/` JSON 协议与 `macos/` Swift 客户端均**无需修改**；桌面工作台与 macOS IMKit 通过共用单一 `SessionController` 实例自动共享持久化记忆与实时重排能力。
