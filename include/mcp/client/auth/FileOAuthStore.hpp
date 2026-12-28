#pragma once
#include <mcp/Export.hpp>
#include <mcp/storage/FileTokenCache.hpp>

#include <filesystem>
#include <string_view>

namespace mcp {

class MCP_API FileOAuthStore : public FileTokenCache {
public:
    FileOAuthStore(std::filesystem::path base_dir, std::string_view user_key = {});
    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }

private:
    [[nodiscard]] static std::filesystem::path MakePath(
        const std::filesystem::path& base_dir, std::string_view user_key);

    std::filesystem::path path_;
};

} // namespace mcp
