#include "TestServerUtil.hpp"

#include <mcp/McpError.hpp>
#include <mcp/client/auth/OAuthFlowClient.hpp>
#include <mcp/client/auth/FileOAuthStore.hpp>
#include <mcp/http/HttpServer.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace mcp;

namespace {

std::string ExtractState(std::string_view url) {
    const size_t pos = url.find("state=");
    if (pos == std::string::npos) return {};
    size_t end = url.find_first_of("&", pos);
    if (end == std::string::npos) end = url.size();
    return std::string(url.substr(pos + 6, end - pos - 6));
}

std::filesystem::path StoreBase() {
    static const std::filesystem::path base =
        std::filesystem::temp_directory_path() / "mcp_oauth_flow_client_tests";
    std::filesystem::create_directories(base);
    return base;
}

struct LocalAs {
    uint16_t port;
    mcp::HttpServer server;
    std::string issuer;
    std::atomic<int> token_requests{0};
    std::atomic<int> last_scope_step{0};
    std::string last_grant;
    std::mutex grant_mutex;

    explicit LocalAs(uint16_t base_port)
        : port(PickFreePort(base_port)), server(port) {
        issuer = "http://127.0.0.1:" + std::to_string(port);
        server.SetHandler("GET", "/.well-known/oauth-protected-resource",
            [this](const mcp::HttpRequest&, mcp::HttpResponse& resp) {
                resp.body = "{\"resource\":\"" + issuer +
                    "\",\"authorization_servers\":[\"" + issuer +
                    "\"],\"scopes_supported\":[\"a\",\"b\",\"c\"]}";
            });
        server.SetHandler("GET", "/.well-known/oauth-authorization-server",
            [this](const mcp::HttpRequest&, mcp::HttpResponse& resp) {
                resp.body = "{\"issuer\":\"" + issuer +

                    "\",\"authorization_endpoint\":\"" + issuer + "/authorize" +

                    "\",\"token_endpoint\":\"" + issuer + "/token" +

                    "\",\"registration_endpoint\":\"" + issuer + "/register" +

                    "\",\"response_types_supported\":[\"code\"]," +

                    "\"grant_types_supported\":[\"authorization_code\",\"client_credentials\",\"refresh_token\"]," +

                    "\"code_challenge_methods_supported\":[\"S256\"]," +

                    "\"token_endpoint_auth_methods_supported\":[\"none\",\"client_secret_post\"]}";
            });
        server.SetHandler("POST", "/register",
            [](const mcp::HttpRequest&, mcp::HttpResponse& resp) {
                resp.body = R"({"client_id":"dynamic-client"})";
            });
        server.SetHandler("POST", "/token",
            [this](const mcp::HttpRequest& req, mcp::HttpResponse& resp) {
                ++token_requests;
                {
                    std::lock_guard<std::mutex> lock(grant_mutex);
                    if (req.body.find("grant_type=client_credentials") != std::string::npos)
                        last_grant = "client_credentials";
                    else if (req.body.find("grant_type=refresh_token") != std::string::npos)
                        last_grant = "refresh_token";
                    else last_grant = "authorization_code";
                }
                if (req.body.find("grant_type=client_credentials") != std::string::npos) {
                    resp.body = "{\"access_token\":\"m2m-token\",\"token_type\":\"Bearer\","
                        "\"expires_in\":3600,\"iss\":\"" + issuer + "\"}";
                } else {
                    const bool refresh = req.body.find("grant_type=refresh_token") != std::string::npos;
                    resp.body = "{\"access_token\":\"fresh-token\",\"refresh_token\":\"new-refresh\","
                        "\"token_type\":\"Bearer\",\"expires_in\":3600,\"scope\":\"" +
                        std::string(refresh ? "a b c" : "a") +
                        "\",\"iss\":\"" + issuer + "\"}";
                }
            });
        server.Start();
        if (!WaitUntilReady(port)) throw std::runtime_error("local AS not ready");
    }
};

} // namespace

TEST(OAuthFlowClientTest, FileOAuthStoreIsolatesUsersAndRedactsSecrets) {
    const auto base = StoreBase() / "store";
    std::filesystem::remove_all(base);
    FileOAuthStore alice(base, "alice");
    FileOAuthStore bob(base, "bob");
    EXPECT_NE(alice.Path(), bob.Path());
    TokenContainer token;
    token.access_token = "secret-access";
    token.refresh_token = "secret-refresh";
    token.scopes = {"a"};
    token.expires_at = 5736432860LL;
    alice.StoreTokens(token);
    FileOAuthStore reopened(base, "alice");
    const auto loaded = reopened.GetTokens();
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->access_token, "secret-access");
    EXPECT_FALSE(bob.GetTokens().has_value());
    reopened.ClearTokens();
    EXPECT_FALSE(FileOAuthStore(base, "alice").GetTokens().has_value());
    EXPECT_EQ(OAuthFlowClient::Redact("Bearer secret-access refresh=secret-refresh"),
              "Bearer <redacted> refresh=<redacted>");
}

TEST(OAuthFlowClientTest, ServiceCredentialsEntry) {
    LocalAs as(18600);
    OAuthFlowOptions options;
    options.kind = OAuthFlowKind::ServiceCredentials;
    options.server_url = as.issuer;
    options.client_id = "svc-client";
    options.client_secret = "svc-secret";
    OAuthFlowClient client(options);
    ASSERT_TRUE(client.Authenticate());
    EXPECT_EQ(client.GetAccessToken(), "m2m-token");
    EXPECT_EQ(client.RedactSecrets("token=m2m-token"), "token=<redacted>");
    as.server.Stop();
}

TEST(OAuthFlowClientTest, ExistingTokenAutoRefreshIsSingleFlight) {
    LocalAs as(18700);
    const auto base = StoreBase() / "existing";
    std::filesystem::remove_all(base);
    auto store = std::make_shared<FileOAuthStore>(base, "alice");
    TokenContainer expired;
    expired.access_token = "expired-token";
    expired.refresh_token = "old-refresh";
    expired.expires_at = 1;
    expired.scopes = {"a"};
    store->StoreTokens(expired);

    OAuthFlowOptions options;
    options.kind = OAuthFlowKind::ExistingToken;
    options.server_url = as.issuer;
    options.client_id = "existing-client";
    options.token_cache = store;
    OAuthFlowClient client(options);
    ASSERT_TRUE(client.Authenticate());
    std::vector<std::thread> threads;
    std::vector<std::string> results(4);
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&client, &results, i] { results[i] = client.GetAccessToken(); });
    }
    for (auto& t : threads) t.join();
    for (const auto& token : results) EXPECT_EQ(token, "fresh-token");
    EXPECT_EQ(as.token_requests.load(), 1);
    as.server.Stop();
}

TEST(OAuthFlowClientTest, BrowserInteractiveAndMultiUserWebEntries) {
    LocalAs as(18800);
    const auto base = StoreBase() / "users";
    std::filesystem::remove_all(base);
    for (const auto& user : {"alice", "bob"}) {
        OAuthFlowOptions options;
        options.kind = OAuthFlowKind::BrowserInteractive;
        options.server_url = as.issuer;
        options.redirect_uri = "http://127.0.0.1/callback";
        options.client_id = "browser-client";
        options.scopes = {"a"};
        options.token_cache = std::make_shared<FileOAuthStore>(base, user);
        std::string captured_state;
        options.authorization_redirect_handler = [&captured_state](std::string_view url) {
            captured_state = ExtractState(url);
        };
        options.authorization_code_callback = [&captured_state]() -> std::optional<AuthorizationCodeResult> {
            return AuthorizationCodeResult{"auth-code", captured_state};
        };
        OAuthFlowClient client(options);
        ASSERT_TRUE(client.Authenticate());
        EXPECT_EQ(client.GetAccessToken(), "fresh-token");
    }
    EXPECT_TRUE(FileOAuthStore(base, "alice").GetTokens().has_value());
    EXPECT_TRUE(FileOAuthStore(base, "bob").GetTokens().has_value());
    as.server.Stop();
}

TEST(OAuthFlowClientTest, StepUpRequestsOnlyMissingScopes) {
    LocalAs as(18900);
    OAuthFlowOptions options;
    options.kind = OAuthFlowKind::BrowserInteractive;
    options.server_url = as.issuer;
    options.redirect_uri = "http://127.0.0.1/callback";
    options.client_id = "step-client";
    options.scopes = {"a"};
    std::string captured_state;
    options.authorization_redirect_handler = [&captured_state](std::string_view url) {
        captured_state = ExtractState(url);
    };
    options.authorization_code_callback = [&captured_state]() -> std::optional<AuthorizationCodeResult> {
        return AuthorizationCodeResult{"auth-code", captured_state};
    };
    OAuthFlowClient client(options);
    ASSERT_TRUE(client.Authenticate());
    EXPECT_EQ(client.MissingScopes({"a", "b", "c"}), (std::vector<std::string>{"b", "c"}));
    EXPECT_TRUE(client.StepUp({"a", "b", "c"}));
    as.server.Stop();
}

TEST(OAuthFlowClientTest, LegacyFallbackEndpointsCompleteAuthorizationFlow) {
    const uint16_t port = PickFreePort(18940);
    HttpServer as(port);
    const std::string issuer = "http://127.0.0.1:" + std::to_string(port);
    std::atomic<int> authorization_requests{0};
    std::atomic<int> token_requests{0};
    as.SetHandler("POST", "/token",
        [&](const HttpRequest& req, HttpResponse& resp) {
            ++token_requests;
            EXPECT_NE(req.body.find("grant_type=authorization_code"), std::string::npos);
            EXPECT_NE(req.body.find("code=legacy-code"), std::string::npos);
            EXPECT_NE(req.body.find("code_verifier="), std::string::npos);
            resp.body = "{\"access_token\":\"legacy-token\",\"token_type\":\"Bearer\","
                "\"expires_in\":3600,\"iss\":\"" + issuer + "\"}";
        });
    as.Start();
    ASSERT_TRUE(WaitUntilReady(port));

    OAuthClientOptions opts;
    opts.server_url = issuer;
    opts.redirect_uri = "http://127.0.0.1/callback";
    opts.client_id = "legacy-client";
    opts.allow_legacy_metadata_fallback = true;
    std::string seen_url;
    opts.authorization_redirect_handler = [&](std::string_view url) {
        ++authorization_requests;
        seen_url = std::string(url);
        EXPECT_EQ(seen_url.rfind(issuer + "/authorize?", 0), 0u);
        EXPECT_NE(seen_url.find("code_challenge_method=S256"), std::string::npos);
    };
    opts.authorization_code_callback = [&]() -> std::optional<AuthorizationCodeResult> {
        return AuthorizationCodeResult{"legacy-code", ExtractState(seen_url), std::nullopt, std::nullopt};
    };
    OAuthClientProvider provider(opts);
    EXPECT_TRUE(provider.Authenticate());
    EXPECT_EQ(authorization_requests.load(), 1);
    EXPECT_EQ(token_requests.load(), 1);
    EXPECT_EQ(provider.GetAccessToken(), "legacy-token");
    as.Stop();
}

TEST(OAuthFlowClientTest, LegacyFallbackDisabledByDefaultInFlowClient) {
    const uint16_t port = PickFreePort(18960);
    HttpServer as(port);
    const std::string issuer = "http://127.0.0.1:" + std::to_string(port);
    std::atomic<int> authorization_requests{0};
    std::atomic<int> token_requests{0};
    as.SetHandler("POST", "/token",
        [&](const HttpRequest& req, HttpResponse& resp) {
            ++token_requests;
            EXPECT_NE(req.body.find("grant_type=authorization_code"), std::string::npos);
            resp.body = "{\"access_token\":\"legacy-token\",\"token_type\":\"Bearer\","
                "\"expires_in\":3600,\"iss\":\"" + issuer + "\"}";
        });
    as.Start();
    ASSERT_TRUE(WaitUntilReady(port));

    OAuthFlowOptions options;
    options.kind = OAuthFlowKind::BrowserInteractive;
    options.server_url = issuer;
    options.redirect_uri = "http://127.0.0.1/callback";
    options.client_id = "legacy-client";
    options.scopes = {"a"};
    std::string seen_url;
    options.authorization_redirect_handler = [&](std::string_view url) {
        ++authorization_requests;
        seen_url = std::string(url);
    };
    options.authorization_code_callback = [&]() -> std::optional<AuthorizationCodeResult> {
        return AuthorizationCodeResult{"legacy-code", ExtractState(seen_url),
            std::nullopt, std::nullopt};
    };
    OAuthFlowClient strict_client(options);
    EXPECT_FALSE(strict_client.Authenticate());
    EXPECT_EQ(authorization_requests.load(), 0);
    EXPECT_EQ(token_requests.load(), 0);

    options.allow_legacy_metadata_fallback = true;
    OAuthFlowClient permissive_client(options);
    EXPECT_TRUE(permissive_client.Authenticate());
    EXPECT_EQ(permissive_client.GetAccessToken(), "legacy-token");
    EXPECT_EQ(authorization_requests.load(), 1);
    EXPECT_EQ(token_requests.load(), 1);
    as.Stop();
}

TEST(OAuthFlowClientTest, RedactsDynamicClientSecretAndDpopPrivateKey) {
    const uint16_t port = PickFreePort(18970);
    HttpServer as(port);
    const std::string issuer = "http://127.0.0.1:" + std::to_string(port);
    as.SetHandler("GET", "/.well-known/oauth-protected-resource",
        [&](const HttpRequest&, HttpResponse& resp) {
            resp.body = "{\"resource\":\"" + issuer +
                "\",\"authorization_servers\":[\"" + issuer + "\"]," +
                "\"scopes_supported\":[\"a\"]}";
        });
    as.SetHandler("GET", "/.well-known/oauth-authorization-server",
        [&](const HttpRequest&, HttpResponse& resp) {
            resp.body = "{\"issuer\":\"" + issuer +
                "\",\"authorization_endpoint\":\"" + issuer + "/authorize" +
                "\",\"token_endpoint\":\"" + issuer + "/token" +
                "\",\"registration_endpoint\":\"" + issuer + "/register" +
                "\",\"response_types_supported\":[\"code\"]," +
                "\"grant_types_supported\":[\"authorization_code\"]," +
                "\"code_challenge_methods_supported\":[\"S256\"]," +
                "\"token_endpoint_auth_methods_supported\":[\"client_secret_post\"]}";
        });
    as.SetHandler("POST", "/register",
        [](const HttpRequest&, HttpResponse& resp) {
            resp.body = R"({"client_id":"dynamic-client","client_secret":"dynamic-secret-value","token_endpoint_auth_method":"client_secret_post"})";
        });
    as.SetHandler("POST", "/token",
        [&](const HttpRequest&, HttpResponse& resp) {
            resp.body = "{\"access_token\":\"dynamic-flow-token\",\"token_type\":\"Bearer\","
                "\"expires_in\":3600,\"iss\":\"" + issuer + "\"}";
        });
    as.Start();
    ASSERT_TRUE(WaitUntilReady(port));

    auto cache = std::make_shared<InMemoryTokenCache>();
    cache->StoreDpopKey({"dpop-x", "dpop-y", "dpop-private-scalar"});
    OAuthFlowOptions options;
    options.kind = OAuthFlowKind::BrowserInteractive;
    options.server_url = issuer;
    options.redirect_uri = "http://127.0.0.1/callback";
    options.scopes = {"a"};
    options.token_cache = cache;
    std::string seen_url;
    options.authorization_redirect_handler = [&](std::string_view url) {
        seen_url = std::string(url);
    };
    options.authorization_code_callback = [&]() -> std::optional<AuthorizationCodeResult> {
        return AuthorizationCodeResult{"auth-code", ExtractState(seen_url),
            std::nullopt, std::nullopt};
    };
    OAuthFlowClient client(options);
    ASSERT_TRUE(client.Authenticate());
    EXPECT_EQ(client.GetAccessToken(), "dynamic-flow-token");

    const std::string raw = "dyn=dynamic-secret-value d=dpop-private-scalar "
        "tok=dynamic-flow-token";
    const std::string redacted = client.RedactSecrets(raw);
    EXPECT_EQ(redacted.find("dynamic-secret-value"), std::string::npos);
    EXPECT_EQ(redacted.find("dpop-private-scalar"), std::string::npos);
    EXPECT_EQ(redacted.find("dynamic-flow-token"), std::string::npos);
    EXPECT_NE(redacted.find("<redacted>"), std::string::npos);
    as.Stop();
}
