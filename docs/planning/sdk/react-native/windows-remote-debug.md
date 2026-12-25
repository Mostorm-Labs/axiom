# Windows 大屏远程调试 Axiom RNW Demo

从 macOS 或 Windows 发起 SSH、SCP、SFTP 操作时，使用目标设备已登记的开发根目录。初次登记默认 `C:\Dev`。目录、工具版本冲突和锁恢复由 [axfoundation #3](https://github.com/Mostorm-Labs/axfoundation/issues/3) 管理。Axiom 固定 [0.1.0 候选提交](https://github.com/Mostorm-Labs/axfoundation/tree/cc0e0a6b82f356f62684a6326ad0e1db7f86a642/windows-remote-dev)，源代码和 ZIP 的校验值在 [锁文件](../../../../tools/windows-remote/axfoundation.lock.json) 中。[上游 PR #4](https://github.com/Mostorm-Labs/axfoundation/pull/4) 已合入，0.1.0 尚待正式发布。

## 首次连接

1. 通过设备登记资料核对 SSH 主机密钥，在发起端配置 `known_hosts` 和 SSH 别名。使用设备已授权的账户和密钥。
2. 连接后核对设备和账户。已有开发根目录时先读取它的 `AGENTS.md` 和 `.dev-environment.json`。遇到未知版本、权限或路径冲突，以及需要安装、升级或迁移时，请设备负责人确认。

   ```sh
   ssh -T -o BatchMode=yes -o StrictHostKeyChecking=yes windows-dev hostname
   ssh -T -o BatchMode=yes -o StrictHostKeyChecking=yes windows-dev whoami
   ```

3. 在发起端从 Axiom 仓库根目录运行引导器。它校验固定提交的源归档，用上游打包器生成 ZIP，校验后用 SCP 传输。目标端复核 ZIP 后运行上游 `bootstrap.ps1`。若已有该 ZIP，使用 `--archive` 直接传输并校验。发起端需要 Python 3.11 或更新版本及 OpenSSH 客户端，目标设备初始化只需已启用的 SSH 和 PowerShell。Windows 发起端可将 `python3` 换成 `py -3`。

   ```sh
   python3 tools/windows-remote/bootstrap.py windows-dev
   ```

   设备使用已登记的自定义目录时可明确指定。需要 SFTP 时使用以下调用。

   ```sh
   python3 tools/windows-remote/bootstrap.py windows-dev --root 'D:\Dev' --transfer sftp
   ```

   保持同一设备和登记目录重跑引导命令，核对返回的根目录和工具版本。需要管理员权限时由设备负责人处理。

## 检查和重连

```sh
ssh -t -o BatchMode=yes -o StrictHostKeyChecking=yes \
  -o ServerAliveInterval=15 -o ServerAliveCountMax=4 windows-dev \
  powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass
```

在 SSH PowerShell 中用初始化返回的根目录。核对登记文件的版本和 [锁文件](../../../../tools/windows-remote/axfoundation.lock.json) 一致。隔离测试使用自定义登记目录时，给每次 axfoundation 调用及 `build_rnw.ps1` 传相同的 `-RegistrationDirectory`。

```powershell
$root = 'C:\Dev'
$task = 'rnw-207-check'
$toolVersion = '0.1.0'
$tools = Join-Path $root "tools\axfoundation\$toolVersion"
Get-Content -LiteralPath (Join-Path $root 'AGENTS.md') -Encoding UTF8
& "$tools\doctor.ps1" -Root $root -Json
& "$tools\status.ps1" -Root $root -Json
& "$tools\workspace.ps1" -Root $root -Action Inspect -Project axiom -Task $task -Json
```

核对主机、账户、剩余空间、当前运行版本和进程、锁持有者及交互会话。SSH 断开时以原任务 ID 重连，对照日志和 PID、进程启动时间。构建仍在运行时继续查看原日志。锁失效时按上游恢复说明核对归属及剩余构建进程，再恢复原工作区。并行任务使用不同的稳定任务 ID。

## 检出和构建

从发起端取 `git rev-parse HEAD` 的完整 40 位 SHA。待验证的本地改动先在功能分支提交并推送，已在 `origin` 的提交直接复用。首次为该任务检出之前，确认设备上的主仓库 `repos\axiom` 已就绪。它缺失时执行下列初始化命令一次。

```powershell
$repo = 'https://github.com/Mostorm-Labs/axiom.git'
& "$tools\workspace.ps1" -Root $root -Action Ensure -Project axiom -Task main -Repository $repo -Branch main -Json
```

任务目录 `worktrees\axiom\<task>` 使用单独的本地分支。若主仓库是普通目录，先核对它已有目标提交。需要取回新提交时，持有 `axiom/main` 的工作区写锁再 fetch。

```powershell
$branch = Read-Host 'Branch already pushed to origin'
$revision = Read-Host 'Full requested commit SHA'
$repo = 'https://github.com/Mostorm-Labs/axiom.git'
$main = & "$tools\workspace.ps1" -Root $root -Action Inspect -Project axiom -Task main `
  -Repository $repo -AllowCompatibilityLink -Json | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw 'Main repository verification failed' }
if (!$main.workspace.compatibilityLink) {
  git -C $main.workspace.source cat-file -e "$revision^{commit}"
  if ($LASTEXITCODE -ne 0) {
    $lease = & "$tools\lock.ps1" -Root $root -Action Acquire -Scope Workspace -Project axiom -Task main -Json | ConvertFrom-Json
    if (!$lease.id) { throw 'Main workspace is occupied' }
    try {
      git -C $main.workspace.source fetch --no-tags --no-recurse-submodules origin "refs/heads/$branch"
      if ($LASTEXITCODE -ne 0) { throw 'Could not fetch from origin' }
    } finally {
      & "$tools\lock.ps1" -Root $root -Action Release -Scope Workspace -Project axiom -Task main -LeaseId $lease.id -Json
    }
  }
}
$checkout = & "$tools\workspace.ps1" -Root $root -Action Ensure -Project axiom -Task $task `
  -Repository $repo -Branch "remote-rnw-$task" -ExpectedCommit $revision -Json | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw 'Workspace verification failed' }
$tree = $checkout.workspace.source
$version = "rnw-$($revision.Substring(0,12))-01"
& "$tree\tools\windows-remote\build_rnw.ps1" -Root $root -Task $task -Revision $revision `
  -OriginBranch $branch -PackageVersion $version
```

在同一工作区再次运行构建即可增量复用。重建已经核实的 SHA 时可省略 `-OriginBranch`。同一任务更新到新提交时，直接给构建入口传新 SHA 和 `-OriginBranch`，由入口在工作区写锁内校验远端分支并快进。省略 `-PackageVersion` 可以只构建。入口使用 x64 MSVC 14.51、Windows SDK 10.0.26100.0、Python 3.12、CMake、Ninja、MSBuild 和符合 Demo `engines` 的 Node。RNW autolink 还需要可发现的 PowerShell 7。需要时用 `-NodeDirectory` 和 `-PowerShellDirectory` 选择已经准备好的工具目录。

- Native SDK 的 Ninja 构建登记在 `build\axiom\<task>`。Semantic SDK 从共享 Store 按锁文件解析，可以用 `-SemanticStore` 指定已登记的 Store。Skia 缓存按锁定 ZIP 哈希分目录，或用 `-SkiaInstallRoot` 核验和复用已有的 `skia-sdk` 安装目录。两个 SDK 都使用已发布的预编译包。
- RNW 通过仓库的 `prepare.py` 和 `build.ps1` 构建。`npm ci` 遵守项目锁文件，`node_modules` 和 NuGet 生成的锁文件保留在各自工作区，通过 npm 和 NuGet 下载缓存复用已取得的依赖。脚本记录就地输出 `demos\react-native\hosts\windows\windows\x64\Release`。
- 需要验证内置绘图和外部 Live 连接时，给 `build_rnw.ps1` 传 `-WithCodex`。构建会在打包前准备并检查 `CodexLive` 下的 Node、stdio 和 HTTP 入口及锁定依赖。`-Offline` 也适用于这一步。运行时使用设备上已登录的 Codex，安装包不含账号配置。
- 准备轻量依赖并填充共享缓存后，可用 `-Offline` 让 Semantic、Skia 和 npm 走已验证的缓存。MSBuild 仍按 RNW 的 `NuGet.config` 执行 NuGet restore。入口在编译原生 SDK、准备 npm 和启动 MSBuild 前分别检查剩余空间。首次完整构建按约 5 GiB 的增量空间加设备的预留量评估。构建日志和 JSON 收据位于 `logs\axiom\<task>`，独立包准备在 `temp\axiom\<task>`。

## 部署、回退和清理

用构建收据中的 `packagePath` 和 `manifestSha256` 登记完整的 Release 包。分开的版本目录能够携带自包含的 RNW 运行库、JavaScript bundle 和 Axiom 资源。如果构建成功而打包中止，`rnw-build.json` 仍会记录 `rnwOutput` 和 `nativeInstall`。空间足够且持有该工作区写锁时，可用这两个目录单独重试打包。

```powershell
$build = Get-Content -LiteralPath (Read-Host 'Path to rnw-build.json') -Raw | ConvertFrom-Json
$destination = Join-Path (Split-Path -Parent $build.nativeInstall) 'package'
$package = python (Join-Path $build.workspace 'tools\windows-remote\package_rnw.py') `
  --source $build.rnwOutput --native-install $build.nativeInstall --output $destination `
  --version $version --revision $build.revision | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw 'RNW packaging failed' }
```

```powershell
if (!$package) { $package = (Get-Content -LiteralPath (Read-Host 'Path to rnw-build.json') -Raw | ConvertFrom-Json).package }
$stage = @{ Root = $root; Project = 'axiom'; Task = $task; Version = $package.version;
  PackagePath = $package.packagePath; ManifestSha256 = $package.manifestSha256 }
& "$tools\deploy.ps1" @stage -Json
```

确认 `runtime\axiom\releases` 中对应版本通过清单校验。切换前核对主动投屏、Demo 和会话占用。获得操作授权后，在目标设备的活动交互桌面会话里执行切换。Axiom 和 NearCast 使用同一登记根目录和同一个 axfoundation 设备前台锁。前台冲突时保留当前演示。用同一个会话执行回退。

```powershell
$session = [System.Diagnostics.Process]::GetCurrentProcess().SessionId
& "$tools\deploy.ps1" @stage -Activate -AuthorizeSwitch -Mode Foreground -SessionId $session -Json
# 需要回退且已获授权时执行
& "$tools\rollback.ps1" -Root $root -Project axiom -Task $task -AuthorizeSwitch `
  -Mode Foreground -SessionId $session -Json
```

健康检查核对版本目录内的 Demo 进程、会话、响应窗口和实际加载的 `axiom.dll`，交互验收仍需在该会话上操作画布。用 Windows App 可以检查挂载、工具切换、撤销和重做。物理触控、压感和 DPI 使用实屏记录。报告构建、启动、就绪和交互各自的结果。

```powershell
& "$tools\status.ps1" -Root $root -Json
& "$tools\cleanup.ps1" -Root $root -Project axiom -Task $task -Json
```

先看清理预览及跳过理由。对已登记、无人使用且已确认可再生成的本任务输出，才使用 `-Apply -ConfirmRegenerable -Path <绝对路径>`。保留运行和回退目录、共享 SDK 缓存、目录联接、其他任务文件及未提交修改。收尾报告包含工作区、完整 SHA、产物、日志、运行版本和剩余空间。需要取回日志时，从发起端执行 `scp 'windows-dev:C:/Dev/logs/axiom/<task>/<run>/build.log' .`，或用 `sftp windows-dev` 后执行 `get`。

此前物理机的 RNW 构建和交互证据保存在 [2026-11-02 验证](evidence/2026-11-02-windows-rnw-physical-003/report.md)和[加速验收](../evidence/20261213-sdk-inventory/acceptance.md)。
