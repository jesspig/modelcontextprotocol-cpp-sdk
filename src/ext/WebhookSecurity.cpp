#include <mcp/ext/WebhookSecurity.hpp>

#include <mcp/McpError.hpp>
#include <mcp/detail/Base64Url.hpp>
#include <mcp/detail/ThreadUtils.hpp>
#include <mcp/detail/sha256.hpp>
#include <mcp/ext/DPoP.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <functional>
#include <limits>
#include <utility>

namespace mcp {
namespace ext {
namespace events {
namespace webhook_internal {

std::array<uint8_t, 32> Sha256Bytes(std::string_view data) {
    detail::Sha256 sha;
    sha.Update(data);
    return sha.Final();
}

std::array<uint8_t, 32> HmacSha256(std::string_view key, std::string_view message) {
    std::array<uint8_t, 64> block{};
    if (key.size() > 64) {
        const auto digest = Sha256Bytes(key);
        std::copy(digest.begin(), digest.end(), block.begin());
    } else {
        std::copy(key.begin(), key.end(), block.begin());
    }
    std::array<uint8_t, 64> ipad{};
    std::array<uint8_t, 64> opad{};
    for (size_t i = 0; i < 64; ++i) {
        ipad[i] = static_cast<uint8_t>(block[i] ^ 0x36);
        opad[i] = static_cast<uint8_t>(block[i] ^ 0x5c);
    }
    std::string inner(reinterpret_cast<const char*>(ipad.data()), ipad.size());
    inner.append(message);
    const auto inner_hash = Sha256Bytes(inner);
    std::string outer(reinterpret_cast<const char*>(opad.data()), opad.size());
    outer.append(reinterpret_cast<const char*>(inner_hash.data()), inner_hash.size());
    return Sha256Bytes(outer);
}

std::string Base64StandardEncode(std::string_view raw) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((raw.size() + 2) / 3 * 4);
    size_t i = 0;
    while (i + 2 < raw.size()) {
        const uint32_t n = (static_cast<unsigned char>(raw[i]) << 16)
            | (static_cast<unsigned char>(raw[i + 1]) << 8)
            | static_cast<unsigned char>(raw[i + 2]);
        out.push_back(kAlphabet[(n >> 18) & 0x3f]);
        out.push_back(kAlphabet[(n >> 12) & 0x3f]);
        out.push_back(kAlphabet[(n >> 6) & 0x3f]);
        out.push_back(kAlphabet[n & 0x3f]);
        i += 3;
    }
    if (i + 1 == raw.size()) {
        const uint32_t n = static_cast<unsigned char>(raw[i]) << 16;
        out.push_back(kAlphabet[(n >> 18) & 0x3f]);
        out.push_back(kAlphabet[(n >> 12) & 0x3f]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == raw.size()) {
        const uint32_t n = (static_cast<unsigned char>(raw[i]) << 16)
            | (static_cast<unsigned char>(raw[i + 1]) << 8);
        out.push_back(kAlphabet[(n >> 18) & 0x3f]);
        out.push_back(kAlphabet[(n >> 12) & 0x3f]);
        out.push_back(kAlphabet[(n >> 6) & 0x3f]);
        out.push_back('=');
    }
    return out;
}

std::optional<std::string> DecodeSecretBase64(std::string_view text) {
    auto value_of = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62;
        if (c == '/' || c == '_') return 63;
        return -1;
    };
    std::string out;
    out.reserve(text.size() / 4 * 3);
    uint32_t buf = 0;
    int bits = 0;
    bool padding = false;
    for (char c : text) {
        if (c == '=') {
            padding = true;
            continue;
        }
        if (padding) return std::nullopt;
        const int v = value_of(c);
        if (v < 0) return std::nullopt;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((buf >> bits) & 0xff));
        }
    }
    if (out.size() < kMinWebhookSecretBytes || out.size() > kMaxWebhookSecretBytes) {
        return std::nullopt;
    }
    return out;
}

bool ConstantTimeEqual(std::string_view lhs, std::string_view rhs) {
    volatile uint8_t diff = static_cast<uint8_t>(lhs.size() ^ rhs.size());
    for (size_t i = 0; i < std::max(lhs.size(), rhs.size()); ++i) {
        const uint8_t a = i < lhs.size() ? static_cast<uint8_t>(lhs[i]) : 0;
        const uint8_t b = i < rhs.size() ? static_cast<uint8_t>(rhs[i]) : 0;
        diff = static_cast<uint8_t>(diff | (a ^ b));
    }
    return diff == 0;
}

std::optional<std::array<uint8_t, 4>> ParseIpv4(std::string_view text) {
    std::array<uint8_t, 4> out{};
    size_t pos = 0;
    for (size_t part = 0; part < 4; ++part) {
        if (pos >= text.size()) return std::nullopt;
        size_t end = text.find('.', pos);
        const bool last = part == 3;
        if (end == std::string_view::npos) {
            if (!last) return std::nullopt;
            end = text.size();
        } else if (last) {
            return std::nullopt;
        }
        const auto segment = text.substr(pos, end - pos);
        if (segment.empty() || segment.size() > 3) return std::nullopt;
        if (segment.size() > 1 && segment[0] == '0') return std::nullopt;
        int value = 0;
        for (char c : segment) {
            if (c < '0' || c > '9') return std::nullopt;
            value = value * 10 + (c - '0');
        }
        if (value > 255) return std::nullopt;
        out[part] = static_cast<uint8_t>(value);
        pos = end + 1;
    }
    return out;
}

std::optional<uint16_t> ParseHexGroup(std::string_view text) {
    if (text.empty() || text.size() > 4) return std::nullopt;
    uint16_t value = 0;
    for (char c : text) {
        value <<= 4;
        if (c >= '0' && c <= '9') value |= static_cast<uint16_t>(c - '0');
        else if (c >= 'a' && c <= 'f') value |= static_cast<uint16_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') value |= static_cast<uint16_t>(c - 'A' + 10);
        else return std::nullopt;
    }
    return value;
}

std::optional<std::vector<uint16_t>> ParseIpv6Groups(std::string_view text, bool allow_ipv4) {
    std::vector<uint16_t> groups;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t end = text.find(':', pos);
        const auto piece = text.substr(pos, end == std::string_view::npos
            ? std::string_view::npos : end - pos);
        if (piece.empty()) return std::nullopt;
        if (allow_ipv4 && piece.find('.') != std::string_view::npos) {
            const auto ipv4 = ParseIpv4(piece);
            if (!ipv4) return std::nullopt;
            groups.push_back(static_cast<uint16_t>((*ipv4)[0] << 8 | (*ipv4)[1]));
            groups.push_back(static_cast<uint16_t>((*ipv4)[2] << 8 | (*ipv4)[3]));
        } else {
            const auto group = ParseHexGroup(piece);
            if (!group) return std::nullopt;
            groups.push_back(*group);
        }
        if (end == std::string_view::npos) break;
        pos = end + 1;
        if (pos == text.size()) return std::nullopt;
    }
    return groups;
}

std::optional<std::array<uint8_t, 16>> ParseIpv6(std::string_view text) {
    if (text.empty() || text.find('%') != std::string_view::npos) return std::nullopt;
    const size_t ellipsis = text.find("::");
    std::vector<uint16_t> groups;
    if (ellipsis == std::string_view::npos) {
        auto parsed = ParseIpv6Groups(text, true);
        if (!parsed || parsed->size() != 8) return std::nullopt;
        groups = std::move(*parsed);
    } else {
        if (text.find("::", ellipsis + 2) != std::string_view::npos) return std::nullopt;
        const auto left_text = text.substr(0, ellipsis);
        const auto right_text = text.substr(ellipsis + 2);
        std::vector<uint16_t> left;
        std::vector<uint16_t> right;
        if (!left_text.empty()) {
            auto parsed = ParseIpv6Groups(left_text, false);
            if (!parsed) return std::nullopt;
            left = std::move(*parsed);
        }
        if (!right_text.empty()) {
            auto parsed = ParseIpv6Groups(right_text, true);
            if (!parsed) return std::nullopt;
            right = std::move(*parsed);
        }
        if (left.size() + right.size() >= 8) return std::nullopt;
        groups.insert(groups.end(), left.begin(), left.end());
        groups.insert(groups.end(), 8 - left.size() - right.size(), 0);
        groups.insert(groups.end(), right.begin(), right.end());
    }
    std::array<uint8_t, 16> out{};
    for (size_t i = 0; i < 8; ++i) {
        out[i * 2] = static_cast<uint8_t>(groups[i] >> 8);
        out[i * 2 + 1] = static_cast<uint8_t>(groups[i] & 0xff);
    }
    return out;
}

bool IsRoutableIpv4(const std::array<uint8_t, 4>& ip) {
    const uint8_t a = ip[0];
    const uint8_t b = ip[1];
    const uint8_t c = ip[2];
    if (a == 0 || a == 10 || a == 127 || a >= 224) return false;
    if (a == 100 && b >= 64 && b <= 127) return false;
    if (a == 169 && b == 254) return false;
    if (a == 172 && b >= 16 && b <= 31) return false;
    if (a == 192 && b == 0 && c == 0) return false;
    if (a == 192 && b == 0 && c == 2) return false;
    if (a == 192 && b == 168) return false;
    if (a == 198 && (b == 18 || b == 19)) return false;
    if (a == 198 && b == 51 && c == 100) return false;
    if (a == 203 && b == 0 && c == 113) return false;
    return true;
}

bool IsRoutableIpv6(const std::array<uint8_t, 16>& ip) {
    const bool mapped_prefix = std::all_of(ip.begin(), ip.begin() + 10,
        [](uint8_t b) { return b == 0; }) && ip[10] == 0xff && ip[11] == 0xff;
    if (mapped_prefix) {
        return IsRoutableIpv4({ip[12], ip[13], ip[14], ip[15]});
    }
    const bool all_zero_prefix = std::all_of(ip.begin(), ip.begin() + 12,
        [](uint8_t b) { return b == 0; });
    if (all_zero_prefix) {
        if (ip[12] == 0 && ip[13] == 0 && ip[14] == 0) {
            return ip[15] > 1 && IsRoutableIpv4({ip[12], ip[13], ip[14], ip[15]});
        }
        return false;
    }
    if ((ip[0] & 0xfe) == 0xfc) return false;
    if (ip[0] == 0xfe && (ip[1] & 0xc0) == 0x80) return false;
    if (ip[0] == 0xff) return false;
    if (ip[0] == 0x20 && ip[1] == 0x01 && ip[2] == 0x0d && ip[3] == 0xb8) return false;
    return true;
}

std::string_view StripBrackets(std::string_view ip) {
    if (ip.size() >= 2 && ip.front() == '[' && ip.back() == ']') {
        return ip.substr(1, ip.size() - 2);
    }
    return ip;
}

bool HostMatchesSuffix(std::string_view host, std::string_view suffix) {
    if (suffix.empty()) return false;
    if (host.size() == suffix.size()) {
        return host.size() >= suffix.size() &&
            std::equal(host.begin(), host.end(), suffix.begin(),
                [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) ==
                                            std::tolower(static_cast<unsigned char>(b)); });
    }
    if (host.size() <= suffix.size() + 1) return false;
    const size_t start = host.size() - suffix.size() - 1;
    if (host[start] != '.') return false;
    return std::equal(host.begin() + start + 1, host.end(), suffix.begin(),
        [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) ==
                                    std::tolower(static_cast<unsigned char>(b)); });
}

bool AllowedBySuffixes(std::string_view host, const std::vector<std::string>& suffixes) {
    if (suffixes.empty()) return true;
    for (const auto& suffix : suffixes) {
        if (HostMatchesSuffix(host, suffix)) return true;
    }
    return false;
}

struct ParsedUrl {
    std::string scheme;
    std::string host;
    std::string port;
};

std::optional<ParsedUrl> ParseUrl(std::string_view url) {
    const size_t scheme_end = url.find("://");
    if (scheme_end == std::string_view::npos) return std::nullopt;
    ParsedUrl parsed;
    parsed.scheme = std::string(url.substr(0, scheme_end));
    std::transform(parsed.scheme.begin(), parsed.scheme.end(), parsed.scheme.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const size_t authority_start = scheme_end + 3;
    size_t authority_end = url.find_first_of("/?#", authority_start);
    if (authority_end == std::string_view::npos) authority_end = url.size();
    const auto authority = url.substr(authority_start, authority_end - authority_start);
    if (authority.empty() || authority.find('@') != std::string_view::npos) return std::nullopt;
    std::string_view hostport = authority;
    if (hostport.front() == '[') {
        const size_t close = hostport.find(']');
        if (close == std::string_view::npos) return std::nullopt;
        parsed.host = std::string(hostport.substr(0, close + 1));
        const auto rest = hostport.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':') return std::nullopt;
            parsed.port = std::string(rest.substr(1));
        }
    } else {
        const size_t colon = hostport.rfind(':');
        if (colon != std::string_view::npos) {
            parsed.host = std::string(hostport.substr(0, colon));
            parsed.port = std::string(hostport.substr(colon + 1));
        } else {
            parsed.host = std::string(hostport);
        }
    }
    if (parsed.host.empty()) return std::nullopt;
    if (!parsed.port.empty()) {
        for (char c : parsed.port) {
            if (c < '0' || c > '9') return std::nullopt;
        }
        if (parsed.port.size() > 5) return std::nullopt;
        int value = 0;
        for (char c : parsed.port) {
            value = value * 10 + (c - '0');
        }
        if (value <= 0 || value > 65535) return std::nullopt;
    }
    return parsed;
}

int64_t NowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace webhook_internal

bool IsValidWebhookSecret(std::string_view secret) {
    if (secret.size() < 7 || secret.compare(0, 6, "whsec_") != 0) return false;
    return webhook_internal::DecodeSecretBase64(secret.substr(6)).has_value();
}

std::string GenerateWebhookSecret() {
    const auto random = dpop::GenerateNonce(32);
    return "whsec_" + random;
}

std::string SignWebhook(std::string_view secret, std::string_view webhook_id,
                        std::string_view timestamp, std::string_view raw_body) {
    const auto decoded = webhook_internal::DecodeSecretBase64(
        secret.size() >= 6 && secret.compare(0, 6, "whsec_") == 0
            ? secret.substr(6) : std::string_view{});
    if (!decoded) return {};
    std::string message;
    message.reserve(webhook_id.size() + timestamp.size() + raw_body.size() + 2);
    message.append(webhook_id);
    message.push_back('.');
    message.append(timestamp);
    message.push_back('.');
    message.append(raw_body);
    const auto digest = webhook_internal::HmacSha256(*decoded, message);
    return "v1," + webhook_internal::Base64StandardEncode(
        std::string_view(reinterpret_cast<const char*>(digest.data()), digest.size()));
}

WebhookVerifyResult VerifyWebhookDelivery(const WebhookDeliveryHeaders& headers,
                                          std::string_view raw_body,
                                          std::string_view secret,
                                          const WebhookPolicy& policy,
                                          int64_t now_seconds) {
    if (raw_body.size() > policy.max_body_bytes) {
        return {WebhookVerifyStatus::kBodyTooLarge, "body exceeds limit"};
    }
    if (headers.webhook_id.empty() || headers.webhook_timestamp.empty() ||
        headers.webhook_signature.empty() || headers.subscription_id.empty()) {
        return {WebhookVerifyStatus::kMissingHeader, "missing required webhook header"};
    }
    if (!IsValidWebhookSecret(secret)) {
        return {WebhookVerifyStatus::kInvalidSecret, "invalid webhook secret"};
    }
    if (headers.webhook_id.size() > kMaxWebhookIdBytes) {
        return {WebhookVerifyStatus::kInvalidId, "webhook-id exceeds limit"};
    }
    for (char c : headers.webhook_id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return {WebhookVerifyStatus::kInvalidId, "invalid webhook-id"};
    }
    int64_t timestamp = 0;
    for (char c : headers.webhook_timestamp) {
        if (c < '0' || c > '9') {
            return {WebhookVerifyStatus::kInvalidTimestamp, "invalid webhook-timestamp"};
        }
        timestamp = timestamp * 10 + (c - '0');
        if (timestamp > std::numeric_limits<int64_t>::max() / 10) {
            return {WebhookVerifyStatus::kInvalidTimestamp, "invalid webhook-timestamp"};
        }
    }
    const int64_t now = now_seconds == 0 ? webhook_internal::NowSeconds() : now_seconds;
    const int64_t skew = timestamp > now ? timestamp - now : now - timestamp;
    if (skew > policy.max_age_seconds) {
        return {WebhookVerifyStatus::kExpiredTimestamp, "webhook-timestamp outside freshness window"};
    }
    const std::string expected = SignWebhook(secret, headers.webhook_id,
        headers.webhook_timestamp, raw_body);
    const std::string_view prefix = "v1,";
    std::string_view signatures(headers.webhook_signature);
    while (!signatures.empty()) {
        const size_t space = signatures.find(' ');
        const auto token = signatures.substr(0, space);
        if (token.size() > prefix.size() && token.compare(0, prefix.size(), prefix) == 0) {
            if (webhook_internal::ConstantTimeEqual(token.substr(prefix.size()),
                                                    std::string_view(expected).substr(prefix.size()))) {
                return {WebhookVerifyStatus::kOk, {}};
            }
        }
        if (space == std::string_view::npos) break;
        signatures = signatures.substr(space + 1);
    }
    return {WebhookVerifyStatus::kInvalidSignature, "signature mismatch"};
}

bool IsGloballyRoutableIp(std::string_view ip) {
    const auto text = webhook_internal::StripBrackets(ip);
    if (text.find(':') != std::string_view::npos) {
        const auto parsed = webhook_internal::ParseIpv6(text);
        return parsed && webhook_internal::IsRoutableIpv6(*parsed);
    }
    const auto parsed = webhook_internal::ParseIpv4(text);
    return parsed && webhook_internal::IsRoutableIpv4(*parsed);
}

bool ValidateResolvedAddress(std::string_view ip, const WebhookPolicy& policy) {
    if (policy.allow_private_addresses) return true;
    return IsGloballyRoutableIp(ip);
}

bool ValidateCallbackUrl(std::string_view url, const WebhookPolicy& policy) {
    if (url.size() > policy.max_url_bytes || url.size() < 9) return false;
    for (char c : url) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte <= 0x20 || byte == 0x7f) return false;
    }
    const auto parsed = webhook_internal::ParseUrl(url);
    if (!parsed || parsed->scheme != "https") return false;
    if (!webhook_internal::AllowedBySuffixes(parsed->host, policy.allowed_host_suffixes)) {
        return false;
    }
    const auto host = webhook_internal::StripBrackets(parsed->host);
    if (host.find(':') != std::string_view::npos) {
        if (!webhook_internal::ParseIpv6(host)) return false;
        return policy.allow_private_addresses || IsGloballyRoutableIp(host);
    }
    if (auto ipv4 = webhook_internal::ParseIpv4(host)) {
        return policy.allow_private_addresses ||
            webhook_internal::IsRoutableIpv4(*ipv4);
    }
    bool numeric_only = true;
    bool has_digit = false;
    for (char c : host) {
        const bool digit = c >= '0' && c <= '9';
        if (!digit && c != '.' && !(c >= 'a' && c <= 'f') && !(c >= 'A' && c <= 'F')) {
            numeric_only = false;
            break;
        }
        has_digit = has_digit || digit;
    }
    if (numeric_only && has_digit) return false;
    std::string lower(host);
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "localhost" || webhook_internal::HostMatchesSuffix(lower, "localhost") ||
        webhook_internal::HostMatchesSuffix(lower, "local") ||
        webhook_internal::HostMatchesSuffix(lower, "internal")) {
        return policy.allow_private_addresses;
    }
    return true;
}

bool ValidateRedirectUrl(std::string_view original_url,
                         std::string_view redirect_url,
                         const WebhookPolicy& policy) {
    if (policy.allowed_host_suffixes.empty()) return false;
    const auto original = webhook_internal::ParseUrl(original_url);
    const auto redirect = webhook_internal::ParseUrl(redirect_url);
    if (!original || !redirect) return false;
    if (!ValidateCallbackUrl(redirect_url, policy)) return false;
    return redirect->host == original->host && redirect->scheme == original->scheme;
}

bool ValidateTtlMs(std::optional<int64_t> ttl_ms, const WebhookPolicy& policy) {
    if (!ttl_ms.has_value()) return true;
    return *ttl_ms > 0 && *ttl_ms <= policy.max_ttl_ms;
}

int64_t ComputeBackoffMs(size_t attempt, const WebhookPolicy& policy,
                         uint64_t jitter_bits) {
    int64_t backoff = policy.base_backoff_ms;
    for (size_t i = 1; i < attempt && backoff < policy.max_backoff_ms; ++i) {
        if (backoff > policy.max_backoff_ms / 2) {
            backoff = policy.max_backoff_ms;
            break;
        }
        backoff *= 2;
    }
    backoff = std::min(backoff, policy.max_backoff_ms);
    const int64_t jitter_span = backoff / 4 + 1;
    return backoff + static_cast<int64_t>(jitter_bits % static_cast<uint64_t>(jitter_span));
}

WebhookReplayGuard::WebhookReplayGuard(size_t capacity, int64_t window_seconds)
    : capacity_(capacity == 0 ? 1 : capacity)
    , window_seconds_(window_seconds) {}

bool WebhookReplayGuard::Accept(std::string_view webhook_id, int64_t timestamp_seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!entries_.empty() &&
        timestamp_seconds < latest_timestamp_ - window_seconds_) {
        return false;
    }
    for (const auto& entry : entries_) {
        if (entry.id == webhook_id) return false;
    }
    entries_.push_back(Entry{std::string(webhook_id), timestamp_seconds});
    latest_timestamp_ = std::max(latest_timestamp_, timestamp_seconds);
    while (entries_.size() > capacity_) entries_.erase(entries_.begin());
    return true;
}

WebhookRetryQueue::WebhookRetryQueue(WebhookPolicy policy)
    : policy_(std::move(policy)) {}

WebhookRetryQueue::~WebhookRetryQueue() {
    Close();
}

void WebhookRetryQueue::Start(std::function<bool(const WebhookRetryItem&)> deliver) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        deliver_ = std::move(deliver);
        stop_ = false;
        worker_done_ = false;
    }
    worker_ = std::thread([this] { WorkerLoop(); });
}

bool WebhookRetryQueue::Enqueue(WebhookRetryItem item, int64_t now_ms) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (items_.size() >= policy_.max_queue_size) {
            ++dropped_;
            return false;
        }
        if (item.created_ms == 0) item.created_ms = now_ms;
        if (item.next_attempt_ms == 0) item.next_attempt_ms = now_ms;
        items_.push_back(std::move(item));
    }
    cv_.notify_one();
    return true;
}

bool WebhookRetryQueue::PopDue(int64_t now_ms, WebhookRetryItem& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto best = items_.end();
    for (auto it = items_.begin(); it != items_.end(); ++it) {
        if (it->next_attempt_ms > now_ms) continue;
        if (best == items_.end() || it->next_attempt_ms < best->next_attempt_ms) best = it;
    }
    if (best == items_.end()) return false;
    out = std::move(*best);
    items_.erase(best);
    return true;
}

bool WebhookRetryQueue::RecordFailure(WebhookRetryItem& item, int64_t now_ms,
                                      bool non_retryable) {
    if (non_retryable) {
        std::lock_guard<std::mutex> lock(mutex_);
        ++dropped_;
        return false;
    }
    ++item.attempts;
    if (item.attempts >= policy_.max_attempts) {
        std::lock_guard<std::mutex> lock(mutex_);
        ++dropped_;
        return false;
    }
    if (item.first_failure_ms == 0) item.first_failure_ms = now_ms;
    if (now_ms - item.first_failure_ms >= policy_.max_retry_window_ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        ++dropped_;
        return false;
    }
    const uint64_t jitter_bits = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count()) ^
        std::hash<std::string>{}(item.webhook_id);
    item.next_attempt_ms = now_ms + ComputeBackoffMs(item.attempts, policy_, jitter_bits);
    return Enqueue(item, now_ms);
}

void WebhookRetryQueue::Close() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    const bool self_join = worker_.joinable() &&
                           worker_.get_id() == std::this_thread::get_id();
    detail::JoinThreadSafely(worker_);
    if (self_join) return;
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return worker_done_; });
}

size_t WebhookRetryQueue::Size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return items_.size();
}

size_t WebhookRetryQueue::DroppedCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dropped_;
}

void WebhookRetryQueue::WorkerLoop() {
    while (true) {
        WebhookRetryItem item;
        std::function<bool(const WebhookRetryItem&)> deliver;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] {
                if (stop_) return true;
                for (const auto& candidate : items_) {
                    if (candidate.next_attempt_ms <=
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()).count()) {
                        return true;
                    }
                }
                return false;
            });
            if (stop_) break;
            const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            auto best = items_.end();
            for (auto it = items_.begin(); it != items_.end(); ++it) {
                if (it->next_attempt_ms <= now_ms &&
                    (best == items_.end() || it->next_attempt_ms < best->next_attempt_ms)) {
                    best = it;
                }
            }
            if (best == items_.end()) continue;
            item = std::move(*best);
            items_.erase(best);
            deliver = deliver_;
        }
        if (deliver && !deliver(item)) {
            const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            (void)RecordFailure(item, now_ms);
        }
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        worker_done_ = true;
        cv_.notify_all();
    }
}

} // namespace events
} // namespace ext
} // namespace mcp
