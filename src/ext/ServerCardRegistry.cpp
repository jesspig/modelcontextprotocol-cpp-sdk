#include <mcp/ext/ServerCardRegistry.hpp>

#include <mcp/McpError.hpp>

#include <algorithm>
#include <cctype>
#include <utility>

namespace mcp {
namespace ext {
namespace card_registry_internal {

bool IsHttpsCardUrl(std::string_view url) {
    if (url.size() < 9 || url.size() > 2048) return false;
    if (url.compare(0, 8, "https://") != 0) return false;
    for (unsigned char c : url) {
        if (c < 0x21 || c > 0x7e) return false;
    }
    const size_t authority_start = 8;
    const size_t end = url.find_first_of("/?#", authority_start);
    const std::string_view authority = end == std::string_view::npos
        ? url.substr(authority_start) : url.substr(authority_start, end - authority_start);
    return !authority.empty() && authority.find('@') == std::string_view::npos;
}

} // namespace card_registry_internal

ServerCardRegistry::ServerCardRegistry(bool enabled) : enabled_(enabled) {}

std::optional<JsonValue> ServerCardRegistry::CapabilitySettings() const {
    (void)enabled_;
    return std::nullopt;
}

void ServerCardRegistry::Register(ServerCard card) {
    if (!enabled_) throw McpError(McpErrorCode::MethodNotFound, "server card registry is disabled");
    const std::string name = card.name;
    cards_[name] = SerializeCard(std::move(card));
}

std::optional<JsonValue> ServerCardRegistry::Get(const std::string& name) const {
    const auto it = cards_.find(name);
    if (it == cards_.end()) return std::nullopt;
    return it->second;
}

std::vector<std::string> ServerCardRegistry::List() const {
    std::vector<std::string> names;
    names.reserve(cards_.size());
    for (const auto& [name, _] : cards_) names.push_back(name);
    return names;
}

bool ServerCardRegistry::Remove(const std::string& name) {
    return cards_.erase(name) > 0;
}

JsonValue ServerCardRegistry::CatalogEntry(const std::string& name,
                                           std::string_view card_url) const {
    if (cards_.count(name) == 0) {
        throw McpError(McpErrorCode::InvalidParams, "unknown server card: " + name);
    }
    if (!card_registry_internal::IsHttpsCardUrl(card_url)) {
        throw McpError(McpErrorCode::InvalidParams, "server card url must be https");
    }
    JsonValue entry(JsonValue::object_tag);
    entry["type"] = JsonValue(std::string(kServerCardMediaType));
    entry["url"] = JsonValue(std::string(card_url));
    return entry;
}

std::string_view ServerCardRegistry::MediaType() { return kServerCardMediaType; }

std::string_view ServerCardRegistry::WellKnownPath() { return kAiCatalogWellKnownPath; }

} // namespace ext
} // namespace mcp
