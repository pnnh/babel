#!/usr/bin/env python3
"""
构建 Babel 高频英文表层词形词频表（方案 A+C）。

数据源组合：
1. wordfreq（多源真实英语表层词形及 Zipf 词频，天然覆盖全部规则/不规则屈折变形）
2. 精选现代开发 / 职场 / 技术高频词与缩写白名单
3. 原 dicts/COCA60000.txt 词元尾部兜底并集

输出：
- babel/content/dictionaries/common-english-words.txt（word<TAB>weight，按真实词频降序）
- babel/content/dictionaries/NOTICE-english-wordfreq.txt（开源许可与数据致谢）

运行方式（无需污染项目环境）：
  uv run --with wordfreq --with lemminflect python3 dicts/scripts/build_english_wordforms.py
"""

from __future__ import annotations

import math
from pathlib import Path
import re

from lemminflect import getAllInflections, getAllLemmas
from wordfreq import iter_wordlist, zipf_frequency

REPO_ROOT = Path(__file__).resolve().parents[2]
COCA_PATH = REPO_ROOT / "dicts/COCA60000.txt"
PINYIN_8105_PATH = REPO_ROOT / "babel/content/dictionaries/8105.dict.yaml"
OUT_WORDS_PATH = REPO_ROOT / "babel/content/dictionaries/common-english-words.txt"
OUT_NOTICE_PATH = REPO_ROOT / "babel/content/dictionaries/NOTICE-english-wordfreq.txt"

TARGET_MAX_WORDS = 115_000
MIN_REQUIRED_WORDS = 100_000
MAX_REQUIRED_WORDS = 120_000
MAX_PINYIN_SYLLABLE_OVERLAP = 80
VALID_WORD_RE = re.compile(r"^[a-z]+$")
TRIPLE_REPEAT_RE = re.compile(r"(.)\1\1")
ALLOWED_SINGLE_CHARS = frozenset({"a", "i"})

# 剔除 COCA60000 中残留的纯汉语拼音/外来音译/拟声短串，避免抢占全拼/国罗第一候选
EXCLUDED_NON_ENGLISH_TOKENS: frozenset[str] = frozenset({
    "hao", "tian", "guan", "sheng", "ling", "wen", "fen", "lei", "ka", "po", "sen", "sou", "ya", "ye",
    "xian", "xiang", "yas", "fei", "chang", "zzzz", "aik", "ni", "wo", "de", "ma", "hong", "kong",
})

PRODUCTIVE_PREFIXES: tuple[str, ...] = (
    "un", "re", "non", "pre", "post", "dis", "mis", "sub", "super", "over", "under", "out",
    "inter", "intra", "multi", "auto", "anti", "co", "micro", "macro", "semi", "mega", "mini",
    "self", "de", "ex", "hyper", "ultra", "trans", "counter", "cross", "bi", "tri", "mono",
    "poly", "tele", "cyber", "bio", "eco", "geo", "neo", "pseudo", "quasi", "retro", "mid",
    "up", "down", "back", "fore",
)

PRODUCTIVE_SUFFIXES: tuple[str, ...] = (
    "s", "es", "ed", "d", "ing", "er", "ers", "est", "ly", "ness", "ment", "ments",
    "able", "ible", "ably", "ibly", "ful", "less", "ity", "ities", "ize", "izes", "ized",
    "izing", "ise", "ises", "ised", "ising", "ation", "ations", "ition", "itions", "tion",
    "tions", "sion", "sions", "al", "ally", "ic", "ical", "ically", "ive", "ively", "iveness",
    "ous", "ously", "ousness", "ist", "ists", "ism", "isms", "ship", "ships", "hood",
    "ward", "wards", "wise", "like", "ish", "y", "ier", "iest", "ily", "iness", "dom", "ry",
    "ery", "ary", "ory", "ee", "ees", "or", "ors", "ant", "ants", "ent", "ents", "ance",
    "ence", "age", "ages",
)

# 现代开发、系统编程、AI、Web 与职场日常高频词与缩写（保底赋予高频 Zipf >= 4.35）
TECH_AND_WORKPLACE_WORDS: tuple[str, ...] = (
    # 核心协议与技术缩写
    "api", "apis", "sdk", "sdks", "cli", "gui", "ui", "ux", "ip", "ips", "tcp", "udp",
    "dns", "ssh", "tls", "ssl", "http", "https", "url", "urls", "uri", "json", "yaml",
    "yml", "xml", "toml", "csv", "tsv", "sql", "nosql", "orm", "rpc", "grpc", "ipc",
    "ai", "llm", "llms", "ml", "nlp", "rag", "gpu", "gpus", "cpu", "cpus", "ram", "ssd",
    "fps", "svg", "png", "jpg", "jpeg", "webp", "pdf", "utf", "ascii", "regex", "cron",
    "wasm", "ide", "os", "vm", "vms", "ci", "cd", "pr", "prs", "qa", "ok", "hi",
    # 常见语言与生态
    "cpp", "cxx", "cmake", "xcode", "swift", "kotlin", "rust", "golang", "python",
    "typescript", "javascript", "nodejs", "react", "vue", "qml", "qt", "sqlite",
    "docker", "kubernetes", "git", "github", "gitlab", "linux", "macos", "unix",
    "homebrew", "vcpkg", "pytest", "gtest", "ctest",
    # 工程开发动词与词形（完整屈折）
    "async", "await", "awaited", "awaiting", "sync", "synced", "syncing",
    "config", "configs", "configured", "configuring", "reconfigure", "reconfigured",
    "debug", "debugs", "debugged", "debugging", "debugger", "debuggers",
    "deploy", "deploys", "deployed", "deploying", "deployment", "deployments",
    "refactor", "refactors", "refactored", "refactoring",
    "compile", "compiles", "compiled", "compiling", "compiler", "compilers",
    "serialize", "serializes", "serialized", "serializing", "serialization",
    "deserialize", "deserializes", "deserialized", "deserializing", "deserialization",
    "parse", "parses", "parsed", "parsing", "parser", "parsers",
    "tokenize", "tokenizes", "tokenized", "tokenizing", "tokenizer", "tokens",
    "cache", "caches", "cached", "caching", "prefetch", "prefetched", "prefetching",
    "benchmark", "benchmarks", "benchmarked", "benchmarking",
    "implement", "implements", "implemented", "implementing", "implementation",
    "analyze", "analyzes", "analyzed", "analyzing",
    "optimize", "optimizes", "optimized", "optimizing", "optimization",
    "validate", "validates", "validated", "validating", "validation",
    "initialize", "initializes", "initialized", "initializing", "initialization",
    "integrate", "integrates", "integrated", "integrating", "integration",
    "deduplicate", "deduplicates", "deduplicated", "deduplicating", "deduplication",
    "rerank", "reranks", "reranked", "reranking", "reranker",
    # 架构与职场名词
    "frontend", "backend", "fullstack", "microservice", "microservices",
    "webhook", "webhooks", "endpoint", "endpoints", "middleware", "middlewares",
    "payload", "payloads", "schema", "schemas", "latency", "throughput", "concurrency",
    "mutex", "mutexes", "thread", "threads", "multithreaded", "coroutine", "coroutines",
    "daemon", "daemons", "sandbox", "sandboxes", "sandboxed", "socket", "sockets",
    "plugin", "plugins", "addon", "addons", "workspace", "workspaces", "repo", "repos",
    "commit", "commits", "committed", "committing", "branch", "branches", "branched",
    "merge", "merges", "merged", "merging", "rebase", "rebased", "rebasing",
    "lint", "linter", "linters", "linting", "formatter", "changelog", "roadmap",
    "hotfix", "rollback", "downtime", "uptime", "telemetry", "metrics", "observability",
    "prompt", "prompts", "prompted", "prompting", "embedding", "embeddings",
    "inference", "inferencing", "quantization", "quantized", "finetune", "finetuning",
    "markdown", "emoji", "emojis", "todo", "todos", "readme", "workflow", "workflows",
    "dev", "devs", "ops", "devops", "env", "envs", "var", "vars", "arg", "args",
    "cfg", "tmp", "bin", "lib", "libs", "pkg", "pkgs", "src", "buf", "idx", "len",
    "str", "ptr", "err", "req", "res", "val", "struct", "structs", "enum", "enums",
    "impl", "const", "tuple", "tuples", "hashmap", "trie", "tries",
)


def is_clean_wordform(w: str) -> bool:
    if not VALID_WORD_RE.fullmatch(w):
        return False
    if len(w) == 1 and w not in ALLOWED_SINGLE_CHARS:
        return False
    if len(w) > 36:
        return False
    if TRIPLE_REPEAT_RE.search(w):
        return False
    if w in EXCLUDED_NON_ENGLISH_TOKENS:
        return False
    return True


def zipf_to_weight(zipf: float) -> int:
    # 将 Zipf (约 2.0~7.8) 映射为 [1, ~600000]，与中文词库权重同一量级
    return max(1, int(round(math.pow(10.0, zipf - 2.0))))


def main() -> None:
    word_weights: dict[str, int] = {}

    # 预先基于清洗后的 COCA60000 + TECH_AND_WORKPLACE_WORDS 构建现代英语词元与全量屈折屈表，
    # 彻底剔除过宽词典或专名音译带来的汉语拼音音节与非英语噪声
    coca_words: list[str] = []
    seen_coca: set[str] = set()
    if COCA_PATH.exists():
        for line in COCA_PATH.read_text(encoding="utf-8").splitlines():
            w = line.strip().lower()
            if w and is_clean_wordform(w) and w not in seen_coca:
                seen_coca.add(w)
                coca_words.append(w)

    known_lemmas = seen_coca | set(TECH_AND_WORKPLACE_WORDS)
    known_forms = set(known_lemmas)
    for lemma in known_lemmas:
        for forms in getAllInflections(lemma).values():
            for form in forms:
                fl = form.lower()
                if is_clean_wordform(fl):
                    known_forms.add(fl)

    def is_productive_english(w: str) -> bool:
        if w in known_forms:
            return True
        for vals in getAllLemmas(w).values():
            if any(l.lower() in known_lemmas for l in vals):
                return True
        for pre in PRODUCTIVE_PREFIXES:
            if w.startswith(pre) and len(w) - len(pre) >= 3:
                if w[len(pre):] in known_forms:
                    return True
        if len(w) >= 5:
            for suf in PRODUCTIVE_SUFFIXES:
                if w.endswith(suf) and len(w) - len(suf) >= 3:
                    stem = w[:-len(suf)]
                    if stem in known_forms or (stem + "e") in known_lemmas:
                        return True
                    if stem.endswith("i") and (stem[:-1] + "y") in known_lemmas:
                        return True
                    if len(stem) >= 4 and stem[-1] == stem[-2] and stem[:-1] in known_lemmas:
                        return True
        if len(w) >= 6:
            for split_idx in range(3, len(w) - 2):
                if w[:split_idx] in known_lemmas and w[split_idx:] in known_forms:
                    return True
        return False

    # 1. 从 wordfreq 'large' 读取真实表层词形及 Zipf 词频，全词长统一执行现代英语构词校验
    candidates: list[tuple[str, float]] = []
    for raw in iter_wordlist("en", wordlist="large"):
        w = raw.strip().lower()
        if not is_clean_wordform(w):
            continue
        z = float(zipf_frequency(w, "en"))
        if z <= 0.0:
            continue
        if not is_productive_english(w):
            continue
        candidates.append((w, z))

    candidates.sort(key=lambda item: (-item[1], item[0]))
    for w, z in candidates[:TARGET_MAX_WORDS]:
        word_weights[w] = zipf_to_weight(z)

    # 2. 合并精选现代 IT / 职场高频词与缩写（保底 zipf >= 4.35 -> weight >= 224）
    min_tech_weight = zipf_to_weight(4.35)
    for w in TECH_AND_WORKPLACE_WORDS:
        if not is_clean_wordform(w):
            continue
        z = float(zipf_frequency(w, "en"))
        w_weight = max(min_tech_weight, zipf_to_weight(z) if z > 0.0 else min_tech_weight)
        if w not in word_weights or w_weight > word_weights[w]:
            word_weights[w] = w_weight

    # 3. 保留原 COCA60000 兜底并集，确保零遗漏历史书面词元
    if coca_words:
        total_coca = len(coca_words)
        for idx, w in enumerate(coca_words):
            if w not in word_weights:
                # 兜底低权梯度（1..50），按原 COCA 顺序保留相对优先级
                fallback_weight = max(1, 1 + int(round(49.0 * (total_coca - idx) / max(1, total_coca))))
                word_weights[w] = fallback_weight

    # 4. 统一按真实权重降序、字典序升序输出，并控制上限不超过 115,000 条
    sorted_items = sorted(word_weights.items(), key=lambda kv: (-kv[1], kv[0]))
    if len(sorted_items) > TARGET_MAX_WORDS:
        sorted_items = sorted_items[:TARGET_MAX_WORDS]

    assert MIN_REQUIRED_WORDS <= len(sorted_items) <= MAX_REQUIRED_WORDS, (
        f"Unexpected word count: {len(sorted_items)}"
    )

    lines = [
        "# Babel 常用英文表层词形词频表（word<TAB>weight，按真实语料词频降序）",
        "# 数据来源：wordfreq (CC-BY-SA 4.0) + 现代 IT/职场高频词 + COCA60000 兜底并集",
        "# 由 dicts/scripts/build_english_wordforms.py 自动生成，请勿手工改动",
    ]
    lines.extend(f"{word}\t{weight}" for word, weight in sorted_items)
    OUT_WORDS_PATH.write_text("\n".join(lines) + "\n", encoding="utf-8")

    notice_text = (
        "Third-Party Data Notice — English Wordform Frequency Table (common-english-words.txt)\n"
        "===================================================================================\n\n"
        "The bundled English wordform list (`common-english-words.txt`) includes surface-form\n"
        "frequencies derived from `wordfreq` (https://github.com/rspeer/wordfreq),\n"
        "combined with curated technical terminology and fallback lemmas from `COCA60000.txt`.\n\n"
        "- `wordfreq` source code: Apache License 2.0\n"
        "- `wordfreq` frequency data: Creative Commons Attribution-ShareAlike 4.0 (CC-BY-SA 4.0)\n"
        "  https://creativecommons.org/licenses/by-sa/4.0/\n"
    )
    OUT_NOTICE_PATH.write_text(notice_text, encoding="utf-8")

    # 5. 自检核心覆盖与体积
    word_set = {w for w, _ in sorted_items}
    must_have = (
        "is", "are", "was", "were", "been", "goes", "went", "gone",
        "writes", "wrote", "written", "writing", "buys", "bought", "buying",
        "teaches", "taught", "builds", "built",
        "develops", "developed", "developing", "developer", "developers",
        "studies", "studied", "systems", "children", "mice", "happier", "happiest",
        "analyzes", "analyzed", "analyzing", "implements", "implemented", "implementing",
        "api", "sdk", "cli", "ui", "ux", "ip", "ai", "llm", "docker", "github",
        "async", "config", "refactor", "frontend", "backend", "webhook",
    )
    missing = [w for w in must_have if w not in word_set]
    assert not missing, f"Missing critical words: {missing}"

    forbidden = (
        "xian", "xiang", "yas", "fei", "chang", "zzzz",
        "aik", "ni", "wo", "de", "ma", "hong", "kong", "hao",
    )
    leaked = [w for w in forbidden if w in word_set]
    assert not leaked, f"Leaked non-English/Pinyin tokens: {leaked}"

    if PINYIN_8105_PATH.exists():
        py_syllables: set[str] = set()
        for line in PINYIN_8105_PATH.read_text(encoding="utf-8").splitlines():
            if "\t" in line and not line.startswith("#"):
                parts = line.split("\t")
                if len(parts) >= 2:
                    syl = parts[1].strip().lower()
                    if syl.isalpha():
                        py_syllables.add(syl)
        py_overlap = sorted(w for w in py_syllables if w in word_set)
        assert len(py_overlap) <= MAX_PINYIN_SYLLABLE_OVERLAP, (
            f"Too many Pinyin syllable collisions ({len(py_overlap)}): {py_overlap}"
        )
        print(f"Pinyin syllable overlap: {len(py_overlap)} / {len(py_syllables)}")

    file_size = OUT_WORDS_PATH.stat().st_size
    assert file_size < 2_200_000, f"Output file too large: {file_size}"

    print(f"Built {OUT_WORDS_PATH} ({len(sorted_items)} words, {file_size / 1024:.1f} KiB)")
    print(f"Wrote {OUT_NOTICE_PATH}")


if __name__ == "__main__":
    main()
