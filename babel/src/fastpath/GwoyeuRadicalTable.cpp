#include "babel/src/fastpath/GwoyeuRadicalTable.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace babel::fastpath {

namespace {

std::string trimAscii(std::string_view sv) {
  std::size_t start = 0;
  while (start < sv.size() && (sv[start] == ' ' || sv[start] == '\t' || sv[start] == '\r')) {
    ++start;
  }
  std::size_t end = sv.size();
  while (end > start && (sv[end - 1] == ' ' || sv[end - 1] == '\t' || sv[end - 1] == '\r')) {
    --end;
  }
  return std::string(sv.substr(start, end - start));
}

}  // namespace

GwoyeuRadicalTable GwoyeuRadicalTable::parseContent(const std::string &content) {
  GwoyeuRadicalTable table;
  std::size_t pos = 0;
  while (pos < content.size()) {
    std::size_t lineEnd = content.find('\n', pos);
    if (lineEnd == std::string::npos) {
      lineEnd = content.size();
    }
    std::string_view rawLine(content.data() + pos, lineEnd - pos);
    pos = lineEnd + 1;

    if (!rawLine.empty() && rawLine.back() == '\r') {
      rawLine.remove_suffix(1);
    }
    if (rawLine.empty() || rawLine.front() == '#') {
      continue;
    }

    const std::size_t tab1 = rawLine.find('\t');
    if (tab1 == std::string_view::npos) {
      continue;
    }
    const std::size_t tab2 = rawLine.find('\t', tab1 + 1);
    if (tab2 == std::string_view::npos || rawLine.find('\t', tab2 + 1) != std::string_view::npos) {
      continue;
    }

    const std::string ch = trimAscii(rawLine.substr(0, tab1));
    const std::string reading = trimAscii(rawLine.substr(tab1 + 1, tab2 - tab1 - 1));
    const std::string suffix = trimAscii(rawLine.substr(tab2 + 1));
    if (ch.empty() || reading.empty() || suffix.empty()) {
      continue;
    }

    if (reading == "*") {
      table.m_defaultSuffixes[ch] = suffix;
    } else {
      auto &vec = table.m_charReadings[ch];
      vec.emplace_back(reading, suffix);
      table.m_defaultSuffixes.try_emplace(ch, suffix);
    }
  }

  for (auto &[ch, vec] : table.m_charReadings) {
    if (vec.size() > 1) {
      std::sort(vec.begin(), vec.end(), [](const auto &a, const auto &b) {
        if (a.first.size() != b.first.size()) {
          return a.first.size() > b.first.size();
        }
        return a.first < b.first;
      });
    }
  }
  return table;
}

GwoyeuRadicalTable GwoyeuRadicalTable::loadFromFile(const std::filesystem::path &path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec) || ec) {
    return {};
  }
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs) {
    return {};
  }
  std::ostringstream oss;
  oss << ifs.rdbuf();
  return parseContent(oss.str());
}

bool GwoyeuRadicalTable::isRadicalStartChar(char lowerAscii) {
  switch (lowerAscii) {
    case 'b':
    case 'c':
    case 'd':
    case 'f':
    case 'j':
    case 'k':
    case 'm':
    case 'p':
    case 's':
    case 't':
    case 'v':
    case 'x':
    case 'z':
      return true;
    default:
      return false;
  }
}

std::string_view GwoyeuRadicalTable::extractLastUtf8Char(std::string_view utf8) {
  if (utf8.empty()) {
    return {};
  }
  std::size_t idx = utf8.size();
  while (idx > 0) {
    --idx;
    if ((static_cast<unsigned char>(utf8[idx]) & 0xC0u) != 0x80u) {
      return utf8.substr(idx);
    }
  }
  return {};
}

std::string GwoyeuRadicalTable::lookupSuffix(std::string_view surfaceForm, std::string_view pureCode) const {
  const std::string_view lastChar = extractLastUtf8Char(surfaceForm);
  if (lastChar.empty()) {
    return {};
  }
  const std::string key(lastChar);

  if (!pureCode.empty()) {
    const auto it = m_charReadings.find(key);
    if (it != m_charReadings.end()) {
      for (const auto &[reading, suffix] : it->second) {
        if (pureCode.size() >= reading.size() &&
            pureCode.substr(pureCode.size() - reading.size()) == reading) {
          return suffix;
        }
      }
    }
  }

  const auto defIt = m_defaultSuffixes.find(key);
  if (defIt != m_defaultSuffixes.end()) {
    return defIt->second;
  }
  return {};
}

}  // namespace babel::fastpath
