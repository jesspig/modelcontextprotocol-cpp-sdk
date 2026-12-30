#pragma once
#include <mcp/CancelToken.hpp>
#include <mcp/Export.hpp>
#include <mcp/JsonRpc.hpp>
#include <mcp/ext/EventsTypes.hpp>
#include <mcp/ext/WebhookSecurity.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {
namespace events {

struct EventsOptions {
    bool enabled{false};
    bool list_changed{false};
    size_t max_buffered_events{4096};
    size_t max_stream_queue{kMaxStreamQueue};
    size_t max_subscriptions{kMaxSubscriptions};
    size_t max_events_per_page{kMaxEventsPerPage};
    int64_t default_heartbeat_ms{kDefaultHeartbeatMs};
    int64_t default_ttl_ms{kDefaultTtlMs};
    WebhookPolicy webhook_policy;
    std::optional<bool> filter_arguments;
};

struct StoredEvent {
    uint64_t sequence{0};
    EventOccurrence occurrence;
};

class IEventStore {
public:
    virtual ~IEventStore() = default;
    virtual uint64_t Append(std::string_view name, JsonValue data,
                            std::optional<std::string> event_id) = 0;
    [[nodiscard]] virtual std::vector<StoredEvent> EventsAfter(uint64_t after_seq,
                                                              size_t limit) const = 0;
    [[nodiscard]] virtual uint64_t OldestSequence() const = 0;
    [[nodiscard]] virtual uint64_t CurrentSequence() const = 0;
};

class InMemoryEventStore final : public IEventStore {
public:
    explicit InMemoryEventStore(size_t capacity);
    uint64_t Append(std::string_view name, JsonValue data,
                    std::optional<std::string> event_id) override;
    [[nodiscard]] std::vector<StoredEvent> EventsAfter(uint64_t after_seq,
                                                      size_t limit) const override;
    [[nodiscard]] uint64_t OldestSequence() const override;
    [[nodiscard]] uint64_t CurrentSequence() const override;

private:
    size_t capacity_;
    uint64_t next_sequence_{1};
    std::deque<StoredEvent> events_;
    mutable std::mutex mutex_;
};

struct EventsStreamCallbacks {
    std::function<bool(const JsonValue& notification)> send_notification;
};

class MCP_API EventsServer {
public:
    explicit EventsServer(EventsOptions options = {},
                          std::shared_ptr<IEventStore> store = nullptr);

    void RegisterEventType(EventTypeDescriptor descriptor);
    [[nodiscard]] std::optional<JsonValue> CapabilitySettings() const;
    [[nodiscard]] std::vector<std::string> SupportedMethods() const;
    [[nodiscard]] JsonValue HandleRequest(const JsonRpcRequest& req,
                                          std::string_view principal = {},
                                          std::string_view protocol_version = "2026-07-28");
    [[nodiscard]] JsonValue StartStream(const JsonRpcRequest& req,
                                        std::string_view principal,
                                        EventsStreamCallbacks callbacks,
                                        CancelToken cancel_token,
                                        std::string_view protocol_version = "2026-07-28");
    [[nodiscard]] std::string Emit(std::string_view name, JsonValue data,
                                   std::optional<std::string_view> event_id = std::nullopt);
    void SendHeartbeat(const RequestId& subscription_id,
                       std::optional<std::string> cursor);
    [[nodiscard]] size_t ActiveStreamCount() const;
    [[nodiscard]] size_t ActiveSubscriptionCount() const;

private:
    struct StreamState {
        RequestId subscription_id;
        std::string name;
        std::string arguments_canonical;
        std::deque<JsonValue> pending;
        EventsStreamCallbacks callbacks;
        CancelToken cancel_token;
    };
    struct WebhookSubscription {
        std::string id;
        std::string principal;
        std::string url;
        std::string name;
        std::string arguments_canonical;
        std::string secret;
        uint64_t after_seq{0};
        int64_t expires_at_ms{0};
    };

    const EventTypeDescriptor& RequireEventType(std::string_view name,
                                                std::string_view mode) const;
    [[nodiscard]] JsonValue ValidateArguments(const EventTypeDescriptor& descriptor,
                                              const JsonValue& arguments) const;
    [[nodiscard]] std::optional<uint64_t> ParseCursor(std::string_view cursor) const;
    [[nodiscard]] std::string MakeCursor(uint64_t sequence) const;
    [[nodiscard]] std::string SubscriptionKey(std::string_view principal,
                                              std::string_view url,
                                              std::string_view name,
                                              std::string_view arguments_canonical) const;
    [[nodiscard]] JsonValue ListEvents(const JsonRpcRequest& req) const;
    [[nodiscard]] JsonValue PollEvents(const JsonRpcRequest& req, int64_t now_ms);
    [[nodiscard]] JsonValue SubscribeWebhook(const JsonRpcRequest& req,
                                             std::string_view principal, int64_t now_ms);
    [[nodiscard]] JsonValue UnsubscribeWebhook(const JsonRpcRequest& req,
                                               std::string_view principal);
    void DeliverToStreams(const EventOccurrence& occurrence, uint64_t sequence);

    EventsOptions options_;
    std::shared_ptr<IEventStore> store_;
    std::string cursor_nonce_;
    std::map<std::string, EventTypeDescriptor> event_types_;
    std::map<std::string, WebhookSubscription> subscriptions_;
    std::map<std::string, StreamState> streams_;
    uint64_t next_stream_id_{1};
    mutable std::mutex mutex_;
};

} // namespace events
} // namespace ext
} // namespace mcp
