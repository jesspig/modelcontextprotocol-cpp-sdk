#pragma once
#include <mcp/Export.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mcp {

struct WifAssertionClaims {
    std::string issuer;
    std::string subject;
    std::vector<std::string> audience;
    int64_t expires_at{0};
    int64_t issued_at{0};
    int64_t not_before{0};
};

struct WifExchangeOptions {
    std::string token_endpoint;
    std::string subject_token;
    std::string subject_token_type{"urn:ietf:params:oauth:token-type:jwt"};
    std::string requested_token_type{"urn:ietf:params:oauth:token-type:access_token"};
    std::optional<std::string> audience;
    std::optional<std::string> resource;
    std::vector<std::string> scopes;
    std::string client_id;
    std::optional<std::string> client_secret;
    std::optional<std::string> expected_issuer;
    int64_t now_seconds{0};
    int64_t clock_skew_seconds{60};
};

struct WifExchangeResult {
    std::string access_token;
    std::string token_type{"Bearer"};
    int64_t expires_in{3600};
    std::optional<std::string> scope;
};

[[nodiscard]] bool ParseWifAssertionClaims(const std::string& jwt,
                                           WifAssertionClaims& out,
                                           std::string& error_out);

[[nodiscard]] WifExchangeResult ExchangeWifToken(const WifExchangeOptions& options);

} // namespace mcp
