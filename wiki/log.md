# 更新摘要

- 2026-12-29 — 修复内置 P-256 倍点校验并完成 OpenSSL 4.1.1 本地验收（分支 `p256-doubling-key-validation`）：安装 OpenSSL 4.1.1 后暴露 `DPoP generated key failed validation`，定位 `P256.hpp` `DoublePoint` 的 `M` 系数多乘 2（既有 `d=1` 固定测试密钥未覆盖非零倍点）；修正并新增 8 组随机密钥守护；OpenSSL 启用下全量 ctest 1360/1360、server modern 197/0、client modern 469/0（9 项 ES256/DPoP 全绿），同步刷新全仓计数与 wiki。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — 文档口径刷新与 conformance 误判纠正（分支 `docs-refresh-verified-counts`）：刷新当前口径为 31 目标 / 1356 ctest（静态 1378 / 6842 断言），同步中英 README/快速上手/安装页、[/tests.md](/tests.md) 目标清单表、[/index.md](/index.md)、[/concepts/tier1-parity.md](/concepts/tier1-parity.md) 与 `AGENTS.md`；记录 `TMP`/`TEMP` 重定向后 server modern 197/0（tasks 扩展全绿）与 client modern 451/9；澄清 `tasks/create` 非官方线协议方法、服务端采样工具循环属应用层职责。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — DPoP 动态注册绑定 `dpop_jkt`（分支 `dpop-jkt-dynamic-registration`）：新增 `OAuthClientProvider::DPoPKeyThumbprint()` 与 `RegisterWithPolicy` 末位可选 `dpop_jkt`，`enable_dpop` 时 DCR 注册体发送 RFC 9449 指纹，默认零行为变化；新增 2 例守护、定向 2/2，同步中英 auth 参考页与 dpop/oauth wiki。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — SEP-1577 采样工具消息平衡校验（分支 `sampling-tool-message-balance`）：新增 `ValidateSamplingToolMessageBalance` 并接入客户端采样处理器与 MRTR 请求构造，仅含工具内容块时校验 assistant/user 工具调用与结果平衡，违规抛 `InvalidParams`；新增 2 例守护、定向 9/9，同步中英类型参考页与 [/concepts/tier1-parity.md](/concepts/tier1-parity.md)。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — SEP-1577 采样工具内容块与内容数组（分支 `sampling-tool-content-blocks`）：按 2026-07-28 schema 补 `ToolUseContent`/`ToolResultContent` 与 `ContentVariant` 追加扩展，`SamplingMessage`/`CreateMessageResult` 补 `contents` 数组与 MRTR 应答支持，A 类单块线格式不变；新增 2 例守护、定向 7/7，同步中英类型参考页与 [/concepts/tier1-parity.md](/concepts/tier1-parity.md)。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — SEP-1577 采样工具参数与 `sampling.tools` 能力门（分支 `sampling-with-tools-params`）：`CreateMessageRequestParams` 补 `tools`/`toolChoice`/`includeContext`，`SamplingCapability` 补 `tools`，客户端与服务端 MRTR 双路径按 `sampling.tools` 返回 `-32021`，A 类默认零行为变化；新增 5 例守护、定向 5/5，同步中英类型参考页与 [/concepts/tier1-parity.md](/concepts/tier1-parity.md)。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — 文档口径对齐当前最新实现（分支 `feature/docs-align-latest-implementation`）：中英 README 与快速上手页刷新为 31 个测试目标 / 1345 个 ctest 用例；referee pin 对齐 `@modelcontextprotocol/conformance@0.2.0`；中英 0.3.13 发布说明补全四腿实测与七席 2026-12-28 官方版本锁；[/concepts/tier1-parity.md](/concepts/tier1-parity.md) 更新为七席当前基线与剩余缺口，历史快照转入 changelog 对照。仅改文档，未改源码、测试与基线。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。
