#pragma once
#include <mcp/client/auth/TokenCache.hpp>
#include <mcp/client/auth/OAuthClientProvider.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mcp {

enum class OAuthFlowKind {
    BrowserInteractive,
    MultiUserWeb,
    ServiceCredentials,
    ExistingToken,
};

struct OAuthFlowOptions {
    OAuthFlowKind kind{OAuthFlowKind::BrowserInteractive};
    std::string server_url;
    std::optional<std::string> redirect_uri;
    std::optional<std::string> client_id;
    std::optional<std::string> client_secret;
    std::vector<std::string> scopes;
    std::optional<std::string> resource;
    std::shared_ptr<ITokenCache> token_cache;
    std::optional<std::string> token_cache_path;
    std::optional<TokenContainer> existing_token;
    std::function<void(std::string_view url)> authorization_redirect_handler;
    std::function<std::optional<AuthorizationCodeResult>()> authorization_code_callback;
    std::function<void(const TokenContainer&)> token_update_handler;
    bool auto_refresh{true};
    int64_t refresh_margin_ms{60000};
    std::optional<bool> allow_legacy_metadata_fallback;
};

} // namespace mcp
