# 快速验证指南：`014-remove-speculative-decoding`

**Branch**: `014-remove-speculative-decoding` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/spec.md)

---

## 1. 编译与全量回归测试

```bash
cmake build/macos
cmake --build build/macos --parallel 8
ctest --test-dir build/macos -C Debug --output-on-failure
```

## 2. 废弃符号零残留检索

```bash
grep -rn "speculative\|DraftCandidate\|RecommendedDraftModelProfile\|pairedDraftCandidate\|classifyDraftCandidateByFileName\|recommendedDraftProfiles\|ForbiddenTokenMask\|m_draftModel\|m_forbiddenTokenMask" babel/src babel/content tests/ || echo "ZERO_RESIDUAL"
```

预期返回 `ZERO_RESIDUAL`。

## 3. 端到端行为检查清单

1. **设置面板干净度检查**：启动桌面主窗口观察右侧 `SettingsPanel`，确认仅显示主模型三档推荐、学习提示气泡开关、本地模型列表与词库声明，无任何草稿模型规格列表、投机解码实验开关或草稿提示文本。
2. **中/高配单模型热切换与防抖**：点选 7B（中配）或 14B（高配）模型切换，确认加载期间无草稿提示弹出，切换完成后 `currentModelName` 更新，且对应防抖延迟（500ms / 800ms）与学习提示（中/高配且开关开启时出现）工作正常。
3. **磁盘残留小模型文件静默兼容**：即使本地模型目录中仍保留早先下载的 `0.5b`/`1.5b` GGUF 文件，启动应用与切换主模型均不报错、不自动删文件，亦不再加载第二份 `llama_context` / 模型权重。
4. **工作台与系统输入法零退化**：运行 `013` 快速验证场景确认中英混输、方案 B 候选排序与 `Enter` 提交均正常工作。
