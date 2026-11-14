# Specification Quality Checklist: macOS 原生基础拼音候选与光标跟随 Panel

**Purpose**: 验证 Phase 2 规范完整性、可测试性与约束清晰度
**Created**: 2026-11-14
**Feature**: [spec.md](../spec.md)

## 内容质量检查

- [x] 语言合规：所有说明性正文、用户故事、功能需求与验收场景均采用简体中文编写。
- [x] 授权范围明确：严格对齐 `docs/plan/macos-ime-evolution-plan.md` Phase 2 核心交付（音节切分与多候选状态机、原生 AppKit `NSPanel` 光标跟随、Marked Text 与退格编辑），未越界提前引入 Phase 3 AI Ghost Text 慢流预览。
- [x] 兼容性保护：明确保留既有 `FastCorrector::correct()`、`buildLattice()` 及 Qt Standalone 模式不退化。
- [x] 边界与异常覆盖：涵盖修饰键透传重置、屏幕边界上下翻转/防裁切、UTF-16 预编辑选区长度、无效页码/数字键拦截、空词库/生僻拼音兜底。
- [x] 成功标准可量化：包含单元测试 100% 通过、Swift 6 零错误编译及多场景实机验证要求。

