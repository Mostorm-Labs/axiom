# 从 Mac 远程调试 Axiom Windows Demo

Windows 电脑负责构建和运行 RNW Demo。Mac 用 SSH 提交一次构建和启动任务，用 Windows App 查看画板、操作 Visual Studio 和检查断点。第一次直接在 Windows 桌面跑通构建和输入测试，再把同一条命令交给任务计划程序。

## 一次配置

1. 在 Windows 确认机器名或局域网地址、用于调试的 Windows 账号、仓库目录和 RNW Demo 工程目录。Mac 与该电脑通过局域网或 VPN 互通。启用 Windows OpenSSH Server，把 Mac 的公钥放进该账号的 `authorized_keys`。用 `ssh windows-dev hostname` 验证连接。管理员账号的公钥目录和 ACL 按微软说明配置。[Windows OpenSSH](https://learn.microsoft.com/en-us/windows-server/administration/openssh/openssh_install_firstuse) · [公钥认证](https://learn.microsoft.com/en-us/windows-server/administration/openssh/openssh_keymanagement)
2. 在 Windows 启用远程桌面并授权同一个账号。用 Mac 上的 Windows App 连接一次，确认可以打开 Windows 上的 Visual Studio 和 Demo 工程。需要在物理屏幕上测笔、触控或显示表现时，保留物理会话，并通过已获授权的屏幕共享查看该会话。[Windows App 连接说明](https://learn.microsoft.com/en-us/windows-app/get-started-connect-devices-desktops-apps)
3. 复用现有 RNW 工程。仓库验证组合为 React Native 0.84.1、React Native Windows 0.84.0、React 19.2.3 和 Node 22。Windows x64 的已有构建使用 VS 2026、MSVC v145 和 Windows SDK 10.0.26100.0。先从 x64 Developer PowerShell 验证 `MSBuild`、`node`、`python`、`cmake` 和 `ninja` 都能运行。[项目开发说明](../../../../sdk/react-native/README.md) · [已有 Windows 构建记录](evidence/2026-11-02-windows-rnw-physical-003/report.md)

Mac 上的 SSH 别名可以放在自己的 `~/.ssh/config` 中。

```sshconfig
Host windows-dev
  HostName WINDOWS_HOST
  User WINDOWS_USER
  IdentityFile ~/.ssh/id_ed25519_axiom_win
```

## 首次构建与运行

在 Windows 使用本次确认的提交创建独立工作树，例如 `C:\AxiomLab\src`。Mac 有尚未提交的变更时，要为这次调试同步经过审查的补丁，或使用包含这些变更的指定提交。日志记录基准 SHA 和工作树状态，避免把旧 DLL 当成本次产物。正式打包脚本要求源码与传入的提交完全匹配。

从该仓库的 x64 Developer PowerShell 运行以下命令。为每次运行指定新的输出目录。

```powershell
$rev = git rev-parse HEAD
$run = "out\windows-remote\$($rev.Substring(0, 8))-$(Get-Date -Format yyyyMMdd-HHmmss)"
python tools/release/build_native_sdk.py --target windows-x64 --build "$run\native-build" --output "$run\native-install" --offline
if ($LASTEXITCODE) { throw "Native SDK build failed: $LASTEXITCODE" }
python tools/release/native_package.py --common --output "$run\rn-common" --revision "$rev"
if ($LASTEXITCODE) { throw "Common package staging failed: $LASTEXITCODE" }
python tools/release/native_package.py --platform windows --install "windows-x64=$run\native-install" --output "$run\rn-windows" --revision "$rev"
if ($LASTEXITCODE) { throw "Windows adapter staging failed: $LASTEXITCODE" }
```

先用仓库的依赖解析入口准备锁定的 Semantic 和 Skia SDK，再验证离线构建。本次测试的消费者同时安装同次生成的 `@mostorm/axiom-react-native` 与 `@mostorm/axiom-react-native-windows`。把两个本地包放到消费者锁文件指定的位置。在新的测试消费者中，从包生成的锁文件开始就使用这两个来源。保留已完成的旧环境用于回归。

在 RNW Demo 工程中使用 `npm ci`、RNW autolink 和 `MSBuild`。

```powershell
npm ci --no-audit --no-fund
if ($LASTEXITCODE) { throw "Dependency install failed: $LASTEXITCODE" }
node node_modules/react-native/cli.js autolink-windows --no-telemetry
if ($LASTEXITCODE) { throw "RNW autolink failed: $LASTEXITCODE" }
MSBuild windows/AxiomRNPhysical.sln /restore /t:AxiomRNPhysical /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v145 /p:PlatformToolsetVersion=145 /p:WindowsTargetPlatformVersion=10.0.26100.0 /p:AppxBundle=Never /m:2 /nr:false /v:minimal
if ($LASTEXITCODE) { throw "RNW build failed: $LASTEXITCODE" }
```

在实际工程里使用它的解决方案和项目名。历史验证的解决方案是外部 RNW 消费者工程的一部分。当前仓库保存了 [参考工程源码](evidence/2026-11-02-windows-rnw-physical-003/consumer) 和 [命令记录](evidence/2026-11-02-windows-rnw-physical-003/commands.json)。启动时核对进程实际加载的 `MostormAxiom.dll`、`axiom.dll` 和同批资源。先启动 Release Demo 验证安装与画板就绪。需要 C++ 断点时，在 Visual Studio 中启动或附加进程，通过「模块」窗口核对 DLL 和符号路径。调试 SDK 内部时使用匹配同一次本机编译的 DLL 与 PDB。[Visual Studio 模块窗口](https://learn.microsoft.com/en-us/visualstudio/debugger/how-to-use-the-modules-window)

## 由 Mac 一键启动

把首次跑通的命令收据固定成 Windows 上的 `Run-AxiomDemoDebug.ps1`。脚本记录完整 SHA、是否有补丁、所用工具链、两个 DLL 的哈希、启动命令和进程 ID，并每次写入新的日志目录。需要调用 VS 环境时，从脚本用 `cmd.exe` 执行 VS 的 `VsDevCmd.bat` 和构建入口。构建失败时记录退出码并跳过启动。通过明确配置选择当前工程的启动方式，本地 EXE 用完整路径启动，打包的应用用已验证的部署和应用入口。

在 Windows 将该脚本注册为 `AxiomDemoDebug`，运行账号与登录桌面的账号一致。任务设为「仅在用户登录时运行」，并设置已有实例运行时忽略重复启动。先在 Windows 执行一次，再从 Mac 发送触发命令。[任务计划交互运行规则](https://learn.microsoft.com/en-us/windows/win32/taskschd/schtasks)

```powershell
$action = New-ScheduledTaskAction -Execute "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" `
  -Argument '-NoProfile -File "C:\AxiomLab\Run-AxiomDemoDebug.ps1"' -WorkingDirectory 'C:\AxiomLab'
$principal = New-ScheduledTaskPrincipal -UserId (whoami) -LogonType Interactive -RunLevel Limited
$settings = New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName AxiomDemoDebug -Action $action -Principal $principal -Settings $settings
Start-ScheduledTask -TaskName AxiomDemoDebug
```

```sh
ssh windows-dev 'schtasks /Run /TN AxiomDemoDebug'
ssh windows-dev 'schtasks /Query /TN AxiomDemoDebug /V /FO LIST'
```

任务接受请求后等待本次运行的日志和进程 ID。可以通过 SCP 取回构建日志、截图和本次产物的哈希。需要同时操作 UI 或停在断点时，从 Mac 打开 Windows App，进入任务所在的用户会话。

## 首轮验收

- 先验证 Demo 启动、画布附着、工具切换、画板二级菜单及重挂载。
- 用鼠标画一笔，观察按下时的即时预览和抬起后的正式笔迹。再核对撤销重做，以及预览在切换工具或丢失窗口焦点后正确清除。优先完成已有报告留下的 Z-order 命中和落笔复测。
- 实机分别测鼠标、触屏和笔，再测窗口大小、DPI 变化和重启。远程桌面记录用于验证远程交互流程，物理笔压和设备显示证据来自实际设备。
- 构建成功、任务启动、Demo 就绪和画板交互分别记录。保留最后一个已验证的产物目录，在新一轮失败时可直接运行它核对环境。遇到无法从 Mac 连接的情况，先核对账号、主机密钥、登录会话和网络，再看应用日志。
