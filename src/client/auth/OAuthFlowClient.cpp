#include <mcp/client/auth/OAuthFlowClient.hpp>

#include <mcp/McpError.hpp>
#include <mcp/client/auth/FileOAuthStore.hpp>

#include <algorithm>
#include <cctype>
#include <utility>

namespace mcp {
namespace {

void ReplaceSecret(std::string& text, std::string_view marker) {
    if (marker.empty()) return;
    size_t pos = 0;
    while ((pos = text.find(marker, pos)) != std::string::npos) {
        if (text.compare(pos, marker.size(), marker) != 0) { pos += marker.size(); continue; }
        const size_t start = pos + marker.size();
        size_t end = start;
        while (end < text.size() && text[end] != ' ' && text[end] != '\t' &&
               text[end] != '\r' && text[end] != '\n' && text[end] != '&' &&
               text[end] != '"' && text[end] != '\'' && text[end] != ',' &&
               text[end] != ';') {
            ++end;
        }
        text.replace(start, end - start, "<redacted>");
        pos = start + std::string("<redacted>").size();
    }
}

std::string RedactMarkers(std::string_view text) {
    std::string out(text);
    ReplaceSecret(out, "Bearer ");
    ReplaceSecret(out, "access_token=");
    ReplaceSecret(out, "refresh_token=");
    ReplaceSecret(out, "client_secret=");
    ReplaceSecret(out, "refresh=");
    return out;
}

} // namespace

OAuthFlowClient::OAuthFlowClient(OAuthFlowOptions options)
    : options_(std::move(options)) {
    if (options_.token_cache) {
        cache_ = options_.token_cache;
    } else if (options_.token_cache_path.has_value()) {
        cache_ = std::make_shared<FileOAuthStore>(*options_.token_cache_path);
    } else {
        cache_ = std::make_shared<InMemoryTokenCache>();
    }
}

OAuthClientOptions OAuthFlowClient::BuildProviderOptions() const {
    OAuthClientOptions opts;
    opts.server_url = options_.server_url;
    opts.redirect_uri = options_.redirect_uri.value_or("");
    opts.client_id = options_.client_id;
    opts.client_secret = options_.client_secret;
    opts.scopes = options_.scopes;
    opts.resource = options_.resource;
    opts.token_cache = cache_;
    opts.allow_legacy_metadata_fallback = true;
    opts.authorization_redirect_handler = options_.authorization_redirect_handler;
    opts.authorization_code_callback = options_.authorization_code_callback;
    opts.token_update_handler = options_.token_update_handler;
    return opts;
}

OAuthClientProvider& OAuthFlowClient::EnsureProvider() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!provider_) provider_ = std::make_unique<OAuthClientProvider>(BuildProviderOptions());
    return *provider_;
}

bool OAuthFlowClient::Authenticate() {
    switch (options_.kind) {
        case OAuthFlowKind::ServiceCredentials: {
            if (!options_.client_id.has_value() || options_.client_id->empty() ||
                !options_.client_secret.has_value() || options_.client_secret->empty()) {
                throw McpError(McpErrorCode::InvalidParams,
                    "service credentials require client_id and client_secret");
            }
            if (options_.authorization_code_callback) {
                throw McpError(McpErrorCode::InvalidParams,
                    "service credentials reject interactive authorization callback");
            }
            return EnsureProvider().AuthenticateClientCredentials();
        }
        case OAuthFlowKind::ExistingToken: {
            TokenContainer token;
            if (options_.existing_token.has_value()) {
                token = *options_.existing_token;
                cache_->StoreTokens(token);
            } else if (auto cached = cache_->GetTokens()) {
                token = *cached;
            } else {
                return false;
            }
            if (token.access_token.empty()) return false;
            if (options_.auto_refresh && !token.refresh_token.empty() &&
                (token.IsExpired() || token.WillExpireSoon(options_.refresh_margin_ms))) {
                return RefreshTokens();
            }
            return true;
        }
        case OAuthFlowKind::BrowserInteractive:
        case OAuthFlowKind::MultiUserWeb: {
            if (!options_.redirect_uri.has_value() || options_.redirect_uri->empty()) {
                throw McpError(McpErrorCode::InvalidParams, "redirect_uri is required");
            }
            if (!options_.authorization_code_callback) {
                throw McpError(McpErrorCode::InvalidParams,
                    "authorization_code_callback is required");
            }
            if (options_.kind == OAuthFlowKind::MultiUserWeb &&
                !options_.token_cache && !options_.token_cache_path.has_value()) {
                throw McpError(McpErrorCode::InvalidParams,
                    "multi-user web flow requires a per-user token store");
            }
            return EnsureProvider().Authenticate();
        }
    }
    return false;
}

std::string OAuthFlowClient::GetAccessToken() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (provider_) return provider_->GetAccessToken();
    }
    const auto cached = cache_->GetTokens();
    if (!cached.has_value()) return {};
    if (options_.auto_refresh && !cached->refresh_token.empty() &&
        (cached->IsExpired() || cached->WillExpireSoon(options_.refresh_margin_ms))) {
        return EnsureProvider().GetAccessToken();
    }
    return cached->access_token;
}

std::string OAuthFlowClient::GetAuthorizationHeader() const {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (provider_) return provider_->GetAuthorizationHeader();
    }
    const auto cached = cache_->GetTokens();
    if (!cached || cached->access_token.empty()) return {};
    return "Bearer " + cached->access_token;
}

bool OAuthFlowClient::RefreshTokens() {
    return EnsureProvider().RefreshTokens();
}

std::vector<std::string> OAuthFlowClient::MissingScopes(
    const std::vector<std::string>& required_scopes) const {
    const auto cached = cache_->GetTokens();
    std::vector<std::string> missing;
    for (const auto& scope : required_scopes) {
        const bool present = cached.has_value() &&
            std::find(cached->scopes.begin(), cached->scopes.end(), scope) != cached->scopes.end();
        if (!present && std::find(missing.begin(), missing.end(), scope) == missing.end()) {
            missing.push_back(scope);
        }
    }
    return missing;
}

bool OAuthFlowClient::StepUp(const std::vector<std::string>& required_scopes) {
    const auto missing = MissingScopes(required_scopes);
    if (missing.empty()) return true;
    return EnsureProvider().StepUpAuthorization(missing);
}

OAuthRecoveryOutcome OAuthFlowClient::RecoverFromChallenge(
    int status_code, std::string_view www_authenticate) {
    return EnsureProvider().RecoverFromChallenge(status_code, www_authenticate);
}

std::string OAuthFlowClient::Redact(std::string_view text) {
    return RedactMarkers(text);
}

std::string OAuthFlowClient::RedactSecrets(std::string_view text) const {
    std::string out = RedactMarkers(text);
    if (const auto cached = cache_->GetTokens()) {
        if (!cached->access_token.empty()) {
            size_t pos = 0;
            while ((pos = out.find(cached->access_token, pos)) != std::string::npos) {
                out.replace(pos, cached->access_token.size(), "<redacted>");
                pos += std::string("<redacted>").size();
            }
        }
        if (!cached->refresh_token.empty()) {
            size_t pos = 0;
            while ((pos = out.find(cached->refresh_token, pos)) != std::string::npos) {
                out.replace(pos, cached->refresh_token.size(), "<redacted>");
                pos += std::string("<redacted>").size();
            }
        }
    }
    if (options_.client_secret.has_value() && !options_.client_secret->empty()) {
        size_t pos = 0;
        while ((pos = out.find(*options_.client_secret, pos)) != std::string::npos) {
            out.replace(pos, options_.client_secret->size(), "<redacted>");
            pos += std::string("<redacted>").size();
        }
    }
    return out;
}

void OAuthFlowClient::Revoke() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (provider_) provider_->Revoke();
    else cache_->ClearTokens();
}

} // namespace mcp
