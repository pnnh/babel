#include "babel/src/fastpath/XiaoheEncoder.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace babel::fastpath {

namespace {

std::string trimAscii(const std::string &s) {
  std::size_t b = 0;
  std::size_t e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) {
    ++b;
  }
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) {
    --e;
  }
  return s.substr(b, e - b);
}

std::string normalizeSyllable(const std::string &raw) {
  std::string out;
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size();) {
    const unsigned char c = static_cast<unsigned char>(raw[i]);
    if (c == 0xC3 && i + 1 < raw.size() && static_cast<unsigned char>(raw[i + 1]) == 0xBC) {
      // UTF-8 'ü' (0xC3 0xBC) -> 'v'
      out.push_back('v');
      i += 2;
      continue;
    }
    if (!std::isspace(c)) {
      out.push_back(static_cast<char>(std::tolower(c)));
    }
    ++i;
  }
  return out;
}

std::vector<std::string> splitWhitespace(const std::string &s) {
  std::vector<std::string> tokens;
  std::istringstream iss(s);
  std::string tok;
  while (iss >> tok) {
    tokens.push_back(std::move(tok));
  }
  return tokens;
}

const std::unordered_map<std::string, std::string> &zeroInitialMap() {
  static const std::unordered_map<std::string, std::string> kMap = {
      {"a", "aa"},   {"o", "oo"},   {"e", "ee"},   {"ai", "ai"},  {"an", "an"},  {"ao", "ao"},
      {"ei", "ei"},  {"en", "en"},  {"er", "er"},  {"ou", "ou"},  {"ang", "ah"}, {"eng", "eg"},
  };
  return kMap;
}

const std::unordered_map<std::string, char> &finalsMap() {
  static const std::unordered_map<std::string, char> kMap = {
      {"a", 'a'},   {"o", 'o'},    {"uo", 'o'},   {"e", 'e'},   {"i", 'i'},   {"u", 'u'},
      {"v", 'v'},   {"ui", 'v'},   {"iu", 'q'},   {"ei", 'w'},  {"uan", 'r'}, {"ue", 't'},
      {"ve", 't'},  {"un", 'y'},   {"ie", 'p'},   {"ong", 's'}, {"iong", 's'},{"ai", 'd'},
      {"en", 'f'},  {"eng", 'g'},  {"ang", 'h'},  {"an", 'j'},  {"uai", 'k'}, {"ing", 'k'},
      {"uang", 'l'},{"iang", 'l'}, {"ou", 'z'},   {"ua", 'x'},  {"ia", 'x'},  {"ao", 'c'},
      {"in", 'b'},  {"iao", 'n'},  {"ian", 'm'},
  };
  return kMap;
}

}  // namespace

XiaoheEncoder::ShapeMap XiaoheEncoder::parseShapesContent(const std::string &content) {
  ShapeMap shapes;
  std::istringstream iss(content);
  std::string line;
  while (std::getline(iss, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::string trimmed = trimAscii(line);
    if (trimmed.empty() || trimmed.front() == '#') {
      continue;
    }
    const std::size_t tab = line.find('\t');
    if (tab == std::string::npos) {
      continue;
    }
    const std::string ch = line.substr(0, tab);
    const std::string codesCol = line.substr(tab + 1);
    if (ch.empty() || codesCol.empty()) {
      continue;
    }
    std::vector<std::string> codes;
    std::size_t pos = 0;
    while (pos <= codesCol.size()) {
      const std::size_t comma = codesCol.find(',', pos);
      const std::string piece =
          trimAscii(comma == std::string::npos ? codesCol.substr(pos) : codesCol.substr(pos, comma - pos));
      if (piece.size() == 2 && std::isalpha(static_cast<unsigned char>(piece[0])) &&
          std::isalpha(static_cast<unsigned char>(piece[1]))) {
        codes.push_back({static_cast<char>(std::tolower(static_cast<unsigned char>(piece[0]))),
                         static_cast<char>(std::tolower(static_cast<unsigned char>(piece[1])))});
      }
      if (comma == std::string::npos) {
        break;
      }
      pos = comma + 1;
    }
    if (!codes.empty()) {
      shapes[ch] = std::move(codes);
    }
  }
  return shapes;
}

XiaoheEncoder::ShapeMap XiaoheEncoder::loadShapesFromFile(const std::filesystem::path &path) {
  std::error_code ec;
  if (path.empty() || !std::filesystem::is_regular_file(path, ec) || ec) {
    return {};
  }
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs) {
    spdlog::warn("XiaoheEncoder: 打开鹤形码表失败 {}", path.string());
    return {};
  }
  std::ostringstream oss;
  oss << ifs.rdbuf();
  return parseShapesContent(oss.str());
}

std::size_t XiaoheEncoder::utf8CodepointCount(const std::string &utf8) {
  std::size_t count = 0;
  for (unsigned char c : utf8) {
    if ((c & 0xC0u) != 0x80u) {
      ++count;
    }
  }
  return count;
}

std::optional<std::string> XiaoheEncoder::pinyinToDoublePinyin(const std::string &syllable) {
  const std::string py = normalizeSyllable(syllable);
  if (py.empty()) {
    return std::nullopt;
  }

  const auto &zeros = zeroInitialMap();
  if (const auto it = zeros.find(py); it != zeros.end()) {
    return it->second;
  }

  char initKey = '\0';
  std::string finalPart;
  if (py.rfind("zh", 0) == 0) {
    initKey = 'v';
    finalPart = py.substr(2);
  } else if (py.rfind("ch", 0) == 0) {
    initKey = 'i';
    finalPart = py.substr(2);
  } else if (py.rfind("sh", 0) == 0) {
    initKey = 'u';
    finalPart = py.substr(2);
  } else {
    if (!std::isalpha(static_cast<unsigned char>(py[0]))) {
      return std::nullopt;
    }
    initKey = py[0];
    finalPart = py.substr(1);
  }

  const auto &finals = finalsMap();
  const auto fit = finals.find(finalPart);
  if (fit == finals.end()) {
    return std::nullopt;
  }
  return std::string{initKey, fit->second};
}

std::optional<std::string> XiaoheEncoder::encodeWord(const std::vector<std::string> &syllables) {
  if (syllables.size() < 2) {
    return std::nullopt;
  }
  std::vector<std::string> sps;
  sps.reserve(syllables.size());
  for (const auto &syl : syllables) {
    const auto sp = pinyinToDoublePinyin(syl);
    if (!sp.has_value() || sp->size() != 2) {
      return std::nullopt;
    }
    sps.push_back(*sp);
  }

  const std::size_t n = sps.size();
  if (n == 2) {
    return sps[0] + sps[1];
  }
  if (n == 3) {
    return std::string{sps[0][0], sps[1][0], sps[2][0], sps[2][1]};
  }
  return std::string{sps[0][0], sps[1][0], sps[2][0], sps.back()[0]};
}

std::vector<DictionaryEntry> XiaoheEncoder::buildXiaoheEntries(const std::vector<DictionaryEntry> &baseEntries,
                                                                 const ShapeMap &shapes,
                                                                 std::size_t maxWordCount) {
  std::vector<DictionaryEntry> out;
  std::unordered_set<std::string> seenPairs;  // "surface\tcode4"

  std::vector<std::size_t> wordIndices;
  wordIndices.reserve(baseEntries.size());

  for (std::size_t i = 0; i < baseEntries.size(); ++i) {
    const auto &entry = baseEntries[i];
    if (entry.surfaceForm.empty() || entry.pinyinFull.empty()) {
      continue;
    }
    const std::size_t cpCount = utf8CodepointCount(entry.surfaceForm);
    if (cpCount == 1) {
      const auto shapeIt = shapes.find(entry.surfaceForm);
      if (shapeIt == shapes.end()) {
        continue;
      }
      const std::string &syl = entry.pinyinSyllables.empty() ? entry.pinyinFull : entry.pinyinSyllables;
      const auto syls = splitWhitespace(syl);
      if (syls.size() != 1) {
        continue;
      }
      const auto sp = pinyinToDoublePinyin(syls[0]);
      if (!sp.has_value()) {
        continue;
      }
      for (std::size_t shIdx = 0; shIdx < shapeIt->second.size(); ++shIdx) {
        const std::string code4 = *sp + shapeIt->second[shIdx];
        const std::string key = entry.surfaceForm + "\t" + code4;
        if (!seenPairs.insert(key).second) {
          continue;
        }
        DictionaryEntry outEntry;
        outEntry.surfaceForm = entry.surfaceForm;
        outEntry.pinyinFull = code4;
        outEntry.frequencyWeight = std::max(0.0, entry.frequencyWeight - static_cast<double>(shIdx));
        out.push_back(std::move(outEntry));
      }
    } else if (cpCount >= 2 && maxWordCount > 0) {
      wordIndices.push_back(i);
    }
  }

  if (maxWordCount > 0 && !wordIndices.empty()) {
    std::stable_sort(wordIndices.begin(), wordIndices.end(), [&](std::size_t a, std::size_t b) {
      return baseEntries[a].frequencyWeight > baseEntries[b].frequencyWeight;
    });

    std::size_t keptWords = 0;
    for (const std::size_t idx : wordIndices) {
      if (keptWords >= maxWordCount) {
        break;
      }
      const auto &entry = baseEntries[idx];
      if (entry.pinyinSyllables.empty()) {
        continue;
      }
      const std::size_t cpCount = utf8CodepointCount(entry.surfaceForm);
      const auto syls = splitWhitespace(entry.pinyinSyllables);
      if (syls.size() != cpCount) {
        continue;
      }
      const auto code4 = encodeWord(syls);
      if (!code4.has_value()) {
        continue;
      }
      ++keptWords;
      const std::string key = entry.surfaceForm + "\t" + *code4;
      if (!seenPairs.insert(key).second) {
        continue;
      }
      DictionaryEntry outEntry;
      outEntry.surfaceForm = entry.surfaceForm;
      outEntry.pinyinFull = *code4;
      outEntry.frequencyWeight = entry.frequencyWeight;
      out.push_back(std::move(outEntry));
    }
  }

  return out;
}

}  // namespace babel::fastpath
