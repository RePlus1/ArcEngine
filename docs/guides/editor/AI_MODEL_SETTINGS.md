# 共用模型与 API Key 设置

AI Assistant 和 AI Provider Sample 共用同一个原生 Windows 设置窗口和本机模型档案，不需要重启程序或手工设置环境变量。

入口：

- Assistant：View → AI Assistant → **Model and API Key settings...**。
- Sample：View → AI Provider Sample... → **Model settings...**。

## 添加与切换模型

点击 New model，填写显示名称、服务类型、完整 Chat Completions URL 和服务实际支持的 Model ID。
云端选择 Compatible HTTPS service；本地选择 Local service，端点必须是 localhost/127.0.0.1。本地服务可不提供 Key。
API Key 输入框默认遮挡，Show key 只显示本次输入；已有 Key 不会回填到输入框。

Key storage 有三种选择：

- Keep existing key：留空时沿用已有 Key；更换 Key 时请选择下面两种存储方式之一。
- This process only：仅在当前进程内可用，退出后消失，不传给另一个进程。
- Windows Credential Manager：保存在当前 Windows 用户的系统凭据库，同一台电脑上的 Editor/Player 均可读取。**希望两个入口共用 Key 时选择此项。**

已有 Key 可用时，留空并切换存储方式可以迁移 Key，无需再次显示或复制它。系统凭据库写入失败时显示错误，不降级为明文文件存储。
模型档案只保存名称、端点、模型、选项和凭据引用；Key 不写入项目 JSON、本机档案、源码或日志。进程 Key 和系统 Key 均绑定完整服务 URL，修改 URL 后不能自动使用旧 Key。

Save and use 保存档案并立即应用到当前入口：Assistant 更新 `editor.plan`，Sample 更新 `sample.custom` 并选中该能力。原有离线能力和其他配置保留。
本机档案放在当前构建目录的 `bin/AIProfiles`，Debug/Release、Editor/Player 共用。独立程序则使用 exe 旁的 AIProfiles，不依赖工作目录，也不自动写入 C 盘 AppData。
另一个已打开的窗口不会自动切换正在使用的模型；重新打开设置窗口选择档案并 Save and use 即可。项目可移动，但仅本进程/Windows 中的 Key 不随项目移动。

模型档案最多 32 项，写入用原子替换和跨进程写锁。不会自动清理目录或删除档案文件。
Forget key 需要确认，只移除所选模型的凭据，模型档案仍保留；环境变量凭据仍可兼容使用，其值需在环境变量中修改。

## 测试连接

Test connection 需要另一次确认，默认 No。确认后只发送一条 `Reply OK.`，输出最多 8 Token，总超时 5 秒，不重试、不缓存；可取消测试或关闭窗口。
测试成功只证明这次传输和认证有响应，不证明模型一定能生成合法的编辑计划。测试可能产生服务商费用，保存设置本身不会发请求。
测试期间锁定表单，结果不展示服务端响应正文或 API Key。

DeepSeek 的关闭思考扩展、流式和用量支持可单独勾选；其他服务不应随意开启不支持的扩展。频率/费用预算及高级策略仍沿用项目配置。

## 默认离线与配置文件

打开 Assistant 仍默认离线；保存并使用某个模型是用户的显式操作。
没有 `Settings/AI.json` 的项目也能打开 Sample：先使用内存中的离线配置，不自动创建配置文件；只有保存 GUI 设置时才写入能力绑定。
已有 `AI.json`/`EditorAI.json` 仍受严格校验；无效文件不会被静默当作正常配置。
本机 AIProfiles 和 Windows/进程 Key 不会被导出。项目配置中只有引用，发布给其他机器时需要用户自己配置凭据或服务。

## Assistant 面板大小

停靠时拖动与相邻区域的分隔线，调整侧栏宽度或堆叠高度；双击标题栏可浮动，再拖动窗口边框调整宽高。
面板不再被完整控件布局强制撑大，缩小时使用滚动区域。Request 页的资源列表和输入框之间也有可拖动分隔条。
原生烟测验证浮动宽高缩放及停靠宽度变化，不需要清除 Editor.ini 或其他布局缓存。

---

