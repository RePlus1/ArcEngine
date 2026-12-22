# 原生工具调用与严格 Schema

2026-12-04：默认助手协议改为原生 function calling。普通聊天直接返回自然语言，编辑计划来自类型化 tool_calls，不再从文字或代码块提取可执行计划。已移除原有数据块协议的解析入口。

## 自动与手动编辑

- Automatic：同一次模型请求设置 tool_choice=auto。模型按语义与历史决定直接回答还是提交编辑提案，不增加分类调用，也不按关键词判断。
- 显式 Edit：设置 tool_choice=required；没有有效工具调用即失败，文字不能冒充成功。
- Chat、Clarify 和 reviewFailure：只读 Text，不提供工具。即使回复含 JSON 命令，也不能编辑。

两种编辑模式都只生成预览。宿主必须核验共享实体和资源、命令字段、引用、业务规则、预算及上下文时效；只有独立确认 apply(..., true) 才能应用，仍支持 Undo/Redo。

Automatic 的普通文本回复（包括澄清问题）统一记录为 Chat，不对文字再做意图分类；显式 Clarify 仍保留原只读模式。

## 工具契约

唯一工具 propose_editor_plan，strict=true、parallel_tool_calls=false。参数为 version、commands、explanation，不需要 intent 字段。Schema 从现有命令注册表生成，所有对象关闭额外属性，所有属性必填；命令分支为具体类型而非任意字符串载荷。为兼容不同服务的严格 Schema 子集，长度和数组数量限制继续由宿主强制执行。

请求使用标准 tools/function 参数，不把 Schema 嵌进普通提示词充当工具。响应经 JSON/SSE 解码成为 AIResponse::toolCalls；流式参数只在完整终止后交给宿主，部分参数不显示、不预览、不执行。工具名称、数量、ID、终止原因、参数 JSON 和完整计划任一不合法，整批拒绝。

聊天文本始终只读，包括旧决策 JSON、普通 JSON 示例和已移除协议的代码块。不会在原生请求失败后自动切换到文本编辑协议。历史仅使用宿主结果摘要，不回放未完成的工具调用，也不把预览说成已经执行。

## 配置、预算与兼容性

requestFormat() 报告本次文字通道为 Text；usesNativeTools() 报告是否同时提供严格工具。configuredEditFormat() 保留已保存的旧设置供迁移展示；这些 text/json_object/json_schema 设置不覆盖新的原生工具约束。输入审阅显示完整工具 Schema、strict、tool_choice 和禁止并行标记。Schema 计入输入预留和缓存身份，输出工具参数计入响应上限。

服务必须支持原生工具及严格 Schema；能力未声明或服务拒绝参数会明确报错，不探测付费接口、不降级、不自动修改端点。OpenAI 严格工具的闭合对象、必填属性与并行限制见 [官方 function calling 文档](https://developers.openai.com/api/docs/guides/function-calling)。DeepSeek 的 strict 模式需要其 beta 端点，配置由用户决定，见 [官方工具调用文档](https://api-docs.deepseek.com/guides/tool_calls/)。客户端声明支持序列化不等于已验证任意第三方服务。

显式构造 nativeTools=false 的旧 JSON 路径仅保留给已有兼容性回归；生产默认 true，不是失败回退，也不支持已移除的数据块协议。

## 受限纠错与错误解释

纠错仍默认关闭、最多一次，额外请求独立审阅；原生纠错固定 tool_choice=required，保持原工具 Schema、预算、输出上限和超时。宿主只接受唯一允许的结构修复，不允许改变命令、引用或业务值。纠错成功仍须重新预览和确认，普通文字不能作为纠错成功。

reviewFailure(...) 返回只读聊天。错误解释不需要 JSON，plan 始终为空；无效聊天 JSON 不会再成为计划校验错误。真实工具参数 JSON 格式错误仍会拒绝编辑。

## 编辑器接口

沿用 AssistantSession::review/reviewFailure/reviewCorrection、intent/replyText/plan/state；usesNativeTools()、requestFormat()、configuredEditFormat() 区分实际工具协议与旧设置；MockCompletion::toolCalls 模拟类型化提案。

---

