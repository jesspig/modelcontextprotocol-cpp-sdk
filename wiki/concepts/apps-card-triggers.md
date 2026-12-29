---
type: Concept
title: Apps、Server Card 与 Triggers（Final SEP 对齐）
description: SEP-1865 MCP Apps Final 元数据与能力声明、SEP-2127 Server Card 静态发现、Triggers 事件触发注册与统一扩展头校验；仅 2026-07-28 时代，默认关闭。
tags: [apps, server-card, triggers, SEP-1865, SEP-2127, 2026-07-28]
timestamp: 2026-12-28T23:55:00+08:00
resource: include/mcp/ext/AppsExtension.hpp
---

# Apps、Server Card 与 Triggers（Final SEP 对齐）

## MCP Apps（SEP-1865，Final）

`AppsExtension` 以 `io.modelcontextprotocol/ui` 为扩展键，启用后 `CapabilitySettings()` 返回 `mimeTypes: ["text/html;profile=mcp-app"]`。`RegisterResource` 校验 `ui://` URI、MIME 类型与 `_meta.ui`（仅允许 `csp` 的 `connectDomains`/`resourceDomains`/`frameDomains`/`baseURIDomains` 源表达式、`permissions` 的 `camera`/`microphone`/`geolocation`/`clipboardWrite`、`domain`、`prefersBorder`）；`RegisterToolBinding` 校验 `visibility` 为 `model`/`app` 子集并生成 `_meta.ui.resourceUri`（可选 `ui/resourceUri` 旧别名）。客户端未声明 `extensions["io.modelcontextprotocol/ui"].mimeTypes` 或缺认证时按 `-32021` 拒绝，旧协议时代返回 `MethodNotFound`。

## Server Card（SEP-2127，Final）

Server Card 是连接前带外发现文档，不声明运行时能力（`CapabilitySettings()` 恒为 `std::nullopt`）。`ServerCardRegistry` 复用 `ValidateCard`/`SerializeCard` 校验并注册卡片，提供按名称查询、枚举与移除；`CatalogEntry` 生成 `application/mcp-server-card+json` 的 AI Catalog 条目，推荐发现路径 `/.well-known/ai-catalog.json`。

## Triggers 与统一头校验

`TriggersExtension` 提供 2026 时代 `triggers/register|unregister|list`（`-32021` 能力门控、仅 https webhook），`TriggerRegistry::Snapshot()` 为只读快照；`TriggersExtensionOptions::webhook_policy` 默认拒绝私网，注册经 `ValidateCallbackUrl`、投递时解析 IP 经 `ValidateResolvedAddress` 并禁用重定向与跨源跳转。三者共用 `ValidateExtensionHeaders`：当 `_meta`（或顶层）携带 `Mcp-Method`/`Mcp-Name` 时与当前方法与目标名逐字比对，与 Events 头规则保持一致而未收紧旧行为。

## 当前接线状态

T-19 为 A 类纯新增（含 `TriggerRegistry::Snapshot` 追加），3 项守护单测与全量 1323 用例通过；与 `McpServer`/`WireCodec`/conformance 的统一接线由 T-24 完成，核心标准行为不变。
