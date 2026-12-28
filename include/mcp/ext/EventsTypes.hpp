#pragma once
#include <mcp/Export.hpp>
#include <mcp/JsonValue.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {
namespace events {

inline constexpr std::string_view kExtensionId = "io.modelcontextprotocol/events";
inline constexpr std::string_view kEventsList = "events/list";
inline constexpr std::string_view kEventsPoll = "events/poll";
inline constexpr std::string_view kEventsStream = "events/stream";
inline constexpr std::string_view kEventsSubscribe = "events/subscribe";
inline constexpr std::string_view kEventsUnsubscribe = "events/unsubscribe";
inline constexpr std::string_view kNotificationActive = "notifications/events/active";
inline constexpr std::string_view kNotificationEvent = "notifications/events/event";
inline constexpr std::string_view kNotificationHeartbeat = "notifications/events/heartbeat";
inline constexpr std::string_view kNotificationError = "notifications/events/error";
inline constexpr std::string_view kNotificationTerminated = "notifications/events/terminated";
inline constexpr std::string_view kNotificationListChanged = "notifications/events/list_changed";
inline constexpr std::string_view kSubscriptionIdMetaKey = "io.modelcontextprotocol/subscriptionId";

inline constexpr int32_t kNotFound = -32023;
inline constexpr int32_t kForbidden = -32024;
inline constexpr int32_t kResourceExhausted = -32025;
inline constexpr int32_t kUnsupported = -32026;
inline constexpr int32_t kCallbackEndpointError = -32027;

inline constexpr size_t kMaxEventTypes = 512;
inline constexpr size_t kMaxNameBytes = 128;
inline constexpr size_t kMaxCursorBytes = 1024;
inline constexpr size_t kMaxArgumentsBytes = 64 * 1024;
inline constexpr size_t kMaxDataBytes = 256 * 1024;
inline constexpr size_t kMaxEventsPerPage = 100;
inline constexpr size_t kMaxSubscriptions = 1024;
inline constexpr size_t kMaxStreamQueue = 64;
inline constexpr int64_t kMinNextPollMs = 1000;
inline constexpr int64_t kDefaultNextPollMs = 30000;
inline constexpr int64_t kMinHeartbeatMs = 1000;
inline constexpr int64_t kMaxHeartbeatMs = 300000;
inline constexpr int64_t kDefaultHeartbeatMs = 30000;
inline constexpr int64_t kMaxTtlMs = 86400000;
inline constexpr int64_t kDefaultTtlMs = 3600000;

struct EventTypeDescriptor {
    std::string name;
    std::optional<std::string> description;
    std::vector<std::string> delivery;
    JsonValue input_schema{JsonValue::object_tag};
    JsonValue payload_schema{JsonValue::object_tag};
    std::optional<JsonValue> meta;
};

using EventCursor = std::string;

struct EventOccurrence {
    std::string event_id;
    std::string name;
    std::string timestamp;
    JsonValue data{JsonValue::object_tag};
    std::optional<EventCursor> cursor;
    std::optional<JsonValue> meta;
};

} // namespace events
} // namespace ext
} // namespace mcp
