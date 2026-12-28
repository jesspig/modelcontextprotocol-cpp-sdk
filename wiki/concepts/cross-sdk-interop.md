---
type: concept
title: 跨 SDK 双向互操作矩阵
description: 对齐 2026-12-28 七席官方最新版本锁，用官方 TypeScript/Python SDK 验证 C++ 客户端/服务端的 Tasks、Skills、OAuth 与 Streamable HTTP 互操作，含精确版本与结论边界。
tags: [interop, typescript-sdk, python-sdk, oauth, tasks, streamable-http]
timestamp: 2026-12-28T17:10:00Z
---

# 跨 SDK 双向互操作矩阵

T-23（ST-04）以七席 2026-12-28 官方版本锁刷新互操作矩阵，执行双向实测。证据根目录 `.handoff/tasks/official-latest-alignment-20261228-194549/evidence/T-23/`（gitignore），复跑入口 [run-interop.sh](../../scripts/run-interop.sh)，fixture 源码在 [tests/interop](../../tests/interop)。

## 七席锁定版本（2026-12-28 一手核实）

| 席位 | 精确版本 | 本机状态 | 来源 |
| ---- | -------- | -------- | ---- |
| TypeScript v1 | `@modelcontextprotocol/sdk@1.32.3` | 已安装并实测（npm ls） | [typescript-sdk releases](https://github.com/modelcontextprotocol/typescript-sdk/releases) |
| TypeScript v2 | `@modelcontextprotocol/core|server|client@2.6.0`、`@modelcontextprotocol/node@2.1.3` | 已安装作版本锁（npm ls）；未编 fixture | [v2.6.0 release](https://github.com/modelcontextprotocol/typescript-sdk/releases/tag/v2.6.0) |
| Python | `mcp==2.4.1` | 已安装并实测（pip show） | [python-sdk releases](https://github.com/modelcontextprotocol/python-sdk/releases) |
| C# | `v2.5.0` | BLOCKED：本机 dotnet 10.0.401，v2.5.0 主目标为 net11.0；无 C# fixture | [v2.5.0 release](https://github.com/modelcontextprotocol/csharp-sdk/releases/tag/v2.5.0) |
| Go | `v1.9.1` | BLOCKED：Go 1.27.2 可用，无 Go fixture | [go-sdk releases](https://github.com/modelcontextprotocol/go-sdk/releases) |
| Rust | `rmcp-v3.17.0` | BLOCKED：rustc 1.99.0（≥MSRV 1.88）可用，无 Rust fixture | [crates.io rmcp 3.17.0](https://crates.io/crates/rmcp/3.17.0) |
| Ruby | `v1.15.0` | BLOCKED：本机无 ruby 工具链，无 Ruby fixture | [ruby-sdk releases](https://github.com/modelcontextprotocol/ruby-sdk/releases) |
| Swift | `1.0.0` | BLOCKED：本机无 swift（需 6.2.3+/Xcode 26.2+），无 Swift fixture | [swift-sdk releases](https://github.com/modelcontextprotocol/swift-sdk/releases/tag/1.0.0) |

Tier 1 七席名单含 TypeScript、Python、C#、Go、Rust、Ruby、Swift（Swift 1.0.0 于 2026-12-16 晋升 Tier 1）。无 `latest`、无版本漂移；完整实测版本与工具链清单见 `.handoff/evidence/T-23/sdk-versions.txt`。

## REQUIRED 双向实测矩阵（16/16 PASS）

| 方向 / 单元格 | 结果 | 关键证据 |
| ---- | ---- | -------- |
| C++ server ↔ TS v1 client：核心八项 | PASS | `d1-ts-client.log`（initialize/tools/resources/prompts/error_mapping/session_header） |
| C++ server ↔ Python 2.4.1 client：核心八项 | PASS | `d2-python-client.log` |
| TS v1 server ↔ C++ client：initialize / tools_call / http-standard-headers / http-invalid-tool-headers | PASS 4/4 | `d3-cpp-*.log`（legacy 2025-11-25） |
| Python 2.4.1 server ↔ C++ client：initialize / tools_call / http-invalid-tool-headers + modern 2026-07-28 http-standard-headers | PASS 4/4 | `d4-cpp-*.log` |
| C++ server ↔ TS v1 client：Tasks 原始 JSON-RPC 七项 | PASS 7/7 | `tasks-ts-client.log`（create/id_propagation/get/terminal/list/result/cancel） |
| C++ server ↔ TS v1 / Python 2.4.1 client：OAuth 本地 AS | PASS 6/6 + 5/5 | `oauth-ts-client.log`、`oauth-python-client.log` |
| Streamable HTTP wire：TS client ↔ C++/Python 服务端 + 超时 | PASS 6/6 + 1/1 | `http-ts-client.log`、`http-timeout.log` |

`scripts/run-interop.sh all` 退出码 0，16 个 `.exit` 全 0，逐格日志无 FAIL；逐格明细表见 `.handoff/evidence/T-23/matrix.md`。任一 REQUIRED 单元格不虚报 PASS。

## OPTIONAL / BLOCKED 与能力边界

- TypeScript v2 2.6.0 拆包仅作版本锁安装：既有 `tests/interop/ts/*.mjs` 基于 v1 `@modelcontextprotocol/sdk` API，v2 的 `ext/` 子路径与 Split Package 需另立 fixture，故 v2 双向单元格为 OPTIONAL/BLOCKED（未实跑，不记 PASS）。
- C# / Go / Rust / Ruby / Swift 五席在本仓库无互操作 fixture；Ruby 与 Swift 还缺本机工具链，C# v2.5.0 另缺 .NET 11 运行时。按 A-03/R-07 全部标 BLOCKED 并写原因，不计入 REQUIRED PASS 分母。
- Python 2.4.1 的 wheel 无 Tasks/Skills 类型化 API，相关类型化单元格不适用；Tasks 走原始 JSON-RPC 经 TS v1 SDK 传输验证。
- TS v1 1.32.3 最高协商 2025-11-25，且无 `server/discover`（2026-07-28 探测）：C++ client 的 Auto 模式在该方向不可用，fixture 以 `MCP_CONFORMANCE_FORCE_LEGACY=1` 跑通。
- OAuth 用本地授权服务器与合成令牌，覆盖发现、401 挑战、PKCE S256、令牌、resource/audience 与 401 恢复；不接真实账号/密钥。方向 3/4 的服务端 OAuth 未在本轮 fixture 启用。
- Windows 原生构建仍无 OpenSSL；WSL 侧 OpenSSL 3.5.5 可用，两者分别记录，不互相替代。

## 复跑

```bash
cmake --preset debug -DMCP_BUILD_CONFORMANCE=ON -DMCP_BUILD_EXAMPLES=ON
cmake --build --preset debug --target conformance-server conformance-client
bash scripts/run-interop.sh versions
bash scripts/run-interop.sh all
```

脚本固定端口、有界等待，支持 Linux/WSL 与 Git Bash 混合环境（自动解析 `python3`/`python`、venv Scripts/bin、`.exe` 后缀与 ASCII `TEMP`/`TMP`）；`MCP_INTEROP_ROOT` 可指定仓库根，`MCP_INTEROP_CPP_DIR` 指定 fixture 二进制目录，`MCP_INTEROP_OUT` 指定日志目录。安装阶段访问 npm/PyPI，运行阶段全部走 localhost。

相关：[tests.md](../tests.md)、[concepts/tasks-extension.md](tasks-extension.md)、[concepts/skills-extension.md](skills-extension.md)、[concepts/oauth.md](oauth.md)、[transports/streamable-http.md](../transports/streamable-http.md)。
