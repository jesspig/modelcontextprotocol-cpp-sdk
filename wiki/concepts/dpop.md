---
type: Concept
title: DPoP 证明绑定令牌
description: DPoP（RFC 9449 / SEP-1932 草案）在本 SDK 的落点：dpop 原语的 JWS 签发与验签链（htm/htu/ath/nonce/iat 窗口 + jti 重放表）、Streamable HTTP 服务端 Bearer 链上的 DPoP 校验门、OAuthClientProvider 发送侧开关与 nonce 接口、传输层逐请求 proof 头注入口与 use_dpop_nonce 单次重试、OpenSSL 可选依赖缺失时的抛错降级语义。
tags: [dpop, oauth, 安全, sep-1932, rfc9449, 传输, openssl]
timestamp: 2026-11-24T23:55:18+08:00
resource: src/ext/DPoP.cpp
---

# DPoP 证明绑定令牌

DPoP（RFC 9449）用持有者私钥签发的 JWS 证明把 access token 绑定到密钥，泄密令牌无法被重放。MCP 侧对应 SEP-1932「DPoP Profile for MCP」，截至 2026-10 仍处 Draft（来源：`modelcontextprotocol/modelcontextprotocol#2753` 与 `go-sdk#1139` 均记 SEP-1932 in-flight / Draft）。

本 SDK 的落点分三层：`mcp::ext::dpop` 原语（密钥、JWS 签发、验签、重放表）、Streamable HTTP 服务端资源服务器的 DPoP 校验门、`OAuthClientProvider` 的发送侧开关与 nonce 接口。传输层已提供逐请求头注入口与响应侧观察入口（见「客户端发送侧」）。`detail::SignEs256JwtWithPem`（以 PEM 私钥签任意 ES256 JWT）同样落在本模块，OpenSSL 缺失时抛错（[DPoP.hpp](../../include/mcp/ext/DPoP.hpp)）。

## 开关与依赖

- 服务端门：`StreamableHttpServerOptions::BearerAuthConfig::enable_dpop`（默认 false，[StreamableHttpServerTransport.hpp](../../include/mcp/transport/StreamableHttpServerTransport.hpp)）——**唯一实际生效的门**，且须先配置 `bearer_auth`；`ServerOptions` 已无 DPoP 字段，服务端开关只在传输配置上。
- 客户端门：`OAuthClientOptions::enable_dpop`（默认 false，[OAuthClientProvider.hpp](../../include/mcp/client/auth/OAuthClientProvider.hpp)），provider 构造期拷贝取值；两端开关互不影响，需各自显式开启。
- **OpenSSL 可选依赖**：本模块严格跟随编译宏 `MCP_HAVE_OPENSSL`——该宏未定义时整条密码学路径不可用，`GenerateKey`/`CreateProof`/`VerifyProof` 三个函数**一律抛** `McpError(InternalError, "DPoP requires OpenSSL EC support, which is not available in this build")`（[DPoP.cpp](../../src/ext/DPoP.cpp)）。`MCP_HAVE_OPENSSL` 由 CMake 开关 `MCP_WITH_OPENSSL`（取值 `AUTO`/`ON`/`OFF`，默认 `AUTO`）与 `find_package(OpenSSL)` 结果共同决定，并经单一 INTERFACE 目标 `mcp-openssl` 统一施加到 `mcp-transport`/`mcp-client`/`mcp-ext`（`mcp-ext` 即本模块所在目标）；构建系统不再用 `__has_include` 嗅探 ec/ecdsa/evp/obj_mac/rand 头来推断 OpenSSL 可用——头可见不等于宏已定义、更不等于已链接。
  - 服务端在 `AuthorizeRequest` 内用 `try/catch` 包住 `VerifyProof`，异常按「校验失败」处理回 401，不中断 HTTP 服务。
  - 客户端 `BuildDPoPProof` 无 catch，无 OpenSSL 构建下开启开关会把异常抛给调用方（授权流直接失败）。
  - 与 OpenSSL 无关的部分：SHA-256 为内置 FIPS 180-4 实现（[sha256.hpp](../../include/mcp/detail/sha256.hpp)），Base64url 为自研。
  - `GenerateNonce` 有 OpenSSL 走 `RAND_bytes`，否则逐字节取 `std::random_device`（[DPoP.cpp](../../src/ext/DPoP.cpp)）——无 OpenSSL 构建的 nonce 随机源不等同 OS CSPRNG。

## 服务端校验链

`StreamableHttpServerTransport::AuthorizeRequest`（[StreamableHttpServerTransport.cpp](../../src/http/StreamableHttpServerTransport.cpp)）。未配置 `bearer_auth` 时直接放行（`:512`），DPoP 分支在其内部，与 Bearer 分支互斥：

1. `Authorization` 必须是 `DPoP ` 方案（前缀大小写不敏感匹配，`:211`）；缺头 / 方案不符 / 令牌去空白后为空 → **401** + `error="invalid_token"` + `DPoP-Nonce`
2. `verify(token)` 回调失败（SDK 不解析 JWT，令牌校验全权委托调用方）→ **401** + `DPoP-Nonce`
3. `DPoP` 证明头验签：构造 `DPoPVerifyOptions`——`htm` 取请求方法；`htu` = `http://<Host><path 去掉 query>`；`alternate_htu` = `https://<Host><path>`（http/https 两种都对）；`access_token` 取本次携带的令牌（`ath` 绑定）；`expected_nonce` 取进程级服务端 nonce（首次访问经 `GenerateNonce` 生成后常驻，`DPoPCurrentServerNonce` 带静态 mutex，`:237`）。`VerifyProof` 外层 `try/catch` 吞异常按失败算；失败 → **401** + `DPoP-Nonce`
4. audience 门（`validate_token_resource && expected_resource` 非空，归一化后不等）→ **401** + `invalid_token` + `DPoP-Nonce`
5. `required_scopes` 未被令牌 scopes 全覆盖 → **403** + `insufficient_scope` + `scope="…"` + `DPoP-Nonce`
6. 放行：响应恒带 `DPoP-Nonce`（成功路径也回，`:580`），客户端据此预取 nonce

一处口径细节：DPoP 分支的 `WWW-Authenticate` 挑战串仍写 `Bearer resource_metadata="…"`（`RespondUnauthorized` 硬编码 `Bearer`，`:185-188`），未改写为 DPoP 方案；`DPoP-Nonce` 头与 401 语义不受影响。

## 证明校验（`dpop::VerifyProof`）

[DPoP.cpp](../../src/ext/DPoP.cpp)，失败一律返回 false（不抛），校验顺序：

- 结构：JWS compact 恰好三段，签名段 base64url 解码须恰 64 字节（P-256 的 `r‖s` 定长）
- 头：`alg` 必须 `ES256`；`typ` 必须 `dpop+jwt`（大小写不敏感）；`jwk` 须 `kty=EC`、`crv=P-256`，`x`/`y` 非空且各解出 32 字节；**`jwk.d` 存在即拒**（证明中夹带私钥材料不接受）
- 载荷：`htm` 精确相等；`htu` 与期望值（或 `alternate_htu`）比较前各自剥掉 `?`/`#` 之后的部分（`StripHtuSuffix`），故 query 差异不致命；`iat` 必须存在且经 `IsNonceFresh` 判新鲜（窗口默认 300s，未来时间戳拒）；`jti` 非空；`ath` 必须等于 `base64url(SHA-256(access_token))`；`nonce` 若出现必须与期望一致，但**不强制出现**——服务端首个不带 nonce 的证明可通过，之后带错 nonce 即拒
- 签名：对 `header.payload` 的 SHA-256 摘要做 `ECDSA_do_verify`
- 重放：验签通过后才进 `replay.CheckAndStore(jti, iat, now)`——先在互斥量内按接收时间 `now - seen > window` 淘汰过期项，再查重，满容量时按接收时间 `now_seconds` 淘汰最旧条目（不采信客户端可控 `iat`），时间窗内已见 jti 直接 false，默认容量 10000。服务端用的是**进程级单例** `DPoPReplayCache()`（`static`，窗口 300s，`:222`），跨全部会话共享

守护测试：`DPoPBoundTokenRequiresMatchingProof`、`DPoPProofReplayRejected`、`DPoPDisabledSkipsProofChecks`（[StreamableHttpTransportTests.cpp](../../tests/unit/StreamableHttpTransportTests.cpp)）；`DPoPDisabledByDefaultSkipsProof`、`DPoPEnabledBindsSchemeAndProof`、`DPoPStaleProofRejectedByWindow`（[OAuthTests.cpp](../../tests/unit/OAuthTests.cpp)）。

## 客户端发送侧

- `GetAuthorizationHeader()`：开关开返回 `DPoP <access_token>`，否则 `Bearer <access_token>`（[OAuthClientProvider.cpp](../../src/client/auth/OAuthClientProvider.cpp)）
- `BuildDPoPProof(htm, htu, access_token)`：开关关直接返回空串；开则在 `dpop_mutex_` 保护下优先从 `ITokenCache::GetDpopKey()` 恢复已校验密钥，缺失才生成（`GenerateKey`）并写回缓存；nonce 从 `htu` 规范化 origin + 当前 token_type 对应的桶读取，命中才写 `nonce` claim。构造期同样恢复并校验持久化密钥，`ValidateKey`（不依赖 OpenSSL）校验 x/y/d 长度、曲线与 `d·G == (x,y)`，失配拒绝且不静默换 key。
- `SetDPoPNonce(nonce)` / 旧 `ObserveDPoPNonce(nonce)`：委托到「当前桶」——最近一次 `BuildDPoPProof` / `ApplyDPoPProofHeader` / `SetDPoPNonceContext` 设置的 (origin, token_type)；不再存在全局单份 nonce。新增 `ObserveDPoPNonce(url, token_type, nonce)` 与 `GetDPoPNonce(url, token_type)` 供显式指定桶，跨桶不复用。
- provider 自己发往授权服务器的 `HttpPost`（令牌交换 / 刷新 / 动态注册等）在开关开时自动附 `DPoP` 头（`:278-280`）；该请求**不带 `ath`**（`BuildDPoPProof` 未传 access_token）——按 RFC 9449，`ath` 只用于绑资源请求，授权服务器请求不绑
- `ComputeThumbprint(x, y)` 提供 P-256 JWK 规范化指纹（SHA-256 of `{"crv","kty","x","y"}` 规范化 JSON，内置摘要不依赖 OpenSSL）；公开 `DPoPKeyThumbprint()` 返回当前密钥指纹，`RegisterClient` 在 `enable_dpop` 时通过 `ClientRegistrationInfo::RegisterWithPolicy` 的 `dpop_jkt` 参数写入动态注册体（A 类默认零行为变化，未开 DPoP 时不发送；见 [/concepts/oauth.md](/concepts/oauth.md)）

## 逐请求 proof 与 nonce 重试（传输层接线）

传输层提供两个可选回调（[StreamableHttpClientTransport.hpp](../../include/mcp/transport/StreamableHttpClientTransport.hpp)），二者均**默认未设置**，未配置时零回归：

- `apply_per_request_headers(context, headers)`：**每次发请求前**（含重试与内部自发的补发）被调用一次，入参 `HttpRequestHeaderContext` 含 `http_method` / `url`（实际请求 URL，重定向后为新 URL）/ `purpose`（`MessagePost`/`ListenStream`/`ResumeStream`/`SessionDelete`/`ToolAnnotationsRefresh`）/ `request_id` / `attempt_index`；回调把要追加的头写进可写 `headers` 引用，**覆盖在静态 `additional_headers` 与 `Authorization` 之后**（后者先写），故回调可覆盖二者。Win32 与 POSIX 两实现共用 `streamable_http_client_impl::ResolvePerRequestHeaders` 判定，行为强制一致。
- `observe_response_challenge(context)`：**每个响应**（含 2xx 与 SSE）被调用一次，入参含 `status_code` / `www_authenticate` / `dpop_nonce`（`DPoP-Nonce` 响应头）。视图存活至本次调用返回，回调不得持有。

provider 侧适配器（可直接绑到上述两个回调）：

- `ApplyDPoPProofHeader(context, headers)`：开关关或 `enable_dpop` 为 false 时直接返回不写头；否则以 `htm = context.http_method`、`htu` = `context.url` **剥掉 query 与 fragment**（`DpopHtu`，防敏感信息落入证明）计算 proof，写入 `headers["DPoP"]`。`ath` 在能取到未过期且 resource 匹配的 access token 时按 RFC 9449 绑定传入（`BuildDPoPProof` 第三参），否则不带。每次调用内部重新签发 → `jti`/`iat` 天然逐请求全新，满足 referee `sep-1932-client-fresh-proof`。
- `ObserveDPoPNonce(dpop_nonce)`：非空且长度 ≤1024 时写入**当前桶**（由最近一次 proof/上下文决定），后续同桶 proof 自动携带该 nonce claim；要显式指定桶用三参数重载，避免跨 origin/token_type 串用。`FileTokenCache` 把完整 P-256 密钥与令牌写在同一份文件（Windows 经 DPAPI），加载失败保留原字段不覆盖。

`use_dpop_nonce` 重试（`RequiresDPoPNonceRetry`，Win32/POSIX 共用）：仅 `attempt == 0`（首轮）且状态码为 **401 或 400**、且 `WWW-Authenticate` 或响应体前 4KB 含 `use_dpop_nonce` 时触发**恰好一次**重试并重算 proof；重试与 `auth_challenge_handler`（401/`insufficient_scope`）及 400 `HeaderMismatch` 刷新共用同一「一次」预算，先命中者占用。响应体扫描做 4KB 上限，防大响应放大开销。

OpenSSL 缺失时 `GenerateKey`/`CreateProof` 抛错的既有失败语义保持不变——`ApplyDPoPProofHeader` **不静默跳过**，异常上抛（无 catch），与 `BuildDPoPProof` 一致；因此该能力**依赖 OpenSSL**。

守护测试：`PerRequestHeadersInjectedOnEveryPost`、`DPoPNonceChallengeRetriesOnceWithFreshProof`、`DPoPNonceRetryBudgetIsSpentOnce`（[StreamableHttpTransportTests.cpp](../../tests/unit/StreamableHttpTransportTests.cpp)）；`DPoPProofHeaderAdapterSkipsWhenDisabled`、`DPoPProofHeaderAdapterStripsQueryAndVariesPerCall`、`DPoPNonceObservationFeedsNextProof`、`DpopNonceBucketsIsolatedByOriginAndTokenType`、`DpopLegacyNonceSetterDelegatesToCurrentBucket`、`DpopKeyRestoredFromCacheAcrossProviderRestart`、`RegisterWithPolicyOmitsDpopJktByDefault`、`ProviderRegistersDpopJktFromCachedKey`、`GeneratedDpopKeyPassesValidation`（[OAuthTests.cpp](../../tests/unit/OAuthTests.cpp)）；密钥持久化与失配拒载见 `DpopKeyValidationAcceptsP256AndRejectsMismatch`、`DpopKeyPersistsAcrossInstances`、`MismatchedDpopKeyRejectedAndOriginalKept`（[FileTokenCacheTests.cpp](../../tests/unit/FileTokenCacheTests.cpp)）。

## 遗留

- `RegisterClient` 已在 `enable_dpop` 时发送 `dpop_jkt`（见上节）；referee（`@modelcontextprotocol/conformance@0.2.0`）**全包不含 `dpop_jkt` 字样、`/register` handler 直接忽略未知字段**，故 conformance 的 `auth/dpop` 场景仍不检查该字段，无法由 referee 覆盖验证，守护用例通过注入已校验密钥在无 OpenSSL 构建下验证注册体。本机安装 OpenSSL 4.1.1 并修复内置 P-256 Jacobian 倍点公式后，`GenerateKey` 与 `ValidateKey` 对随机密钥全部匹配，conformance client modern **469 passed / 0 failed**（`auth/client-credentials-jwt` 7/0、`auth/dpop` 13/0、`auth/dpop-nonce` 15/0）。声明 `dpop_bound_access_tokens` 亦未实现（referee 元数据里刻意不广播该字段）

## 相关页面

- [/concepts/oauth.md](/concepts/oauth.md) — 客户端授权流与服务端 Bearer 资源服务器
- [/transports/streamable-http.md](/transports/streamable-http.md) — 校验门所在的请求入口
- [/concepts/experimental-flags.md](/concepts/experimental-flags.md) — 开关两态语义
- [include/mcp/ext/DPoP.hpp](../../include/mcp/ext/DPoP.hpp) — 原语公开声明