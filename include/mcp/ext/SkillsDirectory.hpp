#pragma once
#include <mcp/Export.hpp>
#include <mcp/McpTypes.hpp>
#include <mcp/client/SkillVerify.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {

struct SkillsDirectoryOptions {
    size_t max_depth{8};
    size_t max_files{kMaxSkillFiles};
    int64_t max_total_bytes{kMaxSkillTotalBytes};
    int64_t max_file_bytes{1048576};
    bool follow_symlinks{false};
};

class MCP_API SkillsDirectorySource {
public:
    explicit SkillsDirectorySource(SkillsDirectoryOptions options = {});
    [[nodiscard]] std::optional<std::vector<Skill>> Load(std::string_view root,
                                                         std::string& error_out) const;

private:
    SkillsDirectoryOptions options_;
};

[[nodiscard]] bool VerifySkillDirectory(const Skill& skill, std::string_view root,
                                        std::string& error_out);

} // namespace ext
} // namespace mcp
