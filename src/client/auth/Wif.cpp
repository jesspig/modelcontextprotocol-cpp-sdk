#include <mcp/client/auth/Wif.hpp>
#include <mcp/McpError.hpp>
#include <mcp/detail/Base64Url.hpp>
#include <mcp/ext/DPoP.hpp>
#include <mcp/JsonValue.hpp>

#include <transport/detail/net/HttpClient.hpp>

#include <algorithm>
#include <exception>
#include <cctype>
#include <map>
#include <string>
#include <string_view>

namespace mcp {
namespace {

constexpr std::string_view kTokenExchangeGrant =
    "urn:ietf:params:oauth:grant-type:token-exchange";

std::string UrlEncode(std::string_view input) {
    std::string out;
    out.reserve(input.size() * 3);
    for (unsigned char c : input) {
        if (('0' <= c && c <= '9') || ('A' <= c && c <= 'Z') ||
            ('a' <= c && c <= 'z') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back("0123456789ABCDEF"[c >> 4]);
            out.push_back("0123456789ABCDEF"[c & 0x0f]);
        }
    }
    return out;
}

bool IsLoopbackHost(std::string_view host) {
    return host == "localhost" || host == "127.0.0.1" || host == "::1";
}

std::string ToLowerAscii(std::string_view input) {
    std::string out(input);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool IsSecureWifEndpoint(std::string_view url) {
    if (url.empty() || url.size() > 2048) return false;
    const size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) return false;
    const std::string scheme = ToLowerAscii(url.substr(0, scheme_end));
    if (scheme != "https" && scheme != "http") return false;
    for (unsigned char c : url) {
        if (c <= 0x20 || c == 0x7f) return false;
    }
    const size_t authority_start = scheme_end + 3;
    const size_t path_start = url.find_first_of("/?#", authority_start);
    std::string authority(url.substr(authority_start,
        path_start == std::string::npos ? std::string::npos : path_start - authority_start));
    const size_t at = authority.rfind('@');
    if (at != std::string::npos) authority = authority.substr(at + 1);
    if (authority.empty() || authority.front() == '[') return false;
    const size_t colon = authority.find(':');
    const std::string host = ToLowerAscii(
        colon == std::string::npos ? authority : authority.substr(0, colon));
    if (scheme == "https") return !host.empty();
    return IsLoopbackHost(host);
}

} // namespace

bool ParseWifAssertionClaims(const std::string& jwt, WifAssertionClaims& out,
                             std::string& error_out) {
    error_out.clear();
    const size_t first = jwt.find('.');
    if (first == std::string::npos) { error_out = "jwt has too few segments"; return false; }
    const size_t second = jwt.find('.', first + 1);
    if (second == std::string::npos || jwt.find('.', second + 1) != std::string::npos) {
        error_out = "jwt must have exactly three segments";
        return false;
    }
    const auto header_raw = detail::Base64UrlDecode(jwt.substr(0, first));
    const auto payload_raw = detail::Base64UrlDecode(jwt.substr(first + 1, second - first - 1));
    if (!header_raw || !payload_raw) { error_out = "jwt segment is not base64url"; return false; }

    JsonValue header;
    try {
        header = JsonValue::Parse(*header_raw);
    } catch (const std::exception&) {
        error_out = "jwt header is invalid";
        return false;
    }
    if (!header.IsObject()) { error_out = "jwt header is invalid"; return false; }
    const JsonValue* alg = header.Find("alg");
    if (alg == nullptr || !alg->IsString() || alg->GetString().empty() ||
        ToLowerAscii(alg->GetString()) == "none") {
        error_out = "jwt alg is missing or none";
        return false;
    }
    JsonValue payload;
    try {
        payload = JsonValue::Parse(*payload_raw);
    } catch (const std::exception&) {
        error_out = "jwt payload is invalid";
        return false;
    }
    if (!payload.IsObject()) { error_out = "jwt payload is invalid"; return false; }
    const JsonValue* iss = payload.Find("iss");
    const JsonValue* sub = payload.Find("sub");
    const JsonValue* exp = payload.Find("exp");
    if (iss == nullptr || !iss->IsString() || iss->GetString().empty() ||
        sub == nullptr || !sub->IsString() || sub->GetString().empty() ||
        exp == nullptr || !exp->IsInt()) {
        error_out = "jwt issuer, subject or expiration is missing";
        return false;
    }
    std::vector<std::string> audience;
    if (const JsonValue* aud = payload.Find("aud")) {
        if (aud->IsString() && !aud->GetString().empty()) {
            audience.push_back(aud->GetString());
        } else if (aud->IsArray()) {
            for (const auto& entry : aud->GetArray()) {
                if (!entry.IsString() || entry.GetString().empty()) {
                    error_out = "jwt audience entry is invalid";
                    return false;
                }
                audience.push_back(entry.GetString());
            }
        }
    }
    if (audience.empty()) { error_out = "jwt audience is missing"; return false; }
    int64_t iat = 0;
    int64_t nbf = 0;
    if (const JsonValue* v = payload.Find("iat")) {
        if (!v->IsInt()) { error_out = "jwt iat is invalid"; return false; }
        iat = v->GetInt();
    }
    if (const JsonValue* v = payload.Find("nbf")) {
        if (!v->IsInt()) { error_out = "jwt nbf is invalid"; return false; }
        nbf = v->GetInt();
    }
    out.issuer = iss->GetString();
    out.subject = sub->GetString();
    out.audience = std::move(audience);
    out.expires_at = exp->GetInt();
    out.issued_at = iat;
    out.not_before = nbf;
    return true;
}

WifExchangeResult ExchangeWifToken(const WifExchangeOptions& options) {
    if (!IsSecureWifEndpoint(options.token_endpoint)) {
        throw McpError(McpErrorCode::InvalidParams, "insecure WIF token exchange endpoint");
    }
    if (!options.resource.has_value() || options.resource->empty()) {
        throw McpError(McpErrorCode::InvalidParams, "WIF exchange requires a target resource");
    }
    if (!options.audience.has_value() || options.audience->empty()) {
        throw McpError(McpErrorCode::InvalidParams, "WIF exchange requires an expected audience");
    }
    WifAssertionClaims claims;
    std::string error;
    if (!ParseWifAssertionClaims(options.subject_token, claims, error)) {
        throw McpError(McpErrorCode::InvalidParams, "invalid WIF assertion: " + error);
    }
    if (options.expected_issuer.has_value() && claims.issuer != *options.expected_issuer) {
        throw McpError(McpErrorCode::InvalidParams, "WIF assertion issuer mismatch");
    }
    if (std::find(claims.audience.begin(), claims.audience.end(),
                  *options.audience) == claims.audience.end()) {
        throw McpError(McpErrorCode::InvalidParams, "WIF assertion audience mismatch");
    }
    const int64_t now = options.now_seconds > 0 ? options.now_seconds : ext::dpop::NowSeconds();
    const int64_t skew = options.clock_skew_seconds < 0 ? 0 : options.clock_skew_seconds;
    if (claims.expires_at <= now - skew ||
        claims.issued_at > now + skew || claims.not_before > now + skew) {
        throw McpError(McpErrorCode::InvalidParams, "WIF assertion is expired or not yet valid");
    }

    std::map<std::string, std::string> form;
    form["grant_type"] = std::string(kTokenExchangeGrant);
    form["subject_token"] = options.subject_token;
    form["subject_token_type"] = options.subject_token_type;
    form["requested_token_type"] = options.requested_token_type;
    form["resource"] = *options.resource;
    form["audience"] = *options.audience;
    if (!options.client_id.empty()) form["client_id"] = options.client_id;
    if (options.client_secret.has_value() && !options.client_secret->empty()) {
        form["client_secret"] = *options.client_secret;
    }
    if (!options.scopes.empty()) {
        std::string scope;
        for (const auto& item : options.scopes) {
            if (!scope.empty()) scope += ' ';
            scope += item;
        }
        form["scope"] = std::move(scope);
    }
    std::string body;
    for (const auto& [key, value] : form) {
        if (!body.empty()) body += '&';
        body += UrlEncode(key) + "=" + UrlEncode(value);
    }
    detail::net::HttpRequestSpec req;
    req.method = "POST";
    req.url = options.token_endpoint;
    req.headers["Content-Type"] = "application/x-www-form-urlencoded";
    req.body = std::move(body);
    detail::net::HttpClient client;
    const auto response = client.Request(req);
    if (response.status_code < 200 || response.status_code >= 300) {
        throw McpError(McpErrorCode::HandlerError,
            "WIF token exchange failed with status " + std::to_string(response.status_code));
    }
    JsonValue json;
    try {
        json = JsonValue::Parse(response.body);
    } catch (const std::exception&) {
        throw McpError(McpErrorCode::HandlerError, "WIF token exchange returned invalid JSON");
    }
    const JsonValue* token = json.IsObject() ? json.Find("access_token") : nullptr;
    if (token == nullptr || !token->IsString() || token->GetString().empty()) {
        throw McpError(McpErrorCode::HandlerError, "WIF token exchange returned no access_token");
    }
    WifExchangeResult result;
    result.access_token = token->GetString();
    if (const JsonValue* v = json.Find("token_type"); v && v->IsString()) {
        result.token_type = v->GetString();
    }
    if (const JsonValue* v = json.Find("expires_in"); v && v->IsInt()) {
        result.expires_in = v->GetInt();
    }
    if (const JsonValue* v = json.Find("scope"); v && v->IsString()) {
        result.scope = v->GetString();
    }
    return result;
}

} // namespace mcp
