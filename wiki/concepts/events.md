---
type: Concept
title: Events 扩展（SEP-3415，Experimental）
description: 官方 Extensions Track 实验性扩展 io.modelcontextprotocol/events 的服务端五方法、事件类型 schema、不透明 cursor、能力声明与有界背压语义；仅 2026-07-28 时代，默认关闭。
tags: [experimental, 实验性, events, SEP-3415, 2026-07-28]
timestamp: 2026-12-28T21:30:00+08:00
resource: include/mcp/ext/EventsServer.hpp
---

# Events 扩展（SEP-3415，Experimental）

> [!warning] Experimental（官方 Extensions Track 实验性级别）
> 本扩展对应 [SEP-3415 Events Extension](https://modelcontextprotocol.org/seps/3415-events-extension.md)，扩展标识 `io.modelcontextprotocol/events`，处于官方 Extensions Track 的实验性阶段，线协议与能力键可能在后续 spec 版本变动；本 SDK 以独立模块实现，默认关闭，需显式启用 `EventsOptions::enabled`，且仅在协商协议版本 `2026-07-28` 及以上生效。

## 服务端契约

| 方法 | 作用 | 关键校验 |
|------|------|----------|
| `events/list` | 分页返回已注册事件类型描述符（按名称字典序） | `limit` 1–100、不透明 `nextCursor`；非法游标 `-32602` |
| `events/poll` | 从游标回放事件；`cursor:null` 表示从当前时刻开始 | `name`、`arguments` 对 `inputSchema`、`maxEvents`、`maxAgeMs`、`cursor` |
| `events/stream` | 长连接推送，复用 `CancelToken` 取消，无每请求线程 | `heartbeatMs` 限幅 1000–300000、有界 pending 队列超限则 `notifications/events/terminated` |
| `events/subscribe` | 注册/刷新 webhook 投递，需已认证 principal | `https://` URL、`whsec_` + 24–64 字节 Base64Url 密钥、`ttlMs`、SSRF/回调端点校验 |
| `events/unsubscribe` | 按 principal + URL + 事件类型 + arguments 取消订阅 | 缺订阅返回 `-32023`（`kind: "subscription"`） |

通知集合：`notifications/events/active`、`notifications/events/event`、`notifications/events/heartbeat`、`notifications/events/error`、`notifications/events/terminated`、`notifications/events/list_changed`；`_meta["io.modelcontextprotocol/subscriptionId"]` 携带订阅标识。`EventsOptions::filter_arguments`（可选，默认 `nullopt` 等价旧全量匹配）启用后流推送与 `events/poll` 按订阅 arguments 子集匹配并在 `CapabilitySettings()` 声明 `argumentsFiltering`；`EventsOptions::webhook_policy` 默认为拒绝私网的地址策略，订阅注册与投递均复用 `ValidateCallbackUrl`/`ValidateResolvedAddress` 且禁用重定向。

能力与错误码：`EventsServer::CapabilitySettings()` 返回 `{"listChanged": bool}`（未启用时 `std::nullopt`）；扩展错误码 `-32023..-32027` 经 `static_cast<McpErrorCode>` 传递，不修改核心 `ErrorCodes.hpp`。

## 游标与背压

`EventCursor` 为不透明字符串（`ev_` / `pg_` 前缀 + 每实例随机 8 字节 nonce + 单调递增 64 位序列号的 Base64Url 编码），跨实例伪造与篡改均被拒绝；`IEventStore` / `InMemoryEventStore` 提供有界事件缓存与 `EventsAfter` 回放。慢消费者场景以 `EventsOptions::max_stream_queue` 限制每流 pending 队列，超限主动终止流并释放 `CancelToken` 资源（对应风险 R-02 的回滚动作）。`events/subscribe` 以请求 cursor 为回放起点并按 `OldestSequence()` 据实回报 `truncated`；`StartStream` 对已取消 token 提前返回并在锁外注册取消回调，避免同步重入同一互斥量。

## 当前接线状态

T-13 实现独立服务端模块与 8 项守护单测（`tests/unit/EventsServerTests.cpp`），核心引擎与旧 API 零改动（A 类新增）；与 `McpServer`/`WireCodec` 的统一接线、客户端与 webhook 安全交付分别由 T-24、T-14 完成。
