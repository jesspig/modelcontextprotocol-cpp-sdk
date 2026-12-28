#include <mcp/ext/TasksExtension.hpp>

#include <mcp/McpError.hpp>
#include <mcp/ext/DPoP.hpp>

#include <algorithm>
#include <utility>
#include <map>

namespace mcp {
namespace ext {
namespace tasks_internal {

JsonValue MakeObject() {
    return JsonValue(JsonValue::object_tag);
}

JsonValue MakeArray() {
    return JsonValue(JsonValue::array_tag);
}

const char* StatusString(TaskStatus status) {
    switch (status) {
        case TaskStatus::Pending: return "pending";
        case TaskStatus::Working: return "working";
        case TaskStatus::Completed: return "completed";
        case TaskStatus::Failed: return "failed";
        case TaskStatus::Cancelled: return "cancelled";
        case TaskStatus::InputRequired: return "input_required";
    }
    return "pending";
}

bool ScopesAllow(const std::vector<std::string>& granted,
                 const std::vector<std::string>& required) {
    for (const auto& scope : required) {
        if (std::find(granted.begin(), granted.end(), scope) == granted.end()) return false;
    }
    return true;
}

std::string RequireTaskId(const JsonValue& params) {
    const JsonValue* id = params.Find("taskId");
    if (id == nullptr || !id->IsString() || id->GetString().empty()) {
        throw McpError(McpErrorCode::InvalidParams, "invalid or missing taskId");
    }
    return id->GetString();
}

void ApplyToolBinding(JsonValue& entry, const TaskState& state,
                      const std::map<std::string, std::pair<std::string, JsonValue>>& bindings) {
    if (entry.Find("toolName") == nullptr) {
        const auto it = bindings.find(state.task_id);
        if (it != bindings.end()) {
            entry["toolName"] = JsonValue(it->second.first);
            entry["toolArguments"] = it->second.second;
        }
    }
}

} // namespace tasks_internal

TasksExtension::TasksExtension(std::shared_ptr<IMcpTaskStore> store,
                               TasksExtensionOptions options)
    : store_(std::move(store)), options_(std::move(options)) {}

std::optional<JsonValue> TasksExtension::CapabilitySettings() const {
    if (!options_.enabled) return std::nullopt;
    return tasks_internal::MakeObject();
}

std::vector<std::string> TasksExtension::SupportedMethods() const {
    return {"tasks/get", "tasks/update", "tasks/cancel",
            "tasks/result", "tasks/list", "tasks/delete"};
}

void TasksExtension::RequireEnabled(std::string_view method, std::string_view principal,
                                    std::string_view protocol_version) const {
    if (!options_.enabled || protocol_version < "2026-07-28") {
        throw McpError(McpErrorCode::MethodNotFound, "method not found: " + std::string(method));
    }
    if (principal.empty()) {
        JsonValue required = tasks_internal::MakeObject();
        required["tasks"] = tasks_internal::MakeObject();
        JsonValue data = tasks_internal::MakeObject();
        data["requiredCapabilities"] = std::move(required);
        throw McpError(McpErrorCode::MissingRequiredClientCapability,
            "authenticated principal required for tasks", std::move(data));
    }
}

JsonValue TasksExtension::SerializeTask(const TaskState& state, bool complete_result_type) {
    JsonValue out = tasks_internal::MakeObject();
    out["taskId"] = JsonValue(state.task_id);
    out["status"] = JsonValue(tasks_internal::StatusString(state.status));
    out["taskResultType"] = JsonValue("task");
    if (complete_result_type) out["resultType"] = JsonValue("complete");
    if (state.result.has_value()) {
        out[state.status == TaskStatus::Failed ? "error" : "result"] = *state.result;
    }
    if (state.error_message.has_value()) out["errorMessage"] = JsonValue(*state.error_message);
    if (!state.created_at.empty()) out["createdAt"] = JsonValue(state.created_at);
    if (state.last_updated_at.has_value()) out["lastUpdatedAt"] = JsonValue(*state.last_updated_at);
    if (state.ttl_ms.has_value()) out["ttl"] = JsonValue(*state.ttl_ms);
    if (state.poll_interval_ms.has_value()) out["pollInterval"] = JsonValue(*state.poll_interval_ms);
    if (state.tool_name.has_value()) out["toolName"] = JsonValue(*state.tool_name);
    if (state.tool_arguments.has_value()) out["toolArguments"] = *state.tool_arguments;
    return out;
}

JsonValue TasksExtension::SerializeStoredTask(const TaskState& state) const {
    JsonValue entry = SerializeTask(state);
    std::lock_guard<std::mutex> lock(mutex_);
    tasks_internal::ApplyToolBinding(entry, state, tool_bindings_);
    return entry;
}

TaskState TasksExtension::RequireOwnedTask(const std::string& task_id,
                                           std::string_view principal,
                                           const std::vector<std::string>& scopes) const {
    const auto stored = store_->GetTask(task_id);
    if (!stored.has_value() || stored->owner != principal ||
        !tasks_internal::ScopesAllow(scopes, stored->authorized_scopes)) {
        JsonValue data = tasks_internal::MakeObject();
        data["kind"] = JsonValue("task");
        throw McpError(McpErrorCode::InvalidParams, "unknown task: " + task_id, std::move(data));
    }
    return *stored;
}

JsonValue TasksExtension::CreateToolTask(std::string tool_name, JsonValue arguments,
                                         std::string_view principal,
                                         const std::vector<std::string>& scopes,
                                         std::optional<int64_t> ttl_ms) {
    RequireEnabled("tasks/create", principal, "2026-07-28");
    if (tool_name.empty()) {
        throw McpError(McpErrorCode::InvalidParams, "invalid tool name");
    }
    const int64_t ttl = ttl_ms.value_or(options_.default_ttl_ms.value_or(60000));
    if (ttl <= 0) {
        throw McpError(McpErrorCode::InvalidParams, "invalid task ttl");
    }
    const std::string id = "task_" + dpop::GenerateNonce(16);
    (void)store_->CreateTask(id, std::string(principal), scopes, ttl);
    (void)store_->BindTaskTool(id, tool_name, arguments);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tool_bindings_[id] = {tool_name, arguments};
    }
    (void)store_->SetTaskStatus(id, TaskStatus::Working);
    const auto state = store_->GetTask(id);
    JsonValue out = tasks_internal::MakeObject();
    out["resultType"] = JsonValue("complete");
    out["task"] = SerializeStoredTask(state.value_or(TaskState{}));
    return out;
}

JsonValue TasksExtension::HandleRequest(const JsonRpcRequest& req,
                                        std::string_view principal,
                                        const std::vector<std::string>& scopes,
                                        std::string_view protocol_version) {
    RequireEnabled(req.method, principal, protocol_version);
    const JsonValue params = req.params.value_or(JsonValue(JsonValue::object_tag));
    if (!params.IsObject()) {
        throw McpError(McpErrorCode::InvalidParams, "params must be an object");
    }
    JsonValue result = tasks_internal::MakeObject();
    result["resultType"] = JsonValue("complete");
    if (req.method == "tasks/list") {
        auto tasks = store_->GetAllTasks();
        std::vector<TaskState> owned;
        for (auto& task : tasks) {
            if (task.owner == principal &&
                tasks_internal::ScopesAllow(scopes, task.authorized_scopes)) {
                owned.push_back(std::move(task));
            }
        }
        std::sort(owned.begin(), owned.end(),
            [](const TaskState& a, const TaskState& b) { return a.task_id < b.task_id; });
        JsonValue items = tasks_internal::MakeArray();
        for (const auto& task : owned) {
            JsonValue entry = SerializeStoredTask(task);
            std::lock_guard<std::mutex> lock(mutex_);
            const auto message = status_messages_.find(task.task_id);
            if (message != status_messages_.end() && entry.Find("statusMessage") == nullptr) {
                entry["statusMessage"] = JsonValue(message->second);
            }
            items.PushBack(std::move(entry));
        }
        result["tasks"] = std::move(items);
        return result;
    }
    const std::string id = tasks_internal::RequireTaskId(params);
    const TaskState state = RequireOwnedTask(id, principal, scopes);
    if (req.method == "tasks/get") {
        JsonValue entry = SerializeStoredTask(state);
        std::lock_guard<std::mutex> lock(mutex_);
        const auto message = status_messages_.find(id);
        if (message != status_messages_.end() && entry.Find("statusMessage") == nullptr) {
            entry["statusMessage"] = JsonValue(message->second);
        }
        return entry;
    }
    if (req.method == "tasks/update") {
        const JsonValue* status = params.Find("status");
        if (status == nullptr || !status->IsString()) {
            throw McpError(McpErrorCode::InvalidParams, "invalid task status");
        }
        const std::string& value = status->GetString();
        const JsonValue* payload = params.Find("result");
        const JsonValue fallback = payload != nullptr ? *payload : JsonValue(JsonValue::object_tag);
        bool ok = false;
        if (value == "completed") ok = store_->UpdateTask(id, payload == nullptr
            ? std::optional<JsonValue>(fallback) : std::optional<JsonValue>(*payload));
        else if (value == "failed") ok = store_->FailTask(id, fallback);
        else if (value == "cancelled") ok = store_->CancelTask(id, std::nullopt);
        else if (value == "working") ok = store_->SetTaskStatus(id, TaskStatus::Working);
        else throw McpError(McpErrorCode::InvalidParams, "invalid task status: " + value);
        if (!ok) {
            throw McpError(McpErrorCode::InvalidParams, "task cannot transition to " + value);
        }
        if (const JsonValue* message = params.Find("message")) {
            if (message->IsString()) {
                std::lock_guard<std::mutex> lock(mutex_);
                status_messages_[id] = message->GetString();
            }
        }
        JsonValue updated = SerializeStoredTask(store_->GetTask(id).value_or(state));
        std::lock_guard<std::mutex> lock(mutex_);
        const auto message = status_messages_.find(id);
        if (message != status_messages_.end()) updated["statusMessage"] = JsonValue(message->second);
        return updated;
    }
    if (req.method == "tasks/cancel") {
        const JsonValue* reason = params.Find("reason");
        const auto text = reason != nullptr && reason->IsString()
            ? std::optional<std::string>(reason->GetString()) : std::nullopt;
        if (!store_->CancelTask(id, text)) {
            throw McpError(McpErrorCode::InvalidParams, "task cannot be cancelled");
        }
        return SerializeStoredTask(store_->GetTask(id).value_or(state));
    }
    if (req.method == "tasks/result") {
        if (state.status == TaskStatus::Failed) {
            throw McpError(McpErrorCode::HandlerError,
                state.error_message.value_or("task failed"), state.result);
        }
        if (state.status == TaskStatus::Cancelled) {
            throw McpError(McpErrorCode::RequestCancelled, "task cancelled");
        }
        if (state.status != TaskStatus::Completed) {
            throw McpError(McpErrorCode::InvalidParams, "task is not complete");
        }
        return SerializeStoredTask(state);
    }
    if (req.method == "tasks/delete") {
        if (!store_->RemoveTask(id)) {
            throw McpError(McpErrorCode::InvalidParams, "unknown task: " + id);
        }
        std::lock_guard<std::mutex> lock(mutex_);
        status_messages_.erase(id);
        tool_bindings_.erase(id);
        return result;
    }
    throw McpError(McpErrorCode::MethodNotFound, "method not found: " + req.method);
}

bool TasksExtension::SetTaskStatus(const std::string& task_id, std::string_view principal,
                                   TaskStatus status,
                                   const std::vector<std::string>& scopes) {
    try {
        (void)RequireOwnedTask(task_id, principal, scopes);
    } catch (const McpError&) {
        return false;
    }
    return store_->SetTaskStatus(task_id, status);
}

size_t TasksExtension::ReclaimExpired(int64_t now_ms) {
    size_t removed = 0;
    for (const auto& id : store_->GetExpiredTaskIds(now_ms)) {
        if (store_->RemoveTask(id)) ++removed;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& id : store_->GetExpiredTaskIds(now_ms)) {
        status_messages_.erase(id);
        tool_bindings_.erase(id);
    }
    return removed;
}

size_t TasksExtension::TaskCount() const {
    return store_->GetAllTasks().size();
}

} // namespace ext
} // namespace mcp
