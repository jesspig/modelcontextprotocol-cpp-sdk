---
type: Class
title: McpClient
description: MCP 客户端门面：创建即协商、请求/通知 API、控制面 API、任务化工具调用（含 tasks 扩展声明守卫与 inputResponses）、技能三方法与缓存、404 会话自愈、progress 回调、MRTR 默认自动驱动、URL elicitation 三态、授权上下文缓存分区与翻页聚合。
tags: [client, 门面, 协商, mrt, progress, tasks, skills]
timestamp: 2026-11-18T16:15:39+08:00
resource: include/mcp/client/McpClient.hpp
---

# McpClient

客户端门面（[McpClient.hpp](../../include/mcp/client/McpClient.hpp)）。**创建即阻塞**：`Create(transport, options)` 构造后立即同步 `NegotiateProtocol()`，返回前协商完成（[McpClient.cpp](../../src/client/McpClient.cpp)）。

## 协商（详见 [/concepts/version-negotiation.md](../concepts/version-negotiation.md)）

| 模式 | 行为 |
|------|------|
| Auto（默认） | 探测 `server/discover`；失败按传输类型分派（见下） |
| Legacy | 强制 initialize 握手 + `notifications/initialized` |
| Pin | 不发送任何探测，版本取 `pin_protocol_version` |

Auto 回退分派（对齐官方 TS SDK，[McpClient.cpp](../../src/client/McpClient.cpp)）：

- **stdio 类传输**（RTTI：typeid name 含 `InMemoryTransportImpl`/`StdioClientSessionTransport`）超时/网络失败 → 回退 initialize
- **HTTP 类传输**超时 → `McpError(RequestTimeout)`；网络异常 → `McpError(ConnectionClosed)`
- **-32022 三分支**：`data.supported` 含 `2026-07-28` → corrective 重发一次、再失败抛 `UnsupportedProtocolVersion`；无任何现代版本 → 回退 initialize；含现代版本但不含 2026-07-28 → 抛 `UnsupportedProtocolVersion`（supported 缺失/格式不符同样回退 initialize）
- **-32001/-32020/-32021/-32601 及其他错误码** → 回退 initialize

四个分支协商完成后都调用 `SetNegotiatedProtocolVersion`。

## 行为要点

- `WireClientHandlers()` 注册 6 个通知处理器（[McpClient.cpp](../../src/client/McpClient.cpp)）：三个 listChanged → `response_cache_->Clear()`；`resources/updated` → 按 uri 键**单键失效**（`Invalidate`，其余缓存保留）；`notifications/progress` → 重置对应请求超时 + 分发 `on_progress` 回调；`subscriptions/acknowledged` → 匹配 `SubscribeAsync` 待确认订阅并转发用户处理器（经 `SetNotificationHandler` 特判存储的 `user_ack_notification_handler_`，不覆盖内部逻辑）；另注册 elicit 请求处理器
- handler 预装：`ClientOptions::elicitation_handler`/`url_elicitation_handler`/`sampling_handler`/`roots_handler` 在构造时复制并安装，`DeriveClientCapabilities` 在协商前自动补声明 elicitation form/url、sampling、roots.listChanged（显式 `capabilities` 优先，只补缺）；后置 `Set*Handler` 仍可覆盖
- 懒注册：`SetSamplingHandler`/`SetRootsHandler`（两 API 已因 SEP-2577 废弃，新代码改用 `SetElicitationHandler`）未设置 → `MethodNotFound`；`SetLoggingHandler` 未设置 → 静默丢弃
- 响应缓存（SEP-2549）：键 = `CacheKey(method, context)`——列表方法带 cursor 键（`<method>\x1F<cursor>`，无 cursor 为空串），`resources/read` 带 uri 键；`ttlMs > 0` 才缓存，TTL **钳制 24h**（`kMaxTtl`）；按 `cacheScope` 分 **public/private 双分区**，private 键再附 `ClientOptions::cache_auth_context` 返回的授权上下文（上下文切换与 `Close` 时 `ClearPrivate`，public 跨上下文共享），每分区 **512 条上限、LRU 逐出**（见 [/concepts/response-cache.md](../concepts/response-cache.md)）；`resources/updated` 只失效对应 uri 键（跨上下文删同键）；`ExtractCacheHint` 与 `CacheIfHinted` 均为顶层 `ttlMs`/`cacheScope` 优先、缺失时字段级回退嵌套 `cacheHint`（[McpClient.cpp](../../src/client/McpClient.cpp)）；`ReadResource` 支持 `cache_mode`（`use`/`bypass`/`refresh`）与 `max_age_ms`
- **etag 条件请求**：服务端响应带 `etag` 字段时本地缓存响应体（`etag_entries_`，**1024 条 FIFO 上限**防无界增长），存表键按 `cache_auth_context` 分区（`<auth_context>\x1F<key>`，未配置时退化为原键，不跨授权上下文命中）；后续同键请求经 `_meta` 携带 `ifNoneMatch`，服务端可回 `notModified` 走本地缓存体；三类 `listChanged` 与 `resources/updated` 通知同步失效 ETag 存表，`Close` 清空存表；`ClientOptions::enable_etag_cache`（默认 true）为实例级开关，与全局 `SetEtagCacheEnabled` 共同生效；服务端对应开关 `ServerOptions::enable_etag_cache` 默认 false，属与 TTL 缓存独立的非标扩展
- MRTR：`SendRequestWithMrtr` 包装 `SendRequestWithMrtrOnce`（后者循环处理 `input_required`）——`ClientOptions::input_required_config` **默认构造**（`auto_fulfill=true`、`max_rounds=10`），默认自动驱动；显式置 `std::nullopt` 或缺少对应 handler 时返回未履行的 `input_required` 结果；`max_rounds` 超限抛 InternalError、`max_total_timeout` 超限抛 RequestTimeout，每轮超时取 `round_timeout` 与调用方超时的较小值；`TryFulfillInputRequired`（[McpClient.cpp](../../src/client/McpClient.cpp)）遍历 `input_requests`（服务端键 → `{method, params}`）逐项按 `method` 分派（`elicitation/create` → `ElicitationHandler`，url 模式 → `UrlElicitationHandler`；`sampling/createMessage` → `SamplingHandler`；`roots/list` → `RootsHandler`），handler 未注册时放弃自动补全并原样返回中间结果，未知 `method` → `HandlerError`；回发 `inputResponses` 用服务端原键、值为裸结果（elicitation 经 `MakeInputResponseFromElicitResult` 只写 `action`+`content`）；无请求项时 state-only 退避（50ms ×2、封顶 250ms，见 [/concepts/mrtr.md](../concepts/mrtr.md)）
- 自动翻页：`ListPages` 上限 `kMaxListPages = 64` 页，不收敛抛 `McpError(ProtocolViolation)`（修复原静默截断）；聚合入口 `ListToolsAll/ListResourcesAll/ListResourceTemplatesAll/ListPromptsAll` 自带 cursor 循环（同样 64 页上限，返回时 `next_cursor` 为空）
- 任务客户端流：`CallToolAsTask(name, arguments?, options?)` 发起任务化 tools/call——对端返回 `resultType=="task"` 时立即得到 `GetTaskResult`（任务句柄），后续 `GetTask`/`PollTaskToCompletion`（500ms 间隔 / 300s 超时，超时抛 `InternalError`）轮询至终态，`CancelTask` 请求取消；`UpdateTask(task_id, result?, input_responses?)` 新增第三参——`inputResponses` 用于回应服务端的 `InputRequired`（与 `result` 互斥，服务端同带时拒绝）；`CallTool`/`GetPrompt` 收到 `resultType=="task"` 的结果同样经 `ResolveTaskResult` 走任务载荷提取（`tasks/result` 仍仅 legacy 可用，见 [/concepts/tasks-extension.md](../concepts/tasks-extension.md)）
- **tasks 扩展声明守卫（modern era）**：`DeclaresTasksExtension(options)` 判定客户端是否声明 `io.modelcontextprotocol/tasks`（`options.capabilities->extensions` 含该键，或 `options.extensions` JsonValue 含该键）；modern 协商版本下收到 `resultType=="task"`（`CallTool`/`GetPrompt` 的 `ResolveTaskResult` 与 `CallToolAsTask` 的 task 分支）而未声明扩展时，抛 `McpError(HandlerError, "received task result without declaring tasks extension io.modelcontextprotocol/tasks")`；legacy era 不检查
- **技能三方法（2026-only，SEP-2640）**：`ListSkills(cursor?)`（翻页聚合 + `CacheIfHinted`，缓存键 `skills/list\x1F<cursor>`；嵌套 `cacheHint` 扁平回填顶层 `ttlMs`/`cacheScope` 后再缓存）、`GetSkill(uri, options?)`（`CacheableRequestOptions`：`cache_mode use/bypass/refresh` + `max_age_ms`，键 `skills/get\x1F<uri>`）、`ReadDirectory(uri, cursor?, options?)`（键 `resources/directory/read\x1F<uri>[\x1F<cursor>]`，同为 cache_mode + max_age）；三者 TTL/分区语义与既有列表/读资源缓存一致（`ttlMs > 0` 才缓存，钳制 24h，public/private 双分区），详见 [/concepts/skills-extension.md](../concepts/skills-extension.md)
- 404 会话自愈：`SessionExpired(-32009)` 且 `reinit_on_expired_session`（默认 true）时，`SendRequestWithMrtr` 捕获后调 `RecoverExpiredSession()`——`session_generation_` 原子世代计数 + `reinit_mutex_` 串行化重协商，持锁前先读世代、并发等待者见世代已变则跳过；随后原请求**恰一次重放**（`SendRequestWithMrtrOnce` 不再捕获，避免二次重放）
- 总量超时：构造时 `SetMaxTotalTimeout(options_.max_total_timeout)` 接线至会话引擎（默认 0 禁用），progress 续命不可越过每请求绝对截止（见 [/classes/mcp-session-handler.md](mcp-session-handler.md)）；MRTR 循环自身的总预算仍取 `input_required_config->max_total_timeout`
- **audience（资源绑定）透传**：OAuth 令牌携带 `resource`（audience），`Authenticate` 在指示符变化时清缓存、`GetAccessToken`/`IsAuthenticated`/`HasToken`/`GetAuthorizationHeader` 在失配时按无 token 处理——客户端无需改调用，行为详见 [/concepts/oauth.md](../concepts/oauth.md)
- URL elicitation：`SetUrlElicitationHandler` 注册 url 模式处理器——收到 `mode=="url"` 的 `elicitation/create` 时调用；handler 返回 `ElicitResult`，action 必须为 `accept`/`decline`/`cancel`（其他值抛 `HandlerError`，未配置 handler 默认 `decline`）。legacy 时代在响应后发送 `notifications/elicitation/complete`（缺 `elicitationId` 回 `InvalidParams`），modern 时代不发 complete 而由 MRTR 完成往返；handler 异常原样回传服务端。旧 void 回调经 deprecated 的 `SetLegacyUrlElicitationHandler` 承接并固定 `accept`
- 客户端控制面：`SendRequest(method, params, RequestOptions)` 返回 `RequestHandle{id, future<RequestOutcome>}`——`RequestOptions` 含 `timeout`、`cancel_on_timeout`、`CancelToken`、`on_progress`，句柄暴露服务端可见的请求 ID，`RequestHandle::Cancel(reason)` 或 `CancelToken::Cancel` 会从 pending 取出条目并投递 `RequestCancelled`；`SendRequestRaw(method, params, meta, timeout)` 与兼容重载 `SendRequest(..., meta, timeout)` 保留 `future<JsonValue>` 的 raw JSON 错误语义（错误对象含 `code`/`message`/`data`），新代码应优先使用 typed 句柄。`SendNotification` 发送任意通知；`CancelRequest(id, reason)` 仅对 pending 请求生效：legacy/stdio 发 `notifications/cancelled`，modern Streamable HTTP 经 `IRequestCanceller` 关闭请求 SSE 流；`SetLoggingLevel(level)` 仅 legacy 发 `logging/setLevel`，modern 抛 `ProtocolViolation`（改用逐请求 `logLevel`）
- 超时：任务类请求 600s、Ping 10s（Ping 已标记 deprecated）；`SubscribeAsync` 发送后等待 `subscriptions/acknowledged` 首帧（**5s**，`kSubscriptionAckTimeout`），超时抛 `McpError(InternalError)`；请求携带 `_meta` `subscriptionId`（调用方提供或自动生成 `client-sub-<时钟>-<计数>`）
- `ClientOptions` 默认：`client_info {"mcp-cpp-client", kSdkVersion}`（版本值取自 [McpVersion.hpp](../../include/mcp/McpVersion.hpp) 的 `kSdkVersion`，当前 `0.3.13`）、`initialization_timeout 60s`、`discover_probe_timeout 5s`、`max_total_timeout 0`（禁用）、`reinit_on_expired_session true`、`enable_etag_cache true`、`input_required_config` 默认构造（`auto_fulfill=true`、10 轮）、handler 字段与 `cache_auth_context` 为空、`span_handler` 为空
- **传输可观测回调**：`ClientOptions::on_transport_close`（传输关闭）与 `on_transport_error(string_view message)`（传输错误）经 `TransportBase::SetOnClose/SetOnError` 挂接，客户端内部先记日志再回调用户处理器（用户回调异常被吞掉），客户端析构时摘除；传输不支持回调（非 `TransportBase` 派生）时记 Warning 跳过

## progress 接收

- **观测钩子**：`ClientOptions::span_handler` 在会话 `Start()` 前注入 `McpSessionHandler`；未配置时不增加事件路径开销，配置后发出 server request 与 transport receive/send 的 Begin/End 事件，详见 [/concepts/span-hooks.md](../concepts/span-hooks.md)

`RequestOptions::on_progress`（`std::function<void(const ProgressNotificationParams&)>`）启用 progress 上报，覆盖 `CallTool`/`GetPrompt`：

- **token 生成**：`options.meta.progressToken`（string/int）显式提供时优先透传，否则 `next_progress_token_` 原子计数自 1 起自动生成（`AttachProgressCallback`，[McpClient.cpp](../../src/client/McpClient.cpp)）
- **注册/清理**：回调存入 `progress_callbacks_`（token 键控），请求结束经 RAII `ScopedProgressCleanup` 确保异常路径也清理
- **分发**：`notifications/progress` 处理器按 token 反查回调，先 `ResetTimeoutByProgressToken` 顺延请求 deadline 再触发；**回调在会话消息循环线程同步执行，必须快速返回**（handler 异常吞掉记 Error 日志）
- **双 era 落点**：legacy era progressToken 写 `params._meta.progressToken`（[McpSessionHandler.cpp](../../src/protocol/McpSessionHandler.cpp)）；modern era 走 `_meta` 信封、序列化层落 `params._meta`

## 客户端 → 服务端通知

`SendRootsListChanged()` 发送 `notifications/roots/list_changed`（[McpClient.cpp](../../src/client/McpClient.cpp)）。协商版本须为 **legacy 且 >= 2025-06-18**（在 `kProtocolVersions` 中比较序位）；modern（>= 2026-07-28）已移除该通知，发送抛 `McpError(ProtocolViolation)`，2026 codec 也不再接受它。

## 相关页面

- [/modules/client.md](../modules/client.md) — 所属库
- [/concepts/version-negotiation.md](../concepts/version-negotiation.md)
- [/concepts/mrtr.md](../concepts/mrtr.md) — MRTR 循环
- [/concepts/span-hooks.md](../concepts/span-hooks.md) — span 观测
- [/classes/mcp-session-handler.md](mcp-session-handler.md) — 底层引擎
