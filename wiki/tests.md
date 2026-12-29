---
type: Test Suite
title: 测试体系
description: 31 个 gtest 测试可执行目标（其中 20 个纳入根目录 Werror 清单；含 unit + integration/conformance），1379 个静态测试用例（`TEST/TEST_F/TEST_P` 口径，googletest v1.18.0 子模块），Windows 本机 ctest 注册 1360（差 19：FileTokenCache 9 个 POSIX-only、PosixStdioEnvTest 4 个、SpawnTest 3 个 POSIX-only、TransportTests 2 个 POSIX stdio、TlsSocketTest 2 个 TLS-only、官方 Schema suite 1 个环境门、DPoPReplay 1 个 OpenSSL-only）；静态断言统计 6843；另有非 ctest 的 `mcp-compat-smoke` 兼容构建目标与五个 `mcp-fuzz-*` libFuzzer harness（`MCP_BUILD_FUZZ=ON`，不进默认 ctest）；保留 MCP_RUN_WITH_TIMEOUT 超时护栏（超时硬退出）与 CurrentTestName 辅助。
tags: [test, googletest, ctest, conformance, compat, fuzz, sanitizer]
timestamp: 2026-11-25T19:14:24+08:00
resource: tests/CMakeLists.txt
---

# 测试体系

全部测试经 `mcp_discover_tests()`（[cmake/McpDiscoverTests.cmake](../cmake/McpDiscoverTests.cmake)，对 CMake `gtest_discover_tests` 的薄封装，逐用例 `TIMEOUT 120`）逐用例注册进 ctest。用例数为**静态口径**：逐文件行首 `TEST(`/`TEST_F(`/`TEST_P(` 计数（`git grep -c -E '^[[:space:]]*(TEST|TEST_F|TEST_P)\('`，口径为 `tests/**/*.cpp`），现为 **1379**；断言数同为静态统计（`\b(EXPECT|ASSERT)_[A-Z0-9_]+` 宏 token 计数，口径 `tests/**/*.cpp`），现为 **6843**。837 → 905 增量来自审计修复批次（批次 1 data-codec/io-lifecycle/delivery 归并后注册 851；wire-era +14 → 865、server-core +15 → 880、auth-security +14 → 894；收口项 +6 → 注册 900，含新增 `ResponseCacheTests.cpp` 并入 `mcp-core-tests`），全量 `ctest --preset debug` **900/900 全绿**（Windows 本机）；其后 905 → 950（+45 用例、+347 断言）来自 2026 协议修复批次（T-01..T-13），`ctest -N` 注册同步 900 → 945，静态 950 与 Windows 注册 945 之差仍为 5 个条件编译用例（见下表注）；最终 T-15/T-17 传输修复再 +2 用例（950 → 952、`ctest -N` 注册 945 → 947，断言 4399 → 4419），listen 生命周期修复再 +2 用例（952 → 954、注册 947 → 949、断言 4419 → 4429，其中 `mcp-server-tests` 删 2 个 result 断言、`mcp-client-tests` +1 用例/+3 断言、`mcp-streamable-http-tests` +1 用例/+9 断言），条件编译差仍为 5。T-04 请求取消批次再 +8 用例（`mcp-wire-codec-tests` 中 `SessionHandlerTests` +4、`mcp-client-tests` +4）；T-05 请求会话上下文批次再 +8 用例（`mcp-server-tests` +3、`mcp-streamable-http-tests` 中 `SessionStoreTests` +5）；T-02 进程 API 批新增第 18 个目标 `mcp-process-tests`（14 用例 / 57 断言）；T-03 stdio 进程生命周期批再 +7 用例 / +24 断言（`mcp-transport-tests` 中 `TransportTest::Stdio*`：stderr 文件/回调、Pid、树终止、并发连接、POSIX shutdown timeout 与无僵尸回收；其中 2 个 POSIX-only）。CI/conformance 修复批再 +1 用例 / +10 断言（`mcp-server-tests` 的 `McpServerTest.LegacyElicitResolvesCapabilitiesForSingleStatefulSession`，覆盖单一 stateful 会话下 legacy elicitation 的能力与协商版本回退解析）。0.3.11 审查修复批（ST-01..ST-02 共 9 条分支）后，静态 **1030** 用例 / **4873** 断言、Windows 注册 **1019**，全量 `ctest --preset debug` **1019/1019 全绿**（261.88s）；新增覆盖回调异常守卫、取消不污染出站、会话键隔离、响应队列上限、HTTP 停止/超时/SSE 帧完整/头部预算/重复头、socket 两级关闭、TLS IP SAN、CLOEXEC、SSE CRLF 分帧与长流、任务 TTL 与终态守卫、机密客户端认证、错误码弃用映射、缓存提示按会话、listen 幂等与上限、类型与等值语义、事件存储常数时间追加、`[[nodiscard]]` 与断言。任务存储压缩修复批再 +2 用例 / +11 断言（`mcp-task-store-tests` 24 → 26 / 188 → 199：跨平台阈值压缩与 Windows 打开句柄注入），当前静态 **1032** 用例 / **4887** 断言、Windows 注册 **1021**；同批按实测校正 `mcp-wire-codec-tests` 断言行 443 → 446（历史统计漏记 3 条，非本轮新增）。0.3.12 对齐批再 +16 用例 / +74 断言：`mcp-oauth-tests` +5 / +19（legacy fallback 三路径、默认值、provider 透传）、`mcp-client-tests` +8 / +48（Skills 读取 6 例、订阅关闭取消与 Pin 赋值 2 例）、`mcp-core-tests` +3 / +7（`-32042` elicitation 解析）；当前静态 **1048** 用例 / **4961** 断言、Windows 注册 **1037**，全量 `ctest --preset debug` **1037/1037 全绿**（389.11s）。T-09 新增 `mcp-schema-tests` 目标（18 → 19）+5 用例、T-14 JSON-RPC 严格入口与出站管线 +13 用例、T-15 存储加固 +18 用例（中间损坏备份/原子重建、末行截断原子重写、cursor 一致/超前/落后/缺失/未落盘、trim 与 Clear 后重启、多进程并发、`uint64` 溢出、原子写五阶段失败注入）；截至 T-20 本轮实测静态 **1263** 用例 / **6051** 断言、Windows 注册 **1242**（`ctest --test-dir build/debug -N`），全量 `ctest --preset debug` **1242/1242**（1 个符号链接权限用例 Skipped、1 个官方 Schema suite 用例按设计需环境变量启用），详见 `.handoff/evidence/T-20/`。

T-20 全量回归收口（2026-11-25，WT-RELEASE / `b10afe0`）：按 `TEMP`/`TMP` 隔离到工作树 `.tmp` 实跑 `cmake --preset debug`、`cmake --build --preset debug`、`ctest --preset debug --output-on-failure`，退出码均为 0，注册 **1242/1242** 通过（316.83s），唯一 Skipped 为本机符号链接权限前置不满足的 `SkillSafetyTest.LocalPathRejectsAbsoluteTraversalAndSymlinkEscape`；`ctest -N` 注册数与静态 1263 宏之差 21 已逐项归因（见上表注）。对 7 个历史不稳定用例用既有 `mcp_bind_ports` 资源锁重复三轮均 7/7 通过，未延长超时；`FileTaskStoreTest.CreateTask` 单独复跑与其压缩/原子写守护用例一并复验通过。覆盖矩阵与命令退出码见 `.handoff/evidence/T-20/`。本轮未新增用例、未放宽断言、未改失败基线。

CI 恢复轮（2026-11-25，`feature/ci-regression-recovery`，基线 `f3b457c`）：修复 AtomicJsonFile 非 Windows 未使用 helper、SchemaValidation 的 GCC dangling-reference、第三方警告策略扩散、FileInput 根目录别名 canonical/raw 比较，以及 Streamable HTTP 把客户端响应 id 误当请求 id。Windows clang-cl 22.1.3 下 `cmake --preset debug`/build 与独立 `MCP_WERROR=ON` 构建均退出码 0；七个 CI 失败用例各重复 5 轮均通过，FileInput 另在目录 junction 环境重复 5 轮 6/6；全量 `ctest --preset debug --output-on-failure --timeout 120`（TEMP/TMP 隔离 `.tmp`）**1250/1250 通过**（327.83s，exit 0），唯一 Skipped 为既有 `SkillSafetyTest.LocalPathRejectsAbsoluteTraversalAndSymlinkEscape` 的本机符号链接权限前置。WSL2 clang++ 21.1.8 与 GCC 15.2.0 均以 `MCP_WERROR=ON` 构建退出码 0；macOS 未实跑，仍需 CI 复验。静态 1271 个用例 / 6091 个断言 token，注册数高于 1037 门槛；证据见 `.handoff/evidence/ci-regression-recovery/`。

T-21 官方 conformance 与 schema 验证（2026-11-25，WT-RELEASE / `6c947db`，含续轮 client 修复）：固定 referee `@modelcontextprotocol/conformance@0.2.0-alpha.12` 与 Node 22.23.3（npm 10.9.9），本机 WSL2 下 curl/环境变量/WSL 路径/CRLF 四类适配仅在 gitignore 的 `.tmp` 临时包装器中完成；仓库脚本、工作流与三份基线文件未改动（新增条目 0）。四腿 core 最终实测：server legacy **73/0**（exit 0）、server modern **169/26**（26 项 tasks 扩展 for visibility，referee 判 expected，exit 0）、client legacy **234/0**（exit 0）、client modern **451/9**（exit 0，9 项为 OpenSSL 环境限制，referee 判 expected）。client 两腿由修复前 136/16 与 309/32 转绿：根因是 T-05 后 conformance client fixture 未适配 `OAuthMetadata::DiscoverWithPolicy` 的 PRM-first 语义，且 SDK `DiscoverWithPolicy` 的 legacy fallback 丢失 OIDC discovery 回退（T-05 回归）；修复为 fixture 侧显式授权 AS origin + loopback resolver（`dns_resolver` 注入点）+ 授权回调透传 `iss`，产品侧最小补 `/.well-known/openid-configuration` 回退候选（A 类，默认行为不变，迁移说明见 `.handoff/evidence/T-21/client-fix.md`），零代码注释、未放宽断言、未改 skip。扩展套件显式跑 server legacy `--suite all --force`（81/0，exit 1，唯一 unexpected 为 pending `server-sse-polling` 0/0）与 server modern `--force`（169/26，exit 0），10 个 tasks 场景逐场景结果见证据。schema 侧：ext-tasks v2 固定快照（`modelcontextprotocol/ext-tasks` @ `cc9aaac1...`，v0.2.3，SHA256 `BF30AFB7...`，76 `$defs`）22/22 正反例通过；官方 JSON Schema Test Suite 固定 `e2a68a15...` 完整 corpus **405 组 / 1300 例 / 142 跳过 / 2 失败**（自定义 metaschema/`$vocabulary` 编译期 `SL.UnsupportedDialect` fail-closed，与 WT-CORE T-09 终态一致），本地守护 15/15。产品代码改动后全量 `ctest --preset debug` **1243/1243**（343.36s，exit 0），2 项 Skipped 为环境门/符号链接权限。详见 [/concepts/schema-validation.md](/concepts/schema-validation.md)、[/concepts/tasks-extension.md](/concepts/tasks-extension.md) 与 `.handoff/evidence/T-21/`。

T-22 fuzz、sanitizer、压力与性能（2026-11-25，WT-RELEASE / `b3f7946` 修订，WSL2 Ubuntu 26.04.1 + clang 21.1.8）：新增五个可离线单进程复跑的 libFuzzer harness（parser/http/sse/websocket/schema），固定 seed `20261125`、字典、`-max_len=4096`、`-timeout=5`，各连续运行 621s；新增 `mcp-stress-tests`（7 用例：慢消费者与满队列、并发生产者、深度嵌套边界、恶意大数组、畸形 WebSocket 帧、断连清理、崩溃恢复）；`MCP_SANITIZE=address|thread` 两套独立构建与 `.github/workflows/hardening.yml` 独立 CI job，长时 fuzz 不进默认 ctest。修复六项逐项都有最小复现：Linux 下两处既有测试编译缺陷、三处 POSIX 测试夹具缺陷（相对符号链接目标、0644 权限、键名前缀长度）、以及 TSan 暴露的跨 getter 协商快照不一致（新增公开 `CurrentNegotiationSnapshot()`，守护用例改为固定单一不可变快照后断言强度不变）。未用 skip、抑制、减少输入或放宽预算制造通过。原始日志与统计见 `.handoff/evidence/T-22/`。

目标数 18 → 17（该分支迁移删除 `mcp-framework-self-tests`）：本分支（tasks/skills/HTTP 加固/OAuth/conformance）全部测试并入既有目标，未新增目标——与原计划 20 目标的差异原因即此（任务存储测入 `mcp-task-store-tests`、技能类型测入 `mcp-core-tests`、服务端技能/任务分流测入 `mcp-server-tests`、客户端技能/任务守卫测入 `mcp-client-tests`、头/会话/重试测入 `mcp-streamable-http-tests` 与 `mcp-transport-tests`）。G 系列冻结批同样无新目标（T11b 基线 691 → 本批 715，增量并入 `mcp-server-tests` +9、`mcp-client-tests` +7、`mcp-streamable-http-tests` +5、`mcp-wire-codec-tests` +2、`mcp-core-tests` +1）。spec-20260728-tier1-parity 批同样无新目标（715 → 748，+33 并入 `mcp-server-tests` +18、`mcp-streamable-http-tests` +7、`mcp-task-store-tests` +4、`mcp-client-tests` +3、`mcp-core-tests` +1；断言 2857 → 3145，+288）；其后 748 → 769（前瞻六开关批，见下）→ 874（+105，后续批次，同样全部并入既有目标，目标数仍 18，分布见上表；715 → 748 起始基线见 [/changelog/2026-10-12-log.md](/changelog/2026-10-12-log.md)）。

T-24 文档与兼容门禁（2026-11-25，WT-RELEASE / `98f7988`）：新增中英 0.3.13 迁移说明（在线文档 `/zh/migration/0.3.13`、`/en/migration/0.3.13`）及可编译片段 `docs/snippets/migration-0.3.13.cpp`；`mcp-docs-snippets` 语法检查 20 个片段退出码 0，`check-parity` 62 页成对/标题差异 0，`check-api-symbols` 未命中 0。`mcp-compat-smoke` 在 Windows clang-cl 档退出码 0：baseline 翻译单元编译、12 个已知破坏全部按预期失败、运行时检查通过；WSL2 clang++ 21.1.8 交叉编译档 12 个探针同样按预期失败（本机 WSL2 未安装 g++，不能声称 GCC 档实跑）。`expected_breaks.txt` 与 0.3.12 逐字一致（SHA256 `F97418A82F52EE6ACBD58005B13E0A212BA89CB5498AB7FC3A944DE029BE82ED`，新增/删除/修改均为 0）。上表测试目标与用例数未被本任务改动；D-07/OQ-06 并发 p99 0.291 → 0.390 ms（+34%）与本机无 OpenSSL 的 9 项环境限制在迁移页如实披露，未改写为达标。证据见 `.handoff/evidence/T-24/`。

2026-12-28 官方基线对齐收口（T-24..T-29，本分支 `feature/official-baseline-alignment`）：统一接线 Events、类型化中间件、公开扩展注册表与 OAuth 现代化入口（A 类默认空操作），新增 `ParallelWiringTests`、`OAuthFlowClientTest.LegacyFallbackEndpointsCompleteAuthorizationFlow` 与 `WireCodecTest.EventsMethodsAreGatedTo2026Era`；修复旧版 OAuth 端点回退的 PKCE S256 声明、skills fixture 协议模式与 Unity OFF 暴露的 `SpanHookTest.ValidTraceContextPairsOnClientAndServer` 异步 span 配对竞态（新增有界轮询 `WaitForSpanPairing`）。T-25 实测 31 个 gtest 测试可执行目标（20 个 Werror 清单目标）、静态 **1367** 用例 / **6731** 断言、Windows clang-cl 注册 **1345**（1 项既有 Skipped），debug Unity ON/OFF 与 release LTO 三配置全量 ctest 均 1345/1345 通过；`MCP_WITH_OPENSSL=ON` 因本机无 OpenSSL 仅验证 configure 失败门禁。T-26 `mcp-transport-bench` body 吞吐 809.659 MB/s、header p50 0.583 ms，`mcp-stress-tests` 7/7，`mcp-compat-smoke` 12 条已知破坏逐项通过且 `expected_breaks.txt` 与上一版逐字一致；Windows clang-cl 下 libFuzzer 运行库缺失，`mcp-fuzz-*` 未在本机执行（CI hardening.yml 在 ubuntu-24.04 + clang 运行）。T-27 新增 `unity-off (werror)` 与 conformance `extensions` CI job 及 Tier 1 100% 零基线门禁，`docs.yml` 仍仅 `master` 触发。conformance v0.2.0 四腿与扩展腿汇总见 `evidence/T-24/scenario-comparison.md`、`evidence/T-29/`。仅本地验证，远端 CI 未运行。

2026-12-29 复验（Windows clang-cl，重定向 `TMP`/`TEMP` 至 `build/debug/mcp-tmp`）：全量 `ctest --preset debug --output-on-failure` **1356/1356**（278.94s，退出码 0，含 1 项既有 Skipped；未启用 OpenSSL 档）；静态 **1378** 用例 / **6842** 断言 token，31 个 gtest 目标，Windows 注册 **1356**（差 22 项条件编译与环境门用例，与上节一致）。2026-12-29 后续安装 OpenSSL 4.1.1 并修复内置 P-256 倍点校验后，启用 OpenSSL 档实测 **1360/1360**（301.10s，静态 **1379** / **6843**，注册 **1360**，差 19）；conformance `@modelcontextprotocol/conformance@0.2.0`：server modern（--requirements 2026-07-28）**197 passed / 0 failed**（含 10 个 tasks 扩展场景全绿，此前 26 项失败纯属系统 Temp 目录拒绝 clang-cl 独占临时文件写入，非源码缺陷）；client modern **469 passed / 0 failed / 0 warnings**（含此前 9 项 ES256/DPoP 认证场景全部转绿），三份 per-leg 基线保持 0 条目。`check-parity` 62 页标题差异 0、`git -c core.whitespace=cr-at-eol diff --check` 0。仅本地验证，远端 CI 未运行。

## 目标清单



| 目标 | 文件 | 用例 | 断言 |

|------|------|------|------|

| mcp-core-tests | JsonRpcTests、McpTypesTests、JsonParserTests、LogTests、ResponseCacheTests、AppsHostBridgeTests | 246 | 754 |

| mcp-schema-tests | JsonSchema2020Tests | 17 | 51 |

| mcp-wire-codec-tests | WireCodecTests、SessionHandlerTests、SpanHookTests | 109 | 563 |

| mcp-server-tests | McpServerTests | 155 | 1213 |

| mcp-client-tests | McpClientTests、SkillSafetyTests、CacheSemanticsTests、BoundsGuardTests | 147 | 758 |

| mcp-oauth-tests | OAuthTests | 104 | 492 |

| mcp-transport-tests | TransportTests、MessageChannelTests | 42 | 189 |

| mcp-process-tests | ProcessTests | 14 | 57 |

| mcp-net-tests | NetStackTests、WebSocketClientTests | 42 | 136 |

| mcp-http-tests | HttpServerTests、ServerCardClientTests | 64 | 360 |

| mcp-message-filter-tests | MessageFilterTests | 7 | 17 |

| mcp-token-cache-tests | FileTokenCacheTests | 23 | 80 |

| mcp-task-store-tests | FileTaskStoreTests | 34 | 252 |

| mcp-event-store-tests | FileEventStoreTests | 21 | 92 |

| mcp-streamable-http-tests | StreamableHttpTransportTests、SessionStoreTests | 116 | 680 |

| mcp-websocket-tests | WebSocketTransportTests | 2 | 5 |

| mcp-stress-tests | StressTests | 7 | 32 |

| mcp-uri-template-tests | UriTemplateTests | 21 | 133 |

| mcp-events-tests | EventsServerTests | 8 | 69 |

| mcp-events-webhook-tests | EventsWebhookTests | 11 | 122 |

| mcp-extension-registry-tests | ExtensionRegistryTests | 6 | 45 |

| mcp-middleware-tests | MiddlewareTests | 7 | 33 |

| mcp-task-extension-tests | TaskExtensionTests | 5 | 42 |

| mcp-skills-directory-tests | SkillsDirectoryTests | 3 | 25 |

| mcp-apps-final-tests | AppsFinalTests | 3 | 25 |

| mcp-oauth-client-tests | OAuthClientTests | 6 | 29 |

| mcp-dpop-wif-tests | DPoPWifTests | 5 | 35 |

| mcp-oauth-recovery-tests | OAuthRecoveryTests | 6 | 27 |

| mcp-parallel-wiring-tests | ParallelWiringTests | 5 | 26 |

| mcp-integration-tests | ClientServerRoundTrip、Phase1InteropTests、Phase2ClosureTests | 19 | 113 |

| mcp-conformance-tests | ProtocolConformance | 124 | 388 |

| **合计** | | **1379** | **6843** |

注（当前实测分类，历史 T-20 口径见上文）：静态 **1379** 与 Windows `ctest -N` 注册 **1360** 之差为 **19** 个条件编译/环境门用例——`FileTokenCacheTests` 9 个 POSIX-only（`#ifndef _WIN32`，含 `AtomicWriteRejectsSymlinkTarget`、`SymlinkedIssuerAnchorRejected`；Windows-only 的 `AtomicWriteRejectsReparsePointTarget` 已注册）、`TransportTests` 2 个 TLS-only（`#ifdef MCP_HAVE_OPENSSL`：`HandshakeAndReadFirstFrame`、`IpSanCertificateVerifies`，本机 OpenSSL 未探到）、`PosixStdioEnvTest` 4 个 POSIX-only（T-11 新增）、`ProcessTests` 3 个 POSIX-only 与 stdio 进程测试 2 个 POSIX-only（`StdioShutdownTimeoutHonored`、`StdioProcessReapedWithoutZombie`）、`JsonSchema2020TestSuite.OfficialValidation2020_12` 1 个环境门（`#ifdef MCP_JSON_SCHEMA_SUITE_DIR`，需 `MCP_RUN_JSON_SCHEMA_SUITE=1`）。逐项归因见 `.handoff/evidence/T-20/coverage-matrix.txt` §5。上表断言合计 6843，`tests/compat/previous_public_api.cpp` 当前无断言 token，全仓静态合计 6843。

## 兼容 smoke（非 ctest）

`mcp-compat-smoke` 是构建目标而非 ctest 测试，不改变上述 19 个测试目标与 1271 个静态用例计数。实现位于 [tests/compat/](../tests/compat/)：

- [previous_public_api.cpp](../tests/compat/previous_public_api.cpp) 的 baseline 翻译单元必须编译通过，覆盖 0.3.9 新写法、接口默认虚函数与主要公共类型。
- 文件内每个 `MCP_COMPAT_PROBE_*` 探针由 [run_compat_smoke.cmake](../tests/compat/run_compat_smoke.cmake) 单独以编译器语法检查模式编译；[expected_breaks.txt](../tests/compat/expected_breaks.txt) 列出的已知破坏必须失败。
- allowlist 外的探针编译失败、已知探针意外编译通过、allowlist 条目找不到对应探针，都会使目标失败。`FileRef` 严格反序列化与 `ResourceLink` 必填 `name` 由 `mcp-compat-runtime` 运行时检查。
- 命令：`cmake --build --preset debug --target mcp-compat-smoke`。2026-10-31 实测 baseline 编译通过、12 个已知破坏全部按预期失败、运行时检查通过；移除 allowlist 中 `GET_CAPABILITIES_SIGNATURE` 的负向对照以退出码 1 失败，证明非 allowlist 失败会拦截。集成分支全量 `ctest` 结果见 [/changelog/2026-10-31-log.md](/changelog/2026-10-31-log.md)。CI 中该门禁改由 ubuntu debug 的 gcc 档执行：clang 18 对 `std::optional` 内嵌套且带默认成员初始化的配置类型存在 `is_constructible` 误判，会把基线 TU 的无参 `emplace()` 误拒；clang 21/22 与 gcc 14 均能编译基线 TU，详见 [/changelog/2026-11-04-log.md](/changelog/2026-11-04-log.md)。

## 测试注意点

- URI 模板（RFC 6570）匹配器由 `mcp-uri-template-tests`（[UriTemplateTests.cpp](../tests/unit/UriTemplateTests.cpp)，21 用例 / 133 断言）覆盖：算子与变量列表解析、非法模板拒绝（括号不平衡/非法变量名/前缀修饰符/双贪婪变量/相邻无分隔变量/长度与变量数上限）、`Expand` 与 `Match` 往返、pct-encoded 解码、贪婪方向与超长 URI 拒绝；实现说明见 [/concepts/uri-template.md](/concepts/uri-template.md)
- 子进程 API 由 `mcp-process-tests`（[ProcessTests.cpp](../tests/unit/ProcessTests.cpp) + [ProcessTestHelper.cpp](../tests/unit/ProcessTestHelper.cpp)，14 用例 / 57 断言）覆盖：无 shell 参数边界与引号、环境继承/覆盖/隔离、工作目录、stdout/stderr 重定向与截断、退出码、Wait 超时、树终止、detached 存活、多线程并发 Spawn；POSIX 额外验证新进程组/session 与 `waitpid` 回收（无僵尸）。语义见 [/concepts/process-spawn.md](/concepts/process-spawn.md)
- `InMemoryTransport` 是**同步**的：消息在 `Send()`/`AsyncReceive()` 时交付（`MessageChannel` 有界队列，默认 64），无外部事件循环
- 超时护栏（保留件）：`MCP_RUN_WITH_TIMEOUT`（[McpTimeout.hpp](../tests/support/include/mcp/test/McpTimeout.hpp)，默认 10s，可 `(timeout, body)` 覆盖）为唯一入口，28 处调用（集成 3 文件 19 处 + SpanHookTests 7 处 + OAuthTests 2 处）签名不变；body 在独立工作线程执行，超时打印 `file:line: Failure: test body hung: did not complete within N ms` 后 `std::_Exit(EXIT_FAILURE)` 硬退出——ctest 逐用例进程模型下与旧 `MarkAbandoned` 语义等价（该用例记 FAILED、其余用例照常继续，已实测验证），ctest 侧另有逐用例 `TIMEOUT 120` 兜底
- 关键协议行为有盲区守护测试：`RejectsRequestsBeforeInitialized`、`InitializeEchoesClientVersion`（回显旧版版本号）、`ProgressNotificationExtendsDeadline`、`IncomingFilterInterceptsRequests`
- `WireCodec::ValidateResponse`/`StampOutgoingRequest` 生产代码无调用者但**有测试守护**——不是死代码，勿删；`WireCodec::ExtractIncomingMeta` 无派生实现（基类默认返回 nullopt）——meta 提取由 `McpSessionHandler::ExtractIncomingMeta` 承担（有真实调用者），守护测试为 `IncomingMetaCarriesProtocolVersion`
- 2026 时代相关新增测试：`PingRejectedIn2026`/`PingAvailableIn2025`（SessionHandler）、`Rev2025ValidateInitializeRequest( +MissingProtocolVersion)`（WireCodec）、`Rev2026EncodeResultFlattensCacheHint`/`Rev2025EncodeResultKeepsCacheHintNested`、`AutoNegotiationCorrectsVersionOnSharedVersion`/`AutoNegotiationFallsBackWhenOnlyLegacySupported`（McpClient）；旧名 `Rev2026HasTaskAndSubscriptionNotifications` 已更名 `Rev2026HasMessageAndSubscriptionNotificationsNoTasks`
- 第一期互操作测试（[Phase1InteropTests.cpp](../tests/integration/Phase1InteropTests.cpp)，4 用例）：InMemory 与 HTTP 的 progress 双向（服务端 `SendProgress` → 客户端 `on_progress`）、客户端 `SendRootsListChanged`、GET SSE 接收流收 `tools/list_changed`；另与 TS conformance 服务器（2025-11-25 legacy）人工联调 7/7 通过（协商、tools/list、progress 0/50/100、roots 通知、logging 通知）
- 第二期收尾测试（[Phase2ClosureTests.cpp](../tests/integration/Phase2ClosureTests.cpp)，7 用例）：任务全生命周期与运行中取消（InMemory/HTTP 双形态）、URL elicitation 往返（InMemory/HTTP）、`ListToolsAll` 翻页聚合、`max_total_timeout` 截断请求
- 期二关键守护测试：`RequireInitialized` era 门控（modern era 未初始化放行 / legacy 拒绝）、任务化 tools/call 立即返回 `CreateTaskResult` + 状态通知流转、`tasks/cancel` 终态不迁移、`RequestContext::IsCancellationRequested` 协作取消、404 会话自愈重放恰一次（SessionExpired）、discover `serverInfo` 容缺与 `supportedVersions` 交集、`ElicitResult` wire 键 `content`、发送侧独立 POST 与接收侧边读边分发（StreamableHttp 传输层）
- 本地行为变更的守护测试（现役用例）：`StreamableHttpTest.ClientOmitsMcpParamHeaders`（未注解参数不生成 `Mcp-Param-*`，仅发 `Mcp-Method`/`Mcp-Name`）、`McpServerTest.RegisterResourceTemplateRejectsInvalidTemplate`（非法模板抛 `InvalidParams`）与 `ReadResourceMatchesRegisteredTemplate`/`ReadResourceTemplateValueIsPctDecoded`/`ReadResourcePrefersStaticOverTemplate`（模板实例 URI 路由、pct 解码、静态优先）、`Conformance.InputRequestsSpecSampleRoundTrip`/`InputResponseValuesAreBareResults`/`InputRequestsRejectsEntryWithoutMethod`/`InputRequestsAcceptsEntryWithoutParamsObject`/`InputRequestsRejectsEntryWithNonObjectParams`（MRTR 线上结构契约）、`McpClientTest.MrtrEchoesServerAssignedInputRequestKeys`/`MrtrUnknownInputRequestMethodThrows`（按 `method` 分派与未知 method 报错）
- SEP-2243 参数头测试覆盖 `x-mcp-header` 的嵌套属性路径、非法 schema、标准 Base64 哨兵编码、服务端与 body 一致性校验、服务端结果响应头镜像，以及客户端只镜像已注解参数；`ClientOmitsMcpParamHeaders` 仅验证未注解参数不生成头
- Span hook 测试覆盖未注入回归、服务端请求/传输边界、trace context 传递和拒绝请求的 Begin/End 配对，详见 [/concepts/span-hooks.md](/concepts/span-hooks.md)
- 期三关键守护测试：Bearer 鉴权 9 用例（无头/非 Bearer 挑战、invalid_token、insufficient_scope、有效 token 透传、元数据端点匿名、未配置零回归、客户端 `auth_challenge_handler` 闭环成功与 scope 不足）；FileEventStore 10 用例（双实例共享、重启恢复、并发写、trim、净化文件名等）；SessionStore 5 用例（外部接管、未知 id 404 `-32009`）；MRTR 端到端 3 用例（`MrtrToolInputRequiredElicitationRoundTrip`、`MrtrMintedRequestStateRoundTrip`、`MrtrForgedRequestStateRejectedWithReason`）；`SendLoggingMessageEncodesLevelAsString`（wire 真 bug 回归）；`ListPromptsIncludesArguments`；`CompleteRequestParamsStandardShape`/`CompleteRequestParamsFlatShapeCompat`；显式能力声明 2 用例
- 非 ctest 基准：`tests/bench/TransportBench.cpp` 构建 `mcp-transport-bench`，覆盖 HTTP 头解析、body 吞吐、并发、延迟响应和连接复用，并输出 p50/p95/p99；峰值 RSS 由 `/usr/bin/time -v` 外部采集。基准不计入上述测试目标和用例数
- 非 ctest fuzz：`tests/fuzz/` 五个 harness 由 `MCP_BUILD_FUZZ=ON` 显式构建（`-fsanitize=fuzzer`），固件、字典与 seed 校验和随 harness 一起版本化；运行入口为 `cmake --build --preset release --target mcp-fuzz-<kind>` 后直接执行二进制，CI 见 [/workflows/hardening.yml](../../.github/workflows/hardening.yml)。它们不注册进 ctest，因此不影响上面的计数
- Sanitizer 是独立构建档：`MCP_SANITIZE=address`（ASan+UBSan，开 leak/halt_on_error）与 `MCP_SANITIZE=thread`（TSan），各自跑全量 ctest，不与普通调试档混用；并发快照守护 `McpClientTest.ConcurrentNegotiationSnapshotIsTornFree` 通过公开的 `CurrentNegotiationSnapshot()` 固定单一不可变快照，避免跨四次 getter 调用的交错被误判为撕裂
- 并发端口抢占（`ba1c9b8`）：`PickFreePort` 先扫 `preferred..preferred+2000` 判空闲、再由传输层绑定，属 TOCTOU；同目标的两个 HTTP 用例并发时可选到同一端口，后绑者失败，表现为 `SetUp` 里 5 秒等不到 `initialized` 后断言失败（[Phase1InteropTests.cpp](../tests/integration/Phase1InteropTests.cpp)），**不是** `MCP_RUN_WITH_TIMEOUT` 触发——按超时护栏加宽预算的初版修法无效，已回退。现 `mcp_discover_tests` 支持向 `gtest_discover_tests` 追加属性，6 个会绑端口的目标（integration、oauth、transport、net、http、streamable-http，共 265 个用例）统一挂 `RESOURCE_LOCK mcp_bind_ports` 串行执行：Windows `-j 8` 单轮由 42.98s 增至 105.54s，改前 4 次并发跑 3 次失败且失败用例在 851/852 间移动，改后单轮与三轮重复均 982/982
- 平台差异（T-20 实测）：Windows 本机注册 1242，与静态 1263 之差为 21 个条件编译用例（18 POSIX-only + 2 TLS-only + 1 官方 Schema suite 环境门）；全量运行另有 1 项 `GTEST_SKIP`——`SkillSafetyTest.LocalPathRejectsAbsoluteTraversalAndSymlinkEscape` 因本机 Windows 无 `SeCreateSymbolicLinkPrivilege` 跳过符号链接子例，绝对路径与 `../` 穿越子例仍执行通过，ctest 退出码 0；`_WIN32` 专属用例（如 `StreamableHttpTransportTest.PostSseStreamEofDeliversConnectionClosedError`，[StreamableHttpTransportTests.cpp](../tests/unit/StreamableHttpTransportTests.cpp)）只在 Windows 编译，Linux 注册总数随 `MCP_WITH_OPENSSL` 档位变化，属平台条件编译的正常结果
- 本分支新增守护测试（均并入既有目标）：任务扩展——`WireCodec` 双时代集合与 `ValidateTaskHeaders` 缺 taskId/头失配、`McpServer` modern 头校验与通知抑制/`tasks/update` inputResponses 分支（互斥/状态门）/`tasks/result|list` 现代拒绝、任务存储新字段 roundtrip 与 `AdvanceTaskWithInput` 状态门、`McpClient` 未声明扩展收 task 抛 `HandlerError`/`UpdateTask` 第三参、`CreateTaskResult` 顶层/嵌套双形态；技能扩展——`Skill/SkillResources` 序列化 roundtrip、`RegisterSkill` 非法 uri 拒绝、目录视图派生与 `directoryRead` 门、客户端技能缓存（`use/bypass/refresh` + `max_age_ms`）；HTTP 加固——未知版本头 400 `-32022`、任务头 400、`initialize` 满存 503、会话闲置过期与 `SweepExpired`、EventStore 扫描追加与 10000 上限、监听流 5xx `GivenUp` 与 `retry:` 钳制（450–1000ms）、SSE `FlushSseBuffer` 尾块补派发；OAuth——`application_type` 注册透传、token `resource` 持久化与失配门、issuer 变更清注册/令牌、challenge 加固（超长/非法 URL 拒绝不抛）；服务端 audience 失配 401、客户端 403 仅 `insufficient_scope` 重试
- 本批（G 系列冻结批）新增守护测试（均并入既有目标，无新目标）：服务端——`CreateTaskResultFlatNoNested`（2026 扁平无嵌套）/`TaskTimestampsPopulated`（创建即置双时间戳）/`ToolErrorMapsToCompleted`（`is_error` 结果入库落 Completed）/`ProtocolErrorMapsToFailedWithError`（`McpError` 按原码内联 error 落 Failed）/`PromptsGetInputRequired`/`ResourceReadInputRequired`（非工具 input_required + 自动签名）/`MetaReachesHandler`（顶层 `_meta` 合并进 params）；客户端——`FlatTaskResultPreferredOverNested`（双形态反序列化顶层优先）/`ElicitationApplyDefaults*`（`applyDefaults` 缺省回填：五字段/禁用透传/保留既有/拒绝忽略/嵌套与变体递归）/`MrtrElicitationApplyDefaultsFillsInputResponses`；传输——`RequestStreamHoldOpenDeliversProgressBeforeResult`/`RequestStreamHoldOpenDeliversMessageBeforeResult`（modern POST 常开按 token 路由缓冲）/`PlainRequestKeepsSingleWriteAndClose`（普通请求仍单写即关）
- 实验开关门控矩阵（`ad547f9`，服务端 10 开关 / 客户端 3 开关默认全关，基线 748/3145 不动；详见 [/concepts/experimental-flags.md](/concepts/experimental-flags.md)；其后 769 → 874 桥接见下节，目标数始终 18）：

| 端 | 开关 | 关：可观测行为 |
|----|------|----------------|
| 服务端 | `enable_tasks_extension` | `tasks/get\|update\|cancel` → `MethodNotFound`，不声明 tasks 键；仅设 `task_store` 时隐式启用 + `Warning` |
| 服务端 | `enable_skills_extension` | `skills/list\|get` 与 `directory/read` → `MethodNotFound`，不声明 skills 键 |
| 客户端 | `enable_tasks_extension` | `UpdateTask`/`PollTaskToCompletion` 抛 `MethodNotFound`，声明判定恒 false |
| 客户端 | `enable_skills_extension` | `ListSkills`/`GetSkill`/`ReadDirectory` 抛 `MethodNotFound` |

既有任务/技能用例的开关适配：客户端 7 处已显式置 flag（tasks 4 处：`CallToolAsTaskReturnsTaskHandle`/`FlatTaskResultPreferredOverNested`/`PollTaskViaTasksGet`/`UpdateTaskCarriesInputResponses`；skills 3 处：`ListSkillsRoundTrip`/`SkillDirectFetchWithoutList`/`TtlExpiryRefetch`）；服务端仅 2 处（`MakeSkillsEnv` 置 skills 开、`SkillsDiscoverIncludesExtensionsAndCache` 双开），其余服务端任务用例仍走 `task_store` 隐式兼容路径（伴 `Warning`，0.3.8 计划移除）

前瞻六开关批次（748 → 769，+21：`mcp-server-tests` +8（文件输入 5 + 触发器 3）、`mcp-client-tests` +7（搜索 3 + ETag 4）、`mcp-streamable-http-tests` +3（DPoP 服务端）、`mcp-oauth-tests` +3（DPoP 客户端）；断言 3145 → 3287，+142；全量 `ctest --preset debug` 769/769 全绿；其后 769 → 874（+105，后续批次，同样并入既有目标，目标数仍 18，分布见上表）；详见 [/concepts/experimental-flags.md](/concepts/experimental-flags.md)）。

- TLS 测试证书使用 [TlsTestCertificate.hpp](../tests/unit/TlsTestCertificate.hpp) 的静态 PEM 夹具（CN=localhost，100 年有效期，测试专用、非敏感）；`TlsStubServe` 通过 `PEM_read_bio_X509`/`PEM_read_bio_PrivateKey` 加载，不再运行时调用 X509 生成 API。重新生成可用 `openssl req -x509 -newkey rsa:2048 -sha256 -days 36500 -nodes -keyout key.pem -out cert.pem -subj "/CN=localhost"`，再按 raw string 格式回填；测试目标仍为 `mcp-transport-tests`，注册数与断言数不变。

## googletest 承载与保留件

- **框架**：googletest v1.18.0（git submodule `third_party/googletest`，`EXCLUDE_FROM_ALL`；`BUILD_GMOCK OFF`/`INSTALL_GTEST OFF`/`gtest_force_shared_crt ON`）；19 个测试目标链接 `mcp-test-support`（[tests/support/](../tests/support/)，保留件 INTERFACE 库）+ `GTest::gtest_main`；断言、夹具、`SCOPED_TRACE`、`GTEST_SKIP`、`SetUpTestSuite`、`AddGlobalTestEnvironment`、`RecordProperty` 等全部由 googletest 原生承载
- **保留件**：[McpTimeout.hpp](../tests/support/include/mcp/test/McpTimeout.hpp)（`MCP_RUN_WITH_TIMEOUT` 超时护栏，见上）与 [McpTestInfo.hpp](../tests/support/include/mcp/test/McpTestInfo.hpp)（`CurrentTestName`/`CurrentSuiteName`，基于 `::testing::UnitTest::GetInstance()->current_test_info()` 重实现，5 处调用零改动）
- **运行控制**（googletest 原生）：`--gtest_filter`（`:` 多模式与 `-` 取反）、`--gtest_list_tests`、`--gtest_repeat`、`--gtest_shuffle`/`--gtest_random_seed`、`--gtest_break_on_failure`、`--gtest_output=json:<path>`（JSON schema 为 googletest 原生格式，现状无消费方）、`--gtest_brief`；`DISABLED_` 前缀自动跳过
- **测试替身**：[TestFakes.hpp](../tests/unit/TestFakes.hpp) 的 `FakeTransport`（`Sent()` 记录序列化出站消息、`PushIncoming` 注入入站、`LastSent`/`Closed`/`Started`）与 `EXPECT_CALL_COUNT`（宏重写为 `EXPECT_EQ((fake).Sent().size(), n)`），支撑无 IO 传输行为测试
- **原自研独有断言收编**：`EXPECT_THROW_MSG`（3 处，[ProtocolConformance.cpp](../tests/conformance/ProtocolConformance.cpp)）改为 try/catch + `EXPECT_NE(std::string(e.what()).find(...), std::string::npos)`（gmock 关闭，不用 `ThrowsMessage`）；其余独有宏（`THROW_MSG`、`STRCASEEQ`、匹配器族）随框架删除，生产测试无残留调用
- **离线属性**：configure 无网络拉取（submodule 于 clone 时获取；仓库无 FetchContent/ExternalProject）

## 官方 conformance suite（.github/workflows/conformance.yml）

- referee pin `@modelcontextprotocol/conformance@0.2.0`（稳定版，2026-10-01；2026-12-28 T-02 由 `0.2.0-alpha.12` 升级）；server/client 双 job 按 `spec` 矩阵（`2025-11-25` / `2026-07-28`，`fail-fast: false`）各跑双 leg：2025 leg 用 `--spec-version`（legacy 有状态 wire），2026 leg 用 `--requirements 2026-07-28`；conformance-server 以 `--stateless` 切换双模式（stateless 下不固定 `protocol_version`、挂 task_store + 全方法 cache_hints + 注册技能/任务 fixture；stateful 固定 `2025-11-25`），就绪探测按 leg 分化（legacy 探 `initialize`，modern 探 `server/discover`，兼作 liveness）
- **退出码语义由 referee `--expected-failures` 机制保证**（2026-12-28 T-04 实测对账：三份 per-leg 基线 `tests/conformance/baseline.yaml`（未知版本回退）、`baseline-2025-11-25.yaml`（legacy）、`baseline-2026-07-28.yaml`（modern）均为 server 0 + client 0；`scripts/run-conformance.sh baseline-check <old.yaml> <new.yaml>` 在 CI 双 job 中强制比对 `HEAD^` 与当前基线，新增条目即拦截，支持块列表与行内列表两种 YAML 写法，CI 不得用 `continue-on-error` 替代）：基线外失败 → exit 1 真回归；过期基线条目 → exit 1 必须删条目；新增场景一律按实跑结果逐条归因后才入基线，绝不预先臆测
- server fixture：`examples/conformance/server`（`conformance-server`，`MCP_BUILD_CONFORMANCE=ON`），stateful 28 工具 / 4 资源（含 1 URI 模板）/ 5 提示词全集；stateless 另增 `SkillsAndTasks.cpp`（3 技能：weather/greeter manifest + dynamic 动态 + `SetSkillsDirectoryRead(true)`，4 任务工具：greet 同步 + slow_compute/failing_job/protocol_error_job 任务模式，`FileTaskStore` 落临时目录）与 MRTR/Content 修补（`_meta` 合并入 `Params().meta` 后 fixture 改读 `Params().meta` 取 progressToken/logLevel/clientCapabilities，不再走 `GetRequest().meta` 旁路）；`InputRequiredResultPrompt` 改两阶段（首轮回 `input_required` + `request_state`，次轮带上下文渲染）；client 驱动：`examples/conformance/client`（`conformance-client`，随 `MCP_BUILD_EXAMPLES`），15 场景注册表（含新增 `sep-2640-client-no-prefetch/verify-digest/verify-size/verify-frontmatter` 技能场景），`MCP_CONFORMANCE_SCENARIO` env + argv[1] URL，退出码回报结果
- 基线现状（2026-12-28 T-04 按 `@modelcontextprotocol/conformance@0.2.0` 四腿真实实测重建，详见下条 T-04 记录）：legacy `73 passed / 0 failed`（server）与 `234 passed / 0 failed`（client），modern `169 passed / 26 failed`（server）与 `451 passed / 9 failed`（client），四腿在各自 `--expected-failures` 下均 exit 0；26 项 server 失败集中于 9 个 tasks 扩展场景、9 项 client 失败集中于 `auth/client-credentials-jwt`、`auth/dpop`、`auth/dpop-nonce`，均为 referee 判 `Not scored for 2026-07-28` 的扩展场景，责任 T-17/T-21/T-24，不入计分基线；三份 per-leg 基线 `server`/`client` 条目均为 0，旧 `server-sse-multiple-streams` 与 `http-custom-headers` 已按实测清空；逐场景归因见 `.handoff/tasks/official-latest-alignment-20261228-194549/evidence/T-04/`
- 历史收敛：T11 四 leg 收口与 `gap-and-ci-green` 分支中间轮次计数已收敛为上表终态（T11 专项复核 request_state 5/5、`$ref` 1/1、schema-preservation 9/9 仍有效），明细与技术对标声明见 [/concepts/tier1-parity.md](/concepts/tier1-parity.md)（仅技术对标、无官方 Tier 申报意向）；auth fixture 场景曾走基线，2026-10-29 四 leg 实测后 auth 相关条目已清空（单元已闭环，见 tier1-parity 页遗留记账）
- server leg 历史：2025 leg 绿（31 场景，GATE1 主会话结论，本任务未复跑）；2026 leg 曾红（modern requirements 23 个 scored 失败，归因表见主会话收口）：G 系列冻结批已解决旧 4 缺口中的 3 个（input-required 非工具双路径 + 自动签名、sep-2164 data 回声、tools-call-with-progress modern 持开缓冲；legacy leg 早已绿），剩余 server-stateless 缺口已于 2026-10-29 复跑转绿（30/0/0 warnings，listen 成功响应不再追加空 result、客户端以 acknowledged 完成订阅，基线条目删除、modern 基线清空），见 tier1-parity 页
- client leg 历史（2026-10-12 Windows 复跑，脚本修复后直跑；T11 收口结论见上表终态）：**2025 leg** unexpected 唯一 `elicitation-sep1034-client-defaults` 0/5（G 批删条目后仍失败，疑 fixture 未声明 `applyDefaults`，待主会话裁决），`sse-retry` 3/3 通过，auth 由基线覆盖；**2026 leg** unexpected 为 `sep-2322-client-request-state` 0/5（5/0 删除证据作废，疑 G 批链路回归，待主会话裁决）与 `json-schema-ref-no-deref` 0/1（新场景未归因、未入基线，基线只减不增），其余非 auth 全绿。保留条目 `server-sse-multiple-streams` 跨 leg 说明见基线注释
- **2026-10-13 四 leg 终态实测**（主代理本地）：**client modern 450 passed + 基线内 9 failed**（`client-credentials-jwt` 1 + `dpop` 3 + `dpop-nonce` 5，全部因本地构建无 OpenSSL——ES256 签名与 DPoP proof 共用 OpenSSL 后端，无 OpenSSL 时按既定契约抛 `InternalError`，不伪造通过；正向路径待 CI runner 证实）；**client legacy 233 passed / 0 failed**（`http-custom-headers` 1 条 client 基线保留，auth 段已清空）；基线按 referee stale 报告删除 8 条（modern 删 `metadata-var1/var2/var3` + `authorization-server-migration`，legacy 删 `metadata-var1/var2/var3` + `scope-step-up`）。fixture 侧假绿（`did not_complete` 但同时被 referee 判绿）由 18 处降至 0 处参与环节，余 4 处 `iss-*` 为「fixture 主动拒绝错误 iss」的被测语义、referee 判绿，属正确行为。保留 6 条见 tier1-parity 页逐条归因
- **`auth/scope-retry-limit` modern leg 偶发挂起（已修）**：fixture 在 `server/discover timed out`（Auto 协商探测超时）后进程不退出，偶发、拖长单次 leg 约 6 分钟需强杀。**根因**（2026-10-14 定位）：`McpSessionHandler::max_total_timeout_` 默认 `0`（禁用，见 [McpSessionHandler.hpp](../include/mcp/protocol/McpSessionHandler.hpp)）时 `absolute_deadlines_` 不登记，而 per-request deadline 会被服务端的 progress 通知不断延长（`ResetTimeoutByProgressToken`，该行为由 `McpClientTest.TotalTimeoutDisabledAllowsProgressExtension` 锁定为既定设计）——服务端只发 progress 不发最终响应时 request 永不超时，主线程永久等 future。**诊断方法**：`/proc/<pid>/task/*/wchan` 确认 4 线程 futex（健康等待）+ 1 线程 nanosleep（timeout 轮询）、无 I/O；把 fixture stderr 重定向到按 PID 命名的文件以绕过 referee 的 socket 全缓冲后，读到卡住进程真实日志——`CheckTimeouts` 持续运行但 `pending` 恒 1 且不超时、`OnResponse` 从未调用。**修复**：fixture 的 `ConnectBearerClient` 与 `ConnectDPoPClient` 显式设 `max_total_timeout = 10s`（< referee 30s 预算）。修复后 referee 正常收尾 EXIT=0，Close 链完整执行
- CI 配置：server/client 双 job `node-version: 22`（referee 依赖 Node 22+ 的 `fs.globSync`）；server 就绪探测为 POST（`probe_ready()`，`--max-time 2`）——旧 `curl GET /mcp` 探测会建立 SSE 长流，`--max-time` 必然超时（退出码 28）
- 本地复现：`scripts/run-conformance.sh server|client`（`CONFORMANCE_SPEC_VERSION` 默认 `2025-11-25`，`2026-07-28` 时自动切 stateless/requirements/probe）；GATE1 修一处 client leg 缺陷：`--command` 此前传相对路径，经 referee `shell:true` spawn 在 Windows 下全败，现转绝对路径（`resolve_binary` 定位逻辑不动，与 CI 工作流的 `${GITHUB_WORKSPACE}` 绝对路径一致），server leg 直启不受影响
- **`tools-call-with-progress` legacy 腿首条通知丢失（已修，2026-10-15）**：CI run 23（a351749）`conformance server (2025-11-25)` 腿 `1 passed, 1 failed`（unexpected，两 attempt 均如此），断言 "Expected at least 3 progress notifications, got 2"——首条 progress=0 被静默丢弃。**根因**：SSE 流注册竞态，`SendMessageAsync` 通知只广播给瞬间已注册客户端，注册在 GET 连接线程写 endpoint 帧之后（[HttpServerImpl.cpp](../src/http/HttpServerImpl.cpp)），裁判客户端异步开流后立即发 `tools/call`，工具入口零延迟的首条通知早于注册。**修复**：有界等待从仅 `IsRequest` 扩到 `IsRequest || IsNotification`（50ms 步长/2s 预算，modern hold-open 缓冲路径不受影响）。**修复后实测**（主代理本地，Windows）：server legacy 连跑 3/3 `67 passed, 0 failed` + 基线通过（修复前 4/4 失败）；上一全绿提交 ef1e26a 打同补丁后 2/2 同样 67/67；server modern `--requirements 2026-07-28` exit=0 基线通过（`tasks-lifecycle` 的 `sep-2663-tasks-get-status-failed` 1 失败为既有问题——无修复时 2/2 同样失败，且属 extension 不计分场景）。新增守护用例 `StreamableHttpTransportTest.NotificationBroadcastWaitsForSseListener`（无修复时两处断言均失败）。详见 [/changelog/2026-10-15-log.md](/changelog/2026-10-15-log.md) 与仓库根 `CI-失败分析-run-38557995243.md`

- **2026-12-28 T-04 基线重建与只减不增门禁**（`@modelcontextprotocol/conformance@0.2.0` 稳定版）：清空三份 per-leg 预填条目后按 v0.2.0 四腿真实实测重建，`scripts/run-conformance.sh baseline-check <old.yaml> <new.yaml>` 按 `server:`/`client:` 条目集合拒绝任何新增（人为新增条目实测 exit 1，未变/删减 exit 0；CI 不得用 `continue-on-error` 掩盖）。四腿带 `--expected-failures` 复验：server legacy `73 passed, 0 failed`（exit 0）、server modern `169 passed, 26 failed`（exit 0，26 项集中于 9 个 tasks 扩展场景，referee 判 `Not scored for 2026-07-28`）、client legacy `234 passed, 0 failed`（exit 0）、client modern `451 passed, 9 failed`（exit 0，9 项集中于 `auth/client-credentials-jwt`、`auth/dpop`、`auth/dpop-nonce`，本机无 OpenSSL 的 ES256/DPoP 环境限制，同属不计分扩展场景）。因无计分失败，三份基线 `server`/`client` 条目均为 0；旧 `server-sse-multiple-streams` 与 `http-custom-headers` 按实测清空。逐场景失败归因与五腿日志见 `.handoff/tasks/official-latest-alignment-20261228-194549/evidence/T-04/`。

## 相关页面

- [/build.md](/build.md) — 构建与运行测试
- [/modules/protocol.md](/modules/protocol.md) — 测试守护的核心行为
- [/transports/in-memory.md](/transports/in-memory.md) — 同步测试传输
