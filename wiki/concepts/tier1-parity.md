---
type: Concept
title: Tier1 技术对标声明（2026-07-28）
description: 与 Tier 1 七实现（TS v2.6.0/v1.32.3、Python v2.4.1、C# v2.5.0、Go v1.9.1、Rust rmcp-v3.17.0、Ruby v1.15.0、Swift v1.0.0；spec 2026-07-28；基线数据截止 2026-12-28）的逐项技术对等状态；含 2026 协议修复批次与 sampling legacy partial 判定；仅技术对标，无官方 Tier 申报意向；自研 WebSocket client 为非标超集。
tags: [tier1, parity, 2026-07-28, conformance, 对标, swift, baseline-2026-12-28]
timestamp: 2026-12-29T15:16:00+08:00
resource: tests/conformance/baseline-2026-07-28.yaml
---

# Tier1 技术对标声明（2026-07-28）

本页记录以 `2026-12-28` 官方一手基线为准的**技术对等状态**（承接 `feature/tier1-parity-2026-07-28` 的 `fb559d5/ba1f8c2/53fbce0/40134f4/e3fa585/8ad053e/2f2fc8d/a581292/b7a613e/8d589ae` 与后续 `feature/official-baseline-alignment` 的 T-01..T-30）。比较基准（官方事实基线，数据截止 2026-12-28）：TypeScript v2.6.0（`v1` 维护线 1.32.3）、Python v2.4.1、C# v2.5.0、Go v1.9.1、Rust rmcp-v3.17.0、Ruby v1.15.0、Swift v1.0.0（2026-12-16 晋升 Tier 1），Tier 1 共七席，均以 spec `2026-07-28` 为准；下一版 spec `2027-03-30`（SEP-3398，每年两次发布，2026-11-11 公告）尚未发布，不在本页对标口径内。2026-11-18 阶段的六席历史基线快照见 [/changelog/2026-11-19-log.md](../changelog/2026-11-19-log.md)。

**仅技术对标、无官方 Tier 申报意向**：本页不构成向 MCP 官方申请 Tier 分级的申报材料，不承诺与任一 Tier1 实现逐行行为一致；差异处以本 SDK 源码与知识库为准。

## SDK 版本基线（2026-12-28 一手核实）

| 项目 | 版本 | 基线日期 | 来源 |
|------|------|----------|------|
| 当前 spec | `2026-07-28`（Stable，45 项 Final SEP） | 2026-12-28 核实 | [官方 spec](https://modelcontextprotocol.io/specification/2026-07-28) |
| 下一版 spec | `2027-03-30`（SEP-3398，半年节奏；软冻结 2027-01-15） | 2026-11-11 公告 | SEP-3398 官方公告；尚未发布 |
| Conformance 驱动包 | `@modelcontextprotocol/conformance@0.2.0` | 2026-12-17 / 2026-12-28 升级 | [npm registry](https://registry.npmjs.org/@modelcontextprotocol/conformance/latest) |
| Tier 1 SDK 名单 | TypeScript、Python、C#、Go、Rust、Ruby、Swift | 2026-12-16（Swift 晋升） | [Swift 进入 Tier 1 官方博客](https://blog.modelcontextprotocol.io/posts/swift-sdk-tier-1/) |
| TypeScript SDK | `v2.6.0`（`@modelcontextprotocol/core\|server\|client`）；`v1` 维护线 `1.32.3` | 2026-12-17 | [GitHub releases](https://github.com/modelcontextprotocol/typescript-sdk/releases) |
| Python SDK | `v2.4.1` | 2026-12-21 | [GitHub releases](https://github.com/modelcontextprotocol/python-sdk/releases) |
| C# SDK | `v2.5.0`（主目标 net11.0） | 2026-12-18 | [v2.5.0 release](https://github.com/modelcontextprotocol/csharp-sdk/releases/tag/v2.5.0) |
| Go SDK | `v1.9.1` | 2026-12-07 | [GitHub releases](https://github.com/modelcontextprotocol/go-sdk/releases) |
| Rust SDK | `rmcp-v3.17.0` | 2026-12-22 | [crates.io rmcp](https://crates.io/crates/rmcp/3.17.0) |
| Ruby SDK | `v1.15.0` | 2026-12-25 | [GitHub releases](https://github.com/modelcontextprotocol/ruby-sdk/releases) |
| Swift SDK | `1.0.0` | 2026-12-16 | [1.0.0 release](https://github.com/modelcontextprotocol/swift-sdk/releases/tag/1.0.0) |

上表为当前对标基线，七席精确版本锁与双向互操作结果见 [/concepts/cross-sdk-interop.md](cross-sdk-interop.md)；2026-11-18 阶段历史快照保留在 [/changelog/2026-11-19-log.md](../changelog/2026-11-19-log.md)。

## 对标总览

| 领域 | 对标结论 | 依据 |
|------|----------|------|
| 现代准入与协商（`server/discover` → `initialize` 回退、双 era 门控） | 对等 | [version-negotiation](/concepts/version-negotiation.md)；`fb559d5` 收敛现代准入 |
| MRTR（InputRequired 循环、`request_state`、`inputResponses`） | 对等 | [mrtr](/concepts/mrtr.md)；`fb559d5` 回填；conformance `sep-2322-client-request-state` 5/5 |
| JSON Schema 2020-12（含 `$ref`、schema 保持） | 对等 | `e3fa585` 补齐关键字；`json-schema-ref-no-deref` 1/1、`schema-preservation` 9/9 |
| 来源校验与资源护栏 | 对等 | `40134f4` |
| 传输（stateless 单连接、持开 listen 流、变更推送、订阅广播寻址） | 对等 | [streamable-http](/transports/streamable-http.md)；`53fbce0` + `8d589ae` |
| OAuth 客户端鉴权表面（CIMD 加固、audience 硬化） | 对等 | [oauth](/concepts/oauth.md)；`ba1f8c2` + `8ad053e` |
| Apps 扩展与 Server Card | Apps 对等；Server Card 服务端生成/客户端发现均已覆盖 | `2f2fc8d` + T-16；服务端 `McpServer::GetServerCard()` 与 `/server-card`（另含 `<endpoint>/server-card`）保留，客户端 `FetchServerCard`/`ParseServerCard` 提供发现、解析、条件请求与强 ETag 校验，开关见 [experimental-flags](/concepts/experimental-flags.md) |
| 单连接语义与 trace 配对可观测 | 对等 | `a581292`；[span-hooks](/concepts/span-hooks.md) |
| 服务端现代任务用例形态 | 对等 | `b7a613e`（逐请求声明） |
| `http-custom-headers` 18/18 | 对等（modern 基线已删，legacy 条目保留待复跑） | `baseline-2026-07-28.yaml` 删除 10 行注释 + 条目；CI Linux 报 stale 即为变绿证据 |

## 2026 协议修复批次（T-01..T-13）

本轮 `feature/mcp-2026-protocol-fixes` 修复双 era 行为，逐项落点如下（依据为源码与守护测试；conformance 实测留给 T-15/T-17，本页不预填结果）：

| 领域 | 状态 | 落点 |
|------|------|------|
| 缓存提示默认与校验 | 对等 | modern 未配置时返回 `ttlMs=0`、`cacheScope="private"`；显式提示必须同时含两字段且取值合法（`0<=ttlMs<=86400000`、scope 为 public/private），否则 `InvalidParams`；客户端 ETag 存表按授权上下文分区并随通知失效，HTTP 私有 ETag 绑定 principal；legacy 线格式不变（`74c143b`） |
| logging 门控 | 对等 | modern 请求无 `logLevel` 时 `RequestContext::Log` 与两参 `SendLoggingMessage` 静默；HTTP 无响应流时丢弃日志通知，stdio/InMemory 保持点对点（`e1c41df`） |
| serverInfo 回填 | 对等 | modern 结果 `_meta["io.modelcontextprotocol/serverInfo"]` 由会话层逐结果注入，保留调用方已有值；discover/initialize 统一走 `ResolveServerInfo`；legacy 不变（`eab0e18`） |
| roots 变更通知门控 | 对等 | `notifications/roots/list_changed` 移入 2025-only 集合；modern 客户端发送抛 `ProtocolViolation`，legacy（>= 2025-06-18）保持可发（`6eea5c6`） |
| completion 上下文 | 对等 | `CompleteRequestParams::context_arguments` 映射 `context.arguments`，序列化仅在非空时写入，反序列化校验对象与字符串值（`e026c08`） |
| ResourceLink | 对等 | 补齐 `name`（必填）、`description`、`mimeType`、`size`（非负）、`icons`；序列化/反序列化校验 name/uri 非空与 size 非负（`35f7efc`） |
| 客户端能力声明 | 对等 | `ClientOptions` 新增 `elicitation_handler`/`url_elicitation_handler`/`sampling_handler`/`roots_handler`，创建时安装；`DeriveClientCapabilities` 在协商前自动补声明 elicitation form/url、sampling、roots.listChanged，显式 `capabilities` 优先（`644efee`） |
| MRTR 默认自动 | 对等 | `input_required_config` 默认构造（`auto_fulfill=true`、10 轮）；显式 `std::nullopt` 或缺少对应 handler 时返回未履行的 `input_required` 结果（`9ac4df2`） |
| URL elicitation 三态 | 对等 | `UrlElicitationHandler` 返回 `ElicitResult`，action 限定 accept/decline/cancel，非法值抛 `HandlerError`；未配置 handler 默认 decline；legacy 保留 complete 通知，modern 走 MRTR（`0e30e48`） |
| 订阅推送 | 对等 | 运行期注册工具/资源/模板/提示词时向匹配订阅推送 list_changed；握手未完成不推送，未订阅静默，手动推送保留（`18c659b`） |
| 客户端控制面 | 对等 | 新增 `SendRequest`（缺省注入 client meta）、`SendNotification`、`CancelRequest`（`notifications/cancelled`）、`SetLoggingLevel`（仅 legacy，modern 抛 `ProtocolViolation`）（`1b582d9`） |
| tools/list 顺序 | 对等 | 工具容器改为按名称有序的 `std::map`，普通列表与渐进分页输出一致顺序（`1c75c67`） |
| private 缓存授权分区 | 对等 | private 键附授权上下文；`cache_auth_context` 变化与 `Close` 清空 private；public 跨上下文共享；`Invalidate` 跨上下文删同键（`16cfa93`） |
| sampling | legacy partial | `SamplingHandler` 仍可用但已废弃（SEP-2577）；SEP-1577 已补 `tools`/`toolChoice`/`includeContext` 参数与 `sampling.tools` 能力门（A 类，缺省等价旧行为），MRTR 双路径对缺失能力返回 `-32021`；内容数组与 `ToolUseContent`/`ToolResultContent` 已补齐（A 类，单块线格式不变），消息平衡校验已落地（仅含工具内容块时校验，A 类），线协议三单元（参数/能力门、工具内容块与内容数组、消息平衡校验）已补齐；服务端按工具结果再次采样构成应用层工具循环，SDK 提供类型、校验与能力门原语，不代应用执行循环 |

## conformance modern 两腿复验（2026-12-29，TMP/TEMP 重定向至构建内目录，OpenSSL 4.1.1 启用）

- server modern 2026-07-28：**197 passed / 0 failed**（含 10 个 tasks 扩展场景全绿与 `json-schema-2020-12` 8/0；此前 22~26 项 tasks 失败均为系统 Temp 目录拒绝 clang-cl 独占临时文件写入所致，非源码缺陷，详见 [/tests.md](/tests.md)）
- client modern 2026-07-28：修复内置 P-256 倍点校验缺陷后 **469 passed / 0 failed / 0 warnings**（含 `auth/client-credentials-jwt` 7/0、`auth/dpop` 13/0、`auth/dpop-nonce` 15/0），三份 per-leg 基线保持 0 条目
- legacy 两腿本轮未复跑，历史实测见下节

## conformance 四 leg（2026-10-29 复跑实测）

- server legacy：67 passed / 0 failed
- server modern：197 passed / 0 failed / 0 warnings；`server-stateless` 场景 30/0/0 warnings（listen 成功响应不再追加空 result、客户端以 acknowledged 完成订阅），modern leg 基线条目已清空
- client legacy：233 passed / 0 failed
- client modern：450 passed / 9 failed；9 项均为本地构建无 OpenSSL 的 DPoP/ES256 环境限制（`auth/client-credentials-jwt`、`auth/dpop`、`auth/dpop-nonce`），CI runner 具备 OpenSSL 时预期通过，不新增基线
- 专项：`request_state` 5/5、`$ref` 1/1、`schema-preservation` 9/9

## T-21 复跑（2026-11-25，WT-RELEASE / `6c947db`，含续轮 client 修复）

该轮（T-21，2026-11-25）referee 固定 `@modelcontextprotocol/conformance@0.2.0-alpha.12`、Node 22.23.3（当前已升级为 `0.2.0` 稳定版）；本机为 WSL2，curl/环境变量/WSL 路径/CRLF 适配仅在 gitignore 的 `.tmp` 临时包装器中完成，仓库脚本/工作流与三份基线文件未改（新增条目 0）：

| 腿 | passed / failed（最终） | 退出码 | 判定 |
|----|-------------------------|--------|------|
| server legacy 2025-11-25 | 73 / 0 | 0 | core 全绿 |
| server modern 2026-07-28 | 169 / 26 | 0 | 26 项均属 tasks 扩展 for visibility，referee 判 expected |
| client legacy 2025-11-25 | **234 / 0** | **0** | core 全绿（修复前 136/16） |
| client modern 2026-07-28 | **451 / 9** | **0** | 9 项均为无 OpenSSL 环境限制，referee 判 expected（修复前 309/32） |

与上节（2026-10-29）相比，server 两腿核心结论不变；client 两腿曾因 **T-05 SSRF 防护后 conformance client fixture 未按 `DiscoverWithPolicy` 的 PRM-first 语义适配** 退化为 136/16、309/32，续轮逐层归因并修复：fixture 侧显式授权 AS origin + WSL localhost 双栈 resolver（`dns_resolver` 注入点消除 `peer_address_mismatch`）+ 授权回调透传 `iss`；产品侧 `DiscoverWithPolicy` 的 legacy fallback 补 OIDC `/.well-known/openid-configuration` 回退候选（修复 `auth/metadata-var1`，A 类、默认行为不变、迁移说明见 `client-fix.md`）。逐轮数字与诊断见 `.handoff/evidence/T-21/client-fix.md`。9 项 modern 失败与本机 OpenSSL 未探到一致，属环境阻断，等待受支持 runner 复跑，不写基线。产品代码改动后全量 `ctest --preset debug` 1243/1243（343.36s，退出码 0）。

本轮 `tasks-*` 10 个扩展场景仍有 26 项失败（referee 判 expected，不计 core MUST）；`--suite all --force` 额外披露 pending `server-sse-polling` 0/0（fixture 未覆盖，不写基线）。schema 侧：ext-tasks v2 固定快照 22/22 正反例通过；官方 JSON Schema Test Suite `e2a68a15...` 405 组 / 1300 例 / 142 跳过 / 2 失败（设计性 fail-closed，与上节 T-09 终态一致）。结论：**核心官方 MUST 场景四腿均无失败（除 9 项 OpenSSL 环境限制），ST-05 发布门达成**；未把失败重新标为不支持、未扩大基线。

该轮（T-21）测试计数为静态 **1032** 用例 / **4887** 断言、18 目标（Windows `ctest -N` 注册 1021），仅作历史对照；当前测试基线为静态 **1379** 用例 / **6843** 断言、**31** 个 gtest 目标（Windows `ctest -N` 注册 **1360**，差 19 为条件编译与环境门用例），逐目标分布见 [/tests.md](/tests.md)。conformance 结果为 T-21 四 leg 实测；当前三份 per-leg 基线（`baseline.yaml` / `baseline-2025-11-25.yaml` / `baseline-2026-07-28.yaml`）均为 0 条目，详见 [/tests.md](/tests.md)。

## A-T2 auth 进展（fixture 真实流联调）

`examples/conformance/client/main.cpp`（+1143 行，分支 `feature/gap-and-ci-green` 的 `63c6c15/333130c`）为 client 夹具接上真实 OAuth 流：PRM-first 发现（`/.well-known/oauth-protected-resource` → `authorization_servers[0]` → RFC 8414 元数据）、CIMD 客户端标识（`http(s)://` `client_id` 拉元数据文档）与 DCR 回退（仅未配置 `client_id` 时注册）、授权码交换（`AuthCodeTokenFields` + `ManualToken`）、授权响应 `iss` 校验（缺 `iss`/错 issuer 拒绝）、`token-exchange`/`id-jag` 变体路径。`dpop`/`dpop-nonce` 场景明确标 untestable（逐请求 DPoP proof 需传输层支持，见下生产缺口记账）。

证据为 referee `stale`：转绿条目从两 per-leg 基线删除后复跑不再报缺条目（`baseline-2026-07-28.yaml` 删 21、`baseline-2025-11-25.yaml` 删 10；`84f931f/333130c`）。

## B2 证伪与 B3 收口（server-stateless 已转绿删除，server-sse-multiple-streams 亦于 2026-10-31 转绿删除）

B2（fixture 侧按 listen 拓扑分流以消 `server-stateless`/`server-sse-multiple-streams` 基线）已证伪：listen 拓扑由 referee 控制，fixture 侧无法决定分流。B3 收口结果（2026-10-29 复跑）：`server-stateless` 以 30/0/0 warnings 转绿并删除（modern leg 基线清空）；`server-sse-multiple-streams` 当时仍因 legacy suite 内 skip 以 WARNING 记账，保留于 `baseline-2025-11-25.yaml` 保绿，零代码改动。2026-10-31 更新：stateful HTTP 按会话 SSE 多流路由落地后，该场景在 legacy 实测 2/2 通过，条目转为 stale（referee 以 exit 1 强制删条目），已从 `baseline-2025-11-25.yaml` 删除；`baseline.yaml` 仅作未知版本回退，条目保留作历史记录。

## CI 红根因与修复（三项）

1. DPoP 虚构 API（一行，已修，ubuntu proof 待 CI）：`src/ext/DPoP.cpp` 的 `ECDSA_SIG_get0_sig` 为虚构 API，改为 `ECDSA_SIG_get0`（`48134d8`）
2. inline 链接（已修，release + WERROR 本地证毕）：`src/http/StreamableHttpClientTransport.cpp` 的 `ReconnectDelayForAttempt` 去 `inline`（`48134d8`）
3. 深嵌套栈溢出（解析器改显式栈，已修）：`src/core/JsonParser.cpp` 递归下降（`ParseObject`/`ParseArray` 经 `depth_` 计数）改显式栈迭代（`ParseContainer` + `Frame` 栈，`kMaxDepth` 改按栈深判定）（`ac1d4a3`）；macOS Bus error 为我方 T6/T7 引入、现已修，windows SEGFAULT 早有、本次一并修好

CI 另改 per-leg 基线映射：`.github/workflows/conformance.yml` 的 server/client 双 job 按 `CONFORMANCE_SPEC_VERSION` 选择基线（2026-07-28 → `baseline-2026-07-28.yaml`、2025-11-25 → `baseline-2025-11-25.yaml`，未知回退 `baseline.yaml`）（`b1d529f`）；fallback 对齐同提交。

## 生产缺口记账（2026-10-13 逐条改判，未静默丢弃）

1. ~~token 响应无 `iss` 致 provider 流拿不到可用 token~~（**已修**）：原 `ValidateTokenIssuer` 要求 token 响应必须带 `iss`，而 MCP 规范与 RFC 9207 §2.4 只对**授权响应**的 `iss` 施加义务（后者明示「clients MAY accept 不带 iss，由本地策略决定」），属规范误引导致的过度收紧。改为「存在即校验」后，modern leg 假绿（fixture 退出码 1 但 referee 判绿）由 18 处降至 4 处，余 4 处为 `iss-*` 场景 fixture 主动拒绝错误 `iss` 的被测语义（referee 判绿）；`metadata-var1/2/3`、`authorization-server-migration` 四条随之转绿删除（referee stale 证据）
2. ~~`ExchangeCodeForToken` 忽略 auth method/secret~~（**已修**）：`ApplyClientAuthentication` 覆盖 client_credentials、授权码交换、refresh_token 三个令牌请求
3. ~~`Discover` 无 PRM 路径插入与 openid 回退~~（**已修**）：夹具侧补齐候选 URL 链（根路径优先 + openid 配置回退 + path-based 前置），provider 侧走 `OAuthMetadata::Discover`
4. 无传输层 DPoP proof：**发送侧已补**（`apply_per_request_headers` / `observe_response_challenge` 两个注入点 + `ApplyDPoPProofHeader` / `ObserveDPoPNonce`，夹具 `DriveDPoPScenario` 已接线真实授权流）；`dpop`/`dpop-nonce` 已转绿删除——WSL Linux + OpenSSL 3.5.5 实测 `sep-1932-client-*` 五项全 SUCCESS（0 FAILURE / 0 WARNING）；服务端校验链与开关已具备，见 [dpop](/concepts/dpop.md)；本地无 OpenSSL 构建的 modern leg 仍报 9 failed（`client-credentials-jwt`/`dpop`/`dpop-nonce`），属同一环境限制，不新增基线
5. 私钥 jwt（**已实现且已转绿**）：`client-credentials-jwt` 已转绿删除——WSL Linux + OpenSSL 实测 `client-credentials-jwt-verified` SUCCESS（35 checks / 0 FAILURE）。期间修正一处真实缺陷——`CreateClientAssertion` 的 `aud` 原取 metadata `token_endpoint`，而 RFC 7523 §3 第 3 条规定 `aud` 的确切字符串由 AS 与颁发方带外约定（token endpoint 仅为 MAY），官方 referee 以 issuer identifier 为约定值，已改为优先 `issuer`；`wif-jwt-bearer` 于 2026-10-29 实测 passed 后删除
6. StepUp 无 403 链路：`scope-step-up` 两 leg 均已转绿（modern 24 passed、legacy 20 passed），403 →提权链路可用

## 非标超集声明

自研 WebSocket client（[websocket](/transports/websocket.md)）为**非标超集定位**：RFC 6455 自研实现 + 客户端传输封装，spec 未要求 WebSocket 传输；保留为本 SDK 扩展能力，不计入 Tier1 对等口径，行为以本仓库源码为准。

## 遗留记账（未静默丢弃）

1. auth 基线现状（2026-10-29 复跑收口）：modern 0 条、legacy 仅留 `http-custom-headers`（本 leg 未运行，保留待复跑）；`client-credentials-basic`/`enterprise-managed-authorization`/`wif-jwt-bearer` 实测 passed 后已删除；两 leg 的 `did_not_complete` 假绿已清零（modern 4 处 `iss-*` 为主动拒绝的被测语义，referee 判绿）。client modern 450/9 的 9 项失败均为本地无 OpenSSL 的 DPoP/ES256 环境限制，不新增基线。完整逐条归因见 [baseline-2026-07-28.yaml](../../tests/conformance/baseline-2026-07-28.yaml) 与 [baseline.yaml](../../tests/conformance/baseline.yaml) 的头部注释
2. ~~`maxToolInputElements` 未实现~~（已实现：`ServerOptions::max_tool_input_elements` 门在 `tools/call` 入参侧计数，超限回 `is_error` 工具结果而非协议错误——`ToolInputElementCount(ctx.Params().arguments) > *options_.max_tool_input_elements`，[McpServer.cpp](../../src/server/McpServer.cpp)；`optional` 未设即不限，上限语义见 [experimental-flags](/concepts/experimental-flags.md) 与 `README.md` 「Default upper limits」条）
3. ~~`ttlMs`/`cacheScope` 客户端消费未验证~~（已实现且有用例：客户端 `McpClient::CacheIfHinted`（[McpClient.cpp](../../src/client/McpClient.cpp)）兼容两种线格式——2026 时代结果顶层 `ttlMs`/`cacheScope` 与 2025 时代嵌套 `cacheHint`，`ttlMs > 0` 才入缓存，`cacheScope` 仅 `"private"` 落 Private 分区、其余按 Public，结果类型另落 `ttl_ms`/`cache_scope` 字段；守护用例见 [response-cache](/concepts/response-cache.md) 与 `tests/unit/McpClientTests.cpp` 的分页/skills/TTL 到期用例）
4. ~~`enable_listen_stream` 默认 true~~（本分支 `1668e2e` 已改：字段为 `optional<bool>`，未设置时取 `!stateless`——stateful 默认开、stateless 默认关，显式置 `true` 仍可强制开，`ShouldListenStream` 判定见 [StreamableHttpClientTransport.cpp](../../src/http/StreamableHttpClientTransport.cpp)，`StatelessClientSkipsListenStreamByDefault` / `StatelessClientForcedListenStreamSendsGet` 两用例锁定；口径见 [streamable-http](/transports/streamable-http.md)）
5. ~~`StepUpAuthorization` 空元数据解引用~~（已解除：无元数据路径失败关闭、`OAuthTest.MissingMetadataFailsWithoutCrash` 守护；另无 403 链路，见上生产缺口记账）
6. ~~`GetAccessToken` 持锁同步刷新~~（**已修**）：网络 I/O 已移出 `refresh_mutex_`（`1668e2e` single-flight 合并）；同线程重入死锁亦已消除——新增 `refresh_owner_` 记录持有刷新标志的线程，`token_update_handler` 回调内同线程再调 `GetAccessToken` 时直接返回而不进条件变量等待（原会等自己永久阻塞）。守护用例 `TokenUpdateHandlerReentrantGetAccessTokenDoesNotDeadlock`（超时护栏）与 `ConcurrentWaiterSurvivesRefreshOwnerReentry`（跨线程等待不回归）见 [oauth](/concepts/oauth.md)
7. `MakeModernTaskEnv` 死通知已删、握手守护断言保留：2026 时代服务端丢弃未初始化会话的 `notifications/initialized`，该死通知已从 helper 删除（`tests/unit/McpServerTests.cpp`），现代任务用例改走 `MakeBareModernTaskEnv` 已验证的直连路径——任务门控请求逐请求 `_meta` 声明（`b7a613e` 先例）；helper 仍保留 C-T1 的握手守护断言（initialize 回 `MethodNotFound` 即判失败），引用该 helper 的 12 处用例形态不变
8. `unevaluatedProperties`/`unevaluatedItems`：按 spec §7.3 注解收集 opt-out 归入忽略注解类，无近似路径——`374a591` 删除 `JsonSchemaValidator.hpp` 内两处近似求值实现，改由三条忽略行为守护测试锁定（`tests/unit/McpTypesTests.cpp`）
9. ~~README 的 PKCE/DCR 表述待统一~~（本分支已解决：`README.md`/`README_zh.md` 统一为 `PKCE/CIMD（DCR 回退）`，`ad8075a` 前序 + 本分支 `README` 口径；`jwt-bearer` 不支持声明同步更新）
10. ~~`auth/scope-retry-limit` 在 legacy leg 挂 30s 超时~~（**已修**）：根因是 SSE 拆除路径——服务端不支持 `GET /mcp` 时返404，而 `ListenStateForStatusCode` 仅对 405 判 `Unsupported`，404 落 `Connecting` 触发 5 次退避重连，耗尽 referee 的 30s 预算（检查已跑完但进程退不出）。改判为 4xx 视为不支持监听流并静默放弃（对齐既有 405 语义，200 但 content-type 非 SSE 同样判 `Unsupported`；保留 408/429 与 2xx 非 200 为可重连）。属设计契约变更：既有断言 `ListenStateForStatusCode(404) == Connecting` 已同步翻转，并扩充 401/403/400/204/408/429 覆盖。修复后 legacy leg `scope-step-up` 20 passed 且进程正常退出
11. ~~`scope-retry-limit` fixture 永久挂起~~（**已修**）：现象是 referee modern leg 偶发卡 6 分钟需强杀。诊断路径：`/proc/<pid>/task/*/wchan` 显示 4 线程 futex + 1 线程 nanosleep（均为健康等待），主线程等 future；把 fixture stderr 重定向到按 PID 命名的文件绕过 referee socket 缓冲后，读到卡住进程真实日志——`CheckTimeouts` 持续运行但 `pending` 恒为 1 且**永不超时**，`OnResponse` 从未被调用。根因：`McpSessionHandler::max_total_timeout_` 默认 `0`（禁用，见 [McpSessionHandler.hpp](../../include/mcp/protocol/McpSessionHandler.hpp)），`absolute_deadlines_` 仅在非 0 时登记；而 per-request deadline 会被 progress 通知不断延长（`ResetTimeoutByProgressToken`，该行为由 `McpClientTest.TotalTimeoutDisabledAllowsProgressExtension` 锁定）。服务端只发 progress 不发最终响应时 → 永久挂起。修复：fixture 的 `ConnectBearerClient` 与 `ConnectDPoPClient` 显式设 `max_total_timeout = 10s`（不超过 referee 30s 预算）。修复后 referee 正常收尾 EXIT=0，Close 链完整执行


## 2026-12-28 基线核对记录（T-01）



按官方一手来源复核，基线口径更新为：spec `2026-07-28`（Stable）；Final SEP 45 项与 Accepted SEP-3398；conformance `@modelcontextprotocol/conformance@0.2.0`；TypeScript v2.6.0 / v1.32.3；Python v2.4.1；Tier 1 七席（新增 Swift 1.0.0），100% conformance pass rate 且实现全部非实验特性（含 sampling/elicitation）。



C++ 0.3.13 现状以 2026-12-29 实测的 `cmake --preset debug`、`cmake --build --preset debug`、`ctest --preset debug --output-on-failure`（OpenSSL 4.1.1 启用下 **1360/1360**，`ctest -N` Total Tests: **1360**，静态 1379 / 6843 断言）为当前基准，替代上文 2026-11-18 历史版本快照；对齐前 45 项 Final SEP 逐条差异、兼容分类 A/B/C 与承接任务见 `.handoff/tasks/official-latest-alignment-20261228-194549/evidence/T-01/gap-matrix.md`。本页历史技术对等结论保留作对照；剩余缺口（服务端采样工具循环属应用层职责、TS v2 拆包与其余五席互操作 BLOCKED、授权服务器三场景无 AS fixture、Windows clang-cl 缺 libFuzzer 运行库；本机 OpenSSL 4.1.1 已启用且 client modern 469/0 全绿，TLS/DPoP/ES256 已本地验收）见 [/tests.md](/tests.md) 与 [cross-sdk-interop.md](cross-sdk-interop.md)，不据此宣称零缺口全量对齐。SEP-2663 任务创建为服务端决定的 `tools/call` 异步化，并不存在 `tasks/create` 线协议方法（referee `@modelcontextprotocol/conformance@0.2.0` 全包无该字符串），此前记为「未落地的 tasks/create 线协议方法」属误记，现已澄清。


## T-23 七席版本刷新与互操作矩阵（2026-12-28）

按 [spec/01-goal.md](../../.handoff/tasks/official-latest-alignment-20261228-194549/spec/01-goal.md) 官方一手基线，Tier 1 由六席扩为七席（新增 Swift 1.0.0，2026-12-16 晋升）；版本锁更新为 TypeScript v1 1.32.3 / v2 2.6.0（@modelcontextprotocol/node 2.1.3）、Python 2.4.1、C# 2.5.0、Go 1.9.1、Rust rmcp-v3.17.0、Ruby 1.15.0、Swift 1.0.0。REQUIRED 双向实测单元格经 `scripts/run-interop.sh all` 16/16 PASS（C++ ↔ TS v1 / Python 2.4.1 核心、Tasks 原始 JSON-RPC、OAuth、Streamable HTTP 与超时）；TS v2 拆包仅作版本锁安装，C# / Go / Rust / Ruby / Swift 因无对应 fixture（另 Ruby/Swift 缺本机工具链、C# v2.5.0 缺 .NET 11）标 BLOCKED 并写明确原因，不虚报 PASS。详见 [cross-sdk-interop.md](cross-sdk-interop.md) 与 `.handoff/tasks/official-latest-alignment-20261228-194549/evidence/T-23/`。

## 相关页面

- [/tests.md](/tests.md) — 用例数与 conformance 实测
- [/concepts/version-negotiation.md](/concepts/version-negotiation.md) — 协商双轨
- [/concepts/mrtr.md](/concepts/mrtr.md) — MRTR
- [/concepts/oauth.md](/concepts/oauth.md) — OAuth
- [/concepts/dpop.md](/concepts/dpop.md) — DPoP 验签链与逐请求 proof 缺口
- [/concepts/experimental-flags.md](/concepts/experimental-flags.md) — 实验开关
- [/transports/streamable-http.md](/transports/streamable-http.md) — 传输语义
- [/transports/websocket.md](/transports/websocket.md) — 非标超集
