# Windows 导出与故障排查

适用于当前 源码版的 Windows 导出流程。完整游戏示例见 SampleGame，模型见 [Models](../editor/MODEL_EDITING_EXPORT.md)。

## 导出

在 Edit 模式保存项目与场景，检查项目配置的启动场景，再选择 File → Export Windows Game。目标是现有父目录下一个尚不存在的新目录；导出不替换已有包，失败保留 `.partial-UUID` 夹具。不删除失败目录，选择新的输出路径重试。

源工作区的等价 CLI（PowerShell，在仓库根目录运行）：

```powershell
$exportDir = Join-Path $PWD ('build/windows-vcpkg/KeyEscape-' + [guid]::NewGuid().ToString('N'))
& ./build/windows-vcpkg/bin/Release/ArcExportTool.exe `
  --project ./examples/SampleGame/KeyEscape.arcproj `
  --runtime ./build/windows-vcpkg/bin/Release --output $exportDir
if ($LASTEXITCODE -ne 0) { throw '导出失败，先查看诊断；不要继续运行旧包' }
& ./build/windows-vcpkg/bin/Release/ArcExportTool.exe --verify $exportDir
```

安装载荷对应的工具与运行时目录是 `Release/ArcExportTool.exe` 和 `Release`。工具不构建或安装依赖；必须已经有版本/哈希匹配的 Release Player、着色器、运行库与 notice。`--dry-run` 只做规划；`--startup-scene UUID` 仅覆盖本次包的启动场景，不改源项目。

复制整个输出目录，在任意可写路径启动 ArcPlayer.exe，无需 `--project`。运行日志位于 `Logs/Player.log`，进度在 `project/.arc/Saves`。`game.runtime.json` 使用相对路径，不能只复制单个 EXE。`export-manifest.json` 保存逐文件大小与 SHA-256，`--verify` 检查完整性及依赖，不证明素材授权或游戏玩法正确。

引擎 MIT 在 `ThirdPartyNotices/ArcEngine-MIT.txt`；项目根部 LICENSE/COPYING/NOTICE（无扩展名或 txt/md）和 Assets 下同名文件、`*.LICENSE.txt`/`*.NOTICE.txt` 会保留原路径。不自动给用户游戏内容设置 MIT。notice 最多 256 份、每份 1 MiB、合计 4 MiB；未知名字的授权附件需改为受支持的明确名称，再核对包内是否包含。外部 URL 不是本机授权文件的替代品。

## 排查顺序

先查看 Problems 的当前问题与 Console 的历史记录，再核对错误系统、稳定错误码、宿主原始详情码和对象位置。已解决问题不等于历史日志被删；丢弃计数表示有界队列饱和，不等于全部问题都已显示。

| 现象 | 核对与处置 |
|---|---|
| 导出启动场景不对 | 区分当前编辑文档与项目 startupScene；设置启动场景或使用单次覆盖 |
| 缺资源/UUID 不匹配 | 核对 Assets 与 `.meta`；不要随意重建 UUID，先恢复原始 sidecar，再刷新资源与引用 |
| Player 或依赖缺失 | 对当前 Release 运行增量构建；安装包需保留完整 Release 目录。不要下载随机 DLL |
| 输出已存在或不可写 | 选择新的可写输出子目录；不覆盖已有游戏包，不自动清理失败夹具 |
| 包审计失败 | 保存原包和日志；核对 manifest 指出的路径、哈希和依赖，修复源文件后重新导出 |
| 脚本报错/物理预检拒绝 | 按脚本资源/行号、实体及后端契约修复；先 Stop，不靠重复 Apply 绕过预检 |
| 助手 Invalid JSON | 普通聊天不需要计划 JSON；若是工具参数错误则拒绝编辑。检查原生工具/严格 Schema 能力和当前端点，不启用旧文本协议回退 |
| 助手响应过期或计划冲突 | 重新获取当前共享上下文再请求；不能把旧预览应用到新文档 |
| 旧文件无法载入 | 对照兼容矩阵；在副本中迁移，保留原件和已有备份，未来版本不降级覆盖 |
| 崩溃/未保存修改 | 保留日志、恢复文件、EXE/PDB 版本。恢复后核对再另存；不要先删除缓存或 dump |

诊断包默认仅脱敏元数据，不自动包含源码、凭据或 dump，也不自动上传。dump 可能含敏感内存，须单独选择和确认。捕获可能因磁盘/系统/严重进程损坏而失败，不保证任何崩溃都可恢复。详见 [统一诊断](../../contracts/editor/UNIFIED_DIAGNOSTICS.md)。

## 验证边界

本机 CLI、系统 PATH 和模板闭环不能代替干净目标机安装/卸载；真实服务测试需独立授权，离线 Mock 不证明模型质量。当前性能超限保持阻塞，见 性能复验。
