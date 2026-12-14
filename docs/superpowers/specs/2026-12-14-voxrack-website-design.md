# VoxRack 官方网站（`website/`）设计文档

- **所属仓库**：`VoxRack`（同仓子目录 `website/`）
- **设计文档目标路径**：`docs/superpowers/specs/2026-12-14-voxrack-website-design.md`
- **部署目标**：GitHub Pages（默认 `https://zq940222.github.io/VoxRack/`，同时兼容未来绑定独立根域名）
- **技术栈**：Vite 6 + React 19 + TypeScript + Tailwind CSS v4 + Lucide Icons（零后端纯静态构建）

---

## 1. 背景与意图（Intent & Why）

`VoxRack` 已完成跨平台（macOS + Windows）核心音频引擎、硬件质感调音台 UI、图标打包以及 AGPLv3 开源合规准备。现在需要为其打造一个**兼具专业声卡硬件质感与直观交互体验的产品官网**，让访问者无需先编译代码，在网页上就能直观体验 VoxRack 的调音工作流、看懂监听/直播双母线隔离的价值、按三步教程配好 OBS / 直播伴侣，并一键下载对应系统的安装包或跳转 GitHub 仓库。

---

## 2. 目标、非目标与反目标

### 目标（Goals）
1. **一脉相承的旗舰硬件视觉**：严格延续桌面端「深曜石金属 + 电青 (`#38BDF8`) / 紫罗兰 (`#A78BFA`) / 翡翠绿 (`#10B981`) / 暖琥珀 (`#F59E0B`)」阳极氧化声卡美学，避免千篇一律的通用 SaaS 白底/紫渐变模板感。
2. **首屏可交互网页版调音台预览（Interactive Console Preview）**：
   - 用户可在网页上直接点击切换 **「直播聊天 / 流行唱歌 / 清唱录制 / 纯干声」** 4 套预设，界面上的推子、模块开关灯珠与 EQ 频响曲线实时平滑联动；
   - 支持用鼠标/触屏直接拖拽 **OLED 4 段参量 EQ 节点（`L` / `1` / `2` / `H`）**，用真实双二阶（RBJ Biquad）幅频响应公式实时绘制发光频响曲线；
   - 支持点击体验 **「耳返: 开/关」** 与 **「说话闪避」** 模拟开关，直观看到 `Monitor Out` 与 `Stream Out` 两条电平表的隔离变化。
3. **自动识别系统的一键下载与开源发布闭环**：
   - 自动检测访问者操作系统（macOS 优先高亮 `.dmg` 下载，Windows 优先高亮 `.zip` 下载，同时提供双平台完整下载入口与源码构建指引）；
   - 联动升级 `.github/workflows/build.yml`：当推送 `v*` 标签（如 `v0.1.0`）时自动将 `VoxRack-macOS.dmg` 和 `VoxRack-Windows-x64.zip` 发布到 **GitHub Releases**，使官网下载按钮拥有无需登录即可直连下载的固定链接（`.../releases/latest/download/...`），未打 tag 前平滑引导至 Releases / Actions 页面。
4. **清晰的产品价值与三步直播上手指南**：包含 Bento 特性矩阵、双母线信号流可视化图解、macOS (`BlackHole 2ch`) / Windows (`VB-Cable`) 切换式三步推流配置教程、常见问题与 AGPLv3 开源说明。
5. **中英双语一键切换（ZH / EN）**：默认简体中文（支持自动记忆选择），方便国内主播/翻唱用户阅读，也方便海外 GitHub 开源社区浏览。
6. **自动化部署与多环境路径兼容**：通过 `.github/workflows/deploy-website.yml` 在 `website/**` 变更推送到 `main` 时自动构建并发布至 GitHub Pages；Vite 采用相对资源路径（`base: './'`），确保在 `/VoxRack/` 子路径、自定义根域名及本地静态预览下均零 404。

### 非目标（Non-Goals）
- 不在浏览器端用 Web Audio 真实接管用户麦克风做网页实时混音（浏览器无法加载原生 VST3/AU 和 ASIO，网页交互预览专注于**视觉与真实 EQ 曲线数学响应模拟**，不请求浏览器麦克风权限以免打扰访客）。
- 不做后端服务、数据库、账号登录或付费墙。
- 不在本阶段做多路由博客或数十页的庞大文档系统（专注精品单页官网 + 锚点导航）。

### 反目标（Anti-Goals）
- **廉价通用 AI 模板感**：禁止大面积廉价彩虹渐变字、无意义悬浮气泡或与音频硬件无关的插画。
- **污染 C++ 主工程构建**：前端依赖严格限制在 `website/` 目录内，绝不影响根目录 CMake 构建与 `VoxRackTests`。
- **子路径资源破损**：图片（如 `VoxRack_128.png` / `VoxRack_1024.png`）或 CSS/JS 使用硬编码根路径 `/assets/...` 导致在 `https://zq940222.github.io/VoxRack/` 下加载失败。

---

## 3. 技术方案对比与选型（Approaches）

| 方案 | 说明 | 权衡 | 结论 |
| :--- | :--- | :--- | :--- |
| **方案 A：零依赖原生 HTML5 + CSS + Canvas/SVG** | 纯静态无打包文件放入 `website/` | 零 Node 依赖、构建最简；但交互状态较多（EQ 拖拽+场景联动+双语切换+平台切换）时组件维护不如 React 清晰 | 未选用 |
| **方案 B：Vite + React + TypeScript + Tailwind CSS** | 在 `website/` 下建立独立现代前端工程，由 GitHub Actions 自动打包发布至 GitHub Pages | 组件化清晰（控制台模拟器、EQ 画布、双语字典、教程切换 Tab 各自独立）、后续扩展多页文档或预设分享页极顺手；仅在 `website/` 增加独立 `package.json` | **已选定**（用户确认） |

---

## 4. 页面信息架构与布局草图（Page Architecture & Wireframe）

全站采用深色工作室画布（`#090B10` 主背景 + `#121620` / `#181D2A` 阳极氧化金属卡片 + `1px` 高光描边 + 细腻网格暗纹），支持桌面端（`1280px+`）、平板与手机端自适应响应式布局：

```text
┌──────────────────────────────────────────────────────────────────────────────┐
│ [Logo] VoxRack       功能特性   信号流架构   直播配置   常见问题    [中/EN] [GitHub ★] [立即下载] │
├──────────────────────────────────────────────────────────────────────────────┤
│                                  HERO 首屏                                    │
│        [ v0.1.0 Open Source · AGPLv3 · macOS 13+ & Windows 10/11 ]           │
│              专为直播、K 歌与录音打造的跨平台实时人声调音机架                    │
│     告别臃肿 DAW —— 低延迟耳返、内置专业人声链、原生 VST3/AU 插件挂载、三轨对齐录音 │
│      [ ⬇ 下载 macOS 版 (.dmg) ]   [ 下载 Windows 版 (.zip) ]   [ 查看源码 → ] │
│                                                                              │
│  ┌─────────────────── 网页可交互调音台预览 (Interactive Rack) ──────────────┐  │
│  │ ●●●  VoxRack Studio   [直播聊天] [流行唱歌] [清唱录制] [纯干声]  [耳返:开]│  │
│  │ ┌──────────┬──────────┬──────────┬──────────┐                            │  │
│  │ │人声 (MIC)│伴奏 (BGM)│混响 (FX) │主输出    │  (切换预设/耳返时推子与动态 │  │
│  │ │ [●]噪声门│ [●]闪避  │ [●]混响  │ 监听 ║║  │   分段 LED 电平表实时联动) │  │
│  │ │ [●]EQ均衡│  ║ [推子]│ [●]延迟  │ 直播 ║║  │                            │  │
│  │ │ [●]压缩器│          │  ║ [推子]│          │                            │  │
│  │ └──────────┴──────────┴──────────┴──────────┘                            │  │
│  │ ┌─ OLED 4 段参量 EQ（可直接拖拽 L / 1 / 2 / H 节点实时改变频响曲线）───┐ │  │
│  │ │   ~~~~ 发光双二阶频响曲线 + 频段频率/增益/Q 值实时读数 ~~~~           │ │  │
│  │ └──────────────────────────────────────────────────────────────────────┘ │  │
│  └──────────────────────────────────────────────────────────────────────────┘  │
├──────────────────────────────────────────────────────────────────────────────┤
│                         核心能力 Bento 矩阵 (6 卡片)                          │
│  [极低延迟无锁引擎]         [开箱即用 6 大内置人声模块]    [原生 VST3 / AU 宿主与防崩黑名单] │
│  [双独立声卡时钟漂移重采样] [伴奏自动说话闪避]            [PDC 采样对齐三轨 24-bit WAV 录音]│
├──────────────────────────────────────────────────────────────────────────────┤
│                      监听 vs. 直播双母线信号流可视化图解                      │
│   交互式 SVG 信号流图：可点击「开启耳返 / 关闭耳返（硬件监听模式）」高亮查看音频路径变化 │
├──────────────────────────────────────────────────────────────────────────────┤
│                   3 步接入 OBS / 直播伴侣配置指南 (macOS | Windows Tab)       │
│   Step 1: 安装虚拟声卡 (BlackHole / VB-Cable)                                 │
│   Step 2: 在 VoxRack 设置主监听耳机 + 第二路直播输出                          │
│   Step 3: 在 OBS / 直播伴侣选择虚拟声卡输入，即刻开播                         │
├──────────────────────────────────────────────────────────────────────────────┤
│                      下载与源码构建区 (Download & Build)                      │
│   ┌─ macOS 13.0+ (Apple Silicon / Intel) ─┐ ┌─ Windows 10 / 11 (x64) ─────┐  │
│   │  [ ⬇ 下载 VoxRack-macOS.dmg ]         │ │ [ ⬇ 下载 VoxRack-Win64.zip ]│  │
│   │  CoreAudio · AU & VST3 · 原生低延迟   │ │ WASAPI / 可选 ASIO · VST3   │  │
│   └───────────────────────────────────────┘ └─────────────────────────────┘  │
│   + 折叠/代码块展示 CMake 源码一键编译命令                                    │
├──────────────────────────────────────────────────────────────────────────────┤
│                          常见问题 (FAQ) & 页脚 (Footer)                       │
│   FAQ: 硬件耳返重影怎么关？支持哪些第三方插件？单声道麦克风左耳问题？开源协议说明 │
│   Footer: VoxRack Logo · GNU AGPLv3 · Powered by C++20 & JUCE 8 · GitHub 链接 │
└──────────────────────────────────────────────────────────────────────────────┘
```

---

## 5. 工程结构与 CI/CD 设计

### 5.1 目录结构
```text
VoxRack/
├── .github/workflows/
│   ├── build.yml               # 升级：在 push tag v* 时自动创建 GitHub Release 上传 dmg / zip
│   └── deploy-website.yml      # 新增：构建 website/ 并发布到 GitHub Pages
└── website/
    ├── package.json
    ├── tsconfig.json
    ├── vite.config.ts          # base: './'，兼容子路径与根域名
    ├── index.html              # SEO Meta、OpenGraph、favicon
    ├── public/
    │   └── icon.png            # 复用 resources/icons/VoxRack_128.png / 1024.png
    └── src/
        ├── main.tsx
        ├── App.tsx
        ├── index.css           # Tailwind v4 + 工作室暗色金属质感自定义变量与动画
        ├── i18n/
        │   └── translations.ts # 中/英完整双语文案字典与 Context
        ├── utils/
        │   ├── eqMath.ts       # 真实双二阶 RBJ Biquad 幅频响应计算（与 C++ 引擎公式一致）
        │   └── platform.ts     # macOS / Windows 浏览器平台检测与 Release 下载链接配置
        └── components/
            ├── Navbar.tsx
            ├── HeroSection.tsx
            ├── InteractiveConsole.tsx  # 场景切换 + 动态推子/LED 电平 + 可拖拽 OLED EQ 画布
            ├── BentoFeatures.tsx
            ├── SignalFlowSection.tsx   # 可切换耳返开关的动态双母线信号流 SVG
            ├── StreamingGuide.tsx      # macOS BlackHole / Windows VB-Cable 切换教程 + 命令一键复制
            ├── DownloadSection.tsx
            ├── FaqSection.tsx
            └── Footer.tsx
```

### 5.2 GitHub Pages 与 Release 自动发布机制
1. **`deploy-website.yml`**：
   - 触发条件：`push` 到 `main` 且路径匹配 `website/**` 或 `.github/workflows/deploy-website.yml`，同时支持 `workflow_dispatch` 手动触发。
   - 权限：`contents: read`、`pages: write`、`id-token: write`。
   - 流程：Node 22 → `npm ci`（`working-directory: website`）→ `npm run test` & `npm run build` → `actions/upload-pages-artifact`（上传 `website/dist`）→ `actions/deploy-pages`。
   - **首次启用说明**：用户在仓库转为 Public 后，只需在 GitHub `Settings → Pages → Source` 选为 **GitHub Actions** 即可自动上线。
2. **`build.yml` Release 与 macOS Universal 增强**：
   - `push` 触发条件新增 `tags: ['v*']`，且在 `macos-latest` CI 配置步骤传入 `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` 产出 **Apple Silicon + Intel 通用（Universal）`.dmg`**（不影响本地开发默认单架构极速编译）；
   - 新增 `startsWith(github.ref, 'refs/tags/v')` 条件步骤（`permissions: contents: write`），使用 `softprops/action-gh-release@v2` 将 `VoxRack-macOS.dmg` 与 `VoxRack-Windows-x64.zip` 自动挂载到对应版本的 GitHub Release 下。
3. **官网下载链接渐进降级策略（`platform.ts`）**：
   - 初始静态按钮链接默认指向 `https://github.com/zq940222/VoxRack/releases`（在尚未打 `v*` 标签或国内网络无法访问 `api.github.com` 时也绝不会出现 404，同时附带 `GitHub Actions 构建产物` 备用入口）；
   - 客户端挂载后异步请求 `https://api.github.com/repos/zq940222/VoxRack/releases/latest`（带 3 秒超时与静默容错）：一旦检测到已发布的 Release 资产，自动将 macOS / Windows 按钮无缝升级为 `.dmg` / `.zip` 的一键直链 `browser_download_url` 并更新最新版本号徽章。

---

## 6. 决策归属说明（用户决定 vs. 我的默认设计）

### 用户明确决定的部分
- 为 `VoxRack` 制作产品官网。
- 放在现有 `VoxRack` 仓库的 `website/` 子目录，并配 GitHub Pages 自动部署。
- 采用 **方案 B（Vite + React + Tailwind CSS 前端工程化方案）**。

### 我先替你拍板的默认设计（审批时可随时调整）
1. **中英双语切换**：默认展示简体中文，顶部导航栏提供一键 `中 / EN` 切换。
2. **首屏交互模拟器边界**：采用纯前端数学模拟（与桌面 C++ 引擎同款的 RBJ 双二阶 EQ 频响公式 + 预设/耳返状态联动动画），**不调用**浏览器的麦克风权限，访客打开网页零弹窗打扰、丝滑体验。
3. **下载直链与渐进兜底**：为 `build.yml` 加上 `v*` 标签自动发布 GitHub Release（且 macOS CI 自动编译 Apple Silicon + Intel Universal 通用包）；官网默认指向 `/releases` 保证未打 tag 或弱网环境下永不 404，检测到 Release 后自动升级为 `.dmg` / `.zip` 一键直链。
4. **字体与排版**：标题与正文优先使用无衬线字体栈（`Inter` / `PingFang SC` / `Microsoft YaHei`），频率、dB 数值、计时器与命令行代码块统一使用等宽字体（`JetBrains Mono` / 系统等宽回退），强化专业音频仪器读数感。

---

## 7. 留给实施阶段（Builder）的自由度

- 具体 Tailwind v4 / Vite 插件小版本号及 Vitest 单元测试配置细节（对 `eqMath.ts` 频响公式、平台识别与组件渲染做自动化测试）。
- LED 电平表呼吸跳动的动画曲线参数、响应式断点微调以及 SVG 信号流连线细节。
