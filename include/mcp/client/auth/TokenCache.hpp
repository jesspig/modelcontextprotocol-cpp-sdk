#pragma once
#include <mcp/McpTypes.hpp>
#include <mcp/ext/DPoP.hpp>
#include <mcp/transport/detail/UrlSecurityPolicy.hpp>

#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace mcp {

struct TokenContainer {
    std::string access_token;
    std::string refresh_token;
    std::vector<std::string> scopes;
    int64_t expires_at{0};
    std::string token_type{"Bearer"};
    std::optional<std::string> resource;

    [[nodiscard]] bool IsExpired() const;
    [[nodiscard]] bool WillExpireSoon(int64_t margin_ms = 60000) const;
};

class ITokenCache {
public:
    virtual ~ITokenCache() = default;
    virtual void StoreTokens(const TokenContainer& tokens) = 0;
    [[nodiscard]] virtual std::optional<TokenContainer> GetTokens() = 0;
    virtual void ClearTokens() = 0;

    virtual void StoreBoundIssuer(const std::string& issuer) { (void)issuer; }
    [[nodiscard]] virtual std::optional<std::string> GetBoundIssuer() { return std::nullopt; }

    virtual void StoreDpopKey(const ext::dpop::EcP256Jwk& key) { (void)key; }
    [[nodiscard]] virtual std::optional<ext::dpop::EcP256Jwk> GetDpopKey() { return std::nullopt; }
    virtual void ClearDpopKey() {}
};

class InMemoryTokenCache : public ITokenCache {
public:
    void StoreTokens(const TokenContainer& tokens) override;
    std::optional<TokenContainer> GetTokens() override;
    void ClearTokens() override;
    void StoreBoundIssuer(const std::string& issuer) override;
    std::optional<std::string> GetBoundIssuer() override;
    void StoreDpopKey(const ext::dpop::EcP256Jwk& key) override;
    std::optional<ext::dpop::EcP256Jwk> GetDpopKey() override;
    void ClearDpopKey() override;
private:
    std::optional<TokenContainer> tokens_;
    std::optional<std::string> bound_issuer_;
    std::optional<ext::dpop::EcP256Jwk> dpop_key_;
    std::mutex mutex_;
};

struct OAuthMetadata {
    std::string issuer;
    std::string authorization_endpoint;
    std::string token_endpoint;
    std::optional<std::string> revocation_endpoint;
    std::optional<std::string> registration_endpoint;
    std::optional<std::string> jwks_uri;
    std::optional<std::string> resource;
    std::vector<std::string> scopes_supported;
    std::vector<std::string> response_types_supported;
    std::vector<std::string> grant_types_supported;
    std::vector<std::string> code_challenge_methods_supported;
    std::vector<std::string> token_endpoint_auth_methods_supported;
    bool authorization_response_iss_parameter_supported{false};

    [[nodiscard]] static std::optional<OAuthMetadata> Discover(
        std::string_view server_url,
        bool allow_legacy_fallback = false,
        std::optional<std::string_view> expected_resource = std::nullopt);

    [[nodiscard]] static std::optional<OAuthMetadata> DiscoverWithPolicy(
        std::string_view server_url,
        bool allow_legacy_fallback,
        std::optional<std::string_view> expected_resource,
        std::shared_ptr<const mcp::detail::net::UrlSecurityPolicy> policy);
};

struct OAuthTokenResponse {
    std::string access_token;
    std::optional<std::string> refresh_token;
    int64_t expires_in{3600};
    std::string token_type{"Bearer"};
    std::optional<std::string> scope;
};

struct ClientRegistrationInfo {
    std::string client_id;
    std::optional<std::string> client_secret;
    std::optional<std::string> token_endpoint_auth_method;
    std::vector<std::string> grant_types;
    std::vector<std::string> redirect_uris;

    [[nodiscard]] static std::optional<ClientRegistrationInfo> Register(
        std::string_view registration_endpoint,
        std::string_view redirect_uri,
        std::string_view client_name,
        std::string_view application_type = "native");

    [[nodiscard]] static std::optional<ClientRegistrationInfo> RegisterWithPolicy(
        std::string_view registration_endpoint,
        std::string_view redirect_uri,
        std::string_view client_name,
        std::string_view application_type,
        std::shared_ptr<const mcp::detail::net::UrlSecurityPolicy> policy,
        bool declare_refresh_token_grant = false,
        std::optional<std::string_view> dpop_jkt = std::nullopt);
};

} // namespace mcp
