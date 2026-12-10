# 规格质量检查清单: 英文表层词形词表扩容与真实词频权重支持（方案 A+C）

**Purpose**: 验证 `specs/025-english-wordform-dict-upgrade/spec.md` 在边界、权重兼容、词形清洗与中文规范上的完备性
**Created**: 2026-12-10
**Feature**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/025-english-wordform-dict-upgrade/spec.md)

**语言（宪章《语言与文档规范》）**：检查清单条目与说明 MUST 使用简体中文；路径与技术标识可保留英文。

## 内容质量检查

- [x] CHK001 规格聚焦于用户可感体验（屈折变形保护/补全、科技缩写覆盖、真实词频排序、版本无缝热更新），未耦合无关模块
- [x] CHK002 全部用户故事、验收标准、需求与检查清单均使用简体中文编写（技术标识符保留英文）
- [x] CHK003 全部功能需求均可转化为精确的离线校验、C++ 单元测试或性能回归测试

## 范围边界与对齐

- [x] CHK004 严格锁定用户选择的「方案 A + C」：真实语料表层词形（10–12 万）+ 科技词汇补充 + COCA 兜底并集 + `word<TAB>weight` 真实权重解析（兼容单列）+ 版本哨兵更新
- [x] CHK005 明确 `Out of Scope`（不改动快流策略 A 默认原文逻辑、不改中文词库、不改慢流/UI）
- [x] CHK006 无遗留 `[NEEDS CLARIFICATION]` 未决事项

## Notes

- 所有条目已完成自检（6/6 通过），具备进入 `/speckit-plan` 的条件。
