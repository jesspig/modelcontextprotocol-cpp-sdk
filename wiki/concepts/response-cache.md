---
type: Concept
title: 客户端响应缓存
description: McpClient 对带 cache hint 的列表和资源读取结果使用的双作用域、带 TTL、按授权上下文分区并按 URI 失效的本地缓存。
tags: [client, cache, sep2549, ttl, 订阅]
timestamp: 2026-11-24T23:55:18+08:00
resource: src/detail/ResponseCache.hpp
---

# 客户端响应缓存

`detail::ResponseCache` 是 `McpClient` 使用的进程内缓存，服务于带 `ttlMs` / `cacheScope` 提示的列表和资源读取结果。缓存不跨进程，也不负责持久化。

## 键与作用域

- `CacheKey` 按方法和上下文构成：列表请求包含 cursor，`resources/read` 包含 URI；同一方法的不同页或 URI 使用不同键。
- 条目分为 `public` 与 `private` 两个分区。`GetAny` 先查 public，再查 private；private 键为 `<auth_context>\x1F<key>`，其中 `auth_context` 来自 `ClientOptions::cache_auth_context`（未配置时为空串），因此 private 缓存天然按授权上下文隔离。
- TTL 上限固定为 24 小时；过期或超过调用方传入的 `max_age` 时惰性删除并返回未命中。
- **容量上限与 LRU**：每个作用域默认上限 512 条（`kDefaultMaxEntriesPerScope`，构造参数可注入），超出时逐出**最久未访问**条目（命中访问与重插都刷新最近使用时间）；public 与 private 分区独立计数（private 所有授权上下文共享该上限）。
- `ClearPrivate` 在客户端关闭与授权上下文切换时清除 private 条目，public 条目保留；`ClearPrivate(auth_context)` 只清某个上下文；`Clear` 清空两个分区。

## 失效与协议提示

- `notifications/tools/list_changed`、`resources/list_changed`、`prompts/list_changed` 清空整个响应缓存。
- `notifications/resources/updated` 只调用 `Invalidate(uri)`，删除 public 键并跨所有授权上下文删除 private 中对应 URI 键，不影响其他资源和列表条目。
- `McpClient` 兼容 2026 时代结果顶层 `ttlMs` / `cacheScope` 与 2025 时代嵌套 `cacheHint`；**两个字段各自独立回退**：先取顶层，顶层缺失时再取嵌套 `cacheHint` 的同名字段，顶层存在即胜出（即使嵌套值不同）。`private` 条目始终绑定 `auth_context` 写入 private 分区，public 查询只命中 public 条目，不会吸收 private 结果。服务端在 modern 未配置提示时默认返回 `ttlMs=0`、`cacheScope="private"`（`ttlMs=0` 即不缓存）。
- 该响应缓存与 ETag 条件请求相互独立：前者消费 2026 TTL 提示，后者是本 SDK 的非标扩展（服务端默认关闭 `ServerOptions::enable_etag_cache`）。ETag 存表（`etag_entries_`）按 `cache_auth_context` 分区（`<auth_context>\x1F<key>`），上下文切换不跨授权命中；三类 `listChanged` 通知清空存表，`resources/updated` 按 URI 失效存表，`Close` 清空存表；HTTP 传输层 200/304 均写一致 `Cache-Control`，`cacheScope="private"` 的 ETag 额外绑定认证 principal，跨 principal 的 `If-None-Match` 不会命中 304。服务端 modern 时代 `ttlMs` 校验上界为 86400000 ms（24h，与客户端 `kMaxTtl` 一致），超出抛 `InvalidParams`。
- `cache_mode` 为 `use`、`bypass`、`refresh` 时分别对应正常读取、跳过缓存、绕过旧值后重新写入；`max_age_ms` 约束命中年龄。

## 相关页面

- [/classes/mcp-client.md](../classes/mcp-client.md) — 缓存键、提示兼容和调用入口
- [/modules/client.md](../modules/client.md) — 客户端通知失效
- [/concepts/meta-and-filters.md](../concepts/meta-and-filters.md) — cache hint 的线格式
- [/tests.md](../tests.md) — 客户端缓存守护测试
