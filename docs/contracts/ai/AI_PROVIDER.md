# 阶段 6：Provider 契约、Mock、请求管理与兼容服务

契约版本为 1，公共头文件位于 `include/Arc/AI`，不依赖 Qt，可由 Editor、Player 和测试共同引用。0.6.0 的验证范围与限制见阶段 6 最终验收。

## 当前模块边界（2026-12-02）

当前两个入口共用 GUI 模型设置，提供进程内或 Windows 凭据存储，旧环境变量引用继续兼容。GUI 引用以 `ARC_GUI_` 开头，并绑定完整服务端点；不要将该前缀当作环境变量名使用。使用和验证边界见 [模型设置](../../guides/editor/AI_MODEL_SETTINGS.md)。

阶段 7 已将当前发行版本推进到 0.7.0，当前构建/回归入口为 `tests/ai/Build-Stage7.ps1` 和 `Run-Stage7Regression.ps1`，编辑器助手见 阶段 7 验收。下文阶段 6 的 0.6.0 结果与脚本版本检查保留为历史记录。

AI 实现已从 Core 拆为 `src/ArcAI` 中五个独立 `.cpp`，构建目标为 `ArcAI`（别名 `Arc::AI`）。它不依赖 Core、Qt 或样板窗口；JSON 为私有依赖，Windows 的 WinHTTP 系统库由此目标声明。内部配置/端点及策略辅助声明仅位于私有 `AIInternal.h`。

`src/ArcAISample` 的 `ArcAISample`（`Arc::AISample`）包含样板模型和原生窗口，链接 `ArcAI`、`ArcCore`，独立声明 user32/gdi32 系统库。Editor/Player 和样板测试显式链接此目标，导出模块只链接 `ArcAI` 完成配置校验。公开 `include/Arc/AI` 路径、接口和版本不变；AI 测试由自己的 `AIProviderTests.cpp` 编译，不再借用 `CoreTests.cpp`。

本次在现有 `build/windows-vcpkg` 重新生成构建图，保持 `VCPKG_MANIFEST_INSTALL=OFF`，不增加包依赖。`Build-Stage6.ps1` 已切换为生成的 `build-Debug.ninja` / `build-Release.ninja`，不再使用历史快照入口。下文关于 `BuildInfo.cpp`、`.inl` 和旧构建入口的描述是早期步骤记录。

拆分后 Debug/Release 均通过离线 AI 43 项（904 断言）、HTTP 集成 9 项（143 断言）及 CTest 321 项回归；沿用阶段 6 对两项删除目录用例的排除。两种配置的原生样板及 Release 独立包通过，库符号和可达构建命令检查确认模块边界。结果和哈希见 `tests/ai/module-split-validation.json`，没有再次调用付费 API。

## 请求与事件

`AIRequest` 携带契约版本、能力名称、消息、输出格式/Schema、总超时与输出 Token 上限。模型及凭据不属于请求正文，后续由能力配置映射选择。`ProviderCapabilities` 显式报告流式、结构化输出及用量支持。当前 Mock 仅接受 `text.general` 文本输出，不伪装支持 Schema 校验。

`submit` 返回 `Submission`：成功含非零请求 ID，拒绝含错误并且不产生事件、不消耗脚本。ID 仅在所属 Provider 实例中唯一，不能脱离实例用来跨项目寻址；项目/会话管理与统一句柄属于步骤 3。

`poll` 非阻塞取走就绪事件，不调用用户回调。事件按请求内顺序交付，跨请求不保证按全局时间排序。`TextDelta` 是 UTF-8 字节片段，单片可能截断字符，调用方须增量解码或拼接后解码。完成事件含聚合文本、模型身份、停止原因及可选用量；错误事件区分认证、限流、网络、协议、超时、取消等原因。用量缺失表示未知，不能视作零。

接受的请求在持续 poll 至结束的条件下恰好交付一次终态，终态后无文本或额外结束事件。失败前已交付的文本仍保留，不能视为成功响应。销毁 Provider 放弃尚未领取的事件，不产生回调。

所有公共接口调用由所属线程串行执行；Mock 无工作线程，兼容服务在后台处理 I/O，并通过 poll 向调用方交付结果。后台不访问 Scene，不调用调用方回调；请求管理器也不是可任意并发调用的对象。

## Mock 脚本与时间规则

先 `enqueueScript`，再 `submit`；每个接受的请求按 FIFO 消耗一份脚本。步骤包含从接受请求开始的毫秒偏移和文本/完成/错误之一，偏移须非负、不递减；终态后不能再有步骤。空脚本或无终态脚本模拟卡住的连接，直至取消或超时。

Mock 可注入单调时钟；测试推进时间点而不 sleep。默认时钟为 `steady_clock`。poll 迟到时保留截止时间前已到期的事件，截止时间与脚本事件同刻则超时优先；事件时间记录计划偏移而非 poll 时刻，因此不同轮询频率得到相同的正常事件历史。

取消在下一次 poll 前优先于未领取的脚本事件，包括已经到期但未轮询的完成或超时。第一次取消返回 true，再次取消、取消未知/已领取终态的句柄返回 false。`shutdown` 幂等，拒绝新请求并将未结束请求变为取消，后续 poll 领取取消事件；此前的取消时间保持不变。这是串行调用顺序规则，不声称已验证多线程网络竞争。

Mock 每实例最多保存 128 个待领取请求、128 份排队脚本；每脚本最多 1024 步、合计 1 MiB 文本/错误字节，每请求输入最多 1024 条消息、合计 1 MiB 文本。超时限定为大于零且不超过 24 小时。未领取的取消终态仍占请求槽，避免重复提交/取消造成无限积压。

Mock 用量由脚本显式指定，不包含真实 tokenizer；若脚本声称的输出 Token 超出请求上限，返回协议错误。未知用量时不能证明文本满足 Token 上限，本轮字节上限也不等同于后续调度层的费用预算。

## 使用示例

```cpp
Arc::AI::MockProvider mock;
mock.enqueueScript({{{Arc::AI::Milliseconds{0}, Arc::AI::TextDelta{"hello"}},
                     {Arc::AI::Milliseconds{0}, Arc::AI::MockCompletion{}}}});
Arc::AI::AIRequest request;
request.messages.push_back({Arc::AI::MessageRole::User, "test"});
const auto submitted = mock.submit(std::move(request));
if (submitted) {
    for (const auto& event : mock.poll()) {
        // Inspect TextDelta / AIResponse / AIError through event.payload.
    }
}
```

## 步骤 3：配置、会话与调度

`AIConfiguration` 将逻辑能力映射到 Provider 定义；定义含完整 endpoint、model、credentialRef、stream 及超时。示例为 `tests/ai/provider-config.example.json`。修改 model 或更换能力绑定后调用 `RequestManager::configure`，只影响之后接受的请求；已排队或运行的请求持有原 Provider 实例。配置校验和工厂创建全部成功才替换，失败保留旧配置。

JSON 解析限制 64 KiB 与 16 层嵌套，拒绝未知字段、原始密钥字段、非法类型/引用、带用户信息/查询参数/片段的 endpoint。云端必须 HTTPS，只有显式 allowLoopbackHttp 才允许 HTTP 的 localhost/127.0.0.1。本轮不支持 IPv6 endpoint，不能任意对远程 HTTP 发送凭据。

上层使用 `openSession(project, name)` 创建实例内单调递增的会话句柄，`submit(session, request)` 获得管理器内唯一请求 ID。身份相同的会话重新打开也获得新句柄，`cancel` 检查句柄归属；`poll(session)` 只交付当前会话的结果。`closeSession` 丢弃缓冲结果、取消后台请求并抑制迟到结果。Editor/Runtime 后续须在 Play/Stop、切关和项目关闭时调用对应会话钩子，本轮提供服务 API，不提前增加编辑器 AI 面板或 Lua AI API。

默认并发 2、排队 32、待领取总数 128，可配置为并发 1～8、排队 0～128、总数 1～128。总数包含已结束但尚未领取的结果，防止调用方只提交不领取。排队时间计入总超时，dispatch 只传剩余时间给 Provider。取消、超时与关闭会话后不再交付缓冲文本；已有调用方领取的文本无法收回。处理器每帧在所属线程 `update()` 或 `poll(session)`，从未在后台访问可变项目数据。

本层超时按管理器观察到的当前截止时间执行，过期结果作废；与直接 Mock 的计划事件时间规则区分。取消后仍保留后台槽位至底层终态，避免取消/重提突破实际并发上限。缓冲每请求至多 2048 个待领取事件、2 MiB 文本，超限取消并报 ResourceLimit。shutdown 拒绝新工作，各现有会话仍可领取一次取消终态，析构回收服务持有的工作线程。

## 步骤 4：JSON/SSE 与 Windows 网络

`CompatibleProvider` 实现文本 Chat Completions 子集：System/User/Assistant 消息、max_tokens、普通 JSON 或 SSE，以及可选实际用量。按模型能力保守声明：本轮不支持 Schema 输出、工具调用、图片或推理过程输出；不把 JSON Mode 误当作 Schema 保证。`disableThinking` 是显式启用的 DeepSeek 扩展，其他兼容服务默认不发送。

解析器独立为 `ChatCompletionDecoder`，支持跨读取块的 UTF-8/JSON、LF/CRLF SSE、注释心跳、多个 data 行、[DONE]、stop/length，并兼容结束块携带用量及独立 usage-only 块。其他结束原因、截断、错误 JSON、未知结构和超出请求输出用量的响应失败；响应体/服务端错误正文不进入日志。用量未知不视作零。本轮提供 Token 上限请求和实际用量，不声称完成费用预算或 tokenizer 校验。

传输使用 Windows SDK WinHTTP 系统库，由实现单元的 MSVC 库指令链接，无新增第三方包。每个接受的请求最多一个后台线程，Provider 最多 8 个未领取请求。WinHTTP 开启异步模式，工作线程等待完成通知，所有者线程的 submit/poll 不等待网络。读取先查询可用字节，确保短 SSE 增量在 EOF 前交付；总超时与连接/读取超时分别限制。

取消仅设置取消标记并唤醒工作线程。由工作线程关闭自己的异步请求句柄，等待最终 HANDLE_CLOSING 通知后再释放回调上下文和异步 I/O 缓冲；析构 join 全部线程。本轮不使用跨线程关闭同步 WinHTTP 句柄。保留系统证书校验、使用 TLS 1.2、关闭自动认证/Cookie/重定向，不自动重试 HTTP 请求。HTTP 401/403→Authentication、402/413→ResourceLimit、429→RateLimited、408/504→Timeout、5xx→Network，其余异常状态→Protocol。

credentialRef 默认解析为当前进程的环境变量名，也可注入 CredentialResolver。凭据仅进入进程内存和目标 HTTPS Authorization；不保存到项目、源码、配置或日志。环境变量读取是凭据适配入口，不等同于已交付 OS 凭据保险库。`Run-LiveSmoke.ps1` 支持隐藏输入并在 finally 恢复环境、释放安全字符串；后续发布步骤仍须落实用户自带凭据/代理与独立包检查。

实现通过既有 `src/ArcCore/BuildInfo.cpp` 包含 `AIService.inl` 及其实现片段进入 ArcCore；没有修改 CMake。仍使用原 windows-vcpkg 和 character-incremental 两配置入口，重编工程对象并链接 ArcTests/ArcEditor/ArcPlayer，未重编第三方。后续允许调整构建图时可迁移为独立 AI 编译单元。

验证入口：`tests/ai/Run-Step34Regression.ps1 -Configuration Debug`（另运行 Release），先执行离线 [ai]，再启动 D 盘 Python 标准库 loopback 服务执行 [.ai-http]，最后核对配置后的常规 CTest。服务退出仅停止本次创建的进程，夹具/日志保留，不删除目录。真实 DeepSeek 测试 [.ai-live] 只有显式运行 `Run-LiveSmoke.ps1` 才调用，最多两次、每次 max_tokens=8、关闭思考、无重试，常规回归排除此测试。

官方协议与系统 API 参考（2026-11-28 核对）：[DeepSeek Chat Completions](https://api-docs.deepseek.com/api/create-chat-completion/)、[错误码](https://api-docs.deepseek.com/quick_start/error_codes/)、[WinHTTP 异步关闭生命周期](https://learn.microsoft.com/en-us/windows/win32/api/winhttp/nf-winhttp-winhttpclosehandle)、[增量读取](https://learn.microsoft.com/en-us/windows/win32/api/winhttp/nf-winhttp-winhttpquerydataavailable)。

## 步骤 5：重试、限流、预算与缓存

`AIConfiguration::policy` 默认不开重试或缓存。`maxRetries` 为 0～3，按请求原截止时间进行指数退避及可重复的有界抖动；服务器数值 Retry-After 作为最低等待时间，超过策略上限或不支持的日期格式时不提前重试。仅接受标记可重试的 Network/RateLimited/Timeout；认证、协议、配置错误，以及任何已经产生文本的失败都不重试。每次尝试复用原绑定、占并发槽、计频率和预留预算；不自动换 Provider/模型。

`requestsPerMinute` 与 `tokensPerMinute` 按项目跨会话/Provider 限制 60 秒滑动窗口。Token 频率使用每次尝试的预留量，已返回用量也不提前释放窗口配额。达到频率限制时排队且仍受原总超时控制；取消和退出可以立即生效。配置重载与同项目会话重开不重置项目账本。

每次尝试预留 `inputTokenAllowance + maxOutputTokens`，输入按 UTF-8 字节和消息开销作准入筛查。`maxProjectTokens` 与 `maxProjectCostMicros` 是进程内项目准入上限，0 为不设此限；并发请求共享预留。成功且两类用量均已知时按实际数值结算；取消、失败或用量缺失时保守保留整次预留计入已用，不把未知当零；Provider 在接受前拒绝时释放预留。服务报告的实际用量可高于预留，记录真实值并影响后续准入。这不是通用 tokenizer、服务商账单或跨进程账户硬限额。

Provider 的可选 `pricing` 包含 currency、version、inputMicrosPerMillion、outputMicrosPerMillion，使用整数微币种单位、向上取整及饱和运算；没有配置价格时费用为 unknown。启用费用上限要求各配置 Provider 都有已知且币种一致的价格，项目账本按币种保留累计值，单请求诊断保留价格版本。代码不内置或在线抓取服务商价格，已知价格与未知用量估算分别标记。

缓存须 `cacheEntries > 0` 与单次 `AIRequest::allowCache` 同时开启。只缓存成功 Stop，失败、取消和 OutputLimit 不缓存。键含项目、配置代次、Provider/endpoint/model/凭据引用、消息、能力、输出格式/Schema 和输出上限；TTL 与 LRU 同时限制条目和总字节。配置重载使旧缓存失效，凭据轮换后应重载配置。缓存完全在内存中，容量默认 0、最多 128 项/64 MiB，不创建或删除磁盘缓存。命中返回 `fromCache=true`、attempts=0，不再次计调用、频率或费用；原响应的用量只作来源信息。

`diagnostics(session)` 返回当前请求及本会话最近 32 个已领取终态的元数据：状态、尝试次数、首段/总时间、命中、用量、费用与错误码，不含消息、响应正文、endpoint 或凭据。`usage(session)` 返回项目实际已知 Token、未知尝试、保守占用、预留及分币种费用。项目账本最多 128 个，不能通过无限换会话清除预算。

## 步骤 6：本地服务适配

`ProviderDefinition::kind` 支持 compatible、local、mock。local 只允许 localhost/127.0.0.1；HTTP 必须显式 allowLoopbackHttp，可省略 credentialRef，服务需要鉴权时仍使用引用。支持 Chat Completions 文本子集，stream=false 选择普通响应，includeUsage=false 不发送流式 stream_options；缺少用量明确标为未知。404 为 UnsupportedCapability，507 为 ResourceLimit，服务不通/超时/协议错误保留对应失败，不切换云端。

示例端点为 Ollama 的 `http://127.0.0.1:11434/v1/chat/completions` 与 LM Studio 的 `http://127.0.0.1:1234/v1/chat/completions`，Model 使用服务中已有模型 ID。未安装、下载或分发推理引擎/权重。本机未发现上述服务监听，真实本地推理未实测；本轮使用真实 WinHTTP 到本地标准库夹具验证无鉴权、缺失用量、未启动服务、模型缺失和资源不足。loopback 连接不证明外部服务内部使用本地权重，其路由由服务配置决定。

参考：[Ollama 本地兼容接口](https://docs.ollama.com/api/openai-compatibility)、[LM Studio 兼容接口](https://lmstudio.ai/docs/developer/openai-compat)。

## 步骤 7：Editor/Player 样板与导出

### 可选的服务默认输出长度

`ProviderDefinition::responseFormat` 是显式服务/模型能力配置，持久化为 `text`（旧配置默认）、`json_object` 或 `json_schema`。`AIRequest::format` 决定本轮是否请求相应格式；普通 Text 请求不因配置变更自动带上 response_format。兼容适配器支持 JSON 对象及带 name/schema/strict 的严格 Schema，未开启对应能力则在发送前拒绝，不自动探测、重试或降级。结构化 Schema 纳入输入预留估算和缓存身份，仍受 64 KiB Schema 大小限制。编辑器会话从当前路由选择格式，Runtime 及样板原有 Text 请求不变；共享模型设置可保存该选项，连接测试仍只测文本连通性。

`AIRequest::providerDefaultOutput` 默认 false，保留原有手动输出预算语义。显式设置 true 时必须同时使用 `maxOutputTokens=0`；兼容接口会省略请求的 `max_tokens`，而不是发送 0。服务仍有自己的默认输出长度、模型限制和上下文限制。单独设置 0、未开启该标志仍视为无效请求。

该模式无法预留确定的输出 Token 上限，因此配置了 `tokensPerMinute`、`maxProjectTokens` 或 `maxProjectCostMicros` 时 RequestManager 会在发送前拒绝。无此类预算时仍记录服务报告的实际用量，并保留输入、字节、超时、取消等限制。缓存键区分手动和服务默认模式；Runtime Lua 接口继续使用原有手动预算。编辑器的具体操作见 `EDITOR_AI_CONVERSATIONS.md`。

源项目为 `examples/AIProviderSample`。Editor 的 View → AI Provider Sample... 启动独立原生窗口；Editor/Player 均支持 `--ai-provider-sample --ai-config <AI.json>`，复用 `ProviderSample` 和 RequestManager。窗口包含能力、模型、输入、输出上限、超时、缓存、Send/Cancel/Reload 和诊断；默认离线，模型修改只在内存中生效，重载恢复文件配置。只发送当前输入文本，不抓取场景、源码、资源或对话历史。

普通响应和分片都更新结果区。UI 状态区显示等待、排队、重试、完成、取消及失败；未知用量/价格明确显示 unknown。模型只产出文本，本轮不接场景修改命令或 NPC 行动。未提供正文日志开关，诊断始终不记录正文；命令行真实验证输出仅为计数与耗时。退出取消请求并回收自有工作线程。

导出验证 AI.json 的路径、大小和内容，仅接受配置/凭据引用，包含该设置及 `AI Provider Sample.cmd`；开发凭据文件、日志、编辑器和开发缓存不收集。独立 Player 默认从 exe 旁 project/Settings/AI.json 找到样板配置，无需依赖工作目录或编辑器。普通 Player 游戏启动不主动调用 AI。

自动原生烟测入口在打开窗口前校验三个 offline 能力均绑定 Mock，拒绝将离线测试重映射到付费服务。`Run-Step567Native.ps1` 驱动真实控件验证流式首段、命中、取消、超时、切换模型和带请求退出；Release 再验证中文空格路径、无关工作目录、系统 PATH 独立包、非 AI 场景启动及文件哈希。夹具和旧导出包保留在指定 D 盘 TEMP，不删除目录。

真实共享样板链路使用单独的 `Run-LiveSample.ps1`（不会由常规回归触发）：隐藏输入凭据、临时配置禁用重试、关闭思考、禁用缓存，仅一次 max_tokens=8 请求。其调用与原生窗口复用同一 ProviderSample 服务。

步骤 5～7 当时的 Debug/Release 增量构建记录见 `tests/ai/step567-validation.json`；该轮未修改 CMake 或依赖，不把当时单次延迟当作性能基线或模型质量评估。步骤 8 的版本与评估结果见最终验收。

---

