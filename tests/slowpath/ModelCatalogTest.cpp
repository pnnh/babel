#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QStringList>
#include <chrono>
#include <filesystem>
#include <fstream>

#include "babel/src/slowpath/ModelCatalog.h"
#include "babel/src/slowpath/ModelPaths.h"

using babel::slowpath::ModelCatalog;
using babel::slowpath::ModelDescriptor;
using babel::slowpath::RecommendedModelProfile;

// T025 [US3]：ModelCatalog 单元测试（data-model.md §6/§7，research.md §7.1/7.2/7.3）。
// 先写测试，确认其在 ModelCatalog::scan() 实现完成前处于 FAIL 状态。

namespace {

void writeFile(const std::filesystem::path &path, const std::string &content) {
  std::ofstream ofs(path, std::ios::binary);
  ofs << content;
}

/// 为每个测试用例设置独一无二的 applicationName，使
/// ModelPaths::conventionalModelDirectory() 解析到隔离的临时目录，避免测试相互
/// 干扰、也避免误写入真实用户数据目录。
std::filesystem::path isolatedModelDirectoryFor(const char *testCaseName) {
  QCoreApplication::setApplicationName(QStringLiteral("BabelModelCatalogTest_%1").arg(testCaseName));
  const auto dir = babel::slowpath::ModelPaths::conventionalModelDirectory();
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

}  // namespace

TEST(ModelCatalogTest, ScanEnumeratesHardcodedQwenSlowPathAllowlistOnly) {
  const auto dir = isolatedModelDirectoryFor("Enumerate");
  writeFile(dir / "qwen2.5-14b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "qwen2.5-3b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "qwen2.5-7b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  // 无关模型与专职/历史小模型不应进入慢流模型切换列表
  writeFile(dir / "gemma-4-E2B-it-Q4_K_M.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "qwen2.5-0.5b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "qwen2.5-1.5b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "mystery-model.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "not-a-model.txt", "ignored, not .gguf");

  const auto models = ModelCatalog::scan();
  ASSERT_EQ(models.size(), 3u);
  EXPECT_EQ(models[0].fileName.toStdString(), "qwen2.5-3b-instruct-q4_k_m.gguf");
  EXPECT_EQ(models[0].tierHint, ModelDescriptor::TierHint::Low);
  EXPECT_EQ(models[1].fileName.toStdString(), "qwen2.5-7b-instruct-q4_k_m.gguf");
  EXPECT_EQ(models[1].tierHint, ModelDescriptor::TierHint::Medium);
  EXPECT_EQ(models[2].fileName.toStdString(), "qwen2.5-14b-instruct-q4_k_m.gguf");
  EXPECT_EQ(models[2].tierHint, ModelDescriptor::TierHint::High);

  std::filesystem::remove_all(dir);
}

TEST(ModelCatalogTest, TierHintClassifiesAllowedSlowPathModels) {
  const auto dir = isolatedModelDirectoryFor("TierHint");
  writeFile(dir / "qwen2.5-3b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "qwen2.5-7b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "qwen2.5-14b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));

  const auto models = ModelCatalog::scan();
  ASSERT_EQ(models.size(), 3u);

  const auto findByName = [&models](const std::string &name) -> const ModelDescriptor * {
    for (const auto &m : models) {
      if (m.fileName.toStdString() == name) return &m;
    }
    return nullptr;
  };

  ASSERT_NE(findByName("qwen2.5-3b-instruct-q4_k_m.gguf"), nullptr);
  EXPECT_EQ(findByName("qwen2.5-3b-instruct-q4_k_m.gguf")->tierHint, ModelDescriptor::TierHint::Low);
  EXPECT_EQ(findByName("qwen2.5-7b-instruct-q4_k_m.gguf")->tierHint, ModelDescriptor::TierHint::Medium);
  EXPECT_EQ(findByName("qwen2.5-14b-instruct-q4_k_m.gguf")->tierHint, ModelDescriptor::TierHint::High);

  std::filesystem::remove_all(dir);
}

TEST(ModelCatalogTest, GgufMagicHeaderValidationDeterminesAvailability) {
  const auto dir = isolatedModelDirectoryFor("MagicHeader");
  // 合法 GGUF 文件头魔数 "GGUF" -> Unverified
  writeFile(dir / "qwen2.5-3b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  // 文件头魔数不匹配 -> KnownUnloadable
  writeFile(dir / "qwen2.5-7b-instruct-q4_k_m.gguf", "NOTAGGUFFILE_______________________");
  // 文件过短（不足 4 字节）同样视为校验失败 -> KnownUnloadable
  writeFile(dir / "qwen2.5-14b-instruct-q4_k_m.gguf", "AB");

  const auto models = ModelCatalog::scan();
  ASSERT_EQ(models.size(), 3u);

  const auto findByName = [&models](const std::string &name) -> const ModelDescriptor * {
    for (const auto &m : models) {
      if (m.fileName.toStdString() == name) return &m;
    }
    return nullptr;
  };

  EXPECT_EQ(findByName("qwen2.5-3b-instruct-q4_k_m.gguf")->availability, ModelDescriptor::Availability::Unverified);
  EXPECT_EQ(findByName("qwen2.5-7b-instruct-q4_k_m.gguf")->availability, ModelDescriptor::Availability::KnownUnloadable);
  EXPECT_EQ(findByName("qwen2.5-14b-instruct-q4_k_m.gguf")->availability, ModelDescriptor::Availability::KnownUnloadable);

  std::filesystem::remove_all(dir);
}

TEST(ModelCatalogTest, ScanOnMissingDirectoryReturnsEmptyWithoutError) {
  QCoreApplication::setApplicationName(QStringLiteral("BabelModelCatalogTest_Missing"));
  const auto dir = babel::slowpath::ModelPaths::conventionalModelDirectory();
  std::filesystem::remove_all(dir);

  const auto models = ModelCatalog::scan();
  EXPECT_TRUE(models.empty());
}

TEST(ModelCatalogTest, RecommendedProfilesReturnFixedThreeTiers) {
  const auto profiles = ModelCatalog::recommendedProfiles();
  ASSERT_EQ(profiles.size(), 3u);

  bool hasLow = false, hasMedium = false, hasHigh = false;
  for (const auto &p : profiles) {
    if (p.tier == RecommendedModelProfile::Tier::Low) {
      hasLow = true;
      EXPECT_TRUE(p.modelName.contains(QStringLiteral("3B")));
    }
    if (p.tier == RecommendedModelProfile::Tier::Medium) {
      hasMedium = true;
      EXPECT_TRUE(p.modelName.contains(QStringLiteral("7B")));
    }
    if (p.tier == RecommendedModelProfile::Tier::High) {
      hasHigh = true;
      EXPECT_TRUE(p.modelName.contains(QStringLiteral("14B")));
    }
    EXPECT_FALSE(p.quantization.isEmpty());
    EXPECT_FALSE(p.approxSizeDescription.isEmpty());
    EXPECT_FALSE(p.targetHardwareDescription.isEmpty());
  }
  EXPECT_TRUE(hasLow);
  EXPECT_TRUE(hasMedium);
  EXPECT_TRUE(hasHigh);
}

// T011 [US1]：classifyTierByFileName() 公开静态方法，不经由 scan() 亦可直接调用
// （contracts/debounce-tier-window-internal-contract.md 二）。
TEST(ModelCatalogTest, ClassifyTierByFileNameIsPubliclyCallable) {
  EXPECT_EQ(ModelCatalog::classifyTierByFileName(QStringLiteral("qwen2.5-3b-instruct-q4_k_m.gguf")),
            ModelDescriptor::TierHint::Low);
  EXPECT_EQ(ModelCatalog::classifyTierByFileName(QStringLiteral("qwen2.5-7b-instruct-q4_k_m.gguf")),
            ModelDescriptor::TierHint::Medium);
  EXPECT_EQ(ModelCatalog::classifyTierByFileName(QStringLiteral("qwen2.5-14b-instruct-q4_k_m.gguf")),
            ModelDescriptor::TierHint::High);
  EXPECT_EQ(ModelCatalog::classifyTierByFileName(QStringLiteral("qwen2.5-32b-instruct-q4_k_m.gguf")),
            ModelDescriptor::TierHint::High);
  EXPECT_EQ(ModelCatalog::classifyTierByFileName(QStringLiteral("mystery-model.gguf")),
            ModelDescriptor::TierHint::Unknown);
}

// T012 [US1]：tierDebounceWindow() 四档完整映射（data-model.md 二
// TierDebounceProfile，用户已决策数值，含 Unknown 复用 Low 档位 200ms）。
TEST(ModelCatalogTest, TierDebounceWindowMapsEachTierToDocumentedMilliseconds) {
  EXPECT_EQ(ModelCatalog::tierDebounceWindow(ModelDescriptor::TierHint::Low), std::chrono::milliseconds(200));
  EXPECT_EQ(ModelCatalog::tierDebounceWindow(ModelDescriptor::TierHint::Medium), std::chrono::milliseconds(500));
  EXPECT_EQ(ModelCatalog::tierDebounceWindow(ModelDescriptor::TierHint::High), std::chrono::milliseconds(800));
  EXPECT_EQ(ModelCatalog::tierDebounceWindow(ModelDescriptor::TierHint::Unknown), std::chrono::milliseconds(200));
}

TEST(ModelCatalogTest, DedicatedSmallRerankerAndLegacySmallFilesAreExcludedFromSlowPathScan) {
  const auto dir = isolatedModelDirectoryFor("LegacySmallFiles");
  writeFile(dir / "qwen2.5-0.5b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "qwen2.5-1.5b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));
  writeFile(dir / "qwen2.5-7b-instruct-q4_k_m.gguf", std::string("GGUF") + std::string(100, '\0'));

  const auto models = ModelCatalog::scan();
  ASSERT_EQ(models.size(), 1u);
  EXPECT_EQ(models[0].fileName.toStdString(), "qwen2.5-7b-instruct-q4_k_m.gguf");
  std::filesystem::remove_all(dir);
}
