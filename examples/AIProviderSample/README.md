# AI Provider Sample

这个样板只验证 Provider 调用与诊断，不让模型修改场景或执行游戏动作。所有示例文本为原创；不附带密钥、推理引擎或模型权重。

现在可直接点击 **Model settings...** 编辑服务 URL、Model ID 和 API Key，并与编辑器助手共用已保存的模型档案。要跨进程复用 Key，选择 Windows Credential Manager；仅本进程模式不会把 Key 传给另一个窗口进程。Save and use 会选中 `sample.custom`，原离线能力保留。Test connection 另需确认，可能产生费用。详见 [模型设置](../../docs/guides/editor/AI_MODEL_SETTINGS.md)。

在 ArcEditor 中打开 `Game.arcproj`，选择 **View → AI Provider Sample...**。也可直接运行：

```powershell
& .\build\windows-vcpkg\bin\Debug\ArcPlayer.exe --ai-provider-sample --ai-config .\examples\AIProviderSample\Settings\AI.json
```

默认 `offline.reply` 完全离线；输入文本后 Send 显示分片结果。`offline.slow` 用于 Cancel，`offline.timeout` 用于超时反馈。勾选 Use memory cache 后重复相同请求可命中内存缓存。Model 可以临时修改，Reload config 恢复文件配置。界面展示首段/总耗时、尝试次数、缓存命中、Token 与配置价格对应的费用；没有价格时显示 unknown，未知用量不会冒充零。

`text.general` 使用 DeepSeek，凭据来自启动进程环境 `DEEPSEEK_API_KEY`；不要把实际值放进 JSON。默认输出上限 32、总超时 5 秒，可在界面调整；云端可能需要更长超时。请求仅发送输入框的当前文本，不自动读取场景、脚本、资源或历史对话。

`local.reply` 指向 `http://127.0.0.1:11434/v1/chat/completions`。使用已有 Ollama 服务时，把 Model 改为已安装的本地模型 ID。LM Studio 可在 `Settings/AI.json` 中改为 `http://127.0.0.1:1234/v1/chat/completions` 及其已加载模型 ID。服务不支持 `stream_options` 时设置 `includeUsage: false`；不支持流式时设置 `stream: false`。服务未启动、模型不存在或资源不足会显示失败，不自动回退云端。连接地址为 loopback 不代表外部服务必然离线推理，服务内部的模型路由仍由该服务配置决定。

策略在 `policy` 中统一配置。重试只适用于可重试的连接/HTTP 错误且尚未产生文本；缓存需要配置容量和单次请求勾选双重开启，按项目及配置版本隔离。预算是进程内的准入控制：先预留输入 allowance 和输出上限，用实际用量结算，失败或缺少用量时保守占用预留；它不是服务商账单或通用 tokenizer，不提供跨进程、跨设备的账户硬限额。

Windows 导出包含已校验的 AI.json 和 `AI Provider Sample.cmd`，双击后使用包内 ArcPlayer 打开样板，无需编辑器。普通 ArcPlayer 启动仍打开背景场景，不主动调用 AI。导出排除开发凭据文件、日志、编辑器与开发缓存。

详细契约和限制见 [AI_PROVIDER.md](../../docs/contracts/ai/AI_PROVIDER.md)。
