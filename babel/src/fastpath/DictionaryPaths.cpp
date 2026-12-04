#include "babel/src/fastpath/DictionaryPaths.h"

#include <QStandardPaths>
#include <QString>

namespace babel::fastpath {

std::filesystem::path DictionaryPaths::conventionalDictionaryDirectory() {
  const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  return std::filesystem::path(appData.toStdString()) / "dictionaries";
}

std::filesystem::path DictionaryPaths::conventionalCommonEnglishWordsFilePath() {
  return conventionalDictionaryDirectory() / "common-english-words.txt";
}

std::filesystem::path DictionaryPaths::conventionalUserLexiconDbPath() {
  const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  return std::filesystem::path(appData.toStdString()) / "user_lexicon.sqlite3";
}

std::filesystem::path DictionaryPaths::conventionalStaticBigramsFilePath() {
  return conventionalDictionaryDirectory() / "static-bigrams.tsv";
}

std::filesystem::path DictionaryPaths::conventionalDictionaryDbPath() {
  const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  return std::filesystem::path(appData.toStdString()) / "dictionary.sqlite3";
}

std::filesystem::path DictionaryPaths::conventionalDictionaryVersionFilePath() {
  return conventionalDictionaryDirectory() / ".bundled-dict-version";
}

}  // namespace babel::fastpath
