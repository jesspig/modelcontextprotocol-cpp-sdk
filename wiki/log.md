# 更新摘要

- 2026-12-29 — DPoP 动态注册绑定 `dpop_jkt`（分支 `dpop-jkt-dynamic-registration`）：新增 `OAuthClientProvider::DPoPKeyThumbprint()` 与 `RegisterWithPolicy` 末位可选 `dpop_jkt`，`enable_dpop` 时 DCR 注册体发送 RFC 9449 指纹，默认零行为变化；新增 2 例守护、定向 2/2，同步中英 auth 参考页与 dpop/oauth wiki。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — SEP-1577 采样工具消息平衡校验（分支 `sampling-tool-message-balance`）：新增 `ValidateSamplingToolMessageBalance` 并接入客户端采样处理器与 MRTR 请求构造，仅含工具内容块时校验 assistant/user 工具调用与结果平衡，违规抛 `InvalidParams`；新增 2 例守护、定向 9/9，同步中英类型参考页与 [/concepts/tier1-parity.md](/concepts/tier1-parity.md)。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — SEP-1577 采样工具内容块与内容数组（分支 `sampling-tool-content-blocks`）：按 2026-07-28 schema 补 `ToolUseContent`/`ToolResultContent` 与 `ContentVariant` 追加扩展，`SamplingMessage`/`CreateMessageResult` 补 `contents` 数组与 MRTR 应答支持，A 类单块线格式不变；新增 2 例守护、定向 7/7，同步中英类型参考页与 [/concepts/tier1-parity.md](/concepts/tier1-parity.md)。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — SEP-1577 采样工具参数与 `sampling.tools` 能力门（分支 `sampling-with-tools-params`）：`CreateMessageRequestParams` 补 `tools`/`toolChoice`/`includeContext`，`SamplingCapability` 补 `tools`，客户端与服务端 MRTR 双路径按 `sampling.tools` 返回 `-32021`，A 类默认零行为变化；新增 5 例守护、定向 5/5，同步中英类型参考页与 [/concepts/tier1-parity.md](/concepts/tier1-parity.md)。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-29 — 文档口径对齐当前最新实现（分支 `feature/docs-align-latest-implementation`）：中英 README 与快速上手页刷新为 31 个测试目标 / 1345 个 ctest 用例；referee pin 对齐 `@modelcontextprotocol/conformance@0.2.0`；中英 0.3.13 发布说明补全四腿实测与七席 2026-12-28 官方版本锁；[/concepts/tier1-parity.md](/concepts/tier1-parity.md) 更新为七席当前基线与剩余缺口，历史快照转入 changelog 对照。仅改文档，未改源码、测试与基线。详见 [/changelog/2026-12-29-log.md](/changelog/2026-12-29-log.md)。

- 2026-12-28 — 官方 2026-12-28 基线全量对齐（分支 `feature/official-baseline-alignment`，版本仍为 `0.3.13`）：T-01..T-28 完成双 era 门控、Events/中间件/扩展注册表/Tasks/Skills/Apps/OAuth 全链路接线与 conformance v0.2.0 场景 fixture，新增 CI Unity OFF 与扩展腿零基线门禁，刷新测试口径为 1345 ctest（静态 1367 / 6731 断言）；全量 ctest 三配置全绿、compat smoke 通过，无新增破坏与弃用、未打 tag/push/发布。仅本地验证，远端 CI 未运行。详见 [/changelog/2026-12-28-log.md](/changelog/2026-12-28-log.md)。

- 2026-11-26 — 0.3.13 发版文档收口（分支 `release/0.3.13`）：代码版本号此前已是 `0.3.13`，本轮将文档统一为发布口径——中英迁移页改为「发布说明 / released」并删除候选与「未打 tag、不宣称已发布」文案；安装页 `GIT_TAG` 改为 `0.3.13`，README、导航、协议版本、弃用登记与参考页链接同步；wiki 三页概念页去「候选」并刷新 timestamp。未改源码、未打 tag、未 push、未触发 CI；tag 创建推送前照抄 `GIT_TAG 0.3.13` 会 fetch 失败。详见 [/changelog/2026-11-26-log.md](/changelog/2026-11-26-log.md)。
