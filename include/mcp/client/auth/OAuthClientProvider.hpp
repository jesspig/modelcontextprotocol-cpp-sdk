#pragma once
#include <mcp/Export.hpp>
#include <mcp/JsonValue.hpp>
#include <mcp/client/auth/TokenCache.hpp>
#include <mcp/ext/DPoP.hpp>
#include <mcp/McpTypes.hpp>
#include <mcp/transport/StreamableHttpClientTransport.hpp>
#include <mcp/transport/detail/UrlSecurityPolicy.hpp>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace mcp {

struct AuthorizationCodeResult {
    std::string code;
    std::string state;
    std::optional<std::string> iss;
    std::optional<std::string> error;
};

struct OAuthClientOptions {
    std::string server_url;
    std::string redirect_uri;
    std::optional<std::string> client_id;
    std::optional<std::string> client_secret;
    std::vector<std::string> scopes;
    std::function<std::vector<std::string>(const std::vector<std::string>&)> scope_filter;
    std::shared_ptr<ITokenCache> token_cache;
    std::optional<std::string> resource;
    std::string application_type{"native"};
    bool enable_dpop{false};
    std::optional<std::string> private_key_pem;
    std::string signing_algorithm{"ES256"};
    std::function<int64_t()> client_assertion_clock_seconds;
    std::vector<std::string> allowed_authorization_server_origins;
    bool require_iss_when_advertised{true};
    bool require_pkce_metadata{true};
    std::optional<bool> request_offline_access{std::nullopt};
    bool allow_legacy_metadata_fallback{false};

    std::function<void(std::string_view url)> authorization_redirect_handler;
    std::function<std::optional<AuthorizationCodeResult>()> authorization_code_callback;
    std::function<void(const TokenContainer&)> token_update_handler;

    std::optional<std::vector<std::string>> outbound_origin_allowlist;
    std::vector<std::pair<std::string, std::uint16_t>> loopback_port_exceptions;
    std::shared_ptr<mcp::detail::net::IUrlSecurityResolver> dns_resolver;
    bool allow_cross_origin_redirect{false};
};

enum class OAuthRecoveryAction {
    Refreshed,
    Reauthorized,
    StepUp,
    Rejected,
    Failed,
};

struct OAuthRecoveryOutcome {
    OAuthRecoveryAction action{OAuthRecoveryAction::Failed};
    std::string access_token;
    std::vector<std::string> scopes;
};

class OAuthClientProvider {
public:
    explicit OAuthClientProvider(OAuthClientOptions options);
    ~OAuthClientProvider();

    [[nodiscard]] static bool IsSecureEndpoint(std::string_view url);

    [[nodiscard]] static bool IsSameOrigin(std::string_view lhs, std::string_view rhs);

    [[nodiscard]] static std::string SecretCacheKey(
        std::string_view issuer, std::string_view client_id, std::string_view resource);

    [[nodiscard]] std::optional<std::string> ResolveClientSecret() const;

    [[nodiscard]] bool Authenticate();

    [[nodiscard]] bool AuthenticateClientCredentials();

    std::string GetAccessToken();

    [[nodiscard]] bool RefreshTokens();

    void Revoke();

    [[nodiscard]] bool IsAuthenticated() const;
    [[nodiscard]] bool HasToken() const;

    std::string GetAuthorizationHeader() const;

    std::string BuildDPoPProof(std::string_view htm,
                               std::string_view htu,
                               std::optional<std::string_view> access_token = std::nullopt);

    [[nodiscard]] std::optional<std::string> DPoPKeyThumbprint() const;

    void ApplyDPoPProofHeader(const HttpRequestHeaderContext& context,
                              std::map<std::string, std::string>& headers);

    void ObserveDPoPNonce(std::string_view dpop_nonce);
    void ObserveDPoPNonce(std::string_view url, std::string_view token_type,
                          std::string_view dpop_nonce);
    void SetDPoPNonce(std::string nonce);
    void SetDPoPNonceContext(std::string_view url, std::string_view token_type);
    [[nodiscard]] std::optional<std::string> GetDPoPNonce(
        std::string_view url, std::string_view token_type) const;

    [[nodiscard]] bool StepUpAuthorization(const std::vector<std::string>& additional_scopes);

    [[nodiscard]] bool HandleAuthChallenge(std::string_view www_authenticate);

    [[nodiscard]] OAuthRecoveryOutcome RecoverFromChallenge(
        int status_code, std::string_view www_authenticate);

private:
    enum class RefreshOutcome {
        Refreshed,
        InvalidGrant,
        TransientFailure,
    };

    enum class ClientAuthMethod {
        None,
        ClientSecretPost,
        ClientSecretBasic,
        PrivateKeyJwt,
    };

    struct TokenEndpointResponse {
        bool transport_ok{false};
        int status_code{0};
        JsonValue json;
        std::string error_code;

        bool Succeeded() const {
            return transport_ok && status_code >= 200 && status_code < 300;
        }
        bool IsCredentialRejection() const {
            return error_code == "invalid_grant" || error_code == "invalid_client";
        }
    };

    bool AuthenticateUncoalesced();

    bool DiscoverMetadata();
    bool EnsureMetadata();
    bool RegisterClient();
    bool StartAuthorizationFlow();
    bool ExchangeCodeForToken(std::string_view code, std::string_view code_verifier);
    bool ParseAndStoreTokenResponse(const JsonValue& json);

    RefreshOutcome RefreshTokensInternal();

    OAuthRecoveryOutcome RecoverFromChallengeUncoalesced(
        int status_code, const std::string& www_authenticate,
        bool insufficient_scope);

    bool ValidateTokenIssuer(const JsonValue& response) const;

    bool ValidateAuthorizationResponseIssuer(const std::optional<std::string>& iss) const;

    bool CodeChallengeS256Supported() const;

    void NotifyTokenUpdate(const TokenContainer& tokens) const;

    bool TokenResourceMatches(const TokenContainer& tokens) const;

    void EnforceIssuerBinding();

    bool IssuerBindingAllows(const std::string& issuer) const;

    bool IsAllowedAuthorizationServer(const OAuthMetadata& meta) const;

    void RequireSecureEndpoint(std::string_view url, std::string_view kind) const;

    [[nodiscard]] std::string SecretScope() const;

    void RememberClientSecret(const std::string& secret);

    void ValidateClientId() const;

    void ValidateMetadataEndpoints(const OAuthMetadata& meta) const;

    std::optional<OAuthMetadata> MetadataSnapshot() const;

    std::optional<ClientRegistrationInfo> RegistrationSnapshot() const;

    std::string ResolveResourceIndicator() const;

    std::vector<std::string> ResolveScopes() const;

    bool FetchClientMetadataDocument();

    void EnsureDPoPKeyLocked();

    [[nodiscard]] std::optional<std::string> EnsureDPoPKeyThumbprint();

    [[nodiscard]] static std::string DPoPNonceBucket(
        std::string_view url, std::string_view token_type);
    void RememberDPoPNonce(std::string_view url, std::string_view token_type,
                           std::string_view nonce);

    bool PrivateKeyJwtAdvertised() const;

    bool UsesClientAssertion() const;

    std::string CreateClientAssertion() const;

    ClientAuthMethod ResolveClientAuthMethod() const;

    std::string ResolveClientId() const;

    void ApplyClientAuthentication(std::map<std::string, std::string>& form,
                                   std::map<std::string, std::string>& headers) const;

    TokenEndpointResponse HttpPost(
        std::string_view url,
        const std::map<std::string, std::string>& form_data,
        const std::map<std::string, std::string>& extra_headers = {});

    OAuthClientOptions options_;
    std::shared_ptr<ITokenCache> token_cache_;

    std::optional<OAuthMetadata> metadata_;
    std::optional<ClientRegistrationInfo> registration_;
    std::optional<std::string> bound_issuer_;
    std::shared_ptr<const mcp::detail::net::UrlSecurityPolicy> network_policy_;
    std::map<std::string, std::string> client_secret_cache_;

    mutable std::recursive_mutex state_mutex_;
    std::mutex auth_flow_mutex_;

    std::optional<ext::dpop::EcP256Jwk> dpop_key_;
    std::map<std::string, std::string> dpop_nonces_;
    std::string dpop_nonce_context_url_;
    std::string dpop_nonce_context_token_type_{"Bearer"};
    mutable std::mutex dpop_mutex_;

    std::mutex refresh_mutex_;
    std::condition_variable refresh_cv_;
    bool refresh_in_flight_ = false;
    std::thread::id refresh_owner_;
    std::atomic<OAuthRecoveryAction> last_recovery_action_{
        OAuthRecoveryAction::Rejected};
};

namespace pkce {

std::string GenerateCodeVerifier();

std::string ComputeCodeChallenge(std::string_view code_verifier);

std::string Base64UrlEncode(std::string_view input);

} // namespace pkce

} // namespace mcp
