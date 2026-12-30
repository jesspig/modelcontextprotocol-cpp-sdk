#include "TestServerUtil.hpp"

#include <mcp/ProtocolVersion.hpp>
#include <mcp/client/McpClient.hpp>
#include <mcp/client/auth/OAuthClientProvider.hpp>
#include <mcp/client/auth/OAuthFlowClient.hpp>
#include <mcp/http/HttpServer.hpp>
#include <mcp/server/McpServer.hpp>
#include <mcp/transport/InMemoryTransport.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace mcp;

namespace {

std::string CapturedState(std::string_view url) {
    const size_t pos = url.find("state=");
    if (pos == std::string::npos) return {};
    size_t end = url.find_first_of('&', pos);
    if (end == std::string::npos) end = url.size();
    return std::string(url.substr(pos + 6, end - pos - 6));
}

std::string DecodeSpaces(std::string_view text) {
    std::string out(text);
    size_t pos = 0;
    while ((pos = out.find("%20", pos)) != std::string::npos) {
        out.replace(pos, 3, " ");
        pos += 1;
    }
    for (char& c : out) {
        if (c == '+') c = ' ';
    }
    return out;
}

struct RecoveryAs {
    uint16_t port;
    HttpServer server;
    std::string issuer;
    std::string prm_url;
    std::atomic<int> token_requests{0};
    std::atomic<int> code_requests{0};
    std::atomic<int> refresh_failures{0};
    std::atomic<int> refresh_delay_ms{0};
    std::string last_auth_scope;
    std::mutex scope_mutex;

    explicit RecoveryAs(uint16_t base_port)
        : port(PickFreePort(base_port)), server(port) {
        issuer = "http://127.0.0.1:" + std::to_string(port);
        prm_url = issuer + "/.well-known/oauth-protected-resource";
        server.SetHandler("GET", "/.well-known/oauth-authorization-server",
            [this](const HttpRequest&, HttpResponse& resp) {
                resp.body = "{\"issuer\":\"" + issuer +
                    "\",\"authorization_endpoint\":\"" + issuer + "/authorize" +
                    "\",\"token_endpoint\":\"" + issuer + "/token" +
                    "\",\"registration_endpoint\":\"" + issuer + "/register" +
                    "\",\"response_types_supported\":[\"code\"]," +
                    "\"grant_types_supported\":[\"authorization_code\",\"refresh_token\"]," +
                    "\"code_challenge_methods_supported\":[\"S256\"]," +
                    "\"token_endpoint_auth_methods_supported\":[\"none\"]}";
            });
        server.SetHandler("GET", "/.well-known/oauth-protected-resource",
            [this](const HttpRequest&, HttpResponse& resp) {
                resp.body = "{\"issuer\":\"" + issuer +
                    "\",\"authorization_endpoint\":\"" + issuer + "/authorize" +
                    "\",\"token_endpoint\":\"" + issuer + "/token" +
                    "\",\"resource\":\"" + issuer +
                    "\",\"authorization_servers\":[\"" + issuer +
                    "\"],\"scopes_supported\":[\"a\",\"b\",\"c\"]}";
            });
        server.SetHandler("POST", "/token",
            [this](const HttpRequest& req, HttpResponse& resp) {
                if (req.body.find("grant_type=refresh_token") != std::string::npos) {
                    ++token_requests;
                    const int delay = refresh_delay_ms.load();
                    if (delay > 0)
                        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
                    if (refresh_failures.load() > 0) {
                        --refresh_failures;
                        resp.status_code = 400;
                        resp.body = R"({"error":"invalid_grant"})";
                        return;
                    }
                    resp.body = "{\"access_token\":\"recovered-token\"," +
                        std::string("\"refresh_token\":\"recovered-refresh\",") +
                        "\"token_type\":\"Bearer\",\"expires_in\":3600," +
                        "\"scope\":\"a b c\",\"iss\":\"" + issuer + "\"}";
                    return;
                }
                if (req.body.find("grant_type=authorization_code") != std::string::npos) {
                    ++code_requests;
                    const size_t scope_pos = req.body.find("scope=");
                    std::string scope;
                    if (scope_pos != std::string::npos) {
                        size_t end = req.body.find('&', scope_pos);
                        if (end == std::string::npos) end = req.body.size();
                        scope = DecodeSpaces(req.body.substr(scope_pos + 6,
                            end - scope_pos - 6));
                    }
                    {
                        std::lock_guard<std::mutex> lock(scope_mutex);
                        last_auth_scope = scope;
                    }
                    const std::string effective_scope = scope.empty() ? "a b" : scope;
                    resp.body = "{\"access_token\":\"stepped-up-token\"," +
                        std::string("\"refresh_token\":\"stepped-refresh\",") +
                        "\"token_type\":\"Bearer\",\"expires_in\":3600," +
                        "\"scope\":\"" + effective_scope +
                        "\",\"iss\":\"" + issuer + "\"}";
                    return;
                }
                resp.status_code = 400;
                resp.body = R"({"error":"unsupported_grant_type"})";
            });
        server.Start();
        if (!WaitUntilReady(port)) throw std::runtime_error("recovery AS not ready");
    }

    std::string Challenge(std::string_view params) const {
        return "Bearer " + std::string(params) + ", resource_metadata=\"" + prm_url + "\"";
    }

    std::string AuthScope() {
        std::lock_guard<std::mutex> lock(scope_mutex);
        return last_auth_scope;
    }
};

TokenContainer MakeToken(std::string_view access, std::string_view refresh,
                         int64_t expires_at, std::vector<std::string> scopes) {
    TokenContainer token;
    token.access_token = std::string(access);
    token.refresh_token = std::string(refresh);
    token.expires_at = expires_at;
    token.scopes = std::move(scopes);
    return token;
}

OAuthClientOptions MakeOptions(const RecoveryAs& as,
    const std::shared_ptr<ITokenCache>& cache,
    std::atomic<bool>* deny = nullptr,
    std::string* captured_state = nullptr,
    std::string* captured_url = nullptr)
{
    OAuthClientOptions options;
    options.server_url = as.issuer;
    options.client_id = "recovery-client";
    options.redirect_uri = "http://127.0.0.1/callback";
    options.scopes = {"a"};
    options.token_cache = cache;
    options.authorization_redirect_handler =
        [captured_state, captured_url](std::string_view url) {
            if (captured_state) *captured_state = CapturedState(url);
            if (captured_url) *captured_url = std::string(url);
        };
    options.authorization_code_callback =
        [deny, captured_state]() -> std::optional<AuthorizationCodeResult> {
            if (deny && deny->load()) return std::nullopt;
            return AuthorizationCodeResult{"code-1",
                captured_state ? *captured_state : std::string{}, std::nullopt,
                std::nullopt};
        };
    return options;
}

} // namespace

TEST(OAuthRecoveryTest, ExpiredSessionRecoversThroughMetadataChallenge) {
    RecoveryAs as(19100);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("expired-token", "old-refresh", 1, {"a"}));
    OAuthClientProvider provider(MakeOptions(as, cache));

    const auto outcome = provider.RecoverFromChallenge(401,
        as.Challenge("error=\"invalid_token\""));
    EXPECT_EQ(outcome.action, OAuthRecoveryAction::Refreshed);
    EXPECT_EQ(outcome.access_token, "recovered-token");
    EXPECT_EQ(provider.GetAccessToken(), "recovered-token");
    EXPECT_EQ(as.token_requests.load(), 1);
    as.server.Stop();
}

TEST(OAuthRecoveryTest, ConcurrentExpiryIsBoundedSingleFlight) {
    RecoveryAs as(19200);
    as.refresh_delay_ms.store(120);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("expired-token", "old-refresh", 1, {"a"}));
    OAuthClientProvider provider(MakeOptions(as, cache));

    std::vector<std::thread> threads;
    std::vector<OAuthRecoveryOutcome> outcomes(4);
    std::vector<std::string> tokens(2);
    const auto challenge = as.Challenge("error=\"invalid_token\"");
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&provider, &outcomes, &challenge, i] {
            outcomes[i] = provider.RecoverFromChallenge(401, challenge);
        });
    }
    for (int i = 0; i < 2; ++i) {
        threads.emplace_back([&provider, &tokens, i] {
            tokens[i] = provider.GetAccessToken();
        });
    }
    for (auto& t : threads) t.join();
    for (const auto& outcome : outcomes) {
        EXPECT_EQ(outcome.action, OAuthRecoveryAction::Refreshed);
        EXPECT_EQ(outcome.access_token, "recovered-token");
    }
    for (const auto& token : tokens) EXPECT_EQ(token, "recovered-token");
    EXPECT_EQ(as.token_requests.load(), 1);
    as.server.Stop();
}

TEST(OAuthRecoveryTest, InvalidGrantFallsBackToSingleReauthorization) {
    RecoveryAs as(19300);
    as.refresh_failures.store(1);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("expired-token", "old-refresh", 1, {"a"}));
    std::atomic<bool> deny{false};
    std::string state;
    OAuthClientProvider provider(MakeOptions(as, cache, &deny, &state));

    const auto outcome = provider.RecoverFromChallenge(401,
        as.Challenge("error=\"invalid_token\""));
    EXPECT_EQ(outcome.action, OAuthRecoveryAction::Reauthorized);
    EXPECT_EQ(outcome.access_token, "stepped-up-token");
    EXPECT_EQ(as.token_requests.load(), 1);
    EXPECT_EQ(as.code_requests.load(), 1);
    as.server.Stop();
}

TEST(OAuthRecoveryTest, StepUpDenialPreservesTokenAndRetrySucceeds) {
    RecoveryAs as(19400);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("valid-token", "valid-refresh",
        2967301478000LL, {"a"}));
    std::atomic<bool> deny{true};
    std::string state;
    std::string auth_url;
    OAuthClientProvider provider(MakeOptions(as, cache, &deny, &state, &auth_url));
    const auto challenge = as.Challenge(
        "error=\"insufficient_scope\", scope=\"a b\"");

    const auto rejected = provider.RecoverFromChallenge(403, challenge);
    EXPECT_EQ(rejected.action, OAuthRecoveryAction::Rejected);
    EXPECT_EQ(provider.GetAccessToken(), "valid-token");
    EXPECT_EQ(as.code_requests.load(), 0);

    deny.store(false);
    const auto stepped_up = provider.RecoverFromChallenge(403, challenge);
    EXPECT_EQ(stepped_up.action, OAuthRecoveryAction::StepUp);
    EXPECT_EQ(stepped_up.access_token, "stepped-up-token");
    EXPECT_EQ(stepped_up.scopes, (std::vector<std::string>{"a", "b"}));
    EXPECT_EQ(as.code_requests.load(), 1);
    EXPECT_NE(auth_url.find("scope=a+b"), std::string::npos);
    as.server.Stop();
}

TEST(OAuthRecoveryTest, NonRecoverableStatusAndUnsafeMetadataAreRejected) {
    RecoveryAs as(19500);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("valid-token", "valid-refresh",
        2967301478000LL, {"a"}));
    OAuthClientProvider provider(MakeOptions(as, cache));

    EXPECT_EQ(provider.RecoverFromChallenge(500,
        as.Challenge("error=\"invalid_token\"")).action,
        OAuthRecoveryAction::Rejected);
    EXPECT_EQ(provider.RecoverFromChallenge(401,
        "Bearer error=\"invalid_token\", "
        "resource_metadata=\"http://example.invalid/metadata\"").action,
        OAuthRecoveryAction::Rejected);
    EXPECT_EQ(as.token_requests.load(), 0);
    EXPECT_EQ(provider.GetAccessToken(), "valid-token");
    as.server.Stop();
}

TEST(OAuthRecoveryTest, BatteriesIncludedClientDelegatesChallengeRecovery) {
    RecoveryAs as(19600);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("expired-token", "old-refresh", 1, {"a"}));
    OAuthFlowOptions options;
    options.kind = OAuthFlowKind::ExistingToken;
    options.server_url = as.issuer;
    options.client_id = "recovery-client";
    options.token_cache = cache;
    OAuthFlowClient client(options);

    const auto outcome = client.RecoverFromChallenge(401,
        as.Challenge("error=\"invalid_token\""));
    EXPECT_EQ(outcome.action, OAuthRecoveryAction::Refreshed);
    EXPECT_EQ(client.GetAccessToken(), "recovered-token");
    EXPECT_EQ(as.token_requests.load(), 1);
    as.server.Stop();
}

TEST(OAuthRecoveryTest, McpClientChallengeHandlerReturnsSchemeQualifiedHeader) {
    RecoveryAs as(19650);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("expired-token", "old-refresh", 1, {"a"}));
    OAuthFlowOptions flow_options;
    flow_options.kind = OAuthFlowKind::ExistingToken;
    flow_options.server_url = as.issuer;
    flow_options.client_id = "recovery-client";
    flow_options.token_cache = cache;
    auto flow = std::make_shared<OAuthFlowClient>(flow_options);

    ClientOptions client_options;
    client_options.oauth_flow_client = flow;
    auto pair = InMemoryTransport::CreatePair();
    ServerOptions server_options;
    server_options.protocol_version = std::string(kLatestProtocolVersion);
    auto server = McpServer::Create(std::move(pair.server), server_options);
    auto client = McpClient::Create(std::move(pair.client), client_options);

    const auto header = client->MakeAuthChallengeHandler()(
        as.Challenge("error=\"invalid_token\""));
    EXPECT_EQ(header, "Bearer recovered-token");
    EXPECT_EQ(flow->GetAuthorizationHeader(), "Bearer recovered-token");
    EXPECT_EQ(as.token_requests.load(), 1);

    client->Close();
    server->Close();
    as.server.Stop();
}

TEST(OAuthRecoveryTest, McpClientChallengeHandlerPreservesInsufficientScopeFlow) {
    RecoveryAs as(19660);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("valid-token", "valid-refresh",
        4102444800000, {"a"}));
    std::string state;
    std::string auth_url;
    OAuthFlowOptions flow_options;
    flow_options.kind = OAuthFlowKind::ExistingToken;
    flow_options.server_url = as.issuer;
    flow_options.client_id = "recovery-client";
    flow_options.scopes = {"a"};
    flow_options.redirect_uri = "http://127.0.0.1/callback";
    flow_options.token_cache = cache;
    flow_options.authorization_redirect_handler =
        [&state, &auth_url](std::string_view url) {
            state = CapturedState(url);
            auth_url = std::string(url);
        };
    flow_options.authorization_code_callback =
        [&state]() -> std::optional<AuthorizationCodeResult> {
            return AuthorizationCodeResult{"code-1", state, std::nullopt,
                std::nullopt};
        };
    auto flow = std::make_shared<OAuthFlowClient>(flow_options);

    ClientOptions client_options;
    client_options.oauth_flow_client = flow;
    auto pair = InMemoryTransport::CreatePair();
    ServerOptions server_options;
    server_options.protocol_version = std::string(kLatestProtocolVersion);
    auto server = McpServer::Create(std::move(pair.server), server_options);
    auto client = McpClient::Create(std::move(pair.client), client_options);

    const auto header = client->MakeAuthChallengeHandler()(
        as.Challenge("error=\"insufficient_scope\", scope=\"a b\""));
    EXPECT_EQ(header, "Bearer stepped-up-token");
    EXPECT_EQ(as.code_requests.load(), 1);
    EXPECT_NE(auth_url.find("scope=a+b"), std::string::npos);

    client->Close();
    server->Close();
    as.server.Stop();
}

TEST(OAuthRecoveryTest, UppercaseResourceMetadataParamIsAccepted) {
    RecoveryAs as(19670);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("expired-token", "old-refresh", 1, {"a"}));
    OAuthClientProvider provider(MakeOptions(as, cache));
    const auto challenge = "Bearer error=\"invalid_token\", RESOURCE_METADATA=\""
        + as.prm_url + "\"";

    EXPECT_TRUE(provider.HandleAuthChallenge(challenge));
    const auto outcome = provider.RecoverFromChallenge(401, challenge);
    EXPECT_EQ(outcome.action, OAuthRecoveryAction::Refreshed);
    EXPECT_EQ(outcome.access_token, "recovered-token");
    EXPECT_EQ(as.token_requests.load(), 1);
    as.server.Stop();
}

TEST(OAuthRecoveryTest, ConcurrentAccessTokenRefreshUpdatesFollowerRecoveryAction) {
    RecoveryAs as(19680);
    as.refresh_delay_ms.store(120);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("expired-token", "old-refresh", 1, {"a"}));
    OAuthClientProvider provider(MakeOptions(as, cache));

    std::string leader_token;
    std::thread leader([&provider, &leader_token] {
        leader_token = provider.GetAccessToken();
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const auto outcome = provider.RecoverFromChallenge(401,
        as.Challenge("error=\"invalid_token\""));
    leader.join();

    EXPECT_EQ(leader_token, "recovered-token");
    EXPECT_EQ(outcome.action, OAuthRecoveryAction::Refreshed);
    EXPECT_EQ(outcome.access_token, "recovered-token");
    EXPECT_EQ(as.token_requests.load(), 1);
    as.server.Stop();
}

TEST(OAuthRecoveryTest, FlowClientRedactsPersistedDpopPrivateKey) {
    RecoveryAs as(19690);
    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreTokens(MakeToken("valid-token", "valid-refresh",
        4102444800000, {"a"}));
    cache->StoreDpopKey({"dpop-x", "dpop-y", "recovery-dpop-scalar"});
    OAuthFlowOptions options;
    options.kind = OAuthFlowKind::ExistingToken;
    options.server_url = as.issuer;
    options.client_id = "recovery-client";
    options.token_cache = cache;
    OAuthFlowClient client(options);

    const std::string redacted = client.RedactSecrets(
        "d=recovery-dpop-scalar tok=valid-token");
    EXPECT_EQ(redacted.find("recovery-dpop-scalar"), std::string::npos);
    EXPECT_EQ(redacted.find("valid-token"), std::string::npos);
    EXPECT_NE(redacted.find("<redacted>"), std::string::npos);
    as.server.Stop();
}
