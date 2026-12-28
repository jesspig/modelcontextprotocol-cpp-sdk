#pragma once
#include <mcp/Export.hpp>
#include <mcp/ext/ServerCard.hpp>
#include <mcp/JsonValue.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {

inline constexpr std::string_view kServerCardMediaType =
    "application/mcp-server-card+json";
inline constexpr std::string_view kAiCatalogWellKnownPath =
    "/.well-known/ai-catalog.json";

class MCP_API ServerCardRegistry {
public:
    explicit ServerCardRegistry(bool enabled = false);
    [[nodiscard]] std::optional<JsonValue> CapabilitySettings() const;
    void Register(ServerCard card);
    [[nodiscard]] std::optional<JsonValue> Get(const std::string& name) const;
    [[nodiscard]] std::vector<std::string> List() const;
    [[nodiscard]] bool Remove(const std::string& name);
    [[nodiscard]] JsonValue CatalogEntry(const std::string& name,
                                         std::string_view card_url) const;
    [[nodiscard]] static std::string_view MediaType();
    [[nodiscard]] static std::string_view WellKnownPath();

private:
    bool enabled_;
    std::map<std::string, JsonValue> cards_;
};

} // namespace ext
} // namespace mcp
