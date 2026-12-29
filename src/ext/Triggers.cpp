#include <mcp/ext/Triggers.hpp>

#include <transport/detail/net/HttpClient.hpp>

#include <mcp/ErrorCodes.hpp>
#include <mcp/Log.hpp>
#include <mcp/McpError.hpp>
#include <mcp/ext/WebhookSecurity.hpp>
#include <mcp/transport/detail/UrlSecurityPolicy.hpp>

#include <cstdio>
#include <memory>
#include <thread>

namespace mcp::ext {

namespace {

std::string RedactedWebhookTarget(std::string_view webhook_url) {
    auto scheme_end = webhook_url.find("://");
    if (scheme_end == std::string_view::npos) return "<redacted-webhook>";
    auto rest = webhook_url.substr(scheme_end + 3);
    auto authority_end = rest.find_first_of("/?#");
    std::string authority(rest.substr(0, authority_end));
    auto at = authority.rfind('@');
    if (at != std::string::npos) authority = authority.substr(at + 1);
    if (authority.empty()) return "<redacted-webhook>";
    return std::string(webhook_url.substr(0, scheme_end + 3)) + authority + "/***";
}

std::string StripWebhookSecrets(std::string text, std::string_view webhook_url) {
    if (webhook_url.empty()) return text;
    std::string redacted = RedactedWebhookTarget(webhook_url);
    std::string out;
    size_t pos = 0;
    for (;;) {
        auto found = text.find(webhook_url, pos);
        if (found == std::string::npos) {
            out.append(text, pos, std::string::npos);
            break;
        }
        out.append(text, pos, found - pos);
        out += redacted;
        pos = found + webhook_url.size();
    }
    return out;
}


std::string FormatSecurityAddress(const detail::net::UrlSecurityAddress& address) {
    if (address.family == 4 && address.length == 4) {
        return std::to_string(address.bytes[0]) + "." +
            std::to_string(address.bytes[1]) + "." +
            std::to_string(address.bytes[2]) + "." +
            std::to_string(address.bytes[3]);
    }
    if (address.family == 6 && address.length == 16) {
        std::string out = "[";
        for (size_t i = 0; i < 8; ++i) {
            if (i > 0) out += ":";
            char group[5];
            std::snprintf(group, sizeof(group), "%x",
                (static_cast<unsigned>(address.bytes[i * 2]) << 8) |
                static_cast<unsigned>(address.bytes[i * 2 + 1]));
            out += group;
        }
        out += "]";
        return out;
    }
    return {};
}

std::shared_ptr<detail::net::UrlSecurityPolicy> MakeWebhookSecurityPolicy(
    const detail::net::UrlSecurityOrigin& origin) {
    detail::net::UrlSecurityPolicyConfig config;
    config.allowed_origins = {origin.Key()};
    return std::make_shared<detail::net::UrlSecurityPolicy>(std::move(config));
}

} // anonymous namespace

void TriggerRegistry::Register(const std::string& id,
                               std::vector<std::string> types,
                               const std::string& webhook_url) {
    if (id.empty()) {
        throw McpError(McpErrorCode::InvalidParams, "trigger id must not be empty");
    }
    if (types.empty()) {
        throw McpError(McpErrorCode::InvalidParams, "trigger types must not be empty");
    }
    TriggerRegistration reg;
    reg.types = std::move(types);
    reg.webhook_url = webhook_url;
    std::lock_guard<std::mutex> lock(mutex_);
    entries_[id] = std::move(reg);
}

bool TriggerRegistry::Unregister(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.erase(id) > 0;
}

bool TriggerRegistry::Has(const std::string& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.find(id) != entries_.end();
}

bool TriggerRegistry::Empty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.empty();
}

std::size_t TriggerRegistry::Size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
}

std::vector<std::pair<std::string, TriggerRegistration>> TriggerRegistry::Match(
    const std::string& type) const {
    std::vector<std::pair<std::string, TriggerRegistration>> out;
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, reg] : entries_) {
        for (const auto& candidate : reg.types) {
            if (candidate == type) {
                out.emplace_back(id, reg);
                break;
            }
        }
    }
    return out;
}

std::vector<std::pair<std::string, TriggerRegistration>> TriggerRegistry::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::pair<std::string, TriggerRegistration>> out;
    out.reserve(entries_.size());
    for (const auto& entry : entries_) out.push_back(entry);
    return out;
}

JsonValue SerializeTriggerEvent(const std::string& type, const JsonValue& data) {
    JsonValue out(JsonValue::object_tag);
    out["type"] = JsonValue(type);
    out["data"] = data;
    return out;
}

void PostTriggerWebhook(const std::string& webhook_url,
                        const std::string& body,
                        std::chrono::milliseconds timeout) {
    constexpr int kMaxAttempts = 3;
    constexpr std::chrono::milliseconds kBaseBackoff(100);
    events::WebhookPolicy policy;
    auto reject = [&](std::string_view reason) {
        MCP_LOG(Warning, "trigger webhook POST failed: " +
            RedactedWebhookTarget(webhook_url) + ": " + std::string(reason));
    };
    if (!events::ValidateCallbackUrl(webhook_url, policy)) {
        reject("blocked unsafe webhook target");
        return;
    }
    const auto origin = detail::net::ParseUrlSecurityOrigin(webhook_url);
    auto resolver = detail::net::CreateSystemUrlSecurityResolver();
    if (!origin || !resolver) {
        reject("blocked unsafe webhook target");
        return;
    }
    const auto addresses = resolver->Resolve(origin->host);
    if (addresses.empty()) {
        reject("blocked unresolved webhook target");
        return;
    }
    for (const auto& address : addresses) {
        if (!events::ValidateResolvedAddress(FormatSecurityAddress(address), policy)) {
            reject("blocked unsafe webhook target");
            return;
        }
    }
    auto security_policy = MakeWebhookSecurityPolicy(*origin);
    std::string last_error = "unknown error";
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        if (attempt > 0) {
            std::this_thread::sleep_for(kBaseBackoff * (1 << (attempt - 1)));
        }
        try {
            detail::net::HttpRequestSpec req;
            req.method = "POST";
            req.url = webhook_url;
            req.headers["Content-Type"] = "application/json";
            req.body = body;
            req.timeout = timeout;
            req.redirect_policy = detail::HttpRedirectPolicy::NoFollow;
            req.security_policy = security_policy;
            detail::net::HttpClient client;
            auto resp = client.Request(req);
            if (resp.status_code >= 200 && resp.status_code < 300) return;
            last_error = "unexpected status " + std::to_string(resp.status_code);
        } catch (const std::exception& e) {
            last_error = e.what();
        }
    }
    MCP_LOG(Warning, "trigger webhook POST failed: " +
        RedactedWebhookTarget(webhook_url) + ": " +
        StripWebhookSecrets(last_error, webhook_url));
}

} // namespace mcp::ext
