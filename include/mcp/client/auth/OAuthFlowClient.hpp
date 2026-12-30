#pragma once
#include <mcp/Export.hpp>
#include <mcp/client/auth/OAuthFlowOptions.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {

class MCP_API OAuthFlowClient {
public:
    explicit OAuthFlowClient(OAuthFlowOptions options);

    [[nodiscard]] bool Authenticate();
    [[nodiscard]] std::string GetAccessToken();
    [[nodiscard]] std::string GetAuthorizationHeader() const;
    [[nodiscard]] bool RefreshTokens();
    [[nodiscard]] bool StepUp(const std::vector<std::string>& required_scopes);
    [[nodiscard]] OAuthRecoveryOutcome RecoverFromChallenge(
        int status_code, std::string_view www_authenticate);
    [[nodiscard]] std::vector<std::string> MissingScopes(
        const std::vector<std::string>& required_scopes) const;
    [[nodiscard]] std::string RedactSecrets(std::string_view text) const;
    [[nodiscard]] static std::string Redact(std::string_view text);
    void Revoke();

private:
    [[nodiscard]] OAuthClientOptions BuildProviderOptions() const;
    [[nodiscard]] OAuthClientProvider& EnsureProvider();

    OAuthFlowOptions options_;
    std::shared_ptr<ITokenCache> cache_;
    std::unique_ptr<OAuthClientProvider> provider_;
    mutable std::mutex mutex_;
};

} // namespace mcp
