# 从 Mac 远程调试 Axiom RNW Demo

在 Mac 的功能分支开发并推送到 `origin`。Windows 在独立验证工作树中检出指定提交，用对应源码和 Windows 原生 SDK 运行 RNW Demo。Mac 通过 SSH 发起验证，用 Windows App 操作画板或在 Visual Studio 中检查断点。

## 用 Windows 远程验证

在 Mac 的 Axiom Codex 会话中说「用 Windows 远程验证」，按以下流程执行。

1. 核对 Mac 工作树、分支和本轮改动。验证本地改动时，只提交任务范围内的文件并推送到 `origin` 的功能分支。若当前在共享分支，为本次改动建立功能分支。已有推送的目标提交直接复用。
2. 使用功能分支名和完整提交 SHA 调用 Windows 启动入口。Windows 从 `origin` 获取该分支，在专用工作树内检出指定 SHA 并启动或刷新原生 Demo。
3. 核对请求和实际运行的 SHA、画板就绪状态及本轮要求的交互。带回日志和可用的截图。发现问题时在 Mac 功能分支修复并推送下一笔提交，再按新 SHA 复验。验证通过后按用户的后续指令合并。

推送功能分支后，从 Mac 的仓库根目录执行以下命令。它读取当前分支和完整 `HEAD` SHA，通过标准输入调用已验证的 [Windows 启动入口](#windows-启动入口)。验证其他已推送的提交时，将前两行分别设为目标分支的 `refs/heads/...` 引用和目标提交的完整 SHA。

```sh
rnw_verify_ref=$(git symbolic-ref --quiet HEAD) &&
  rnw_verify_sha=$(git rev-parse --verify HEAD) &&
  printf '%s\n%s\n' "${rnw_verify_ref#refs/heads/}" "$rnw_verify_sha" |
    ssh -T -o BatchMode=yes -o ConnectTimeout=6 -o StrictHostKeyChecking=yes \
      -o HostKeyAlgorithms=ssh-ed25519 -o ServerAliveInterval=15 -o ServerAliveCountMax=4 \
      windows-dev 'powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File C:\Users\NearHub\axrn\rnw-verify\Invoke-AxiomRnwVerify.ps1 -UseStdin'
```

首次连通时先用 `ssh windows-dev hostname` 验证登录。Windows 端需能读取 `origin`，并已配置独立工作树、Metro 和交互式启动任务。遇到阻塞时报告失败的步骤和日志。

## 一次配置

1. 在 Windows 确认机器名或局域网地址、用于调试的 Windows 账号、仓库目录和 RNW Demo 工程目录。Mac 与该电脑通过局域网或 VPN 互通。启用 Windows OpenSSH Server，把 Mac 的公钥放进该账号的 `authorized_keys`。用 `ssh windows-dev hostname` 验证连接。管理员账号的公钥目录和 ACL 按微软说明配置。[Windows OpenSSH](https://learn.microsoft.com/en-us/windows-server/administration/openssh/openssh_install_firstuse) · [公钥认证](https://learn.microsoft.com/en-us/windows-server/administration/openssh/openssh_keymanagement)
2. 在 Windows 启用远程桌面并授权同一个账号。用 Mac 上的 Windows App 连接一次，确认可以打开 Windows 上的 Visual Studio 和 Demo 工程。需要在物理屏幕上测笔、触控或显示表现时，保留物理会话，并通过已获授权的屏幕共享查看该会话。[Windows App 连接说明](https://learn.microsoft.com/en-us/windows-app/get-started-connect-devices-desktops-apps)
3. 复用现有 RNW 工程。仓库验证组合为 React Native 0.84.1、React Native Windows 0.84.0、React 19.2.3 和 Node 22。Windows x64 的已有构建使用 VS 2026、MSVC v145 和 Windows SDK 10.0.26100.0。先从 x64 Developer PowerShell 验证 `MSBuild`、`node`、`python`、`cmake` 和 `ninja` 都能运行。[项目开发说明](../../../../sdk/react-native/README.md) · [已有 Windows 构建记录](evidence/2026-11-02-windows-rnw-physical-003/report.md)

已验证的主机为 `NEARHUB-12450H`。Mac 的 `~/.ssh/config` 使用以下条目。

```sshconfig
Host windows-dev
  HostName 192.168.18.88
  User nearhub
  Port 22
  IdentityFile ~/.ssh/id_ed25519
  IdentitiesOnly yes
```

将 `IdentityFile` 设为与 Windows 上已授权公钥配对的本机密钥。首次连接前核对 ED25519 主机指纹 `SHA256:17Nr5KpNs5WAIab7mRR7rtTz3AfVCRTIljC+GFXsXbU`，匹配后记录到本机 `known_hosts`。

| Windows 配置 | 实测值 |
| --- | --- |
| 验证工作树 | `C:\Users\NearHub\.codex\worktrees\rnw-verify\axiom` |
| RNW 消费者 | `C:\Users\NearHub\Documents\ChatGPT\axiom\out\windows-remote\consumer` |
| Metro 源码目录 | `C:\Users\NearHub\Documents\ChatGPT\axiom\out\windows-remote\shared\axiom-react-native` |
| Metro 地址 | `127.0.0.1:8081` |
| 交互式任务 | `AxiomRnwVerify`，在 `NearHub` 登录的桌面会话中运行 |

## 首次构建与运行

日常验证直接复用 Windows 的独立验证工作树。首次配置该目录时，从 Windows 的 Axiom 仓库运行以下命令。

```powershell
git fetch origin
git worktree add --detach C:/Users/NearHub/.codex/worktrees/rnw-verify/axiom origin/main
```

新环境可以直接使用[仓库中的 RNW 工程](../../../../demos/react-native/README.md#running-the-windows-demo)，通过 `demos/react-native/prepare.py windows` 准备依赖，随后从开发者 PowerShell 运行 `demos/react-native/hosts/windows/build.ps1`。下文保留已有远程验证任务的独立目录和提交校验流程。

复用已安装且配套的原生 SDK 和消费者依赖。首次准备 SDK 或改动涉及原生目标时，从验证工作树的 x64 Developer PowerShell 使用以下构建和打包入口。为每次构建指定新的输出目录。正式打包脚本要求源码干净且与传入的提交完全匹配。

```powershell
$rev = git rev-parse HEAD
$demoTargets = (Resolve-Path demos/react-native/hosts/windows/AxiomDemo.targets).Path
$run = "out\windows-remote\$($rev.Substring(0, 8))-$(Get-Date -Format yyyyMMdd-HHmmss)"
python tools/release/build_native_sdk.py --target windows-x64 --build "$run\native-build" --output "$run\native-install" --offline
if ($LASTEXITCODE) { throw "Native SDK build failed: $LASTEXITCODE" }
python tools/release/native_package.py --common --output "$run\rn-common" --revision "$rev"
if ($LASTEXITCODE) { throw "Common package staging failed: $LASTEXITCODE" }
python tools/release/native_package.py --platform windows --install "windows-x64=$run\native-install" --output "$run\rn-windows" --revision "$rev"
if ($LASTEXITCODE) { throw "Windows adapter staging failed: $LASTEXITCODE" }
```

先用仓库的依赖解析入口准备锁定的 Semantic 和 Skia SDK，再验证离线构建。本次测试的消费者同时安装同次生成的 `@mostorm/axiom-react-native` 与 `@mostorm/axiom-react-native-windows`。把两个本地包放到消费者锁文件指定的位置。在新的测试消费者中，从包生成的锁文件开始就使用这两个来源。保留已完成的旧环境用于回归。

在 RNW Demo 工程中使用 `npm ci`、RNW autolink 和 `MSBuild`。保留上一步解析的 `$demoTargets` 绝对路径，确认工程中安装了与 RNW 匹配的 `@react-native-windows/codegen`。如果还要联调 WPF 批注，改用同目录的 `AxiomDesktopAnnotation.targets`，该文件会一并导入 Demo 的原生弹窗和面板。

```powershell
npm ci --no-audit --no-fund
if ($LASTEXITCODE) { throw "Dependency install failed: $LASTEXITCODE" }
node node_modules/react-native/cli.js autolink-windows --no-telemetry
if ($LASTEXITCODE) { throw "RNW autolink failed: $LASTEXITCODE" }
MSBuild windows/AxiomRNPhysical.sln /restore /t:AxiomRNPhysical /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v145 /p:PlatformToolsetVersion=145 /p:WindowsTargetPlatformVersion=10.0.26100.0 /p:AppxBundle=Never "/p:ForceImportAfterCppTargets=$demoTargets" /m:2 /nr:false /v:minimal
if ($LASTEXITCODE) { throw "RNW build failed: $LASTEXITCODE" }
```

在实际工程里使用它的解决方案和项目名。历史验证的解决方案是外部 RNW 消费者工程的一部分。当前仓库保存了 [参考工程源码](evidence/2026-11-02-windows-rnw-physical-003/consumer) 和 [命令记录](evidence/2026-11-02-windows-rnw-physical-003/commands.json)。启动时核对进程实际加载的 `MostormAxiom.dll`、`axiom.dll` 和同批资源。先启动 Release Demo 验证安装与画板就绪。需要 C++ 断点时，在 Visual Studio 中启动或附加进程，通过「模块」窗口核对 DLL 和符号路径。调试 SDK 内部时使用匹配同一次本机编译的 DLL 与 PDB。[Visual Studio 模块窗口](https://learn.microsoft.com/en-us/visualstudio/debugger/how-to-use-the-modules-window)

### Metro 和 RNW Debug

使用验证消费者的 Debug 配置，从 Metro 加载 JS 并开启 Fast Refresh。让消费者加载当前验证工作树对应的本地 RN 开发包。若通过本地包链接安装，将包的真实目录加入 Metro 的 `watchFolders`，并把消费者的 `node_modules` 加入 `resolver.nodeModulesPaths`。检查共享 TSX 和 `.windows.tsx` 实际解析到同一轮的源码。更新开发包时包含新增、删除和重命名。

在消费者项目里启动 Metro，例如用 `npm start -- --host 127.0.0.1 --port 8081`。端口已被其他项目占用时，为本项目选用固定端口，并同步配置 RNW 宿主。纯 JS、TSX 和样式改动可以复用配套的原生构建，更新开发包后刷新 Demo。涉及 RNW 原生适配或 Runtime 的改动则重编相应目标，并核对实际加载的 DLL。

## Windows 启动入口

实测入口是 `C:\Users\NearHub\axrn\rnw-verify\Invoke-AxiomRnwVerify.ps1`。使用 `-UseStdin` 时，第一行传入分支名，第二行传入完整提交 SHA。启动入口通过已配置的消费者执行以下步骤。

1. 检查专用验证工作树状态。发现本地改动时报告文件并结束本轮。在该工作树内用 `git fetch origin "refs/heads/$Branch"` 获取请求分支，用 `git merge-base --is-ancestor $Commit FETCH_HEAD` 确认请求提交位于分支历史中。以 detached HEAD 检出该完整 SHA，并用 `git rev-parse HEAD` 核对。即使分支已前进也检出请求里的提交。
2. 更新验证消费者实际加载的开发包。按改动范围决定复用 Debug 构建还是重编，将实际源码目录、构建结果和 DLL 路径写入本轮日志。重编时也记录工具链和 DLL 哈希。
3. 用交互式任务启动或刷新 Demo。为每轮生成运行编号和日志目录，复用本项目的 Metro，同一时间只运行一次验证。SSH 调用等待本轮结果，并返回实际 SHA、Demo PID、就绪状态及日志路径。拉取、检出、构建或启动失败时返回对应的错误和非零退出码。

任务 `AxiomRnwVerify` 以登录桌面的 `NearHub` 账号运行。SSH 入口将本轮的分支和 SHA 交给该任务，再按请求 ID 读取 `C:\Users\NearHub\axrn\rnw-verify\logs\<请求 ID>\run.json`，并返回本轮退出码。[任务计划交互运行规则](https://learn.microsoft.com/en-us/windows/win32/taskschd/schtasks)

Windows 登录后，从 Mac 用已有提交调用入口，确认返回的是本轮进程和日志。可以通过 SCP 取回构建日志和截图。需要操作 UI 或停在断点时，从 Mac 打开 Windows App，进入任务所在的用户会话。

Mac 实测提交 `6dd6a59ac9f0fd9d65e473c78e5e1574cb7d3efd` 的检出 SHA 与 JS 执行 SHA 一致，画板就绪，SSH 返回 `0`。该轮请求 ID 为 `92fd45831358410f9dfb952c793a62f6`。

## 首轮验收

- 用已推送的提交验证 Demo 启动、画布附着、工具切换、画板二级菜单及重挂载。再检出另一个已推送的提交，确认第二轮的源码和 Demo 对应第二个 SHA。用无效提交验证错误退出。
- 用鼠标画一笔，观察按下时的即时预览和抬起后的正式笔迹。再核对撤销重做，以及预览在切换工具或丢失窗口焦点后正确清除。既有实屏结果见[加速验收记录](../evidence/20261213-sdk-inventory/acceptance.md)。
- 实机分别测鼠标、触屏和笔，再测窗口大小、DPI 变化和重启。远程桌面记录用于验证远程交互流程，物理笔压和设备显示证据来自实际设备。
- 支持状态订阅的版本还需关闭参数面板，切换圆头笔、马克笔和激光笔核对笔盘标记。检查启用、回退和恢复过程中提示与设置一致，关闭或切板后旧会话不再更新当前 UI。
- 构建成功、任务启动、Demo 就绪和画板交互分别记录。保留最后一个已验证的产物目录，在新一轮失败时可直接运行它核对环境。遇到无法从 Mac 连接的情况，先核对账号、主机密钥、登录会话和网络，再看应用日志。
