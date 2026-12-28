# 服务端门面（`McpServer`）参考

本页是 `McpServer`、`RequestContext<TParams>`、`ServerOptions` 的**唯一权威签名与字段表**；端到端用法与示例见后续 how-to 页面，how-to 页只链接本页、不重复表格。协议语义见 `/zh/learn/protocol-versions`，数据类型见 `/zh/reference/types`，错误码见 `/zh/reference/errors`，传输构造见 `/zh/reference/transports`。

## 工厂与生命周期

| 符号 | 签名/类型 | 默认值/返回 | 说明 |
|---|---|---|---|
| `McpServer::Create` | `static std::unique_ptr<McpServer> Create(std::shared_ptr<ITransport> transport, const ServerOptions& options = {})` | `std::unique_ptr<McpServer>` | 构造即接线入站处理器、推导能力、写入协商版本、`transport->Start()` 并启动消息线程；返回后无需 `Run()` 即可收发 |
| `Run` | `void Run()` | — | 在条件变量上阻塞直到 `Close()` 把 `running_` 置假；消息处理由会话线程完成，`Run()` 只是主线程挂起点 |
| `Close` | `void Close()` | — | 先等待全部在途异步调用（含 URL elicitation watchdog），再关闭会话处理器，最后唤醒 `Run()` |
| `IsRunning` | `bool IsRunning() const` | 首次 `initialize`/`server/discover` 前为 `false` | 等于「已完成握手且处理器在跑」；注册 API 用它决定是否补发 `*/list_changed` 通知 |
| `~McpServer` | `virtual ~McpServer() = default` | — | 虚析构，可经 `unique_ptr` 安全销毁；销毁不等价于 `Close()` |

声明集中在 `include/mcp/server/McpServer.hpp`，构造与生命周期实现在 `src/server/McpServer.cpp`。

::: warning
传输对象由调用方持有：`Create()` 只存 `shared_ptr`，`Close()` 只关会话处理器，不会析构传输。服务端不暴露 `Connect()`，客户端侧才需要工厂连接。
:::

## 注册 API

| 符号 | 签名/类型 | 默认值/返回 | 说明 |
|---|---|---|---|
| `RegisterTool`（对象路径） | `void RegisterTool(std::shared_ptr<McpServerTool> tool)` | `void` | 入表 `tools_`（按名有序）并失效工具列表缓存；成功后重推导能力 |
| `RegisterTool`（lambda 重载） | `void RegisterTool(std::string_view name, const ToolOptions& options, std::function<CallToolResult(const RequestContext<CallToolRequestParams>&)> fn)` | `void` | 内联转调 `McpServerTool::Create(name, std::move(fn), options)`，行为与对象路径完全一致 |
| `McpServerTool::Create` | `template <typename Callable> static std::shared_ptr<McpServerTool> Create(std::string_view name, Callable&& callable, const ToolOptions& options = {})` | `shared_ptr<McpServerTool>` | 生成 `McpServerToolImpl<std::decay_t<Callable>>`；`options.input_schema` 缺省时补 `{"type":"object","properties":{}}` |
| `McpServerTool` | `virtual const Tool& ProtocolTool() const` / `virtual void InvokeAsync(const RequestContext<CallToolRequestParams>&, std::promise<CallToolResult>)` | 纯虚 | 自定义执行体的扩展点；`McpServerToolImpl::InvokeAsync` 直接在调用线程同步执行 callable，异常经 promise 转成 `exception_ptr` |
| `RegisterResource` | `void RegisterResource(std::string_view name, std::string_view uri, const ResourceOptions&, std::function<ReadResourceResult(const std::string& uri)> handler)` | `void` | 静态资源；handler 收实际 uri |
| `RegisterResourceTemplate` | `void RegisterResourceTemplate(std::string_view name, std::string_view uri_template, const ResourceOptions&, std::function<ReadResourceResult(const std::string& uri, const std::map<std::string, std::string>& vars)> handler)` | `void` | URI 模板在注册期即解析校验；handler 额外收已展开的变量表 |
| `RegisterPrompt` | `void RegisterPrompt(std::string_view name, const PromptOptions&, std::function<GetPromptResult(const std::string& name, const std::optional<JsonValue>& args)> handler)` | `void` | `PromptOptions::arguments` 原样进 `prompts/list` |
| `RegisterSkill` | `void RegisterSkill(Skill skill)` | `void` | 按 `Skill::uri` 去重；能力声明还要求 `enable_skills_extension` 与已具备 `resources` 能力；不发 `list_changed` |
| `SetSkillsDirectoryRead` | `void SetSkillsDirectoryRead(bool enabled)` | `void`（默认 `false`） | 置技能目录浏览开关，写入 skills 扩展设置 `directory_read`，影响 `skills/directory` 可用集合 |
| `SetCompletionHandler` | `using CompletionHandler = std::function<CompleteResult(const CompleteRequestParams&)>; void SetCompletionHandler(CompletionHandler handler)` | `void` | 未注册时 `completion/complete` 回 `MethodNotFound`（`"No completion handler registered"`）；能力声明只由 `declare_completions` 决定 |

注册方法声明在 `include/mcp/server/McpServer.hpp`，工具对象契约在 `include/mcp/server/McpServerTool.hpp`，入表与缓存失效在 `src/server/McpServer.cpp`。

## 注册期校验与错误

| 触发条件 | 抛出 | 消息/依据 |
|---|---|---|
| 工具名为空、超 128 字符，或含 `[A-Za-z0-9._-]` 之外字符 | `McpError(InvalidParams)` | `invalid tool name: <name>` |
| `ToolOptions::input_schema` 的 `x-mcp-header` 参数注解非法 | `McpError(InvalidParams)` | 解析器给出的 `invalid_reason` |
| 同名工具重复注册 | `McpError(InvalidParams)` | `tool already registered: <name>` |
| 传入空 `shared_ptr<McpServerTool>` | 不抛，直接解引用空指针 | 实现无 null 检查（`tool->ProtocolTool()`） |
| 资源/模板/提示/技能 handler 为空 | `McpError(InvalidParams)` | `resource handler must not be empty: <name>`、`resource template handler must not be empty: <name>`、`prompt handler must not be empty: <name>` |
| URI 模板语法非法 | `McpError(InvalidParams)` | `invalid resource template '<uri>': <error>` |
| 资源名或 uri_pattern（含模板）与既有资源冲突 | `McpError(InvalidParams)` | `resource already registered: <name>` / `resource uri already registered: <uri>`；静态资源与模板共用同一张冲突表 |
| 提示名重复 | `McpError(InvalidParams)` | `prompt already registered: <name>` |
| 技能 uri 不合法 | `McpError(InvalidParams)` | `invalid skill uri: <uri>`；规则为必须以 `/SKILL.md` 结尾且具 `scheme://host/…` 结构 |
| 技能 uri 重复 | `McpError(InvalidParams)` | `skill already registered: <uri>` |
| 补全 handler 为空 | `McpError(InvalidParams)` | `completion handler must not be empty` |

上述判定全部在各注册函数入口处，位于 `src/server/McpServer.cpp`；工具名与技能 uri 的形状规则同文件内的 `IsValidToolName` / `IsSkillEntryUri`。

## 反向请求：`Elicit` / `ElicitUrl`

| 符号 | 签名/类型 | 默认值/返回 | 说明 |
|---|---|---|---|
| `Elicit` | `std::future<ElicitResult> Elicit(const ElicitRequestParams& params, std::string_view session_id = {})` | `future<ElicitResult>` | 表单模式反向请求；超时取 `options.input_required_config->round_timeout`，未配置时 600s |
| `ElicitUrl` | `std::future<ElicitResult> ElicitUrl(const std::string& url, const std::string& message, std::chrono::seconds timeout = std::chrono::seconds(600), std::string_view session_id = {})` | `future<ElicitResult>` | URL 模式（SEP-1034）；legacy 时代自增 `elicitationId`（`elicit-<n>`）并等 `notifications/elicitation/complete`，watchdog 以 `RequestTimeout` 结算 |

会话尾参（两者一致）由 `EffectiveSessionId()` 解析，顺序为：显式传入的非空 `session_id` > 全局能力已设置（返回空串，走全局）> `client_sessions_` 恰有一个非空会话时回退该会话 > 其余情况返回空串（即读不到按会话能力）。stateful HTTP 下能力只落在 `client_sessions_`，无参调用会落到「全局为空」分支而误抛 `-32021`，因此工具 handler 内应传 `RequestContext::SessionId()`。解析逻辑在 `src/server/McpServer.cpp` 的 `EffectiveSessionId()`。

协议时代差异（重要）：

- **modern 时代**（协商版本 `>= 2026-07-28`）：两者**不发送** `elicitation/create`，而是抛出实现内部异常 `ElicitationInputRequired`，携带 `inputRequests["elicitation"]`；该异常由 `HandleCallTool` 三条路径捕获并转成 `CallToolResult::input_required`，由客户端 `SetElicitationHandler` / `SetUrlElicitationHandler` 履行。`ElicitUrl` 的 `timeout` 实参在此分支被忽略。
- **legacy 时代**：`Elicit` 先校验客户端能力，缺失即抛 `McpError(MissingRequiredClientCapability)` 且 `data.requiredCapabilities.elicitation` 带 `form`/`url` 空对象。表单模式的「已声明」判定为 `elicitation.form` 存在 **或** 未声明 `url`；`params.mode="url"` 时要求 `elicitation.url` 存在。`ElicitUrl` 不做该预检。
- 响应里带已知 JSON-RPC 错误码时，`Elicit` 的 future 以 `McpError(code, message)` 结算。

::: warning
`ElicitationInputRequired` 只存在于 `src/server/McpServer.cpp` 的匿名 namespace，未在任何导出头中出现：用户代码不得按名字捕获它，只能观察工具结果的 `input_required` 字段。
:::

## 通知与推送 API

| 符号 | 签名/类型 | 默认值/返回 | 说明 |
|---|---|---|---|
| `SendToolListChanged` | `void SendToolListChanged()` | — | 转 `SendListChangedNotification(tools/list_changed)` |
| `SendResourceListChanged` | `void SendResourceListChanged()` | — | 同上，`resources/list_changed` |
| `SendPromptListChanged` | `void SendPromptListChanged()` | — | 同上，`prompts/list_changed` |
| `SendResourceUpdated` | `void SendResourceUpdated(const std::string& uri)` | — | 只经 `NotifySubscribers` 投递给订阅了该 uri 的订阅者；modern 专用 |
| （路由规则） | `SendListChangedNotification` 内部 | — | modern 时代 → `NotifySubscribers`；legacy 时代 → `SendNotification` 广播 |
| `SendLoggingMessage` | `void SendLoggingMessage(LoggingLevel level, std::string_view data)` | — | **modern 时代直接返回不发送**；legacy 时代按 `logging/setLevel` 记录的级别过滤 |
| `SendLoggingMessage`（重载） | `void SendLoggingMessage(LoggingLevel level, std::string_view data, std::optional<LoggingLevel> min_level)` | `min_level = nullopt` | 给了 `min_level` 就只按它过滤并发送（可越过 `setLevel` 记录）；`nullopt` 时行为回落到二参版本 |
| `SendTaskStatus` | `void SendTaskStatus(std::string_view task_id, TaskStatus status)` | — | 从 `task_store` 反查任务；modern 发送单 `notifications/tasks`（完整 `DetailedTask`），legacy 按 owner 会话协商版本广播 `notifications/tasks/status`；须配 `enable_tasks_extension` + `task_store` 才有可用任务 |
| `SetSessionPrincipal` | `void SetSessionPrincipal(std::string_view session_id, std::string_view principal)` | — | 绑定该会话的 authenticated principal；任务 owner 的唯一可信来源 |
| `ClearSessionPrincipal` | `void ClearSessionPrincipal(std::string_view session_id)` | — | 清除会话 principal 绑定 |
| `SetDefaultPrincipal` | `void SetDefaultPrincipal(std::string_view principal)` | — | 为未单独绑定的会话提供默认 principal；传空串即关闭默认绑定 |
| `SendProgress` | `void SendProgress(const ProgressToken& token, double progress, std::optional<double> total = std::nullopt, std::optional<std::string> message = std::nullopt)` | — | modern 时代先尝试写入请求流缓冲（`BufferRequestStreamNotification`），失败则发全局 `notifications/progress` |
| `SetCacheable` | `void SetCacheable(std::function<std::optional<CacheHint>(std::string_view method)> resolver)` | — | 运行时替换缓存钩子，优先于 `ServerOptions::cache_hints`；modern 时代仍校验 `ttlMs`/`cacheScope` |

声明在 `include/mcp/server/McpServer.hpp`，投递与时代路由在 `src/server/McpServer.cpp`。

`TaskStatus` 取值：`Pending`、`Working`、`Completed`、`Failed`、`Cancelled`、`InputRequired`（定义见 `include/mcp/server/McpTaskStore.hpp`）。

任务 owner 只能由上述 principal 注入接口提供：modern 任务操作在缺少 principal 时失败关闭（`TaskNotFound`），不从 `params`、`_meta`、`taskId` 或客户端自报字段读取 owner；legacy 任务在无 principal 时回退到会话 id 以保持旧线协议行为。跨 owner 的 get/update/cancel/delete/list 与不存在任务返回同一拒绝语义。任务预算常量 `kMaxTasksPerPrincipal`(10000)、`kMaxTaskResultBytes`(8388608)、`kMaxTaskNotificationBytes`(1048576)、`kMaxTaskIdsPerSubscription`(1024) 定义在 `include/mcp/server/McpTaskStore.hpp`。

`ServerRequestContext`（`include/mcp/ServerRequestContext.hpp`）是服务端内部请求上下文，随 `JsonRpcRequest::request_context` 传递，显式标记 `sessionful`/`stateless` 并携带 authenticated principal 与授权作用域；`RequestContext::Identity()` 供 handler 读取，handler 不得从原始 header 或 `params` 重建信任。owner 解析优先取上下文 principal，其次才是会话绑定与默认 principal，因此 stateless 任务无需活动会话也能按记录 owner 与当前 principal 重新授权。`TaskState::authorized_scopes` 随任务持久化（旧记录为空时兼容放行），访问时与当前请求作用域比对，无交集即按不存在处理。上下文的 `CorrelationId()`/`RedactedSession()` 生成脱敏关联字段，不暴露会话 id 或 principal 原文。

## 客户端状态查询

| 符号 | 签名/类型 | 默认值/返回 | 说明 |
|---|---|---|---|
| `GetClientCapabilities` | `std::shared_ptr<const ClientCapabilities> GetClientCapabilities() const` | 未握手为 `nullptr` | 全局槽位；`initialize`（空会话 id）与 modern 的 `server/discover`（`_meta.clientCapabilities`）都会写入 |
| `GetClientCapabilities`（按会话） | `GetClientCapabilities(std::string_view session_id) const` | 未知会话为 `nullptr` | 精确查 `client_sessions_`，**不做** `EffectiveSessionId` 回退 |
| `GetClientInfo` / `GetClientInfo(session_id)` | `std::shared_ptr<const Implementation>` | 未握手为 `nullptr` | 全局槽位只由 `initialize` 写入；modern 直连（discover）不带 `clientInfo` 时仍为 `nullptr`，需从 `RequestContext` 的 `_meta` 读 |
| `GetCapabilities` | `ServerCapabilities GetCapabilities() const` | **按值返回** | 锁内拷贝推导结果，调用方不得持引用；能力无手工赋值入口 |
| `GetNegotiatedProtocolVersion` | `std::string GetNegotiatedProtocolVersion() const` / `(std::string_view session_id) const` | 未协商且未设 `protocol_version` 时返回**空串** | 按会话重载在会话未知时回退全局版本；`IsModernProtocolVersion("")` 为假，故空串按 legacy 处理。legacy `initialize` 未声明版本 → `kDefaultNegotiatedProtocolVersion`（`2025-03-26`）；声明了但不在支持表或属 modern → `kLegacyProtocolVersion`（`2025-11-25`） |
| `IsMrtrSupported` | `bool IsMrtrSupported() const` | `false` | 非 stateless 且 `EffectiveSessionId({})` 解析到的会话声明了 `elicitation` |
| `GetServerCard` | `ext::ServerCard GetServerCard() const` | 值 | `enable_server_card=false` 时抛 `McpError(HandlerError, "server card is disabled")`；未给 `server_card` 时按 `server_info`/`kSdkVersion`/全版本表合成，端点为占位 URL |
| `SessionId` | `const std::string& SessionId() const` | 构造期随机 8 字节 hex | **实例级**标识，仅用于任务 owner 锚定：任务 id 形如 `task-<session>-<16 字节 hex>` |
| `RequestContext::SessionId` | `std::string_view SessionId() const` | stdio / stateless HTTP 为空串 | **请求级** MCP 会话 id（stateful HTTP 为 `mcp-session-id`） |
| `GetSessionHandler` | `McpSessionHandler& GetSessionHandler()` | 引用 | 逃生口，直取会话处理器；常规场景不需要 |

查询接口声明在 `include/mcp/server/McpServer.hpp`，`RequestContext::SessionId` 在 `include/mcp/server/RequestContext.hpp`；版本回退规则的实现横跨 `src/server/McpServer.cpp` 与 `src/protocol/McpSessionHandler.cpp`。

::: danger
`McpServer::SessionId()` 与 `RequestContext::SessionId()` 语义无关，禁止混用：前者是进程内实例随机标识（任务 owner），后者是当次请求的协议会话。给 `Elicit`/`ElicitUrl` 传 `McpServer::SessionId()` 会解析到错误会话能力。
:::

## `RequestContext<TParams>` 成员

| 符号 | 签名/类型 | 默认值/返回 | 说明 |
|---|---|---|---|
| `Params` | `const TParams& Params() const` | 值引用 | 反序列化后的请求参数（工具路径为 `CallToolRequestParams`） |
| `Server` | `McpServer& Server() const` | 引用 | 反向调用门面（`Elicit`、`SendProgress` 等）的入口 |
| `GetRequest` | `const mcp::JsonRpcRequest& GetRequest() const` | 引用 | 原始 JSON-RPC 请求，含 `id`/`method`/`params`/`meta` |
| `LogLevel` | `std::optional<LoggingLevel> LogLevel() const` | 缺 `_meta.logLevel` 为 `nullopt` | 取自 `_meta["io.modelcontextprotocol/logLevel"]`，整数或字符串形式均可解析，解析失败静默忽略 |
| `SessionId` | `std::string_view SessionId() const` | 空串 | 请求级会话 id，内部持 `std::string` 拷贝，异步 handler 中仍可安全读取 |
| `Log` | `void Log(LoggingLevel level, std::string_view data) const` | — | 两级门控：要求 `logLevel` 但未提供时丢弃；低于 `LogLevel()` 时丢弃 |
| `IsCancellationRequested` | `bool IsCancellationRequested() const` | 无标志时 `false` | 协作取消；`notifications/cancelled` 与 `tasks/cancel` 置位同一标志，普通工具 handler 同样可轮询 |

`using LogFn = std::function<void(LoggingLevel, std::string_view)>`。全部成员与类型声明在 `include/mcp/server/RequestContext.hpp`；构造器虽公开，仅供 SDK 在 `HandleCallTool` 等处注入 `log_fn`、取消标志、`require_request_log_level`（modern 时代为真）与会话 id；用户代码不得自建 `RequestContext`，应经 `Params()` 等访问器取用。

## `ServerOptions` 逐字段

| 字段 | 类型 | 默认值 | 说明 / 前置条件 |
|---|---|---|---|
| `server_info` | `std::optional<Implementation>` | `nullopt` → `{"mcp-server", kSdkVersion}` | `initialize`/`discover` 回体的服务端标识 |
| `protocol_version` | `std::optional<std::string>` | `nullopt` | 固定线路编解码版本并覆盖协商结果（每会话写入）；不改变能力集合 |
| `server_instructions` | `std::optional<std::string>` | `nullopt` | 随 `initialize`/`discover` 下发 `instructions` |
| `initialization_timeout` | `std::chrono::seconds` | `60` | **服务端实现当前无任何读取点**（仅客户端同名项生效）；不要依赖它约束握手 |
| `cache_hints` | `std::optional<std::map<std::string, CacheHint, std::less<>>>` | `nullopt` | 按方法静态映射 `ttlMs`/`cacheScope`；modern 时代缺字段或非法值（`ttlMs < 0` 或 `> 86400000`、`cacheScope` 非 `public`/`private`）抛 `InvalidParams` |
| `cache_hint_resolver` | `std::function<std::optional<CacheHint>(std::string_view method)>` | 空 | 优先级高于 `cache_hints`，可被 `SetCacheable` 运行时替换 |
| `request_state_verifier` | `std::function<bool(std::string_view)>` | 空 | MRTR `requestState` 校验器；给了它就不再用 `request_state_key` 内置校验 |
| `request_state_key` | `std::optional<std::string>` | `nullopt` | HMAC 密钥：置值即接内置校验器，并在回 `input_required` 时签入 `iat` |
| `request_state_ttl` | `std::chrono::seconds` | `0`（不校验过期） | 仅随内置校验器生效，比对载荷 `iat` |
| `input_required_config` | `std::optional<InputRequiredConfig>` | `nullopt` | MRTR/elicitation 参数包 |
| `input_required_config->max_rounds` | `int` | `10` | **服务端实现无读取点**（轮次上限只在客户端 MRTR 循环生效） |
| `input_required_config->round_timeout` | `std::chrono::seconds` | `600` | 用作 `Elicit` 的等待超时；配置存在时覆盖默认 600s |
| `declare_logging` | `bool` | `false` | 即使尚无 handler 也显式声明 `logging` 能力 |
| `declare_completions` | `bool` | `false` | 显式声明 `completions` 能力（与是否注册 handler 无关） |
| `on_method_called` | `std::function<void(std::string_view method)>` | 空 | 与 `on_request` 链式同时触发 |
| `on_client_connected` | `std::function<void(const Implementation& client_info)>` | 空 | `initialize` 解析出 `clientInfo` 后触发 |
| `on_initialized` | `std::function<void()>` | 空 | 首次收到该会话的 `notifications/initialized` 时触发（重复通知不再触发），回调内异常被吞并记日志 |
| `on_protocol_error` | `std::function<void(std::string_view error)>` | 空 | 与 `on_error` 链式同时触发，只收错误消息 |
| `on_request` | `std::function<void(std::string_view method, const JsonRpcRequest&)>` | 空 | 每个入站请求 |
| `on_response` | `std::function<void(const JsonRpcResponse&)>` | 空 | 每个出站成功响应 |
| `on_error` | `std::function<void(const JsonRpcErrorResponse&)>` | 空 | 每个出站错误响应 |
| `on_notification` | `std::function<void(const JsonRpcNotification&)>` | 空 | 每个入站通知 |
| `span_handler` | `SpanHandler`（`std::function<void(const SpanEvent&)>`） | 空 | 观测钩子，移交会话处理器；`SpanHandler` 定义见 `include/mcp/SpanHooks.hpp` |
| `incoming_filters` / `outgoing_filters` | `std::shared_ptr<FilterPipeline>` | `nullptr` | 入站/出站消息管道，建 handler 时一次性注入 |
| `on_transport_close` | `std::function<void()>` | 空 | 仅当传输是 `TransportBase` 子类才接上（`dynamic_cast` 失败即静默忽略） |
| `on_transport_error` | `std::function<void(std::string_view)>` | 空 | 同上 |
| `max_tool_input_elements` | `std::optional<std::size_t>` | `nullopt`（不限） | 对象按键数、数组按长度、标量按 1 计；超限回 `is_error` 工具结果而非协议错误 |
| `supported_protocol_versions` | `std::optional<std::vector<std::string>>` | `nullopt`/空 → 全表 `kProtocolVersions` | 同时收窄 `discover` 应答、`initialize` 候选集与错误 `data.supported` |
| `subscriptions_enabled` | `bool` | `true` | 置 `false` 时 `subscriptions/listen` 回 `MethodNotFound`（`"subscriptions are disabled"`）；非 modern 版本本就回 `MethodNotFound` |
| `task_store` | `std::shared_ptr<IMcpTaskStore>` | `nullptr` | 任务化执行的持久化后端；缺省即不产生任务句柄 |
| `enable_tasks_extension` | `bool` | `false` | 声明扩展并放行 `tasks/*`；`task_store` 存在但此开关为假时 `tasks/*` 被拒 |
| `enable_skills_extension` | `bool` | `false` | 放行 `skills/list`、`skills/get`、`skills/directory`（否则 `MethodNotFound`） |
| `enable_apps_extension` | `bool` | `false` | 声明 apps 扩展并放行 apps 相关请求 |
| `enable_server_card` | `bool` | `false` | 声明 server-card 扩展，`GetServerCard()` 才可用 |
| `server_card` | `std::optional<ext::ServerCard>` | `nullopt` | 提供则原样校验后返回；否则合成默认卡片 |
| `enable_etag_cache` | `bool` | `false` | **进程级副作用**：构造期写全局 `SetEtagCacheEnabled`，同进程内其他客户端/服务端的 etag 行为一并受影响 |
| `enable_progressive_discovery` | `bool` | `false` | 关闭时 `tools/list` 走整表缓存并忽略 `query`/`pageSize`；开启后按页与关键字过滤 |
| `enable_file_input` | `bool` | `false` | 展开 `arguments` 中的 `FileRef`（`file://`、`resource://`）；`http(s)://` 原样透传；关闭时参数原样透传，双 era 语义不变 |
| `file_input_config` | `std::optional<FileInputConfig>` | `nullopt` | `FileInputConfig` 含 `allowed_roots`（根目录白名单，空即拒绝全部本地文件）、`max_refs`（默认 16）、`max_file_bytes`（默认 8 MiB）、`max_total_bytes`（默认 8 MiB，单次工具调用累计）、`max_inline_bytes`（默认 256 KiB）；未配置时本地与资源引用仍按请求级预算执行，但无根目录可放行 |
| `enable_triggers_events` | `bool` | `false` | `EmitTriggerEvent` 在此为假时静默返回（注册/注销不受控） |
| `TasksImplicitlyEnabled()` | `[[deprecated]] bool`（方法） | 计算值 | 已废弃的隐式推导（`enable_tasks_extension \|\| task_store`），改为显式置 `enable_tasks_extension` |
| `SkillsImplicitlyEnabled()` | `[[deprecated]] bool`（方法） | `enable_skills_extension` | 已废弃，改显式置 `enable_skills_extension` |

全部字段声明在 `include/mcp/server/ServerOptions.hpp`，构造期生效点与各处读取点在 `src/server/McpServer.cpp`。

### 类型化中间件（A 类 additive，默认空操作）

`include/mcp/ext/Middleware.hpp` 提供 `MiddlewareContext`、`MiddlewareResult`、`ServerMiddleware`、`ClientMiddleware` 与 `MiddlewareChain`（别名 `ServerMiddlewareChain`/`ClientMiddlewareChain`），对请求/响应/通知/错误四阶段支持 inspect、modify、reject；拒绝默认抛 `McpError(McpErrorCode::HandlerError, reason)`，可指定标准协议错误码。`FilterPipeline` 与 `McpServer/McpClient::Create` 签名和行为不变；通过 `ExecuteThrough` 桥接时顺序固定为「既有 `FilterPipeline` → 新中间件链」，空链即透传。拦截、改写与审计示例见 `docs/snippets/use-typed-middleware.cpp`；本 API 属本 SDK 公开扩展点，非官方核心稳定性承诺。

<<< @/snippets/use-typed-middleware.cpp#server-interceptor

<<< @/snippets/use-typed-middleware.cpp#server-modifier

<<< @/snippets/use-typed-middleware.cpp#server-audit

<<< @/snippets/use-typed-middleware.cpp#client-interceptor

<<< @/snippets/use-typed-middleware.cpp#client-audit-and-bridge

### 统一接线（T-24，A 类 additive，默认空操作）

`ServerOptions` 新增 `events_options`（`std::optional<ext::events::EventsOptions>`）、`middleware_chain`（`std::shared_ptr<ext::MiddlewareChain>`）与 `extension_registry`（`std::shared_ptr<ext::ExtensionRegistry>`），默认 `nullopt`/`nullptr`，未配置时构造与请求分发行为完全不变。`McpServer` 新增 `RegisterEventType`、`EmitEvent`、`GetEventsServer` 与 `WireEventsHandlers`，按 2026-07-28 时代门控接入 Events 五方法；`DeriveCapabilities` 合并 Events 与注册表声明的能力，配置注册表时 `server/extensions/list` 委派 `ExtensionRegistry::HandleExtensionsList`，任务能力门统一按 `TasksExtensionDeclaredForRequest` 判定。`MakeMiddlewareFilter` 将类型化链桥接为 `MessageFilter`，顺序固定为「既有 `FilterPipeline` → 新中间件链」，并捕获 `McpError`/`std::exception` 经 `SendErrorResponse` 返回协议错误，不让异常 killing 消息循环。

<<< @/snippets/register-an-extension.cpp#define-method

<<< @/snippets/register-an-extension.cpp#register-and-freeze

<<< @/snippets/register-an-extension.cpp#dual-end-call

<<< @/snippets/register-an-extension.cpp#extensions-list

## 能力推导规则

能力没有赋值入口，全部由注册状态与开关推导（每次注册后重跑，推导函数与调用点都在 `src/server/McpServer.cpp`）：

| 能力 | 触发条件 |
|---|---|
| `tools.list_changed` | `tools_` 非空 |
| `resources.subscribe` + `list_changed` | `resources_` 非空（静态与模板共用此表） |
| `prompts.list_changed` | `prompts_` 非空 |
| `logging` | 仅 `declare_logging` |
| `completions` | 仅 `declare_completions` |
| `extensions["io.modelcontextprotocol/tasks"]` | `enable_tasks_extension` |
| `extensions[apps]` / `extensions[server-card]` | `enable_apps_extension` / `enable_server_card`（id 见 `ext::kAppsExtensionId`、`ext::kServerCardExtensionId`） |
| `extensions[skills]` | `enable_skills_extension` **且** 已注册技能 **且** 已有 `resources` 能力；`directory_read` 取 `SetSkillsDirectoryRead` |

## 工具调用的错误语义

以 `src/server/McpServer.cpp` 同步路径（无 `task_store` 或未任务化）为准：

| 场景 | 对外表现 |
|---|---|
| handler 抛 `McpError` | 结果 `is_error=true`，`content` 为单条 `text` = `ErrorMessage()`；**错误码与 `data` 被丢弃** |
| handler 抛其它 `std::exception` 或未知异常 | 对外文本泛化为 `Error executing tool <name>`；原始 `what()` 只写内部日志（默认日志全关，故外部不可见） |
| handler 抛 `ElicitationInputRequired`（`Elicit`/`ElicitUrl` 在 modern 时代抛出） | 转为 `resultType=input_required` 结果，`inputRequests["elicitation"]` 携发起参数 |
| `arguments` 不合 `input_schema` | SDK 主动 JSON Schema 校验并回 `is_error` + `"invalid arguments: <原因>"`，handler 不被调用 |
| `structured_content` 不合 `output_schema` | **协议错误**而非 `is_error`：`InvalidParams` + `"tool output does not match outputSchema: <原因>"`，该次调用不会产出工具结果 |
| 参数元素数超 `max_tool_input_elements` | `is_error` + `"tool arguments exceed maximum input element count"` |
| 工具名未注册 | 协议错误 `InvalidParams`，`tool not found: <name>`（不是 `is_error`） |
| legacy 时代未完成握手 | 协议错误 `InvalidRequest`，`Server not initialized`；modern 时代跳过该检查 |
| 任务化路径的 handler 异常 | 不走 `is_error`：`McpError` 经 `FailTask` 保留 code/message/data，其它异常统一 `InternalError` + `Error executing tool <name>` |

## 内部符号（非用户 API，勿当接口引用）

- `ElicitationInputRequired`、`ToolExecutionFailureMessage`、`IsValidToolName`、`IsSkillEntryUri`、`kElicitTimeout`（600s）、`kFileInputMaxBytes`（8MB）均为 `src/server/McpServer.cpp` 匿名 namespace 内的实现细节，未从头文件导出。
- `detail::MintRequestState` / `detail::VerifyRequestState` / `detail::DecodeRequestStatePayload`（`include/mcp/server/RequestState.hpp`）是 `mcp::detail` 的内部 HMAC/base64url 工具，用户侧只需配置 `request_state_key`/`request_state_verifier`。
- `McpServer` 的 `Wire*`、`Handle*`、`EffectiveSessionId`、`ClientCapabilitiesFor` 等为私有成员函数（见 `include/mcp/server/McpServer.hpp`），不可作为公共契约引用。
- `ResolveToolParamAnnotations` 虽是公开方法，返回值却是 `std::vector<detail::McpParamAnnotation>`，属高级用法，常规注册无需触碰。

相关任务写法：[/zh/howto/register-a-tool](/zh/howto/register-a-tool)、[/zh/howto/collect-user-input](/zh/howto/collect-user-input)、[/zh/howto/run-long-tasks](/zh/howto/run-long-tasks)。

## 本页对应源码

- `include/mcp/server/McpServer.hpp`
- `include/mcp/server/ServerOptions.hpp`
- `include/mcp/server/RequestContext.hpp`
- `include/mcp/server/McpServerTool.hpp`
- `include/mcp/server/McpTaskStore.hpp`
- `include/mcp/server/RequestState.hpp`（实现内部）
- `include/mcp/McpTypes.hpp`（`ToolOptions`、`ResourceOptions`、`PromptOptions`、`CallToolResult`、`Skill`、`ElicitRequestParams`、`ElicitResult`）
- `include/mcp/Meta.hpp`（`RequestMeta`、`CacheHint`、`LoggingLevel`、`ProgressToken`）
- `include/mcp/Capabilities.hpp`、`include/mcp/SpanHooks.hpp`、`include/mcp/McpVersion.hpp`、`include/mcp/ProtocolVersion.hpp`
- `src/server/McpServer.cpp`
