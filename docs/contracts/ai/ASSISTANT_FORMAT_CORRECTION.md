# 助手受限格式纠错（阶段 9 步骤 3）

纠错默认关闭。`AssistantSession::review(...)` 在 `RequestIntent` 后新增 `std::uint32_t maxCorrections=0`；只接受 0 或 1，表示每次原始请求允许的额外格式纠错次数。该参数独立于 `AIConfiguration::policy.maxRetries` 的传输重试设置，不修改已有配置、预算或模型协议。

2026-12-04 协议升级：Automatic 使用原生工具调用 + 严格 Schema，模型可直接聊天或提交 propose_editor_plan；手动 Edit 必须工具调用。已移除原有代码块编辑协议，所有文字及 JSON 示例只读；无格式降级。宿主整批校验、独立预览确认和预算边界不变，受限纠错仍独立审阅且固定 required。见 [原生工具协议](ASSISTANT_CONVERSATION_PROTOCOL.md)。

## 请求与确认流程

1. 调用 `review(..., RequestIntent::Edit, 1)`，原输入审阅显示 `max_format_corrections=1`；原请求仍须通过 `sendReviewed(...)` 发送。
2. 原计划失败后，宿主判断格式是否可修复，并对整批结构修复候选执行原范围下的预检。`canReviewCorrection()` 为 true 时仅表示可以审阅，没有自动调用模型，也没有场景或文件修改。
3. 调用 `reviewCorrection(project, services, assets)`，状态变为 `Reviewed`。`reviewedInput()` 展示原输入、被拒绝的模型回复、安全宿主诊断、唯一允许的结构修正以及“额外请求 1”标记。用户可以取消或确认发送。
4. 通过同一个 `sendReviewed(...)` 发送纠错请求，消耗唯一一次纠错尝试，沿用原请求的模型及严格工具 Schema（tool_choice 固定 required）、输出上限或服务默认输出模式、超时和项目预算。预算拒绝不会自动增加额度、降低协议或再次纠错。
5. 宿主要求纠错回复的命令与允许候选完全一致，再进行完整计划校验。成功只进入 `Preview`，仍须独立确认 `apply(..., true)`；支持原有 Undo/Redo。纠错失败、传输失败、超时或仍然越权不产生第二轮纠错。

## 支持范围与拒绝条件

首轮只支持完整、可解析 JSON 的结构修正：缺失 `version`、缺失命令 `localId`、以及字段结构能够唯一匹配现有命令定义的未知命令名。局部标识由宿主提供稳定且不冲突的候选；未知命令若可能对应多个操作则拒绝纠错。字段契约复用统一命令注册表，不另建命令白名单。

现有字段值、命令顺序和数量、目标/资源/实例引用、属性值及 Lua 源码必须保持。无法从结构确定的字段，包括缺失目标、资源或实际业务值，不由模型猜测补全。整批候选预检可以发现被首个缺字段错误掩盖的后续越权、非法引用或语义错误，此时不提供纠错入口。

截断、无效 JSON、重复键、错误版本、超限、Lua 语法错误、只读聊天和专用错误解释请求不进入纠错流程。纠错结果即使改为另一个合法的共享引用或合法操作也会被拒绝；需要改变业务意图时，应重新发起原始请求并审阅。

取消、切会话、关闭或重新配置模型会清除待纠错状态；上下文在审阅、等待或应用前改变时沿用原有判旧机制。所有准备与预检使用原快照和私有候选场景，不执行生成的 Lua，不写入场景或脚本文件。

## 计数与诊断

- `correctionAttempts()`：当前原请求已消耗的纠错提交尝试，最多 1；即使入队前被拒绝也不重新开放。
- `MemoryTurn::correctionRequests`：已被 RequestManager 接受的额外逻辑请求数，最多 1；接受不代表实际发往模型或已计费。
- `MemoryTurn::correctionSourceFailure`：触发纠错的安全宿主诊断，序列化后命令序号从 1 开始。成功纠错清除当前失败状态，但保留该来源诊断。
- `diagnostics()` 与 `usage()`：实际传输次数、重试、Token/费用及预算记录；纠错与原请求共用项目账本。若明确配置了传输重试，单个逻辑请求可能产生多次传输，它不等于多轮格式纠错。取消后瞬时会话查询沿用原有生命周期，持久的会话内展示使用 `MemoryTurn` 数据。

被拒绝模型原文仅用于本次显式审阅与额外请求，不自动加入共享历史；会话历史只增加安全来源诊断和逻辑请求计数。可识别的凭据值不会被再次发送给纠错请求。

## 编辑器接口

`review(..., RequestIntent intent, std::uint32_t maxCorrections)`、`canReviewCorrection()`、`reviewCorrection(project, services, assets)`、`reviewedInput()`、`sendReviewed(...)`、`correctionAttempts()`、`diagnostics()`、`usage()`；会话展示使用 `MemoryTurn::correctionRequests/correctionSourceFailure`。

---

