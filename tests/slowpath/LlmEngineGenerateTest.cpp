#include <gtest/gtest.h>

#include <QCoreApplication>
#include <atomic>

#include "babel/src/slowpath/LlmEngine.h"
#include "babel/src/slowpath/ModelPaths.h"

// 回归测试：验证 023 英文主输出、<<<ZH_GLOSS>>> 中文核对句与取消令牌在真实模型下的健壮性与正确性。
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
  for (int round = 0; round < 3; ++round) {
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
    GTEST_SKIP() << "本地未放置真实模型文件（" << modelPath.string() << "），跳过核对分隔符等价性验证。";
  }

  const QString input = QStringLiteral("wo today bushi very e");
  const QString defaultOutput = engine.generate(input);
  const QString explicitFalseOutput = engine.generate(input, /*includeLearningTip=*/false);
  EXPECT_FALSE(defaultOutput.contains(QString::fromUtf8(babel::slowpath::LlmEngine::kLearningTipSeparator)));
  EXPECT_FALSE(explicitFalseOutput.contains(QString::fromUtf8(babel::slowpath::LlmEngine::kLearningTipSeparator)));
}

TEST(LlmEngineGenerateTest, GenerateIncludeZhGlossTrueProducesEnglishPrimaryAndChineseGlossOn3BAndDefaultModel) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto lowPath = babel::slowpath::ModelPaths::conventionalModelDirectory() /
                       babel::slowpath::ModelPaths::kLowSlowPathModelFileName;
  const auto defaultPath = babel::slowpath::ModelPaths::conventionalModelFilePath();

  babel::slowpath::LlmEngine lowEngine(lowPath);
  babel::slowpath::LlmEngine defaultEngine(defaultPath);
  if (!lowEngine.modelAvailable() && !defaultEngine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实 3B 或 7B 模型文件，跳过英文主输出与中文核对回归验证。";
  }

  const QString separator = QString::fromUtf8(babel::slowpath::LlmEngine::kLearningTipSeparator);
  const auto verifyEngine = [&](const char *label, const babel::slowpath::LlmEngine &eng) {
    // 1) 带冠词与大小写瑕疵的完整英文句：必须保留完整主谓宾（包含 want / develop）并修正语法，不得退化为局部短语
    const QString flawedEn = QStringLiteral("I want to develop an system level Input Method Project.");
    const QString out1 = eng.generate(flawedEn, /*includeLearningTip=*/true);
    ASSERT_FALSE(out1.isEmpty()) << label;
    const int sep1 = out1.indexOf(separator);
    ASSERT_GE(sep1, 0) << label << " raw=" << out1.toStdString();
    const QString enPrimary1 = out1.left(sep1).trimmed();
    const QString zhGloss1 = out1.mid(sep1 + separator.length()).trimmed();
    EXPECT_TRUE(enPrimary1.contains(QStringLiteral("want"), Qt::CaseInsensitive) &&
                enPrimary1.contains(QStringLiteral("develop"), Qt::CaseInsensitive))
        << label << " enPrimary1=" << enPrimary1.toStdString();
    EXPECT_FALSE(enPrimary1.contains(QStringLiteral("an system"), Qt::CaseInsensitive))
        << label << " enPrimary1=" << enPrimary1.toStdString();
    EXPECT_FALSE(zhGloss1.isEmpty()) << label;

    // 2) 中英混杂输入：输出完整地道英文整句
    const QString mixed = QStringLiteral("我今天想send一个email给teacher");
    const QString out2 = eng.generate(mixed, /*includeLearningTip=*/true);
    ASSERT_FALSE(out2.isEmpty()) << label;
    const int sep2 = out2.indexOf(separator);
    ASSERT_GE(sep2, 0) << label << " raw=" << out2.toStdString();
    EXPECT_TRUE(out2.left(sep2).contains(QStringLiteral("email"), Qt::CaseInsensitive))
        << label << " raw=" << out2.toStdString();
    EXPECT_FALSE(out2.mid(sep2 + separator.length()).trimmed().isEmpty()) << label;
  };

  if (lowEngine.modelAvailable()) {
    verifyEngine("3B", lowEngine);
  }
  if (defaultEngine.modelAvailable()) {
    verifyEngine("7B/Default", defaultEngine);
  }
}

TEST(LlmEngineGenerateTest, GenerateStopsEarlyOnCancellationFlagAndRecoversForNextCall) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  babel::slowpath::LlmEngine engine(modelPath);
  if (!engine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实模型文件，跳过取消令牌真实模型验证。";
  }

  std::atomic<bool> preCancelled{true};
  const QString cancelledOut =
      engine.generate(QStringLiteral("please send me a letter"), /*includeLearningTip=*/false, &preCancelled);
  EXPECT_TRUE(cancelledOut.isEmpty());

  // 取消之后后续正常生成仍可正常产出完整英文
  std::atomic<bool> active{false};
  const QString nextOut = engine.generate(QStringLiteral("please send me a letter"), /*includeLearningTip=*/false, &active);
  EXPECT_FALSE(nextOut.isEmpty());
  EXPECT_TRUE(nextOut.contains(QStringLiteral("letter"), Qt::CaseInsensitive)) << "out=" << nextOut.toStdString();
}

TEST(LlmEngineGenerateTest, GenerateTeachingTipHandlesUnavailableCancelledAndRealModel) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));

  // 无模型实例安全返回空字符串
  babel::slowpath::LlmEngine missingEngine(std::filesystem::path("/nonexistent/missing-model.gguf"));
  EXPECT_FALSE(missingEngine.modelAvailable());
  EXPECT_TRUE(missingEngine
                  .generateTeachingTip(QStringLiteral("an system"), QStringLiteral("A system."),
                                       QStringLiteral("一个系统。"))
                  .isEmpty());

  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  babel::slowpath::LlmEngine engine(modelPath);
  if (!engine.modelAvailable()) {
    GTEST_SKIP() << "本地未放置真实模型文件，跳过真实教学提示推理验证。";
  }

  std::atomic<bool> preCancelled{true};
  EXPECT_TRUE(engine
                  .generateTeachingTip(QStringLiteral("I want to develop an system level Input Method Project."),
                                       QStringLiteral("I want to develop a system-level Input Method Project."),
                                       QStringLiteral("我想开发一个系统级输入法项目。"), &preCancelled)
                  .isEmpty());

  std::atomic<bool> active{false};
  const QString tip = engine.generateTeachingTip(
      QStringLiteral("I want to develop an system level Input Method Project."),
      QStringLiteral("I want to develop a system-level Input Method Project."),
      QStringLiteral("我想开发一个系统级输入法项目。"), &active);
  EXPECT_FALSE(tip.isEmpty());
}
