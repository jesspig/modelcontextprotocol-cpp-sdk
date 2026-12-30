#include <mcp/client/auth/FileOAuthStore.hpp>
#include <mcp/detail/sha256.hpp>

namespace mcp {
namespace {
std::filesystem::path StorePath(const std::filesystem::path& base, std::string_view user_key) {
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    static constexpr char kHex[] = "0123456789abcdef";
    const auto digest = detail::Sha256::Hash(user_key);
    std::string suffix;
    for (size_t i = 0; i < 8; ++i) {
        const auto byte = static_cast<unsigned char>(digest[i]);
        suffix.push_back(kHex[byte >> 4]);
        suffix.push_back(kHex[byte & 0x0f]);
    }
    return base / ("oauth-" + suffix + ".json");
}
} // namespace

std::filesystem::path FileOAuthStore::MakePath(const std::filesystem::path& base_dir,
                                               std::string_view user_key) {
    return StorePath(base_dir, user_key);
}

FileOAuthStore::FileOAuthStore(std::filesystem::path base_dir, std::string_view user_key)
    : FileTokenCache(MakePath(base_dir, user_key)), path_(MakePath(base_dir, user_key)) {}

} // namespace mcp
