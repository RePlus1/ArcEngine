# 助手由模型选择回复或编辑计划

2026-12-04 按用户要求替换阶段 9 步骤 2 的本地关键词分流。`RequestIntent` 的枚举值与 `AssistantSession::review(...)` 调用方式保持不变；删除 `classifyRequest`，自动模式不再根据前缀、疑问号或中文关键词预判意图。

## 自动模式

`review(..., RequestIntent::Automatic)` 先保持 `intent()==Automatic`。审阅展示“automatic (model chooses)”及真实请求格式；同一次模型请求同时决定意图并生成回复或计划，不额外发送分类请求。

2026-12-04 协议升级：Automatic 使用原生工具调用 + 严格 Schema，模型可直接聊天或提交 propose_editor_plan；手动 Edit 必须工具调用。已移除原有代码块编辑协议，所有文字及 JSON 示例只读；无格式降级。宿主整批校验、独立预览确认和预算边界不变，受限纠错仍独立审阅且固定 required。见 [原生工具协议](ASSISTANT_CONVERSATION_PROTOCOL.md)。

自动模式的 Text + 严格工具通道在审阅前明确选择，不增加分类请求，不进行失败后格式降级。显式 Edit 和已审阅纠错使用原生严格工具；requestFormat()/configuredEditFormat() 分别表示本次实际格式和已保存编辑设置。

## 宿主边界与纠错

模型选择 edit 不会授予额外权限：未共享实体、资源、非法脚本及任何失败批次都不能提交。只有 `apply(..., true)` 能在有效预览后应用；聊天和澄清始终 `plan()==nullptr`、状态为 `Explained`，回复中的命令 JSON 只是文本。

显式 Chat/Clarify 仍为宿主只读覆盖，发送 plain text 指令；即使模型返回 edit 信封，也不会解析为计划。显式 Edit 要求原生工具提案；专用 `reviewFailure(...)` 已改为真正的只读文本，不依赖 JSON。旧测试中直接提供旧计划的夹具明确选择 Edit；默认原生测试分别模拟自然语言和类型化工具调用，不能依赖被删除的关键词规则。

模型已选择 edit 后，受限纠错仍默认关闭、最多一次、额外请求独立审阅。支持的格式修复继续按原始快照预检；纠错固定 tool_choice=required，参数不携带 intent。切换为聊天、澄清或修改命令/引用/值都不能绕过边界。普通文本不需要 intent，也不会被猜测或修复为计划。

## 接口与可观测性

- `AssistantSession::intent()`：发送前为 Automatic，成功解析后返回模型选择；显式模式不变。
- `replyText()`、`plan()`、`state()`：沿用现有回复、预览与失败状态。
- `MemoryTurn::modelDecision`：保存已解析的模型选择；共享历史中的 `modelDecision` 为 chat/clarify/edit。它记录提案类别，不表示修改已应用。
- `assistantDecisionSchema(bool editOnly=false)`、`assistantDecisionInstructions()`、`parseAssistantDecision(...)`：旧 JSON 兼容回归接口；默认协议使用 assistantNativeEditTool()/assistantNativeToolInstructions()。

模型无法产生有效编辑提案时不得应用。服务的语义理解能力需按实际模型单独验证。

## 编辑器接口

发送前 `intent()==Automatic` 应显示“由模型选择/待响应”，收到响应后绑定 `intent()` 或 `MemoryTurn::modelDecision`。回复仍用 replyText/会话 reply，编辑仍用 plan/state。

---

