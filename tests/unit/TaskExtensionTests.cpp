#include <mcp/McpError.hpp>
#include <mcp/ext/TasksExtension.hpp>
#include <mcp/storage/FileTaskStore.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace mcp;
using namespace mcp::ext;

namespace {

TasksExtensionOptions Enabled() {
    TasksExtensionOptions options;
    options.enabled = true;
    options.default_ttl_ms = 60000;
    options.poll_interval_ms = 1000;
    return options;
}

JsonRpcRequest MakeRequest(std::string method, std::string params = "{}") {
    JsonRpcRequest req;
    req.id = int64_t{1};
    req.method = std::move(method);
    req.params = JsonValue::Parse(params);
    return req;
}

std::string TaskIdOf(const JsonValue& handle) {
    return handle.Find("task")->Find("taskId")->GetString();
}

std::filesystem::path TaskPath() {
    static const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "mcp_task_extension_tests";
    std::filesystem::create_directories(dir);
    return dir / "tasks.jsonl";
}

} // namespace

TEST(TaskExtensionTest, CapabilityGatingAnd2026EraOnly) {
    TasksExtension disabled(std::make_shared<InMemoryTaskStore>());
    EXPECT_FALSE(disabled.CapabilitySettings().has_value());
    EXPECT_THROW((void)disabled.HandleRequest(MakeRequest("tasks/list"), "alice"), McpError);

    TasksExtension enabled(std::make_shared<InMemoryTaskStore>(), Enabled());
    ASSERT_TRUE(enabled.CapabilitySettings().has_value());
    EXPECT_EQ(enabled.SupportedMethods().size(), 6u);
    EXPECT_THROW((void)enabled.HandleRequest(MakeRequest("tasks/list"), "alice", {}, "2025-11-25"),
                 McpError);
    try {
        (void)enabled.HandleRequest(MakeRequest("tasks/list"), "");
        FAIL() << "missing principal must fail closed";
    } catch (const McpError& error) {
        EXPECT_EQ(static_cast<int32_t>(error.Code()), -32021);
        ASSERT_TRUE(error.Data().has_value());
        EXPECT_TRUE(error.Data()->Find("requiredCapabilities") != nullptr);
    }
}

TEST(TaskExtensionTest, CreateToolTaskAndHandleLifecycle) {
    TasksExtension extension(std::make_shared<InMemoryTaskStore>(), Enabled());
    const JsonValue handle = extension.CreateToolTask(
        "slow_compute", JsonValue::Parse(R"({"seconds":2})"),
        "alice", {"tools:read"}, 45000);
    const std::string id = TaskIdOf(handle);
    EXPECT_EQ(id.rfind("task_", 0), 0u);
    EXPECT_EQ(handle.Find("task")->Find("status")->GetString(), "working");
    EXPECT_EQ(handle.Find("task")->Find("ttl")->GetInt(), 45000);
    EXPECT_EQ(handle.Find("task")->Find("toolName")->GetString(), "slow_compute");
    EXPECT_EQ(extension.TaskCount(), 1u);

    const JsonValue fetched = extension.HandleRequest(
        MakeRequest("tasks/get", "{\"taskId\":\"" + id + "\"}"), "alice", {"tools:read"});
    EXPECT_EQ(fetched.Find("status")->GetString(), "working");
    EXPECT_EQ(fetched.Find("taskResultType")->GetString(), "task");
    EXPECT_EQ(fetched.Find("resultType")->GetString(), "complete");

    EXPECT_TRUE(extension.SetTaskStatus(id, "alice", TaskStatus::Working, {"tools:read"}));
    const JsonValue updated = extension.HandleRequest(
        MakeRequest("tasks/update", std::string("{\"taskId\":\"") + id +
            "\",\"status\":\"completed\",\"message\":\"done\"}"), "alice", {"tools:read"});
    EXPECT_EQ(updated.Find("status")->GetString(), "completed");
    EXPECT_EQ(updated.Find("statusMessage")->GetString(), "done");

    const JsonValue result = extension.HandleRequest(
        MakeRequest("tasks/result", "{\"taskId\":\"" + id + "\"}"), "alice", {"tools:read"});
    EXPECT_EQ(result.Find("status")->GetString(), "completed");
    EXPECT_TRUE(result.Find("result") != nullptr);

    const JsonValue deleted = extension.HandleRequest(
        MakeRequest("tasks/delete", "{\"taskId\":\"" + id + "\"}"), "alice", {"tools:read"});
    EXPECT_EQ(deleted.Find("resultType")->GetString(), "complete");
    EXPECT_EQ(extension.TaskCount(), 0u);
}

TEST(TaskExtensionTest, OwnerAndScopeIsolation) {
    TasksExtension extension(std::make_shared<InMemoryTaskStore>(), Enabled());
    const std::string id = TaskIdOf(extension.CreateToolTask(
        "job", JsonValue::Parse(R"({})"), "alice", {"tools:read"}));
    const std::string get_params = "{\"taskId\":\"" + id + "\"}";
    for (const auto& method : {"tasks/get", "tasks/result", "tasks/cancel"}) {
        try {
            (void)extension.HandleRequest(MakeRequest(method, get_params), "bob");
            FAIL() << "cross-principal access must be rejected";
        } catch (const McpError& error) {
            EXPECT_EQ(error.Code(), McpErrorCode::InvalidParams);
            ASSERT_TRUE(error.Data().has_value());
            EXPECT_EQ(error.Data()->Find("kind")->GetString(), "task");
        }
    }
    EXPECT_THROW((void)extension.HandleRequest(MakeRequest("tasks/get", get_params),
                                               "alice", {}), McpError);
    EXPECT_NO_THROW((void)extension.HandleRequest(MakeRequest("tasks/get", get_params),
                                                  "alice", {"tools:read", "tools:write"}));

    const JsonValue alice_list = extension.HandleRequest(MakeRequest("tasks/list"),
                                                         "alice", {"tools:read"});
    EXPECT_EQ(alice_list.Find("tasks")->GetArray().size(), 1u);
    const JsonValue bob_list = extension.HandleRequest(MakeRequest("tasks/list"), "bob");
    EXPECT_EQ(bob_list.Find("tasks")->GetArray().size(), 0u);
    EXPECT_FALSE(extension.SetTaskStatus(id, "bob", TaskStatus::Cancelled));
}

TEST(TaskExtensionTest, CancelAndTerminalTransitions) {
    TasksExtension extension(std::make_shared<InMemoryTaskStore>(), Enabled());
    const std::string id = TaskIdOf(extension.CreateToolTask("job", JsonValue::Parse(R"({})"), "alice"));
    const std::string params = "{\"taskId\":\"" + id + "\"}";
    const JsonValue cancelled = extension.HandleRequest(MakeRequest("tasks/cancel", params), "alice");
    EXPECT_EQ(cancelled.Find("status")->GetString(), "cancelled");
    EXPECT_THROW((void)extension.HandleRequest(MakeRequest("tasks/result", params), "alice"),
                 McpError);
    EXPECT_THROW((void)extension.HandleRequest(
        MakeRequest("tasks/update", "{\"taskId\":\"" + id + "\",\"status\":\"completed\"}"),
        "alice"), McpError);
    EXPECT_THROW((void)extension.HandleRequest(MakeRequest("tasks/get", R"({})"), "alice"),
                 McpError);
}

TEST(TaskExtensionTest, ExpirationReclaimAndFilePersistence) {
    const auto path = TaskPath();
    std::filesystem::remove(path);
    {
        TasksExtension extension(std::make_shared<FileTaskStore>(path), Enabled());
        const JsonValue short_handle = extension.CreateToolTask(
            "short", JsonValue::Parse(R"({})"), "alice", {}, 1000);
        const std::string short_id = TaskIdOf(short_handle);
        const int64_t created_at = std::stoll(
            short_handle.Find("task")->Find("createdAt")->GetString());
        (void)extension.CreateToolTask("long", JsonValue::Parse(R"({})"),
                                       "alice", {}, 60000);
        EXPECT_EQ(extension.TaskCount(), 2u);
        (void)extension.HandleRequest(
            MakeRequest("tasks/update", "{\"taskId\":\"" + short_id +
                "\",\"status\":\"completed\"}"), "alice");
        EXPECT_EQ(extension.ReclaimExpired(created_at + 1500), 1u);
        EXPECT_EQ(extension.TaskCount(), 1u);
    }
    std::ofstream out(path, std::ios::app);
    out << "{\"truncated\":\n";
    out.close();

    TasksExtension reopened(std::make_shared<FileTaskStore>(path), Enabled());
    EXPECT_EQ(reopened.TaskCount(), 1u);
    const JsonValue list = reopened.HandleRequest(MakeRequest("tasks/list"), "alice");
    const auto& tasks = list.Find("tasks")->GetArray();
    ASSERT_EQ(tasks.size(), 1u);
    EXPECT_EQ(tasks[0].Find("status")->GetString(), "working");
    EXPECT_EQ(tasks[0].Find("ttl")->GetInt(), 60000);
    std::filesystem::remove(path);
}
