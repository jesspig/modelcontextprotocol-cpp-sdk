#include "TestServerUtil.hpp"
#include <mcp/McpError.hpp>
#include <mcp/client/auth/Wif.hpp>
#include <mcp/detail/Base64Url.hpp>
#include <mcp/ext/DPoP.hpp>
#include <mcp/http/HttpServer.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <stdexcept>
#include <string>

using namespace mcp;

namespace {

std::string MakeJwt(std::string_view header, std::string_view payload) {
    return detail::Base64UrlEncode(header) + "." + detail::Base64UrlEncode(payload) + ".signature";
}

std::string ValidAssertion(int64_t exp = 2000) {
    const std::string payload = std::string("{\"iss\":\"https://idp.example.com\",\"sub\":\"workload-1\",") +
        "\"aud\":[\"https://token.example.com\"],\"exp\":" + std::to_string(exp) +
        ",\"iat\":1000,\"nbf\":900}";
    return MakeJwt(R"({"alg":"RS256","typ":"JWT"})", payload);
}
} // namespace

TEST(DPoPReplayTest, BoundedJtiCacheAndNonceFreshness) {
    ext::dpop::JtiReplayCache cache(300, 3);
    EXPECT_TRUE(cache.CheckAndStore("jti-1", 1000, 1000));
    EXPECT_FALSE(cache.CheckAndStore("jti-1", 1000, 1001));
    EXPECT_TRUE(cache.CheckAndStore("jti-2", 1001, 1001));
    EXPECT_TRUE(cache.CheckAndStore("jti-3", 1002, 1002));
    EXPECT_EQ(cache.Size(), 3u);
    EXPECT_TRUE(cache.CheckAndStore("jti-4", 1003, 1003));
    EXPECT_EQ(cache.Size(), 3u);
    EXPECT_TRUE(cache.CheckAndStore("jti-1", 1000, 1003));
    EXPECT_TRUE(ext::dpop::IsNonceFresh(900, 1000, 300));
    EXPECT_FALSE(ext::dpop::IsNonceFresh(600, 1000, 300));
    EXPECT_FALSE(ext::dpop::IsNonceFresh(1100, 1000, 300));
}

TEST(DPoPReplayTest, FullCapacityRejectsReplayWithClientControlledIat) {
    ext::dpop::JtiReplayCache cache(300, 2);
    EXPECT_TRUE(cache.CheckAndStore("jti-old", 1, 1000));
    EXPECT_TRUE(cache.CheckAndStore("jti-new", 9999999999, 1001));
    EXPECT_FALSE(cache.CheckAndStore("jti-old", 1, 1002));
    EXPECT_TRUE(cache.CheckAndStore("jti-next", 1002, 1002));
    EXPECT_EQ(cache.Size(), 2u);
    EXPECT_FALSE(cache.CheckAndStore("jti-new", 9999999999, 1002));
    EXPECT_TRUE(cache.CheckAndStore("jti-old", 1, 1301));
}

#ifdef MCP_HAVE_OPENSSL
TEST(DPoPReplayTest, Es256ProofClaims) {
    auto key = ext::dpop::GenerateKey();
    const auto proof = ext::dpop::CreateProof(key, "GET", "https://example.com/mcp",
                                              std::nullopt, "nonce-value", 1000);
    const auto first = proof.find('.') + 1;
    const auto last = proof.rfind('.');
    const auto segments = detail::Base64UrlDecode(proof.substr(first, last - first));
    ASSERT_TRUE(segments.has_value());
    EXPECT_NE(segments->find("\"htm\":\"GET\""), std::string::npos);
    EXPECT_NE(segments->find("\"nonce\":\"nonce-value\""), std::string::npos);
    EXPECT_NE(segments->find("\"iat\":1000"), std::string::npos);
}
#endif
TEST(WifTest, ParseAssertionClaimsValidatesRequiredFields) {
    WifAssertionClaims claims;
    std::string error;
    ASSERT_TRUE(ParseWifAssertionClaims(ValidAssertion(), claims, error)) << error;
    EXPECT_EQ(claims.issuer, "https://idp.example.com");
    EXPECT_EQ(claims.subject, "workload-1");
    ASSERT_EQ(claims.audience.size(), 1u);
    EXPECT_EQ(claims.audience[0], "https://token.example.com");
    EXPECT_EQ(claims.expires_at, 2000);
    EXPECT_FALSE(ParseWifAssertionClaims(MakeJwt(R"({"alg":"none"})", R"({})"),
                                         claims, error));
    EXPECT_FALSE(ParseWifAssertionClaims("not-a-jwt", claims, error));
    EXPECT_FALSE(ParseWifAssertionClaims(MakeJwt(R"({"alg":"RS256"})",
        R"({"iss":"https://idp.example.com","aud":"x","exp":2000})"), claims, error));
}

TEST(WifTest, ExchangeValidatesIssuerAudienceExpiryAndResource) {
    const uint16_t port = PickFreePort(19100);
    const std::string endpoint = "http://127.0.0.1:" + std::to_string(port) + "/exchange";
    std::atomic<int> requests{0};
    mcp::HttpServer server(port);
    server.SetHandler("POST", "/exchange",
        [&requests](const mcp::HttpRequest& req, mcp::HttpResponse& resp) {
            ++requests;
            EXPECT_NE(req.body.find("grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Atoken-exchange"),
                      std::string::npos);
            EXPECT_NE(req.body.find("resource="), std::string::npos);
            resp.body = R"({"access_token":"wif-access","token_type":"Bearer","expires_in":1800})";
        });
    server.Start();
    if (!WaitUntilReady(port)) throw std::runtime_error("wif server not ready");

    WifExchangeOptions options;
    options.token_endpoint = endpoint;
    options.subject_token = ValidAssertion();
    options.audience = "https://token.example.com";
    options.resource = "https://mcp.example.com";
    options.expected_issuer = "https://idp.example.com";
    options.now_seconds = 1000;
    options.client_id = "wif-client";

    const auto result = ExchangeWifToken(options);
    EXPECT_EQ(result.access_token, "wif-access");
    EXPECT_EQ(result.expires_in, 1800);
    EXPECT_EQ(requests.load(), 1);

    options.expected_issuer = "https://evil.example.com";
    EXPECT_THROW((void)ExchangeWifToken(options), McpError);
    options.expected_issuer = "https://idp.example.com";
    options.audience = "https://other.example.com";
    EXPECT_THROW((void)ExchangeWifToken(options), McpError);
    options.audience = "https://token.example.com";
    options.subject_token = ValidAssertion(500);
    EXPECT_THROW((void)ExchangeWifToken(options), McpError);
    options.subject_token = ValidAssertion();
    options.resource.reset();
    EXPECT_THROW((void)ExchangeWifToken(options), McpError);
    EXPECT_EQ(requests.load(), 1);
    server.Stop();
}

TEST(WifTest, RejectsInsecureEndpointWithoutLeakingAssertion) {
    WifExchangeOptions options;
    options.token_endpoint = "http://example.com/exchange";
    options.subject_token = "secret-assertion-jwt";
    options.audience = "https://token.example.com";
    options.resource = "https://mcp.example.com";
    try {
        (void)ExchangeWifToken(options);
        FAIL() << "insecure token endpoint must be rejected";
    } catch (const McpError& error) {
        EXPECT_EQ(std::string(error.what()).find("secret-assertion-jwt"), std::string::npos);
    }
}
