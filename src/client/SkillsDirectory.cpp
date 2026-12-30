#include <mcp/ext/SkillsDirectory.hpp>

#include <mcp/client/SkillVerify.hpp>
#include <mcp/detail/sha256.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mcp {
namespace ext {
namespace skills_directory_internal {

std::string HexEncode(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 0x0f]);
    }
    return out;
}

std::string Digest(std::string_view bytes) {
    return "sha256:" + HexEncode(detail::Sha256::Hash(bytes));
}

std::string SlashPath(const std::filesystem::path& path) {
    std::string out = path.generic_u8string();
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

bool ReadRegularFile(const std::filesystem::path& path, int64_t max_bytes,
                     std::string& content, std::string& error_out) {
    std::error_code ec;
    const bool symlink = std::filesystem::is_symlink(path, ec);
    if (ec) {
        error_out = "skill file cannot be inspected: " + path.u8string();
        return false;
    }
    if (symlink) {
        error_out = "symlink file is rejected: " + path.u8string();
        return false;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || !std::filesystem::is_regular_file(path, ec)) {
        error_out = "skill entry is not a regular file: " + path.u8string();
        return false;
    }
    if (static_cast<int64_t>(size) > max_bytes) {
        error_out = "skill file exceeds byte budget: " + path.u8string();
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error_out = "skill file cannot be opened: " + path.u8string();
        return false;
    }
    content.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (static_cast<int64_t>(content.size()) > max_bytes) {
        error_out = "skill file exceeds byte budget: " + path.u8string();
        return false;
    }
    return true;
}

bool CanonicalRoot(std::string_view root, std::filesystem::path& out,
                   std::string& error_out) {
    namespace fs = std::filesystem;
    if (root.empty()) {
        error_out = "skill directory root is empty";
        return false;
    }
    std::error_code ec;
    const fs::path given{std::string(root)};
    if (fs::is_symlink(given, ec) || ec) {
        error_out = "skill directory root must not be a symbolic link";
        return false;
    }
    const fs::path absolute = fs::absolute(given, ec).lexically_normal();
    if (ec) {
        error_out = "skill directory root cannot be resolved";
        return false;
    }
    out = fs::weakly_canonical(absolute, ec);
    if (ec || !fs::is_directory(out, ec) || ec) {
        error_out = "skill directory root is not a directory";
        return false;
    }
    return true;
}

struct DiskFile {
    std::filesystem::path absolute;
    std::string relative;
    size_t depth;
};

bool CollectFiles(const std::filesystem::path& root,
                  const SkillsDirectoryOptions& options,
                  std::vector<DiskFile>& out, std::string& error_out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::none, ec);
    fs::recursive_directory_iterator end;
    if (ec) {
        error_out = "skill directory cannot be traversed";
        return false;
    }
    for (; it != end; it.increment(ec)) {
        if (ec) {
            error_out = "skill directory traversal failed";
            return false;
        }
        if (it->is_symlink(ec)) {
            error_out = "symbolic link inside skill directory is rejected";
            return false;
        }
        const fs::path relative = fs::relative(it->path(), root, ec);
        if (ec) {
            error_out = "skill entry path cannot be resolved";
            return false;
        }
        size_t depth = 0;
        for (const auto& part : relative) {
            if (!part.empty() && part != ".") ++depth;
        }
        if (depth > options.max_depth) {
            error_out = "skill directory depth limit exceeded";
            return false;
        }
        if (it->is_regular_file(ec) && !ec) {
            out.push_back({it->path(), SlashPath(relative), depth});
        } else if (!it->is_directory(ec) || ec) {
            error_out = "unsupported skill entry type";
            return false;
        }
    }
    std::sort(out.begin(), out.end(),
        [](const DiskFile& a, const DiskFile& b) { return a.relative < b.relative; });
    return true;
}

bool SkillPrefix(const Skill& skill, std::string& prefix) {
    const JsonValue* name = skill.frontmatter.Find("name");
    if (name == nullptr || !name->IsString() || name->GetString().empty()) return false;
    prefix = "skill://";
    return skill.uri == "skill://" + name->GetString() + "/SKILL.md";
}

} // namespace skills_directory_internal

SkillsDirectorySource::SkillsDirectorySource(SkillsDirectoryOptions options)
    : options_(std::move(options)) {}

std::optional<std::vector<Skill>> SkillsDirectorySource::Load(std::string_view root,
                                                              std::string& error_out) const {
    namespace fs = std::filesystem;
    error_out.clear();
    fs::path root_real;
    if (!skills_directory_internal::CanonicalRoot(root, root_real, error_out)) return std::nullopt;
    std::vector<skills_directory_internal::DiskFile> files;
    if (!skills_directory_internal::CollectFiles(root_real, options_, files, error_out)) {
        return std::nullopt;
    }
    std::map<std::string, std::vector<skills_directory_internal::DiskFile>> grouped;
    for (const auto& file : files) {
        const size_t slash = file.relative.find('/');
        if (slash == std::string::npos || slash + 1 == file.relative.size()) {
            error_out = "skill file is outside a skill directory: " + file.relative;
            return std::nullopt;
        }
        grouped[file.relative.substr(0, slash)].push_back(file);
    }
    std::vector<Skill> skills;
    int64_t total_bytes = 0;
    size_t total_files = 0;
    for (const auto& group : grouped) {
        const std::string& name = group.first;
        const auto& entries = group.second;
        const std::string main_uri = "skill://" + name + "/SKILL.md";
        const auto main_it = std::find_if(entries.begin(), entries.end(),
            [&name](const skills_directory_internal::DiskFile& f) {
                return f.relative == name + "/SKILL.md";
            });
        if (main_it == entries.end()) {
            error_out = "skill directory has no SKILL.md: " + name;
            return std::nullopt;
        }
        std::string main_bytes;
        if (!skills_directory_internal::ReadRegularFile(main_it->absolute,
                options_.max_file_bytes, main_bytes, error_out)) {
            return std::nullopt;
        }
        std::string frontmatter_text;
        std::string body;
        if (!SplitSkillDocument(main_bytes, frontmatter_text, body, error_out)) {
            return std::nullopt;
        }
        JsonValue frontmatter;
        if (!ParseFrontmatter(frontmatter_text, frontmatter, error_out)) return std::nullopt;
        const JsonValue* fm_name = frontmatter.Find("name");
        const JsonValue* fm_description = frontmatter.Find("description");
        if (fm_name == nullptr || !fm_name->IsString() || fm_name->GetString() != name ||
            fm_description == nullptr || !fm_description->IsString() ||
            fm_description->GetString().empty()) {
            error_out = "SKILL.md frontmatter name or description is invalid: " + name;
            return std::nullopt;
        }
        Skill skill;
        skill.uri = main_uri;
        skill.frontmatter = std::move(frontmatter);
        if (entries.size() > options_.max_files) {
            error_out = "skill file count limit exceeded: " + name;
            return std::nullopt;
        }
        total_files += entries.size();
        if (total_files > options_.max_files) {
            error_out = "total skill file count limit exceeded";
            return std::nullopt;
        }
        std::vector<SkillResource> resources;
        for (const auto& entry : entries) {
            std::string bytes;
            if (!skills_directory_internal::ReadRegularFile(entry.absolute,
                    options_.max_file_bytes, bytes, error_out)) {
                return std::nullopt;
            }
            total_bytes += static_cast<int64_t>(bytes.size());
            if (total_bytes > options_.max_total_bytes) {
                error_out = "total skill byte limit exceeded";
                return std::nullopt;
            }
            SkillResource resource;
            resource.uri = "skill://" + entry.relative;
            resource.digest = skills_directory_internal::Digest(bytes);
            resource.size = static_cast<int64_t>(bytes.size());
            resources.push_back(std::move(resource));
        }
        skill.resources = std::move(resources);
        if (!CheckSkillLimits(skill, error_out)) return std::nullopt;
        if (!VerifyFrontmatterBytes(skill, main_bytes, error_out)) return std::nullopt;
        skills.push_back(std::move(skill));
    }
    std::sort(skills.begin(), skills.end(),
        [](const Skill& a, const Skill& b) { return a.uri < b.uri; });
    return skills;
}

bool VerifySkillDirectory(const Skill& skill, std::string_view root,
                          std::string& error_out) {
    error_out.clear();
    const auto* manifest = std::get_if<std::vector<SkillResource>>(&skill.resources);
    if (manifest == nullptr) {
        error_out = "skill resources are not a file manifest";
        return false;
    }
    if (!skill.frontmatter.IsObject()) {
        error_out = "skill frontmatter is not an object";
        return false;
    }
    const JsonValue* name = skill.frontmatter.Find("name");
    if (name == nullptr || !name->IsString() || name->GetString().empty()) {
        error_out = "skill frontmatter has no name";
        return false;
    }
    std::string prefix;
    if (!skills_directory_internal::SkillPrefix(skill, prefix)) {
        error_out = "skill uri is malformed";
        return false;
    }
    if (!CheckSkillLimits(skill, error_out)) return false;
    std::filesystem::path root_real;
    if (!skills_directory_internal::CanonicalRoot(root, root_real, error_out)) return false;
    int64_t total_bytes = 0;
    for (const auto& resource : *manifest) {
        if (resource.uri.rfind(prefix, 0) != 0) {
            error_out = "skill resource uri escapes its directory: " + resource.uri;
            return false;
        }
        const std::string relative = resource.uri.substr(prefix.size());
        std::string resolved;
        if (!ResolveSkillLocalPath(root_real.u8string(), relative, resolved, error_out)) {
            return false;
        }
        std::string bytes;
        if (!skills_directory_internal::ReadRegularFile(std::filesystem::path{resolved},
                kMaxSkillDecodedBytes, bytes, error_out)) {
            return false;
        }
        total_bytes += static_cast<int64_t>(bytes.size());
        if (total_bytes > kMaxSkillTotalBytes) {
            error_out = "total skill byte limit exceeded";
            return false;
        }
        if (!VerifyFileBytes(resource, bytes, error_out)) return false;
        if (relative == name->GetString() + "/SKILL.md" &&
            !VerifyFrontmatterBytes(skill, bytes, error_out)) {
            return false;
        }
    }
    return true;
}

} // namespace ext
} // namespace mcp
