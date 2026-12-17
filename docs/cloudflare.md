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

## 用户反馈

### 管理后台

发布后通过 [VoxRack 反馈管理](https://voxrack.qzai.org/admin/) 登录。仅主站域名开放管理接口，不提供注册或找回密码入口。后台地址可以收藏。只有持有专属随机密码的人能登录，请勿把密码、校验值或会话令牌发到聊天、工单或仓库。

- **查看和筛选**　按处理状态、反馈类型、来源组合筛选，或搜索编号、标题、描述、环境、联系方式和内部备注。每页 20 条，最新反馈排在前面。状态栏显示整个收件箱的数量，列表显示当前筛选结果数。时间按浏览器本地时区显示。
- **处理**　选中反馈，设置为待处理、已计划、处理中、已解决或已关闭，填写内部备注并保存。备注不会发送给用户。遇到版本冲突时先复制本次备注，再刷新查看其他窗口的修改。
- **垃圾箱**　标记垃圾后，系统会拦截标题和正文相同的后续提交。比较时忽略大小写、空白和不可见格式字符。误判时在垃圾箱恢复，若另有相同内容仍在垃圾箱，拦截继续生效。不会永久删除反馈。
- **登录和退出**　会话最长 8 小时，退出后服务端撤销当前会话。登录接口按网络限制每 10 分钟 5 次。专属密码仅用于登录，无需登录 Cloudflare 即可日常处理反馈。

### 管理员凭据

请将管理员密码保存在个人密码管理器中。只在主站 HTTPS 后台输入正式密码。后台登录采用 [OWASP 会话管理建议](https://cheatsheetseries.owasp.org/cheatsheets/Session_Management_Cheat_Sheet.html)，会话使用 HttpOnly、Secure、SameSite=Strict Cookie。管理接口校验同源请求和会话，响应禁止缓存。

更换密码或自行部署时，使用密码管理器生成 **32 个加密随机字节**，用无填充 Base64URL 编码为 43 个字符，安全保存。请勿使用自行编写的短密码。将这 43 个字符的 SHA-256 小写十六进制摘要（不含换行）写入生产环境的 [Pages Secret](https://developers.cloudflare.com/pages/functions/bindings/#secrets) `FEEDBACK_ADMIN_SHA256`，重新部署后旧密码和旧会话失效。若凭据泄露，立即撤销活动会话并轮换密码。可在 D1 执行 `DELETE FROM feedback_sessions;` 使所有设备退出。

### 防刷和存储

官网和客户端共享服务端限制。IPv4 按地址、IPv6 按 /64 网段统计。固定窗口每分钟限 3 次、每 10 分钟限 5 次。相同内容在同一网络每 10 分钟限 1 次，跨网络每 10 分钟最多 4 次。原请求重试沿用原编号。额外检查请求大小、字段长度、过多链接、空白内容和网页隐藏字段。限流表仅保存带时间窗口的哈希、到期时间和计数，后续请求清理过期记录。限流可能影响共用出口的用户，也无法完全阻止分布式滥用。

正式库为 `voxrack-feedback`。需要排查时，可在 D1 查询未处理的反馈，以下时间为 UTC。

```sql
SELECT f.id, f.created_at, f.category, f.source, f.title
FROM feedback f LEFT JOIN feedback_review r ON r.id = f.id
WHERE f.status = 'new' AND COALESCE(r.spam, 0) = 0
ORDER BY f.created_at DESC LIMIT 50;
```

联系方式仅用于跟进。反馈正文可能包含个人信息，转到公开 Issue 前先去除个人信息和私密内容。反馈表不会自动清理，完成跟进后可按需清除联系方式或删除记录。

### 首次部署和验证

`website/wrangler.json` 已配置 [Pages 的 D1 绑定](https://developers.cloudflare.com/pages/functions/wrangler-configuration/) `FEEDBACK`。现有正式库已初始化，无需重复创建。预览部署不接入正式库。更换账户时，请使用具备 D1 写入权限的身份在 `website` 目录执行 `npm run wrangler -- d1 create voxrack-feedback`，更新配置内的 `database_id`，再用 `npm run wrangler -- d1 execute voxrack-feedback --remote --file feedback.sql` 初始化表。无需将个人凭据写进网页或客户端。

先发布 Cloudflare Pages，再发布带反馈功能的客户端。客户端和 GitHub Pages 备用站向 `https://voxrack.qzai.org/api/feedback` 提交，Cloudflare 主站和默认域名使用同源接口。此接口只接收提交，不提供公开查询。部署后可用 GET 请求检查路径，预期返回 HTTP 405。只有收到有效编号才显示提交成功。

本地联调在 `website` 目录运行以下命令。测试后台时，在被 Git 忽略的 `.dev.vars` 写入独立测试密码的 `FEEDBACK_ADMIN_SHA256` 校验值，访问本机 `/admin/`。不要复用正式密码。使用 Wrangler 本地 D1 和 Pages Functions，普通 Vite 预览没有写入接口。

```sh
npm run build
npm run wrangler -- d1 execute voxrack-feedback --local --file feedback.sql
npm run wrangler -- pages dev dist
```

打开本地地址的 `/zh/#feedback` 提交一条测试数据，在另一个终端运行 `npm run wrangler -- d1 execute voxrack-feedback --local --command "SELECT id, source, category, status FROM feedback"` 核对回执。切换到下述可选 R2 方案时，需一并迁移 `functions/api/`、`server/`、管理员校验值和 D1 绑定。

## 可选的 R2 迁移

[Pages 单文件上限为 25 MiB](https://developers.cloudflare.com/pages/platform/limits/)。超过上限时构建会停止。当前线上无需 R2。若要切换，先在控制台启用 R2，创建私有桶 `voxrack-releases`，为上传步骤配置 R2 写权限，并同步调整自动部署流程，防止下次覆盖。

在 website 目录中使用 prepare-pages.sh 获取的同一份 release.json、三个安装包和校验文件。将脚本中 `--pages` 改为 `--remote` 会先上传四个对象再更新清单。用 `--local` 可在本机模拟。使用 `r2/wrangler.json` 和 r2/functions 下的下载处理器，从 r2 目录运行 `npx --yes wrangler@4.174.0 pages dev ../dist` 验证下载，再用 `npx --yes wrangler@4.174.0 pages deploy ../dist --branch main` 部署。此模式的浏览器测试也需连接该 Pages 服务，Vite 预览无法访问私有桶。下载路径保持不变。
