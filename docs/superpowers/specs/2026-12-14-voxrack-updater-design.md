# VoxRack 跨平台自动版本更新模块（应用内自更新 + CLI 更新）设计文档

- **所属仓库**：`VoxRack`
- **设计文档目标路径**：`docs/superpowers/specs/2026-12-14-voxrack-updater-design.md`
- **目标平台**：macOS 13+（Apple Silicon / Intel Universal `.dmg`）+ Windows 10/11（x64 `.zip`）
- **核心技术栈**：C++20 + JUCE 8（系统原生 HTTPS 网络栈 + `juce_cryptography::SHA256` + `juce_core::ZipFile`）+ GitHub Releases

---

## 1. 背景与意图（Intent & Why）

用户在 Mac 和 Windows 两台电脑上日常使用 VoxRack 进行直播、唱歌与录音，且项目已在 GitHub 开源并配置了双平台自动化构建与 Release 发布流水线。当前桌面客户端缺乏应用内版本检测与自动升级机制，每次发版后需手动打开网页下载压缩包或镜像并手动替换文件。

本模块旨在无需额外部署任何私有更新服务器的前提下，直接依托 **GitHub Releases** 实现**后台静默检测、防打扰提示、应用内进度条下载、SHA-256 完整性校验，以及跨平台自动覆盖与自重启升级**（同时打通 `voxrack-cli update` 命令行更新）。

---

## 2. 目标、非目标与反目标

### 目标（Goals）
1. **单一版本真相源（Single Source of Truth）**：由 `CMakeLists.txt` 的 `project(VoxRack VERSION ...)` 统一向 C++ 编译注入 `VOXRACK_VERSION_STRING`，确保主程序、`voxrack-cli`、回环服务与关于界面版本号永远一致。
2. **零打扰后台检测**：桌面端启动 3 秒后在后台线程静默检查 GitHub Releases 最新正式版（可在设置中开关“启动时自动检查更新”）；发现新版时**绝不弹出模态框抢夺焦点**，仅在顶部栏显示醒目胶囊 **`⬆ 新版 vX.Y.Z`**。
3. **带完整性校验的应用内下载**：支持查看新版更新日志（Release Notes）与实时下载进度（百分比与字节数）；发版流水线自动产出 `SHA256SUMS.txt`，客户端用 `juce::SHA256` 校验通过后才允许执行自动覆盖安装。
4. **先暂存验证、后退出原子替换（Stage-Before-Quit Atomic Swap）**：
   - **退出前完成 99% 重活**：在当前程序退出前完成下载、SHA-256 校验、DMG 静默挂载拷贝 / ZIP 解压验证以及目标目录写权限预检；若空间不足、包损坏或无写权限，当前程序保持正常运行并安全回退（如打开安装包供手动拖拽）；
   - **退出后毫秒级替换重启**：保存用户当前场景与设置后优雅退出，由脱离父进程的轻量脚本等待原 PID 退出释放文件锁后，原子替换 `.app`（macOS，自动清除 `com.apple.quarantine` 隔离属性）或 `VoxRack.exe` + `voxrack-cli.exe`（Windows，带 `.bak` 失败回滚），并自动重新启动新版。
5. **录音中防误触保护**：正在录音（`isRecording() == true`）时禁用「重启并安装更新」按钮并给出清晰提示，杜绝直播或录歌中途误点导致录音丢失。
6. **CLI 同步支持**：新增 `voxrack-cli update [--check] [--yes] [--no-restart] [--json]`，终端或 AI Agent 也可一键检查并升级本机版本。

### 非目标（Non-Goals）
- 不引入第三方重型动态库（如 `Sparkle.framework` / `WinSparkle.dll`）或维护额外的 `appcast.xml` 服务器。
- 不做二进制差分增量补丁（VoxRack 安装包仅约 3.7 MB，全量下载只需 1–2 秒，全量包 + SHA256 最稳健）。
- 不强制要求商业付费的 Apple Developer ID 公证或 Windows EV 代码签名证书。

### 反目标（Anti-Goals）
- **直播/唱歌中途弹窗打断或卡顿音频线程**：所有网络请求、SHA256 计算、解压与 DMG 挂载均严格在低优先级后台线程运行，绝不触碰实时音频线程。
- **更新失败把原程序删没了变砖**：替换脚本必须先将旧版重命名为 `.bak`、确认新版移动到位后再清理 `.bak`，任一步失败立即回滚恢复旧版。
- **任意 URL 重定向投毒**：更新器仅信任 `https://` 且白名单限定 GitHub 官方域名（`api.github.com`、`github.com`、`objects.githubusercontent.com`、`release-assets.githubusercontent.com`、`github-releases.githubusercontent.com`），拒绝非 HTTPS 或未知域名资产链接。

---

## 3. 技术方案对比与选型（Approaches）

| 方案 | 说明 | 权衡 | 结论 |
| :--- | :--- | :--- | :--- |
| **方案 A：GitHub Releases 原生 C++ 自更新引擎** | 复用 JUCE 系统原生 HTTPS（macOS `NSURLSession` / Windows `WinInet`）、`juce::SHA256` 与 `juce::ZipFile`，配合脱离进程轻量替换脚本 | 零第三方动态库依赖、零额外服务器维护，桌面端与 `voxrack-cli update` 共用一套核心代码；只读权限目录需走安全回退 | **已选定**（用户确认） |
| **方案 B：Sparkle (macOS) + WinSparkle (Windows)** | 双平台分别接入第三方原生更新库并维护 `appcast.xml` + EdDSA 密钥 | 需维护两套异构二进制依赖和独立订阅源流水线，且无法覆盖 `voxrack-cli` 更新 | 未选用 |

---

## 4. 系统架构与升级流程设计

### 4.1 升级状态机与先暂存后替换流水线

```text
[启动延迟 3s / 手动点击检查 / voxrack-cli update]
        │
        ▼
1. CheckLatestRelease (HTTPS GET api.github.com/repos/zq940222/VoxRack/releases/latest)
   ├── 解析 tag_name (SemVer 比较 latest > current，忽略 draft / prerelease)
   ├── 提取对应平台资产 URL (macOS: *.dmg / Windows: *.zip)
   └── 提取校验指纹 (优先读取 GitHub API asset.digest "sha256:..."，或下载 SHA256SUMS.txt 解析)
        │
        ▼ (发现新版 → TopBar 亮起 [⬆ 新版 vX.Y.Z]；用户点击“立即更新”)
2. DownloadAndVerify (后台线程流式下载至临时目录 *.part)
   ├── 64KB 分块写入 + 实时进度回调 + 支持随时取消
   └── 计算本地文件 juce::SHA256 与预期指纹严格比对 (不匹配则删除 *.part 并报错中止)
        │
        ▼
3. StageBeforeQuit (主程序退出前完成预检与解压暂存)
   ├── 检查当前安装父目录是否可写 (排除 macOS 只读 DMG / AppTranslocation 或 Windows 受保护 Program Files)
   │     └── 若不可写：自动在 Finder / Explorer 打开已校验的安装包并提示手动覆盖，安全结束
   ├── macOS: hdiutil 静默只读挂载 DMG → ditto 拷贝至同目录 .VoxRack.app.staged → xattr 清除 quarantine → 卸载 DMG
   └── Windows: juce::ZipFile 解压至同目录 .voxrack-staged\ 并校验 VoxRack.exe / voxrack-cli.exe 完整性
        │
        ▼ (暂存 100% 成功后，检查 !recorder.isRecording())
4. SaveQuitAndSwap
   ├── 主程序保存当前场景与设置 (savePersistentState) 并停止 LocalControlServer
   ├── 启动脱离父进程的替换脚本 (传入当前 PID、原路径、.staged 路径、是否重启)
   ├── 主程序调用 JUCEApplication::quit() 退出
   └── 脱离脚本等待原 PID 退出 → 原版改名 .bak → .staged 原子改名为正式版 → 删 .bak (失败则从 .bak 回滚) → 重新拉起新版！
```

### 4.2 关键模块详细设计

1. **版本与 SemVer 模块（`src/update/SemVer.h/.cpp` & `VoxRackVersion.cpp`）**
   - `CMakeLists.txt` 为 `VoxRackCore` 定义 `VOXRACK_VERSION_STRING="${PROJECT_VERSION}"`，`getAppVersion()` 直接返回该宏。
   - `SemVer::parse("v0.2.0")` 支持可选 `v/V` 前缀、`major.minor.patch` 及预发布后缀（如 `-beta.1`，正式版高于同号预发布版）。

2. **发版校验清单（`.github/workflows/build.yml`）**
   - 在 `release` 任务的 `Download release artifacts` 之后、`Publish GitHub Release` 之前，自动对 `release-assets/` 下的 `VoxRack-macOS.dmg` 和 `VoxRack-Windows-x64.zip` 生成标准 `SHA256SUMS.txt` 并随 Release 一同上传。

3. **更新管理器与安全校验（`src/update/UpdateManager.h/.cpp`）**
   - 链接 `juce::juce_cryptography` 使用 `juce::SHA256`。
   - **逐跳域名白名单校验**：使用 `withNumRedirectsToFollow(0)` 手动处理 301/302/303/307/308 跳转（最多 5 跳），每一跳均强制经过 `isTrustedGitHubHttpsUrl(url)` 校验 `https://` 协议以及精确匹配的 GitHub 托管主机名，防止重定向投毒或降级攻击。
   - **双源 SHA-256 获取**：同时支持从 GitHub Release API 返回的 `assets[].digest`（格式 `"sha256:<64-hex>"`）以及同 Release 下的 `SHA256SUMS.txt` 解析目标文件哈希；若远端 Release 未携带任何 SHA-256 指纹（例如旧版手工创建的测试 Release），拒绝无人值守自动覆盖，仅允许下载后在文件夹中显示供用户手动确认。
   - **偏好持久化**：在 `<AppData>/VoxRack/updater_settings.json` 中记录 `autoCheckOnStartup`（默认 `true`）与 `skippedVersion`（用户可选择“跳过此版本”，避免同一版本反复提示）。

4. **跨平台暂存与脱离替换器（`src/update/UpdateInstaller.h/.cpp`）**
   - **macOS 实现**：
     - 通过 `currentExecutableFile`（或 `runtime.json` 记录的运行中主程序路径）向上定位 `.app` Bundle 根目录（如 `/Applications/VoxRack.app`）；若路径位于 `/Volumes/` 或包含 `/AppTranslocation/` 或父目录测试创建临时文件失败，判定为不可原地替换，直接打开下载好的 `.dmg` 引导拖拽到 `Applications`。
     - 可写时：调用 `/usr/bin/hdiutil attach -nobrowse -readonly -noidme -mountpoint <tmpMnt> <dmg>`，用 `/usr/bin/ditto <tmpMnt>/VoxRack.app <parent>/.VoxRack.app.staged` 完整保留符号链接与权限，执行 `/usr/bin/xattr -dr com.apple.quarantine <parent>/.VoxRack.app.staged`，并在清理阶段 `hdiutil detach <tmpMnt>`。
     - 启动脱离脚本（`/bin/sh -c '...' _ "$guiPid" "$cliPid" "$appPath" "$stagedPath" "$relaunchFlag"`，双 fork 背景脱离并重定向 `</dev/null >/dev/null 2>&1`）：轮询等待相关 PID 退出（最多 15 秒）→ `rm -rf "$3.bak" && mv "$3" "$3.bak" && mv "$4" "$3"`（若失败自动把 `"$3.bak"` 移回 `"$3"`）→ `rm -rf "$3.bak"` → `[ "$5" = "1" ] && /usr/bin/open "$3"`。
   - **Windows 实现**：
     - 定位 `VoxRack.exe` / `voxrack-cli.exe` 所在安装目录，写入并删除探测文件检测写权限（若无写权限如未提权的 `C:\Program Files`，调用 Explorer 打开下载包目录并给出清晰指引）。
     - 可写时：使用 `juce::ZipFile` 将 `.zip` 解压到 `<installDir>\.voxrack-staged\`（严格校验所有 zip 条目规范化路径防 Zip Slip 目录穿越！），确认 `<installDir>\.voxrack-staged\VoxRack.exe` 与 `voxrack-cli.exe` 存在且大小 `> 0`。
     - 启动脱离进程 `powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand <UTF16LE_Base64>`：同时等待传入的主程序 PID 与 CLI PID 全部退出释放文件锁（最多 15 秒）→ 将原目录 `VoxRack.exe` 与 `voxrack-cli.exe` 备份为 `.bak` → 移入新版文件（任一失败自动从 `.bak` 完整恢复）→ 删除 `.bak` 与 `.voxrack-staged` → 按标志重新拉起新版 `VoxRack.exe`！

5. **桌面 UI 与 CLI 交互入口**
   - **主界面顶部栏（`TopBarComponent`）**：
     - 默认隐藏更新按钮，不占多余视觉注意力；当检测到新版本（且未被标记为 `skippedVersion`）时，在 `✨ AI 调音` 左侧平滑显示 **`⬆ 新版 vX.Y.Z`** 高亮胶囊按钮。
   - **设置面板 & 独立更新弹窗（`SettingsDialog` + `UpdateDialog`）**：
     - 在 `⚙ 设置` 中新增第三个标签页 **`版本与更新`**（显示当前版本号、开启/关闭启动自动检查、「立即检查更新」按钮、GitHub 开源仓库链接）；
     - 点击顶部 **`⬆ 新版 vX.Y.Z`** 或在设置里检测到新版时，展示更新详情弹窗：版本号对比、Release Notes 更新说明、SHA-256 校验状态、实时下载进度条，以及 **`立即下载并重启更新`** / **`稍后提醒`** / **`跳过此版本`** 按钮（录音中自动置灰重启安装按钮并提示先停止录音）。
   - **命令行与桌面端协同（`voxrack-cli update` + `POST /v1/prepare-update-quit`）**：
     - `LocalControlServer` 在 `runtime.json` 中记录主程序可执行路径，并新增鉴权接口 `POST /v1/prepare-update-quit`（若正在录音返回 `409 Conflict`；否则保存持久化状态并异步触发 `JUCEApplication::quit()` 返回主程序 PID）；
     - `voxrack-cli update --check [--json]`：仅检查并输出当前版本、最新版本、是否有更新与下载大小；
     - `voxrack-cli update [--yes] [--no-restart] [--json]`：未传 `--yes` 时在终端交互确认 `[y/N]`；若检测到桌面端正在录音则直接拦截提示；下载、SHA-256 校验与暂存完成后，若桌面端原先在运行则调用 `POST /v1/prepare-update-quit` 令其安全保存退出，并仅在桌面端原本处于运行状态（且未传 `--no-restart`）时在替换完成后自动重新拉起桌面端！

---

## 5. 决策归属说明（用户决定 vs. 我的默认设计）

### 用户明确决定的部分
- 为系统增加版本更新模块，选择 **应用内全自动下载 + 覆盖自重启升级** 档位。
- 技术路线采用 **方案 A（基于 GitHub Releases 的原生 C++ 自更新引擎）**。

### 我先替你拍板的默认设计（已获用户确认）
1. **零打扰提示原则**：启动后台检测到新版后只在顶部栏点亮 `⬆ 新版 vX.Y.Z` 胶囊，绝不强弹模态窗口打断直播/K歌；同时在 `⚙ 设置` 新增「版本与更新」标签页方便随时手动检查。
2. **先暂存验证、后退出替换 + 失败自动回滚**：所有下载、SHA-256 校验与解压/挂载拷贝都在当前程序退出前完成，退出后仅做毫秒级 `.bak` 原子重命名，任何异常自动回滚恢复旧版，绝不会把软件更坏或更丢。
3. **macOS 自动清理下载隔离属性（Quarantine）**：替换新版 `.app` 时自动清除 `com.apple.quarantine`，避免开源未公证应用自更新重启后被 macOS 拦截提示“已损坏/无法打开”。
4. **只读目录优雅降级**：如果用户直接双击在只读 `.dmg` 镜像内运行软件，或放在无写权限的系统保护目录，更新器下完并校验通过后会自动在 Finder/资源管理器中打开新安装包引导覆盖，不盲目报错。
5. **同步打通 `voxrack-cli update`**：命令行也能直接查版本和一键升级。

---

## 6. 留给实施阶段（Builder）的自由度

- `juce::URL::createInputStream` / `juce::WebInputStream` 超时参数、重定向最大跳数与 `64 KB` 流式读取缓冲区细节。
- `UpdateInstaller` 单元测试中使用临时模拟目录（Mock `.app` Bundle / Mock `.zip` 包与本地注入的测试 Release JSON）验证完整暂存、Zip Slip 防护、SHA-256 拦截与替换回滚脚本的组织方式。
