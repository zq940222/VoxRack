# VoxRack 官网与下载发布

主站为 [voxrack.qzai.org](https://voxrack.qzai.org/)，[Cloudflare Pages 默认域名](https://voxrack.pages.dev/) 和 [GitHub Pages](https://zq940222.github.io/VoxRack/) 保留备用。主站的版本清单和安装包与网页同域。Pages 每次部署只包含 GitHub 最新正式版，历史版本请从 [Releases](https://github.com/zq940222/VoxRack/releases) 下载。对外分享请用 [下载页](https://voxrack.qzai.org/#download)，版本直链可能随下次发版失效。

## 自动发布

仓库的 Actions Secrets 需要以下两项。

- `CLOUDFLARE_ACCOUNT_ID` 对应 Pages 项目 `voxrack` 所在账户。
- `CLOUDFLARE_API_TOKEN` 使用仅限该账户的 Cloudflare Pages 编辑令牌。不要提交令牌或复制个人 OAuth 凭据。

修改 main 分支的 website 目录或 Cloudflare 工作流，以及推送 v 开头的标签并完成 GitHub Release 发布后，均会触发 Cloudflare 部署。也可在 [Deploy Cloudflare Pages](https://github.com/zq940222/VoxRack/actions/workflows/cloudflare.yml) 选择 main 手动运行。每次均从 main 构建官网，并以 GitHub 的 latest 正式版为准。手动更改 GitHub 最新版后请重新运行工作流。

Windows 构建生成 `VoxRack-Windows-x64.zip`。安装器工作流从同一份 ZIP 生成 `VoxRack-Setup.exe`，依次测试英文安装、中文覆盖安装、快捷方式和卸载。打标签前确认标签与应用版本一致，例如 `v1.0.0` 对应 `1.0.0`。如需为旧版补包，可手动运行 [Package Windows installer from a release](https://github.com/zq940222/VoxRack/actions/workflows/windows-backfill.yml)，输入正式版标签。默认只生成构建产物。选择 main 并勾选 `publish` 时，工作流会核对旧版 DMG 和 ZIP 的摘要，补发 EXE 并更新校验清单，已有 EXE 时停止。补发后需重新触发官网部署。

脚本校验 Windows EXE、便携 ZIP、macOS DMG 和 SHA256SUMS.txt 后，生成 /downloads/latest.json。浏览器测试通过后整体部署。失败时保留上一次部署，在 Actions 查看失败步骤后重试。可在 Cloudflare Pages 的 Deployments 中回滚官网和下载。回滚前请核对目标部署包含的版本。

客户端默认通过 `https://voxrack.pages.dev/downloads/latest.json` 访问同一份清单，按版本号拼接同域下载路径，校验安装包 SHA256。镜像不可用时使用 GitHub。旧客户端须升级到包含此改动的版本才能使用新地址。自行构建可传 `-DVOXRACK_SITE_ORIGIN=` 仅使用 GitHub。

## 从本机部署

需要 Node.js 22.19 以上、Chrome、已登录的 GitHub CLI 和 Wrangler。以下命令在仓库根目录执行。最后一步发布到正式站。

```sh
cd website
npm ci
npm test
npm run prepare:pages
npm run deploy:pages
```

普通的 `npm run build` 产生 GitHub Pages 备用站，不包含安装包。部署后检查 /zh/、/en/ 和 /downloads/latest.json，并将三个下载文件与 GitHub Release 的 SHA256SUMS.txt 比对。

## 可选的 R2 迁移

[Pages 单文件上限为 25 MiB](https://developers.cloudflare.com/pages/platform/limits/)。超过上限时构建会停止。当前线上无需 R2。若要切换，先在控制台启用 R2，创建私有桶 `voxrack-releases`，为上传步骤配置 R2 写权限，并同步调整自动部署流程，防止下次覆盖。

在 website 目录中使用 prepare-pages.sh 获取的同一份 release.json、三个安装包和校验文件。将脚本中 `--pages` 改为 `--remote` 会先上传四个对象再更新清单。用 `--local` 可在本机模拟。使用 `r2/wrangler.json` 和 r2/functions 下的下载处理器，从 r2 目录运行 `npx --yes wrangler@4.174.0 pages dev ../dist` 验证下载，再用 `npx --yes wrangler@4.174.0 pages deploy ../dist --branch main` 部署。此模式的浏览器测试也需连接该 Pages 服务，Vite 预览无法访问私有桶。下载路径保持不变。
