# Data Model: Tab 候选首项确认与移除分隔符隐式直出

**Feature**: `021-tab-candidate-selection` | **Date**: 2026-12-07

## 1. 结构体与属性变更对照

### 1.1 `babel::fastpath::FastCorrectorOptions`（[FastCorrector.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.h#L18-L25)）

| 字段 | 变更 | 说明 |
|---|---|---|
| `enableEnglishCandidates` | 保留 | 是否检索英文词表（精确 + 渐进前缀） |
| `maxPrefixOverreach` | 保留 | 渐进前缀最大溢出长度（默认 6） |
| `enablePinyin` | 保留 | 是否启用全拼 |
| `enableXiaohe` | 保留 | 是否启用小鹤音形 |
| `enableGwoyeuRadicals` | 保留 | 是否启用国罗 + 康熙部首辅助 |
| `autoResolveUnambiguous` | **删除** | 原 018 分隔符零歧义自动直出开关彻底移除 |

### 1.2 `babel::fastpath::PinyinLatticeCell`（[PinyinLattice.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.h#L40-L65)）

| 字段/方法 | 变更 | 说明 |
|---|---|---|
| `originalToken` | 保留 | 用户原始击键词元 |
| `autoResolvedSurface` | **删除** | 不再存在隐式分隔符自动直出词形 |
| `manualOverride` | 保留 | 用户通过 `Tab` 或数字 `1–9` 显式选定的目标词形 |
| `effectiveSurface()` | **简化** | 优先级简化为 `manualOverride > originalToken`（不再经由 `autoResolvedSurface`） |

### 1.3 `SessionController`（[SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h#L82-L147)）

| 属性 / 成员 | 变更 | 说明 |
|---|---|---|
| `Q_PROPERTY(bool autoResolveUnambiguousEnabled ...)` | **删除** | 不再向 QML 暴露自动转写开关 |
| `autoResolveUnambiguousEnabled()` / `setAutoResolveUnambiguousEnabled()` | **删除** | 对应 getter/setter 移除 |
| `m_autoResolveUnambiguousEnabled` / `m_autoResolveUserTouched` | **删除** | 移除内部状态及与小鹤/国罗开关的联动逻辑 |
| QSettings `inputSchemes/autoResolveUnambiguous`、`autoResolveUserTouched` | **停止读写** | 不再读取或写入（遗留 INI 中的旧键自动忽略，保持向后无害兼容） |

## 2. 状态流转（`Tab` 与 `Space` 行为）

```text
[空闲态 (m_imeComposingText == "")]
  ├── 按 Tab (keyCode == 48) ----------> 返回 consumed=false, action="NONE"（透传宿主）
  └── 按字母 [a-zA-Z] ---------------> 进入预编辑态，触发快流候选

[预编辑态 (m_imeComposingText != "")]
  ├── 按 Space (keyCode == 49) ------> m_imeComposingText.push_back(' ')，仅分词，不隐式选词
  ├── 按标点 -------------------------> 追加标点字符，仅分词，不隐式选词
  ├── 按 Tab (keyCode == 48)
  │     ├── (modifiers & 0x20000) != 0 (Shift+Tab) -> 不选词，消费并保持预编辑
  │     ├── activeCandidateCell() != nullptr       -> selectCandidate(1) 写入 manualOverride 并收起候选栏
  │     └── activeCandidateCell() == nullptr       -> 无操作，消费并保持预编辑（不插 '\t'）
  └── 按数字 1–9 ---------------------> activeCandidateCell() 非空时 selectCandidate(num)
```
