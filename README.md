# Babel —— AI 辅助英语输出混合输入法

Babel 是一款**全程本地离线运行**的桌面端双流混合输入法（支持独立 QML 工作台与 macOS 系统级 IMKit 输入法），面向希望在日常打字中高频练习英语主动表达的中文用户：**你可以随意输入存在瑕疵的英文、拼音/国罗/小鹤辅助词或其混杂草稿，慢流 AI 会在本地实时输出完整、自然且已纠错的地道英文整句并默认随 `Enter` 上屏，同时在下方附上简短中文核对提示（亦可按 `Alt/Option+Enter` 提交中文）**。

即使不加载任何本地大模型，Babel 也是一套完整、零延迟、多方案按需混输的离线中文/中英混输引擎。

---

## 目录

- [项目背景与设计理念](#项目背景与设计理念)
- [核心特性](#核心特性)
- [系统架构与仓库结构](#系统架构与仓库结构)
- [环境依赖与构建测试](#环境依赖与构建测试)
- [本地大模型配置（可选）](#本地大模型配置可选)
- [macOS 系统级输入法安装](#macos-系统级输入法安装)
- [日常用法与快捷键](#日常用法与快捷键)
- [词库构建与自定义扩展](#词库构建与自定义扩展)
- [常见问题（FAQ）](#常见问题faq)
- [隐私、开源许可与数据致谢](#隐私开源许可与数据致谢)

---

## 项目背景与设计理念

1. **传统英语学习与翻译输入法的痛点**：
   - 大量英语学习者长期处于“能看懂但写不出”的**主动输出瓶颈**；独立英语陪练 App 需要专门抽时间打开，摩擦力大、很难坚持。
   - 常规输入法自带的“翻译模式”普遍是**输中文、出英文**——用户大脑始终用中文思考，完全跳过了英语组句训练。
2. **习惯叠加 + 逆向输出范式（Habit Stacking）**：
   - **日常无痛嵌入**：把英语表达练习融合进每天最高频的桌面击键行为里，不改变日常聊天与办公节奏。
   - **逆向辅助输入流**：**输入英文草稿或中英/拼音混杂草稿 → 输出地道英文整句**。当你不确定某个英文词怎么写时，可无缝夹杂全拼、国罗或小鹤，慢流大模型会结合上下文整句意译并纠错为完整英文（如 *"wo today bu tai xiang work"* → 主输出 *"I don't really feel like working today."*，同时以中文核对句确认原意）。
3. **无模型同样好用**：不放置 GGUF 模型时，快流引擎（`C++23` + `PinyinTrie` + 上下文重排）依然完整工作，支持策略 A（原文默认保留 + 手动选词）与辅助方案分隔符零歧义直出。

> 更完整的产品动机与设计推演请参阅 [docs/IME.md](docs/IME.md)。

---

## 核心特性

### 1. 无模式切换中英混输与高频英文保护
- **统一分词与策略 A**：按空白及半/全角标点（含 `` ` ``）自动分词，刻意保留 `-`、`_`、`＿` 以保护英文复合词与代码标识符；未手动选词时默认保留用户输入文本。
- **11.5 万词形英文保护**：内置基于真实表层词形与词频的高频英文词表（`common-english-words.txt`，涵盖不规则/规则屈折变形及常见开发/职场缩写），任何命中高频英文的词元，`ExactEnglish` 恒居第 1 候选且按真实词频提供补全排序。

### 2. 多中文方案按需自由组合
可在设置面板独立开关以下方案（支持任意非全空组合，按 **英文 > 国罗 > 全拼 > 小鹤** 固定优先级排序且同词形自动去重）：

| 方案 | 随包词库规模 | 核心特点与交互设计 |
| :--- | :--- | :--- |
| **全拼（默认开启）** | `8105` 单字 + 白霜 1.0.6 Top 10 万词 | 统一 7 亿语料权重梯度；支持限深渐进前缀联想（`maxOverreach = 6`）与未登录多字连写 **DP 动态切分**（返回 Top 1–3 供 `Tab` / `1–3` 选词）。 |
| **国语罗马字 + 形码辅助** | 纯国罗 `8105` 单字 + Top 10 万词 + 按需康熙部首后缀 | 采用**音形分离**设计：~93.3% 高频词直打纯国罗即可唯一收窄到首位；重码单字或词组在词尾按需补 **1–4 位**正交康熙部首辅音（如 `aik` → `哎`、`aycl` → `爱`、`jehged` → `这个`）即可实时过滤至首项，按 `Tab` 或 `1` 确认；同时支持未登录纯国罗 DP 切分。 |
| **小鹤音形** | 基于 `8105` 鹤形动态派生单字与 Top 3 万四码词 | 运行时纯 C++ 派生，零冗余大词表；唯一四码可直接按 `Tab` 或 `1` 确认上屏。 |

- **纯分词与 Tab 首项确认**：空格与标点始终只做分词，绝不隐式直出或篡改英文缩写（如 `IP`、`cli`）；所有方案在候选栏可见时均可按 `Tab`（等效按 `1`）快速确认当前页第 1 候选。

### 3. 双流异步协同与混合上下文重排
- **快流（Fast Path，毫秒级）**：纯 C++ Trie、音形后缀过滤、`UnspacedDpSegmenter` 与多页候选格构建。
- **混合上下文重排**：默认基于本地 SQLite（`user_lexicon.sqlite3`）记录一元/二元个人选词记忆；若本地存在轻量 `Qwen2.5-1.5B`（或兼容回退 `0.5B`）模型，可启用神经网络重排器按前文语义微调同层候选顺序。
- **三态工作流模式（按应用隔离）**：支持 **`纯英文` → `字词（默认）` → `整句` → `纯英文`** 统一经 `Alt+\`（macOS `Option+\`）单键循环切换，且各外部宿主应用与工作台互相隔离、不跨重启持久化。
- **慢流（Slow Path，本地 AI）**：整句模式下由 `llama.cpp` 驱动本地 `Qwen2.5-Instruct`（macOS 开启 Metal GPU 加速），按模型档位防抖异步触发完整地道英文整句改写与中文语义核对（支持 Low/Medium/High 全档位及协作式中断取消）；热切换模型期间采用线程安全隔离，绝不阻塞键盘输入。

---

## 系统架构与仓库结构

### 双形态与 C/S 进程隔离架构

```text
  [macOS 宿主应用: 微信/Xcode/浏览器等]          [独立桌面应用: Qt 6 / QML]
                  │                                           │
    macOS IMK Stub (Swift 6)                          Babel 混合输入工作台
                  │                                    (主视图 + 右上角⚙️设置页 + 按需教学提示)
                  └──── Unix Domain Socket ───────────────────┘
                        (~/.local/run/babel.sock)
                                      │
                                      ▼
                       SessionController (C++23 / Qt6Core)
                       ├── 快流 Fast Path (PinyinTrie / GwoyeuRadicalTable / DP / Reranker)
                       └── 慢流 Slow Path (llama.cpp + Metal / Qwen2.5 + 防抖队列)
```

### 目录结构

| 目录 / 文件 | 职责说明 |
| :--- | :--- |
| [babel/](babel/) | Qt 6 守护进程与 QML 工作台主机代码，含 `src/fastpath/`（快流引擎）、`src/slowpath/`（模型与推理）、`src/session/`（会话状态与持久化）、`src/ipc/`（本地 Socket 协议）、`src/inject/`（剪贴板注入）、`content/`（QML 界面与随包词库资产）。 |
| [macos/](macos/) | macOS 原生 Swift 6 `InputMethodKit` 输入法前端（`BabelInputMethod/`）、图标生成器、`tis_register` 工具及一键安装脚本 `build_and_install_imk.sh`。 |
| [dicts/](dicts/) | 国语罗马字（1928 规范）与康熙部首消歧全量码表源库、小鹤形码源与随包精简词库导出脚本 [export_bundled_dicts.py](dicts/scripts/export_bundled_dicts.py)。 |
| [tests/](tests/) | 基于 GoogleTest / CTest 的 130+ 自动化测试套件（快流算法、真实 10 万词库性能回归、IPC 状态机、会话控制器、慢流推理）。 |
| [docs/](docs/) | 产品架构设计 [IME.md](docs/IME.md) 与 macOS 输入法排障手册 [macos-imkit-registration-and-troubleshooting.md](docs/macos-imkit-registration-and-troubleshooting.md)。 |
| [specs/](specs/) | Spec Kit 历代特性规格、设计契约与验收清单归档。 |

---

## 环境依赖与构建测试

### 前置依赖
- **通用**：`CMake >= 3.29`、支持 **C++23** 的编译器、`Qt 6`（含 `Core`、`Qml`、`Quick`、`QuickControls2`、`Widgets`、`ShaderTools`、`QuickDialogs2`、`Network`）、[vcpkg](https://github.com/microsoft/vcpkg)（清单 `vcpkg.json` 自动管理 `spdlog`、`boost-filesystem`、`sqlite3`、`gtest`、`llama-cpp`）。
- **macOS 额外要求**：Xcode（工程预设 `CMAKE_OSX_ARCHITECTURES=arm64`、`CMAKE_PREFIX_PATH=$HOME/Qt/6.12.0/macos`）、`Swift 6`、Apple Silicon（自动开启 `llama-cpp[metal]`）。
- **Linux / Windows**：[CMakePresets.json](CMakePresets.json) 已内置 `linux`（Ninja + GCC + `Qt 6.11.1`）与 `windows`（VS 2026 + `Qt 6.11.0`）预设；macOS IMK 壳仅针对 macOS 平台。

### 编译与测试（以 macOS 为例）

确保环境变量 `VCPKG_ROOT` 已指向本机 vcpkg 根目录后执行：

```bash
# 1. 使用预设配置工程（首次会自动拉取并编译 vcpkg 依赖）
cmake --preset macos

# 2. 并行编译工作台主程序与全部测试目标
cmake --build build/macos --parallel 8

# 3. 运行全量 CTest 回归套件（133 项测试，无本地大模型时相关慢流测试自动降级/跳过）
ctest --test-dir build/macos -C Debug --output-on-failure
```

> Linux / Windows 可将预设名替换为 `linux` 或 `windows`（如 `cmake --preset linux && cmake --build --preset linux`），或按本机 Qt 安装路径覆盖 `-DCMAKE_PREFIX_PATH=...`。

---

## 本地大模型配置（可选）

Babel **默认扫描 `~/.local/models/`**（单元测试自动隔离至临时目录，绝不触碰用户模型文件），也支持通过环境变量指定自定义 GGUF 文件路径。所有模型文件均需为 **GGUF** 格式（校验文件头 `GGUF` 魔数）：

| 角色 | 约定文件名 | 档位与防抖窗口 | 推荐场景 |
| :--- | :--- | :--- | :--- |
| **慢流主模型（低配）** | `qwen2.5-3b-instruct-q4_k_m.gguf` | `Low`（200 ms） | 约 2 GB，轻量笔记本 / 低显存设备 |
| **慢流主模型（默认）** | `qwen2.5-7b-instruct-q4_k_m.gguf` | `Medium`（500 ms） | 约 4.6 GB，Apple M1 Pro 32GB / RTX 4090 等 |
| **慢流主模型（高配）** | `qwen2.5-14b-instruct-q4_k_m.gguf` | `High`（800 ms） | 约 9 GB，追求更高长句翻译与改写质量 |
| **轻量神经重排（可选）** | `qwen2.5-1.5b-instruct-q4_k_m.gguf`（兼容回退 `0.5b`） | 独立零抖动预取 | 优先加载 1.5B 无感语义微调快流候选排序；仅存 0.5B 时兼容回退 |

- **环境变量覆盖**（支持 `~` 展开）：
  - `BABEL_MODEL_PATH`：覆盖慢流主模型路径。
  - `BABEL_RERANKER_MODEL_PATH`：覆盖 1.5B/0.5B 轻量重排模型路径。
- 在桌面工作台点击右上角 ⚙️ 进入设置页，可直接点击列表热切换已检测到的 `3B / 7B / 14B` 模型，也可开关轻量语义重排与中文核对提示。

---

## macOS 系统级输入法安装

1. 首先启动 Babel 后台守护/工作台进程（监听 Unix Domain Socket `~/.local/run/babel.sock`；亦可先于工作台测试输入效果）：
   ```bash
   open build/macos/babel/Debug/Babel.app
   ```
2. 编译并安装 Swift 6 IMKit 前端插件，同时自动完成矢量图标生成、Ad-hoc 签名、LaunchServices 刷新与 TIS 注册：
   ```bash
   # 安装到当前用户目录 ~/Library/Input Methods/Babel.app
   bash macos/build_and_install_imk.sh --install

   # 若系统策略要求安装到系统级目录 /Library/Input Methods/Babel.app（需管理员权限）
   sudo bash macos/build_and_install_imk.sh --install-system
   ```
3. 打开 **系统设置 → 键盘 → 输入法 → 编辑 → 添加**，选择 **Babel** 即可在微信、浏览器、编辑器等任意应用中切换使用；如需从状态栏激活桌面端配置/测试窗口，可点击输入法菜单中的“打开 Babel 工作台”。

> 注意：请务必从桌面 Finder/Dock、Launchpad 或上述 `open` 方式正常启动以完成资源与版本哨兵初始化。系统级注册与图标缓存排障详参 [docs/macos-imkit-registration-and-troubleshooting.md](docs/macos-imkit-registration-and-troubleshooting.md)。

---

## 日常用法与快捷键

### 按键速查

| 按键 | 作用说明 |
| :--- | :--- |
| `Option/Alt` + `\` | 跨平台单键循环切换输入模式：`纯英文` → `字词（默认）` → `整句` → `纯英文`；各宿主应用独立记忆、不跨重启持久化；从整句/字词切出时自动提交当前未上屏草稿并弹出状态 HUD |
| `字母 / 空格 / 标点` | 整句模式下按统一分词保留原文；字词模式下按 `Space`/标点将原文连同分隔符直接上屏（不误替换为汉字）；纯英文模式下前端直接透传 IDE 与游戏按键 |
| `←` / `→` | 系统输入法与工作台下在句中逐字符移动光标；跨入已有词元时自动重新弹出该词候选框 |
| `Option` + `←`/`→`（Win/Linux 为 `Alt` + `←`/`→`） | 在当前句内按词元边界向左/向右快速跳转 |
| `Home` / `End`（MacBook `Fn` + `←`/`→`） | 跳转至当前编辑句首 / 句尾 |
| `Backspace` / `Forward Delete`（MacBook `Fn+Backspace`，Win/Linux `Delete`） | 分别向前（左侧）/ 向后（右侧）删除 1 个字符；删空整句自动退出组字 |
| `Tab` | 预编辑且候选栏可见时确认当前页第 1 个候选（等效按数字 `1`；字词模式立即上屏，整句模式非破坏性覆盖）；空闲态透传宿主应用；`Shift+Tab` 不触发选词 |
| `1` – `5` | 选择当前页对应序号候选词（字词模式立即上屏并更新窗口内滚动前文；整句模式更新当前词覆盖；纯字母零命中状态下按数字不误上屏） |
| `-` / `=` | 候选列表上一页 / 下一页翻页（每页最多 5 项） |
| `Enter` | 提交英文结果（默认提交慢流地道英文整句；慢流未就绪或无模型时回退快流规整结果；工作台同时写入剪贴板历史；IMKit 模式无论光标在句中或句尾一律提交整句最终结果） |
| `Option/Alt` + `Enter` | 提交中文结果（提交慢流简短中文核对句；无中文核对或未就绪时安全回退快流结果；空闲态透传宿主应用） |
| `Option/Alt` + `/`（或点击 `🎓`） | 慢流输出就绪后展开或收起按需「教学提示」面板（未就绪时无效；空闲态在 IMKit 下透传宿主应用；新输入/提交时自动中止清理） |
| `Esc` | 两段式取消：当存在候选或零命中提示时先收起提示并保留原文；再次按 `Esc` 清空当前编辑态 |

### 典型输入示例

- **中英混输（策略 A + 慢流整句规整）**：
  - 键入 `wo today bu xiang work`，全拼与英文高频词互不干扰，慢流实时输出完整英文整句 `"I don't feel like working today."`，并在下方附带简短中文核对句；按 `Enter` 直接提交英文，按 `Option/Alt+Enter` 可改为提交中文。
- **全拼未登录多字连打（DP 切分）**：
  - 键入静态 Top 10 万词库未收录的多字组合（如 `wojintian`），系统展示 `wo jintian 我今天` 等 Top 1–3 条 DP 切分结果供按 `Tab` 或 `1–3` 选词，不会强制篡改未选词串。
- **国语罗马字“纯音码 + 按需末字形码”**：
  - **无重码词组快速确认**：键入 `dannshyh` / `suooyii` / `tzyhji` → 候选首位即为 `但是` / `所以` / `自己`，按 `Tab` 立即确认；
  - **重码词组末字消歧**：键入 `jehge` 出现 `这个` / `这歌` 候选 → 顺手补 `d`（`jehged`）收窄至 `这个`，按 `Tab` 或 `1` 确认；
  - **重码单字按需补码与早停**：键入 `ai` 提示 `aik 哎`、`aikf 唉` 等完整提示 → 敲 `aik` + `Tab` 确认 `哎`；敲 `aycl`（`爱` 后缀 `clt` 唯一前缀早停）+ `Tab` 确认 `爱`。

---

## 词库构建与自定义扩展

- **随包词库数据与热更新机制**：
  - 随包内置白霜 `1.0.6` 精简全拼（`8105` + Top 10 万）、高频英文（`11.5` 万真实表层词形，源自 `wordfreq` + IT 词汇增补 + `COCA60000` 兜底）、小鹤 8105 鹤形（动态派生 3 万四码词）、纯国罗（`8105` + Top 10 万 + `gwoyeu_radicals.tsv`）。
  - 首次启动或版本号更新时，[main.cpp](babel/main.cpp) 会依据 `.bundled-dict-version` 自动将内嵌词库部署至平台标准用户数据目录（如 macOS 下 `~/Library/Application Support/Babel/dictionaries/`）并重建派生索引 `dictionary.sqlite3`。
- **用户自定义词库（升级无损保留）**：
  - 你可以将符合 Rime 三列 TSV 格式（`词条<TAB>空格分隔拼音<TAB>权重`）的自定义 `.dict.yaml` 文件直接放入上述 `dictionaries/` 根目录；应用重建索引时会自动合并用户词库，且版本升级绝不覆盖用户自定义词库与个人选词库 `user_lexicon.sqlite3`。
- **重新导出/裁剪词库资产**：
  - 仓库提供可复现脚本 [dicts/scripts/export_bundled_dicts.py](dicts/scripts/export_bundled_dicts.py)（支持 `--only-gwoyeu`、`--top-words`、`--gr-top-words` 参数）。国语罗马字编码规范与康熙部首构建详情见 [dicts/README.md](dicts/README.md) 与 [dicts/gwoyeu_radicals/README.md](dicts/gwoyeu_radicals/README.md)。

---

## 常见问题（FAQ）

1. **没有下载 Qwen2.5 模型能正常使用吗？**
   - 可以。工作台与 IMKit 的快流引擎（中英混输、全拼/国罗/小鹤查词、DP 切分、个人选词统计记忆）100% 不依赖大模型，打开即用；只是慢流整句翻译与英文学习提示会处于未加载状态。
2. **为什么同时开启“全拼”和“国语罗马字”时，`jintian` / `kongjian` 等部分词敲空格没有自动直出？**
   - 因为国语罗马字阴平（第一声）拼写与全拼重合。为防止全拼用户误上屏，当前启用了**保守跨方案阻断**：只要全拼在同一拼写下也命中了其他异字词（如 `kongjian` 在全拼下同时对应 `空间` 与 `控件`），就不会自动直出。若你以国罗为主力方案，建议在设置页关闭“全拼”，仅保留“国语罗马字 + 形码辅助”即可畅享 ~93%+ 词组直接空格直出。
3. **macOS 系统里切换不到 Babel 或刚重新编译后图标/名称没变？**
   - 确认主程序 `Babel.app` 已运行（存在 `~/.local/run/babel.sock`），并尝试重新执行安装脚本中的缓存清理与 `tis_register` 步；系统菜单缓存顽固时可注销重登 macOS。详细步骤见 [docs/macos-imkit-registration-and-troubleshooting.md](docs/macos-imkit-registration-and-troubleshooting.md)。
4. **如何清空个人选词习惯？**
   - 可在桌面工作台设置中触发重置，或关闭应用后删除平台用户数据目录下的 `user_lexicon.sqlite3`。

---

## 隐私、开源许可与数据致谢

- **本地隐私承诺**：Babel 为纯本地桌面程序——击键内容、个人选词库、本地大模型推理与学习提示均完全在本机完成，**零网络请求、零遥测上报**。
- **开源协议**：本项目源代码依据 **GNU Affero General Public License v3.0（AGPL-3.0）** 发布，完整条款见 [LICENSE](LICENSE)。
- **第三方开源项目与词库致谢**：
  - 中文全拼基础词库与 7 亿语料权重源自 [gaboolic/rime-frost](https://github.com/gaboolic/rime-frost/tree/1.0.6)（GPL-3.0），衍生自 [iDvel/rime-ice](https://github.com/iDvel/rime-ice)。
  - 小鹤双拼鹤形码数据源自 [boomker/rime-fast-xhup](https://github.com/boomker/rime-fast-xhup)（LGPL-3.0）。
  - 康熙部首义符数据源自 Unicode `Unihan_IRGSources.txt`（`kRSUnicode`，Unicode License）。
  - 英文词形词频表基于 [rspeer/wordfreq](https://github.com/rspeer/wordfreq)（代码 Apache-2.0，词频数据 CC-BY-SA 4.0）与精选科技词汇构建，详见 [NOTICE-english-wordfreq.txt](babel/content/dictionaries/NOTICE-english-wordfreq.txt)。
  - 本地推理引擎基于 [llama.cpp](https://github.com/ggml-org/llama.cpp)，默认支持 [Qwen2.5](https://github.com/QwenLM/Qwen2.5) 系列量化模型；词库许可与分发细则详见 [NOTICE-rime-frost.txt](babel/content/dictionaries/NOTICE-rime-frost.txt)。
