#include <mcp/client/SkillVerify.hpp>
#include <mcp/ext/SkillsDirectory.hpp>
#include <mcp/detail/sha256.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace mcp;
using namespace mcp::ext;

namespace {

std::filesystem::path DirRoot() {
    static const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "mcp_skills_directory_tests";
    return root;
}

void WriteFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

std::string Sha256Hex(const std::string& content) {
    static constexpr char kHex[] = "0123456789abcdef";
    const auto raw = detail::Sha256::Hash(content);
    std::string out;
    for (unsigned char c : raw) {
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 0x0f]);
    }
    return "sha256:" + out;
}

} // namespace

TEST(SkillsDirectoryTest, EnumerateAndVerifyFrontmatterDigestAndSize) {
    const auto root = DirRoot() / "valid";
    std::filesystem::remove_all(root);
    const std::string main = "---\nname: alpha\ndescription: Alpha skill\n---\nHello\n";
    const std::string note = "reference notes\n";
    WriteFile(root / "alpha" / "SKILL.md", main);
    WriteFile(root / "alpha" / "references" / "notes.md", note);
    std::string error;
    const auto skills = SkillsDirectorySource().Load(root.string(), error);
    ASSERT_TRUE(error.empty()) << error;
    ASSERT_TRUE(skills.has_value()) << error;
    ASSERT_EQ(skills->size(), 1u);
    EXPECT_EQ((*skills)[0].uri, "skill://alpha/SKILL.md");
    ASSERT_TRUE((*skills)[0].frontmatter.IsObject());
    EXPECT_EQ((*skills)[0].frontmatter.Find("name")->GetString(), "alpha");
    EXPECT_EQ((*skills)[0].frontmatter.Find("description")->GetString(), "Alpha skill");
    const auto* manifest = std::get_if<std::vector<SkillResource>>(&(*skills)[0].resources);
    ASSERT_NE(manifest, nullptr);
    ASSERT_EQ(manifest->size(), 2u);
    EXPECT_EQ((*manifest)[0].digest, Sha256Hex(main));
    EXPECT_EQ((*manifest)[0].size, static_cast<int64_t>(main.size()));
    EXPECT_EQ((*manifest)[1].digest, Sha256Hex(note));
    EXPECT_TRUE(VerifySkillDirectory((*skills)[0], root.string(), error)) << error;
    std::filesystem::remove_all(root);
}

TEST(SkillsDirectoryTest, RejectDigestMismatchAndOversizedFile) {
    const auto root = DirRoot() / "tampered";
    std::filesystem::remove_all(root);
    const std::string main = "---\nname: beta\ndescription: Beta\n---\nbody\n";
    WriteFile(root / "beta" / "SKILL.md", main);
    std::string error;
    const auto skills = SkillsDirectorySource().Load(root.string(), error);
    ASSERT_TRUE(skills.has_value()) << error;
    ASSERT_EQ(skills->size(), 1u);
    Skill tampered = (*skills)[0];
    auto* resources = std::get_if<std::vector<SkillResource>>(&tampered.resources);
    ASSERT_NE(resources, nullptr);
    (*resources)[0].digest = Sha256Hex("other content");
    EXPECT_FALSE(VerifySkillDirectory(tampered, root.string(), error));
    EXPECT_NE(error.find("digest"), std::string::npos);

    SkillsDirectoryOptions limits;
    limits.max_file_bytes = 4;
    EXPECT_FALSE(SkillsDirectorySource(limits).Load(root.string(), error));
    std::filesystem::remove_all(root);
}

TEST(SkillsDirectoryTest, RejectTraversalAbsoluteAndSymlinkEscape) {
    const auto root = DirRoot() / "safety";
    std::filesystem::remove_all(root);
    WriteFile(root / "safe" / "SKILL.md",
              "---\nname: safe\ndescription: Safe\n---\nok\n");
    const auto outside = DirRoot() / "outside.txt";
    WriteFile(outside, "secret");
    std::string error;
    const auto skills = SkillsDirectorySource().Load(root.string(), error);
    ASSERT_TRUE(skills.has_value()) << error;
    ASSERT_EQ(skills->size(), 1u);
    Skill escaping = (*skills)[0];
    auto* resources = std::get_if<std::vector<SkillResource>>(&escaping.resources);
    ASSERT_NE(resources, nullptr);
    resources->push_back(SkillResource{"skill://safe/../../outside.txt",
                                       Sha256Hex("secret"), 6});
    EXPECT_FALSE(VerifySkillDirectory(escaping, root.string(), error));

    std::error_code ec;
    std::filesystem::create_directory_symlink(outside,
        root / "safe" / "link.txt", ec);
    if (!ec) {
        EXPECT_FALSE(SkillsDirectorySource().Load(root.string(), error));
    }
    EXPECT_FALSE(SkillsDirectorySource().Load("C:\\absolute", error));
    std::filesystem::remove_all(root);
    std::filesystem::remove(outside, ec);
}
