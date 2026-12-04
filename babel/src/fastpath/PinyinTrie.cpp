#include "babel/src/fastpath/PinyinTrie.h"

#include <algorithm>
#include <queue>

namespace babel::fastpath {

namespace {

/// 统计 UTF-8 字符串中的 Unicode 码点个数（用于准确区分单字与词组，兼容扩展区 4 字节汉字）。
std::size_t countUtf8CodePoints(const std::string &utf8) {
  std::size_t count = 0;
  for (const unsigned char ch : utf8) {
    if ((ch & 0xC0) != 0x80) {
      ++count;
    }
  }
  return count;
}

struct HeapComparator {
  bool operator()(const PinyinTrie::TrieMatch &a, const PinyinTrie::TrieMatch &b) const {
    return a.weight > b.weight;  // 最小堆：堆顶为当前 Top-K 中权重最小者
  }
};

using MatchMinHeap =
    std::priority_queue<PinyinTrie::TrieMatch, std::vector<PinyinTrie::TrieMatch>, HeapComparator>;

void pushTopK(MatchMinHeap &heap, std::size_t maxResults, PinyinTrie::TrieMatch candidate) {
  if (maxResults == 0) {
    return;
  }
  if (heap.size() < maxResults) {
    heap.push(std::move(candidate));
  } else if (candidate.weight > heap.top().weight) {
    heap.pop();
    heap.push(std::move(candidate));
  }
}

std::vector<PinyinTrie::TrieMatch> drainHeapDescending(MatchMinHeap &heap) {
  std::vector<PinyinTrie::TrieMatch> out;
  out.reserve(heap.size());
  while (!heap.empty()) {
    out.push_back(heap.top());
    heap.pop();
  }
  std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
    if (a.weight != b.weight) {
      return a.weight > b.weight;
    }
    if (a.matchedPinyin.size() != b.matchedPinyin.size()) {
      return a.matchedPinyin.size() < b.matchedPinyin.size();
    }
    return a.surfaceForm < b.surfaceForm;
  });
  return out;
}

}  // namespace

PinyinTrie::PinyinTrie() : m_fullRoot(std::make_unique<TrieNode>()) {}

PinyinTrie::~PinyinTrie() = default;

void PinyinTrie::insert(TrieNode *root, const std::string &key, const std::string &surfaceForm, double weight) {
  if (key.empty() || surfaceForm.empty()) {
    return;
  }
  TrieNode *node = root;
  for (const char ch : key) {
    auto &child = node->children[ch];
    if (!child) {
      child = std::make_unique<TrieNode>();
    }
    node = child.get();
  }
  if (countUtf8CodePoints(surfaceForm) <= 1) {
    node->charCandidates.emplace_back(surfaceForm, weight);
  } else {
    node->wordCandidates.emplace_back(surfaceForm, weight);
  }
}

void PinyinTrie::finalizeNode(TrieNode *node) {
  if (!node) {
    return;
  }
  const auto sortDesc = [](std::vector<std::pair<std::string, double>> &vec) {
    if (vec.size() > 1) {
      std::sort(vec.begin(), vec.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    }
  };
  sortDesc(node->charCandidates);
  sortDesc(node->wordCandidates);

  node->maxCharSubtreeWeight = node->charCandidates.empty() ? -1.0 : node->charCandidates.front().second;
  node->maxWordSubtreeWeight = node->wordCandidates.empty() ? -1.0 : node->wordCandidates.front().second;

  for (auto &[ch, child] : node->children) {
    finalizeNode(child.get());
    node->maxCharSubtreeWeight = std::max(node->maxCharSubtreeWeight, child->maxCharSubtreeWeight);
    node->maxWordSubtreeWeight = std::max(node->maxWordSubtreeWeight, child->maxWordSubtreeWeight);
  }
  node->maxTotalSubtreeWeight = std::max(node->maxCharSubtreeWeight, node->maxWordSubtreeWeight);
}

void PinyinTrie::build(const std::vector<DictionaryEntry> &entries) {
  m_fullRoot = std::make_unique<TrieNode>();
  for (const auto &entry : entries) {
    if (!entry.pinyinFull.empty()) {
      insert(m_fullRoot.get(), entry.pinyinFull, entry.surfaceForm, entry.frequencyWeight);
    }
  }
  finalizeNode(m_fullRoot.get());
}

const PinyinTrie::TrieNode *PinyinTrie::findNode(const std::string &prefix) const {
  if (!m_fullRoot) {
    return nullptr;
  }
  const TrieNode *node = m_fullRoot.get();
  for (const char ch : prefix) {
    const auto it = node->children.find(ch);
    if (it == node->children.end()) {
      return nullptr;
    }
    node = it->second.get();
  }
  return node;
}

std::vector<PinyinTrie::TrieMatch> PinyinTrie::queryByFullPinyin(const std::string &pinyin, std::size_t maxResults,
                                                                  std::size_t maxOverreach) const {
  if (maxResults == 0) {
    return {};
  }
  const TrieNode *rootNode = findNode(pinyin);
  if (!rootNode) {
    return {};
  }

  if (maxOverreach == 0) {
    std::vector<TrieMatch> exact;
    exact.reserve(std::min(maxResults, rootNode->charCandidates.size() + rootNode->wordCandidates.size()));
    std::size_t ci = 0;
    std::size_t wi = 0;
    while (exact.size() < maxResults &&
           (ci < rootNode->charCandidates.size() || wi < rootNode->wordCandidates.size())) {
      const bool takeChar = (wi >= rootNode->wordCandidates.size()) ||
                            (ci < rootNode->charCandidates.size() &&
                             rootNode->charCandidates[ci].second >= rootNode->wordCandidates[wi].second);
      if (takeChar) {
        exact.push_back(TrieMatch{rootNode->charCandidates[ci].first, pinyin,
                                  rootNode->charCandidates[ci].second, true, true});
        ++ci;
      } else {
        exact.push_back(TrieMatch{rootNode->wordCandidates[wi].first, pinyin,
                                  rootNode->wordCandidates[wi].second, true, false});
        ++wi;
      }
    }
    return exact;
  }

  MatchMinHeap heap;
  std::string currentKey = pinyin;

  auto dfs = [&](auto &self, const TrieNode *node, std::size_t depth) -> void {
    if (!node || depth > maxOverreach) {
      return;
    }
    if (heap.size() >= maxResults && node->maxTotalSubtreeWeight <= heap.top().weight) {
      return;
    }
    const bool isExact = (depth == 0);
    for (const auto &[surface, weight] : node->charCandidates) {
      if (heap.size() >= maxResults && weight <= heap.top().weight) {
        break;
      }
      pushTopK(heap, maxResults, TrieMatch{surface, currentKey, weight, isExact, true});
    }
    for (const auto &[surface, weight] : node->wordCandidates) {
      if (heap.size() >= maxResults && weight <= heap.top().weight) {
        break;
      }
      pushTopK(heap, maxResults, TrieMatch{surface, currentKey, weight, isExact, false});
    }
    if (depth >= maxOverreach || node->children.empty()) {
      return;
    }
    std::vector<std::pair<char, const TrieNode *>> orderedChildren;
    orderedChildren.reserve(node->children.size());
    for (const auto &[ch, child] : node->children) {
      orderedChildren.emplace_back(ch, child.get());
    }
    std::sort(orderedChildren.begin(), orderedChildren.end(),
              [](const auto &a, const auto &b) {
                return a.second->maxTotalSubtreeWeight > b.second->maxTotalSubtreeWeight;
              });
    for (const auto &[ch, child] : orderedChildren) {
      if (heap.size() >= maxResults && child->maxTotalSubtreeWeight <= heap.top().weight) {
        break;
      }
      currentKey.push_back(ch);
      self(self, child, depth + 1);
      currentKey.pop_back();
    }
  };

  dfs(dfs, rootNode, 0);
  return drainHeapDescending(heap);
}

PinyinTrie::PrefixSplitResult PinyinTrie::queryPrefixSplit(const std::string &pinyin, std::size_t maxChars,
                                                           std::size_t maxWords, std::size_t maxOverreach) const {
  PrefixSplitResult result;
  if (maxOverreach == 0 || (maxChars == 0 && maxWords == 0)) {
    return result;
  }
  const TrieNode *rootNode = findNode(pinyin);
  if (!rootNode || rootNode->children.empty()) {
    return result;
  }

  MatchMinHeap charHeap;
  MatchMinHeap wordHeap;
  std::string currentKey = pinyin;

  auto collectBranchBound = [&](auto &self, const TrieNode *node, std::size_t depth, bool collectChars) -> void {
    if (!node || depth > maxOverreach) {
      return;
    }
    const std::size_t limit = collectChars ? maxChars : maxWords;
    MatchMinHeap &targetHeap = collectChars ? charHeap : wordHeap;
    const double subtreeMax = collectChars ? node->maxCharSubtreeWeight : node->maxWordSubtreeWeight;
    if (subtreeMax < 0.0) {
      return;
    }
    if (targetHeap.size() >= limit && subtreeMax <= targetHeap.top().weight) {
      return;
    }

    if (depth >= 1) {
      const auto &candidates = collectChars ? node->charCandidates : node->wordCandidates;
      for (const auto &[surface, weight] : candidates) {
        if (targetHeap.size() >= limit && weight <= targetHeap.top().weight) {
          break;
        }
        pushTopK(targetHeap, limit, TrieMatch{surface, currentKey, weight, false, collectChars});
      }
    }
    if (depth >= maxOverreach || node->children.empty()) {
      return;
    }

    std::vector<std::pair<char, const TrieNode *>> orderedChildren;
    orderedChildren.reserve(node->children.size());
    for (const auto &[ch, child] : node->children) {
      const double childMax = collectChars ? child->maxCharSubtreeWeight : child->maxWordSubtreeWeight;
      if (childMax >= 0.0) {
        orderedChildren.emplace_back(ch, child.get());
      }
    }
    std::sort(orderedChildren.begin(), orderedChildren.end(),
              [collectChars](const auto &a, const auto &b) {
                const double wa = collectChars ? a.second->maxCharSubtreeWeight : a.second->maxWordSubtreeWeight;
                const double wb = collectChars ? b.second->maxCharSubtreeWeight : b.second->maxWordSubtreeWeight;
                return wa > wb;
              });
    for (const auto &[ch, child] : orderedChildren) {
      const double childMax = collectChars ? child->maxCharSubtreeWeight : child->maxWordSubtreeWeight;
      if (targetHeap.size() >= limit && childMax <= targetHeap.top().weight) {
        break;
      }
      currentKey.push_back(ch);
      self(self, child, depth + 1, collectChars);
      currentKey.pop_back();
    }
  };

  if (maxChars > 0) {
    collectBranchBound(collectBranchBound, rootNode, 0, true);
    result.singleChars = drainHeapDescending(charHeap);
  }
  if (maxWords > 0) {
    collectBranchBound(collectBranchBound, rootNode, 0, false);
    result.multiWords = drainHeapDescending(wordHeap);
  }
  return result;
}

std::vector<PinyinTrie::TrieMatch> PinyinTrie::queryExactFullPinyin(const std::string &pinyin,
                                                                    std::size_t maxResults) const {
  return queryByFullPinyin(pinyin, maxResults, 0);
}

std::vector<PinyinTrie::PrefixEdge> PinyinTrie::findPrefixEdges(std::string_view text, std::size_t startPos,
                                                                std::size_t maxPerEdgeChars,
                                                                std::size_t maxPerEdgeWords) const {
  std::vector<PrefixEdge> edges;
  if (!m_fullRoot || startPos >= text.size() || (maxPerEdgeChars == 0 && maxPerEdgeWords == 0)) {
    return edges;
  }

  const TrieNode *node = m_fullRoot.get();
  for (std::size_t pos = startPos; pos < text.size(); ++pos) {
    const auto it = node->children.find(text[pos]);
    if (it == node->children.end()) {
      break;
    }
    node = it->second.get();

    const std::size_t charLimit = std::min(maxPerEdgeChars, node->charCandidates.size());
    const std::size_t wordLimit = std::min(maxPerEdgeWords, node->wordCandidates.size());
    if (charLimit == 0 && wordLimit == 0) {
      continue;
    }

    PrefixEdge edge;
    edge.endPos = pos + 1;
    edge.chars.reserve(charLimit);
    for (std::size_t i = 0; i < charLimit; ++i) {
      edge.chars.push_back(node->charCandidates[i]);
    }
    edge.words.reserve(wordLimit);
    for (std::size_t i = 0; i < wordLimit; ++i) {
      edge.words.push_back(node->wordCandidates[i]);
    }
    edges.push_back(std::move(edge));
  }
  return edges;
}

}  // namespace babel::fastpath
