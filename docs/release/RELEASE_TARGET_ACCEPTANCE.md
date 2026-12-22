# 干净目标机手动验收

此流程只验证 随附候选版，不授权标签或正式发布。性能由开发机独立验收，仍是发布门槛；目标机的功能通过不能替代性能证据。首轮冻结环境为独立的 Windows 11 x64 23H2 / build 22631；其他系统结果单列，不能替代该环境。

## 准备和运行

使用候选交付工具生成的 `ArcEngine-<version>-target-validation.zip`、同名 `.sha256`，复制到目标机任意可写目录。候选包内含安装器、校验值、PowerShell 脚本、入口 cmd、说明及候选状态；无需安装 VS、CMake、Ninja、vcpkg 或 Python。安装器未签名，先核对交付的 SHA-256，不关闭系统安全功能。

在目标机的 64 位 Windows PowerShell 执行（替换 ZIP 实际路径）：

```powershell
$ErrorActionPreference = 'Stop'
$validationRoot = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'ArcEngineAcceptance'
$targetTemp = Join-Path $validationRoot 'tmp'
if (!(Test-Path -LiteralPath $targetTemp)) { New-Item -ItemType Directory -Path $targetTemp | Out-Null }
$env:TEMP = $targetTemp
$env:TMP = $targetTemp
$candidateZip = (Read-Host '输入验收 ZIP 完整路径（盘符不限）').Trim().Trim('"')
if (!(Test-Path -LiteralPath $candidateZip -PathType Leaf)) { throw 'ZIP 路径不存在，请核对实际文件名。' }
$hashFile = $candidateZip + '.sha256'
if (!(Test-Path -LiteralPath $hashFile -PathType Leaf)) { throw '请将配套校验文件放在同目录，文件名应为 ZIP 完整文件名加 .sha256。' }
$expectedHash = ((Get-Content -LiteralPath $hashFile -Raw).Trim() -split '\s+')[0]
$actualHash = (Get-FileHash -LiteralPath $candidateZip -Algorithm SHA256).Hash
if ($expectedHash -notmatch '^[A-Fa-f0-9]{64}$' -or $actualHash -ine $expectedHash) { throw 'ZIP SHA-256 不匹配，停止解压。' }
# 选择尚不存在的新解压目录；任何前置失败都会停止，不继续运行缺失的入口。
$bundleDir = Join-Path $validationRoot ('Bundle-' + [guid]::NewGuid().ToString('N'))
Expand-Archive -LiteralPath $candidateZip -DestinationPath $bundleDir
& (Join-Path $bundleDir 'Run-Target-Acceptance.cmd')
```

脚本接受任意盘符，默认工作目录为当前用户 LocalAppData\ArcEngineAcceptance；可用 `-WorkRoot` 指定其他目录。仍拒绝路径 junction/symlink 和已有 ArcEditor 卸载注册，避免替换已有安装。请仅在独立干净目标机输入 `CLEAN`；它还记录系统版本及 PATH 中可见的开发工具，但工具未发现不单独证明机器干净。版本与冻结目标不符时，保留验证结果但不标记必验环境通过。

## 验收内容

1. 校验安装器 SHA，标准安装到本次唯一的 `Installed` 子目录，逐文件核对安装 manifest。TEMP/TMP 与日志在同次验证目录。
2. 编辑器打开复制的 Key Escape 样板。请另外通过模板创建新的可写项目，完成新建、组件/属性编辑、保存、关闭重开、Play/Stop、Undo/Redo，并检查 Problems/Console。新版清单还要求首次打开助手、关闭后再开、从设置打开 AI 设置并正常退出编辑器；在窄/宽 Inspector 中检查 Transform、Camera、Sprite 与角色控制器的文字和多行控件没有被压扁或裁切。个人项目放在提示的 Projects 目录，不放在 Installed 中；不要破坏用于后续自动游戏验证的 Key Escape 副本。
   清单版本 4 另要求：普通窗口拖动、从最大化状态拖出还原、标题栏双击最大化/还原、边角缩放；菜单、播放和窗口按钮仍能点击。请在实际目标机操作验证，不能以 viewport 冒烟代替这些交互。
3. 关闭编辑器后，全部通过才输入 `PASS`。脚本使用安装后的工具和运行时导出 Key Escape，在不同工作目录、系统 PATH 下运行两关逃脱冒烟，再核对包完整性。
4. 卸载前会列出准确安装路径、用途和预计可释放文件字节数。核对后输入 `UNINSTALL` 才执行同一安装器的卸载程序。其他输入会保留安装并将验收记为未完成，不执行补充目录清理。
5. 检查 payload 文件与卸载注册是否移除。可能保留的程序设置单列记录；Projects、ExportedGame、运行日志和结果均保留，不自动删除。缺失/失败任何一项，保留原报告，不手改为 passed。

回传 脚本打印的 `<WorkRoot>\<本次标识>\target-results.json`、`install.log`、`uninstall.log`（如执行），失败时另附 Player 日志。不要附 API 密钥或未经选择的 dump。开发会话核对这些结果后才能关闭目标机项；人工口头“安装成功”不能代替完整结果。

本机自动安装测试使用 `/PORTABLE=1` 验证同一安装器的文件安装流程，不注册/卸载，不删除目录；它不等于本节的标准安装及卸载，也不等于干净目标机。

## 从人工确认处续跑

旧版确认区分大小写，小写 pass 会记录失败。现已改为忽略大小写及首尾空格；原报告不能直接改成通过。新脚本可通过 ResumeResult 读取旧记录，要求与原机名、OS build、架构一致，核对可信安装器/manifest SHA 及安装文件后跳过安装和项目复制，再请用户确认人工操作结果。

针对 B777C255… 候选的补救包入口为 Resume-Acceptance.cmd，须在原验收电脑运行。默认定位 `LocalAppData/ArcEngineAcceptance/20261206-164849-8c674195/target-results.json`，找不到时才提示输入原报告路径。原报告、安装和项目保留，新报告写入同目录 `target-results-resumed-<本次标识>.json`；已有导出目录不覆盖。导出/Player 后，仍须列明准确目录、用途、空间，并由用户确认卸载。

新报告分开记录 workflowPassed 与 passed。Windows 11 24H2 / build 26100 的功能结果单列，不能自动满足冻结的 22631 要求。退出码 0 为全部已声明门槛通过，1 为执行失败，2 为验收尚未完成（例如跳过卸载，或功能通过但冻结环境未覆盖）。回传新生成的 resumed JSON 与新卸载日志，不要覆盖旧证据。
