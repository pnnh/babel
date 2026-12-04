#include <gtest/gtest.h>

#include <filesystem>
#include <memory>

#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/session/SessionController.h"
#include "babel/src/slowpath/LlmEngine.h"

using babel::session::SessionController;
using babel::slowpath::LlmEngine;

// T012 [US2]：慢流模型缺失时（modelAvailable == false）工作台快流仍可用、慢流保持 Idle 且不崩溃。

TEST(ModelUnavailableTest, ModelMarkedUnavailableWhenFileMissing) {
  const std::filesystem::path missingPath =
      std::filesystem::temp_directory_path() / "babel_test_modelunavailable.gguf";
  std::filesystem::remove(missingPath);

  SessionController controller;
  controller.setLlmEngine(std::make_unique<LlmEngine>(missingPath));
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());

  EXPECT_FALSE(controller.modelAvailable());
}

TEST(ModelUnavailableTest, FastPathStillWorksWhileModelUnavailable) {
  const std::filesystem::path missingPath =
      std::filesystem::temp_directory_path() / "babel_test_modelunavailable2.gguf";
  std::filesystem::remove(missingPath);

  SessionController controller;
  controller.setLlmEngine(std::make_unique<LlmEngine>(missingPath));
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());

  // 快流（原始输入槽）不受慢流不可用影响，仍可正常规整化展示。
  EXPECT_NO_THROW(controller.submitKeystrokes(QStringLiteral("wo hao")));
  EXPECT_FALSE(controller.rawInputSlotText().isEmpty());
  // 慢流不应被驱动：outputPreviewState 保持 Idle，工作台不崩溃。
  EXPECT_EQ(controller.outputPreviewState(), QStringLiteral("Idle"));
}
