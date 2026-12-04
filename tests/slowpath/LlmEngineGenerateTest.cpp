#include <gtest/gtest.h>

#include <QCoreApplication>

#include "babel/src/slowpath/LlmEngine.h"
#include "babel/src/slowpath/ModelPaths.h"

// 回归测试：验证纯单模型 LlmEngine::generate() 与学习提示参数在真实模型下的健壮性与正确性。
// 依赖用户手动下载的真实模型文件；文件不存在的环境中自动跳过，不影响 CI。

TEST(LlmEngineGenerateTest, GeneratesWithoutCrashingOnMixedChineseEnglishDraft) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  babel::slowpath::LlmEngine engine(modelPath);
  if (!engine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实模型文件（" << modelPath.string() << "），跳过真实推理生成验证。";
  }

  const QString output = engine.generate(QStringLiteral("wo today bushi very e"));
  EXPECT_FALSE(output.isEmpty());
}

TEST(LlmEngineGenerateTest, RepeatedGenerateCallsOnSameEngineDoNotCrash) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  babel::slowpath::LlmEngine engine(modelPath);
  if (!engine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实模型文件，跳过真实推理生成验证。";
  }

  const QStringList baseDrafts = {
      QStringLiteral("wo"),
      QStringLiteral("wo today"),
      QStringLiteral("wo today bushi"),
      QStringLiteral("wo today bushi very"),
      QStringLiteral("wo today bushi very e"),
      QStringLiteral("wo today bushi very e if you e"),
      QStringLiteral("wo today bushi very e if you e we go eat malatang"),
  };
  for (int round = 0; round < 5; ++round) {
    for (const QString &draft : baseDrafts) {
      const QString output = engine.generate(draft);
      EXPECT_FALSE(output.isEmpty()) << "round=" << round << " draft=" << draft.toStdString();
    }
  }
}

TEST(LlmEngineGenerateTest, GenerateDoesNotFilterLegalMixedContentLikeBrandNamesOrEmoji) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  babel::slowpath::LlmEngine engine(modelPath);
  if (!engine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实模型文件，跳过真实推理生成验证。";
  }

  const QString mixedContentInput =
      QStringLiteral("wo gang mai le yi tai xin de iPhone，上面用 GPT 写了一段测试代码 😀");
  const QString output = engine.generate(mixedContentInput);
  EXPECT_FALSE(output.isEmpty());
}

TEST(LlmEngineGenerateTest, GenerateDefaultIncludeLearningTipFalseNeverContainsSeparator) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  babel::slowpath::LlmEngine engine(modelPath);
  if (!engine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实模型文件（" << modelPath.string() << "），跳过学习提示分隔符等价性验证。";
  }

  const QString input = QStringLiteral("wo today bushi very e");
  const QString defaultOutput = engine.generate(input);
  const QString explicitFalseOutput = engine.generate(input, /*includeLearningTip=*/false);
  EXPECT_FALSE(defaultOutput.contains(QString::fromUtf8(babel::slowpath::LlmEngine::kLearningTipSeparator)));
  EXPECT_FALSE(explicitFalseOutput.contains(QString::fromUtf8(babel::slowpath::LlmEngine::kLearningTipSeparator)));
}

TEST(LlmEngineGenerateTest, GenerateIncludeLearningTipTrueDoesNotCrashAndReturnsNonEmptyOutput) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  babel::slowpath::LlmEngine engine(modelPath);
  if (!engine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实模型文件，跳过学习提示生成验证。";
  }

  EXPECT_NO_THROW({
    const QString output = engine.generate(QStringLiteral("wo today bushi very e"), /*includeLearningTip=*/true);
    EXPECT_FALSE(output.isEmpty());
  });
}

TEST(LlmEngineGenerateTest, GenerateIncludeLearningTipTrueWhenSeparatorPresentTextBeforeSeparatorIsNonEmptyAfterTrim) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  babel::slowpath::LlmEngine engine(modelPath);
  if (!engine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实模型文件，跳过分隔符前文本非空交叉验证。";
  }

  const QString output = engine.generate(QStringLiteral("wo today bushi very e"), /*includeLearningTip=*/true);
  const QString separator = QString::fromUtf8(babel::slowpath::LlmEngine::kLearningTipSeparator);
  const int idx = output.indexOf(separator);
  if (idx < 0) {
    GTEST_SKIP() << "本次真实推理输出未包含分隔符（模型遵循格式指令概率不保证），跳过该条件式断言。";
  }
  const QString beforeSeparator = output.left(idx).trimmed();
  EXPECT_FALSE(beforeSeparator.isEmpty());
}

TEST(LlmEngineGenerateTest, GeneratesCompleteChineseWithoutDroppingNounOn3BAndDefaultModel) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto lowPath = babel::slowpath::ModelPaths::conventionalModelDirectory() /
                       babel::slowpath::ModelPaths::kLowSlowPathModelFileName;
  const auto defaultPath = babel::slowpath::ModelPaths::conventionalModelFilePath();

  babel::slowpath::LlmEngine lowEngine(lowPath);
  babel::slowpath::LlmEngine defaultEngine(defaultPath);
  if (!lowEngine.modelAvailable() && !defaultEngine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实 3B 或 7B 模型文件，跳过完整名词保留回归验证。";
  }

  if (lowEngine.modelAvailable()) {
    const QString out3b = lowEngine.generate(QStringLiteral("please send me a letter"));
    EXPECT_FALSE(out3b.isEmpty());
    EXPECT_TRUE(out3b.contains(QStringLiteral("信"))) << "3B actual output: " << out3b.toStdString();
  }

  if (defaultEngine.modelAvailable()) {
    const QString outDefault = defaultEngine.generate(QStringLiteral("please send me a letter"));
    EXPECT_FALSE(outDefault.isEmpty());
    EXPECT_TRUE(outDefault.contains(QStringLiteral("信"))) << "7B actual output: " << outDefault.toStdString();
  }
}
