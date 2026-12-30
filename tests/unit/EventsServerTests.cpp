#include <mcp/McpError.hpp>
#include <mcp/JsonValue.hpp>
#include <mcp/detail/Base64Url.hpp>
#include <mcp/ext/EventsServer.hpp>
#include <mcp/ext/EventsTypes.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <vector>

using namespace mcp;
using namespace mcp::ext::events;

namespace {

JsonRpcRequest MakeRequest(std::string_view method, std::string params = "{}") {
    JsonRpcRequest req;
    req.id = int64_t{1};
    req.method = std::string(method);
    req.params = JsonValue::Parse(params);
    return req;
}

EventTypeDescriptor MakeDescriptor(std::string name, std::vector<std::string> delivery) {
    EventTypeDescriptor descriptor;
    descriptor.name = std::move(name);
    descriptor.delivery = std::move(delivery);
    descriptor.input_schema = JsonValue::Parse(
        R"({"type":"object","properties":{"severity":{"type":"string"}},"required":["severity"]})");
    descriptor.payload_schema = JsonValue::Parse(R"({"type":"object"})");
    return descriptor;
}

std::string ValidSecret() {
    return "whsec_" + detail::Base64UrlEncode(std::string(24, 'a'));
}

EventsOptions EnabledOptions() {
    EventsOptions options;
    options.enabled = true;
    options.list_changed = true;
    return options;
}

}

TEST(EventsServerTest, CapabilityAndProtocolGating) {
    EventsServer disabled;
    EXPECT_FALSE(disabled.CapabilitySettings().has_value());
    EXPECT_THROW((void)disabled.HandleRequest(MakeRequest(kEventsList)), McpError);

    EventsServer server(EnabledOptions());
    ASSERT_TRUE(server.CapabilitySettings().has_value());
    EXPECT_EQ(server.CapabilitySettings()->Find("listChanged")->GetBool(), true);
    EXPECT_EQ(server.SupportedMethods().size(), 5u);
    EXPECT_THROW(
        (void)server.HandleRequest(MakeRequest(kEventsList), "principal", "2025-11-25"),
        McpError);
    EXPECT_NO_THROW((void)server.HandleRequest(MakeRequest(kEventsList)));
}

TEST(EventsServerTest, ListSortedDescriptorsAndInvalidCursor) {
    EventsServer server(EnabledOptions());
    server.RegisterEventType(MakeDescriptor("z.event", {"poll"}));
    server.RegisterEventType(MakeDescriptor("a.event", {"webhook", "push", "poll"}));
    server.RegisterEventType(MakeDescriptor("m.event", {"push"}));

    auto page = server.HandleRequest(MakeRequest(kEventsList, R"({"limit":2})"));
    EXPECT_EQ(page.Find("resultType")->GetString(), "complete");
    const auto& events = page.Find("events")->GetArray();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].Find("name")->GetString(), "a.event");
    EXPECT_EQ(events[1].Find("name")->GetString(), "m.event");
    ASSERT_TRUE(page.Find("nextCursor") != nullptr);

    auto cursor = page.Find("nextCursor")->GetString();
    auto second = server.HandleRequest(
        MakeRequest(kEventsList, "{\"cursor\":\"" + cursor + "\"}"));
    ASSERT_EQ(second.Find("events")->GetArray().size(), 1u);
    EXPECT_EQ(second.Find("events")->GetArray()[0].Find("name")->GetString(), "z.event");
    EXPECT_EQ(second.Find("nextCursor"), nullptr);

    try {
        (void)server.HandleRequest(MakeRequest(kEventsList, R"({"cursor":"bogus"})"));
        FAIL() << "invalid cursor must be rejected";
    } catch (const McpError& error) {
        EXPECT_EQ(static_cast<int32_t>(error.Code()), -32602);
    }
}

TEST(EventsServerTest, PollBootstrapReplayPaginationAndValidation) {
    EventsServer server(EnabledOptions());
    server.RegisterEventType(MakeDescriptor("incident.created", {"poll", "push"}));
    auto bootstrap = server.HandleRequest(MakeRequest(kEventsPoll,
        R"({"name":"incident.created","arguments":{"severity":"P1"},"cursor":null})"));
    EXPECT_TRUE(bootstrap.Find("events")->GetArray().empty());
    EXPECT_TRUE(bootstrap.Find("cursor")->IsString());
    EXPECT_EQ(bootstrap.Find("resultType")->GetString(), "complete");
    auto cursor = bootstrap.Find("cursor")->GetString();

    std::string first_id = server.Emit("incident.created",
        JsonValue::Parse(R"({"id":"INC-1"})"), "evt_001");
    EXPECT_EQ(first_id, "evt_001");
    (void)server.Emit("incident.created", JsonValue::Parse(R"({"id":"INC-2"})"), "evt_002");
    (void)server.Emit("incident.created", JsonValue::Parse(R"({"id":"INC-3"})"), "evt_003");

    auto partial = server.HandleRequest(MakeRequest(kEventsPoll,
        "{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},\"cursor\":\"" +
        cursor + "\",\"maxEvents\":2}"));
    ASSERT_EQ(partial.Find("events")->GetArray().size(), 2u);
    EXPECT_EQ(partial.Find("events")->GetArray()[0].Find("eventId")->GetString(), "evt_001");
    EXPECT_EQ(partial.Find("hasMore")->GetBool(), true);
    auto next_cursor = partial.Find("cursor")->GetString();
    auto rest = server.HandleRequest(MakeRequest(kEventsPoll,
        "{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},\"cursor\":\"" +
        next_cursor + "\"}"));
    ASSERT_EQ(rest.Find("events")->GetArray().size(), 1u);
    EXPECT_EQ(rest.Find("events")->GetArray()[0].Find("eventId")->GetString(), "evt_003");
    EXPECT_EQ(rest.Find("hasMore")->GetBool(), false);
    EXPECT_EQ(rest.Find("truncated")->GetBool(), false);

    try {
        (void)server.HandleRequest(MakeRequest(kEventsPoll,
            R"({"name":"unknown.event","arguments":{}})"));
        FAIL() << "unknown event must be rejected";
    } catch (const McpError& error) {
        EXPECT_EQ(static_cast<int32_t>(error.Code()), kNotFound);
        ASSERT_TRUE(error.Data().has_value());
        EXPECT_EQ(error.Data()->Find("kind")->GetString(), "event");
    }
    try {
        (void)server.HandleRequest(MakeRequest(kEventsPoll,
            R"({"name":"incident.created","arguments":{}})"));
        FAIL() << "missing required argument must be rejected";
    } catch (const McpError& error) {
        EXPECT_EQ(static_cast<int32_t>(error.Code()), -32602);
    }
}

TEST(EventsServerTest, StreamLifecycleHeartbeatAndCancellation) {
    EventsServer server(EnabledOptions());
    server.RegisterEventType(MakeDescriptor("incident.created", {"push"}));
    std::vector<JsonValue> notifications;
    EventsStreamCallbacks callbacks{[&](const JsonValue& notification) {
        notifications.push_back(notification);
        return true;
    }};
    CancelToken token;
    auto result = server.StartStream(
        MakeRequest(kEventsStream, R"({"name":"incident.created","arguments":{"severity":"P1"},"heartbeatMs":5000})"),
        "alice", callbacks, token);
    EXPECT_EQ(result.Find("resultType")->GetString(), "complete");
    ASSERT_EQ(notifications.size(), 1u);
    EXPECT_EQ(notifications[0].Find("method")->GetString(), kNotificationActive);
    EXPECT_EQ(notifications[0].Find("params")->Find("heartbeatMs")->GetInt(), 5000);
    ASSERT_TRUE(notifications[0].Find("params")->Find("_meta") != nullptr);
    EXPECT_EQ(server.ActiveStreamCount(), 1u);

    (void)server.Emit("incident.created", JsonValue::Parse(R"({"id":"INC-9"})"), "evt_009");
    ASSERT_EQ(notifications.size(), 2u);
    EXPECT_EQ(notifications[1].Find("method")->GetString(), kNotificationEvent);
    EXPECT_EQ(notifications[1].Find("params")->Find("eventId")->GetString(), "evt_009");
    EXPECT_TRUE(notifications[1].Find("params")->Find("cursor")->IsString());

    auto active_cursor = notifications[0].Find("params")->Find("cursor")->GetString();
    server.SendHeartbeat(int64_t{1}, active_cursor);
    ASSERT_EQ(notifications.size(), 3u);
    EXPECT_EQ(notifications[2].Find("method")->GetString(), kNotificationHeartbeat);

    token.Cancel("client closed");
    EXPECT_EQ(server.ActiveStreamCount(), 0u);
    (void)server.Emit("incident.created", JsonValue::Parse(R"({"id":"INC-10"})"), "evt_010");
    EXPECT_EQ(notifications.size(), 3u);
}

TEST(EventsServerTest, WebhookSubscribeRefreshAndUnsubscribe) {
    EventsServer server(EnabledOptions());
    server.RegisterEventType(MakeDescriptor("incident.created", {"webhook"}));
    const std::string url = "https://hooks.example.com/mcp/client123";
    const std::string secret = ValidSecret();
    const std::string body =
        std::string("{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},") +
        "\"delivery\":{\"mode\":\"webhook\",\"url\":\"" + url + "\",\"secret\":\"" + secret + "\"}," +
        "\"ttlMs\":60000}";

    EXPECT_THROW((void)server.HandleRequest(MakeRequest(kEventsSubscribe, body), ""), McpError);
    EXPECT_THROW((void)server.HandleRequest(MakeRequest(kEventsSubscribe,
        R"({"name":"incident.created","arguments":{"severity":"P1"},"delivery":{"mode":"webhook","url":"http://hooks.example.com","secret":"whsec_short"}})"),
        "alice"), McpError);

    auto first = server.HandleRequest(MakeRequest(kEventsSubscribe, body), "alice");
    EXPECT_EQ(first.Find("resultType")->GetString(), "complete");
    EXPECT_TRUE(first.Find("id")->IsString());
    EXPECT_TRUE(first.Find("refreshBefore")->IsString());
    EXPECT_EQ(server.ActiveSubscriptionCount(), 1u);

    auto refresh = server.HandleRequest(MakeRequest(kEventsSubscribe, body), "alice");
    EXPECT_EQ(refresh.Find("id")->GetString(), first.Find("id")->GetString());
    EXPECT_EQ(server.ActiveSubscriptionCount(), 1u);

    auto unsub = server.HandleRequest(MakeRequest(kEventsUnsubscribe,
        std::string("{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},") +
        "\"delivery\":{\"url\":\"" + url + "\"}}"), "alice");
    EXPECT_EQ(unsub.Find("resultType")->GetString(), "complete");
    EXPECT_EQ(server.ActiveSubscriptionCount(), 0u);

    try {
        (void)server.HandleRequest(MakeRequest(kEventsUnsubscribe,
            std::string("{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},") +
            "\"delivery\":{\"url\":\"" + url + "\"}}"), "alice");
        FAIL() << "missing subscription must be rejected";
    } catch (const McpError& error) {
        EXPECT_EQ(static_cast<int32_t>(error.Code()), kNotFound);
        ASSERT_TRUE(error.Data().has_value());
        EXPECT_EQ(error.Data()->Find("kind")->GetString(), "subscription");
    }
}

TEST(EventsServerTest, CursorIsUnpredictableAndRejectsForgery) {
    EventsOptions options = EnabledOptions();
    EventsServer first(options);
    EventsServer second(options);
    first.RegisterEventType(MakeDescriptor("incident.created", {"poll"}));
    second.RegisterEventType(MakeDescriptor("incident.created", {"poll"}));
    auto a = first.HandleRequest(MakeRequest(kEventsPoll,
        R"({"name":"incident.created","arguments":{"severity":"P1"}})"));
    auto b = second.HandleRequest(MakeRequest(kEventsPoll,
        R"({"name":"incident.created","arguments":{"severity":"P1"}})"));
    EXPECT_NE(a.Find("cursor")->GetString(), b.Find("cursor")->GetString());
    EXPECT_THROW((void)first.HandleRequest(MakeRequest(kEventsPoll,
        "{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},\"cursor\":\"" +
        b.Find("cursor")->GetString() + "\"}")), McpError);
}

TEST(EventsServerTest, StreamQueueIsBoundedUnderSlowConsumer) {
    EventsOptions options = EnabledOptions();
    options.max_stream_queue = 2;
    EventsServer server(options);
    server.RegisterEventType(MakeDescriptor("incident.created", {"push"}));
    std::vector<JsonValue> notifications;
    EventsStreamCallbacks callbacks{[&](const JsonValue& notification) {
        notifications.push_back(notification);
        return false;
    }};
    CancelToken token;
    (void)server.StartStream(MakeRequest(kEventsStream, R"({"name":"incident.created","arguments":{"severity":"P1"}})"),
        "alice", callbacks, token);
    EXPECT_EQ(server.ActiveStreamCount(), 1u);
    for (int i = 0; i < 10; ++i) {
        (void)server.Emit("incident.created", JsonValue::Parse(R"({"id":"x"})"), "evt_" + std::to_string(i));
    }
    EXPECT_EQ(server.ActiveStreamCount(), 0u);
    EXPECT_EQ(notifications.back().Find("method")->GetString(), kNotificationTerminated);
}

TEST(EventsServerTest, DescriptorValidationRejectsInvalidDelivery) {
    EventsServer server(EnabledOptions());
    EXPECT_THROW(server.RegisterEventType(MakeDescriptor("bad.event", {})), McpError);
    EXPECT_THROW(server.RegisterEventType(MakeDescriptor("bad.event", {"unknown"})), McpError);
    EXPECT_NO_THROW(server.RegisterEventType(MakeDescriptor("good.event", {"poll", "push", "webhook"})));
    EXPECT_NO_THROW(server.RegisterEventType(MakeDescriptor("good.event", {"poll"})));
    auto listed = server.HandleRequest(MakeRequest(kEventsList));
    ASSERT_EQ(listed.Find("events")->GetArray().size(), 1u);
    EXPECT_EQ(listed.Find("events")->GetArray()[0].Find("delivery")->GetArray().size(), 1u);
}

TEST(EventsServerTest, WebhookSubscriptionRejectsPrivateAndMetadataUrls) {
    EventsServer server(EnabledOptions());
    server.RegisterEventType(MakeDescriptor("incident.created", {"webhook"}));
    auto make_sub = [](const std::string& url) {
        return MakeRequest(kEventsSubscribe,
            std::string("{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},") +
            "\"delivery\":{\"mode\":\"webhook\",\"url\":\"" + url +
            "\",\"secret\":\"" + ValidSecret() + "\"}}");
    };
    EXPECT_THROW((void)server.HandleRequest(make_sub("https://127.0.0.1/hook"), "alice"), McpError);
    EXPECT_THROW((void)server.HandleRequest(make_sub(
        "https://169.254.169.254/latest/meta-data"), "alice"), McpError);
    EXPECT_THROW((void)server.HandleRequest(make_sub("https://[::1]/hook"), "alice"), McpError);
    EXPECT_THROW((void)server.HandleRequest(make_sub(
        "https://hooks.example.com:" + std::string(64, '9') + "/hook"), "alice"), McpError);
    EXPECT_NO_THROW((void)server.HandleRequest(make_sub("https://hooks.example.com/hook"), "alice"));
    EXPECT_EQ(server.ActiveSubscriptionCount(), 1u);

    EventsOptions permissive = EnabledOptions();
    permissive.webhook_policy.allow_private_addresses = true;
    EventsServer local_server(permissive);
    local_server.RegisterEventType(MakeDescriptor("incident.created", {"webhook"}));
    EXPECT_NO_THROW((void)local_server.HandleRequest(
        make_sub("https://127.0.0.1/hook"), "alice"));
}

TEST(EventsServerTest, StartStreamWithCancelledTokenDoesNotDeadlock) {
    EventsServer server(EnabledOptions());
    server.RegisterEventType(MakeDescriptor("incident.created", {"push"}));
    CancelToken token;
    token.Cancel("already closed");
    std::vector<JsonValue> notifications;
    EventsStreamCallbacks callbacks{[&](const JsonValue& notification) {
        notifications.push_back(notification);
        return true;
    }};
    auto result = server.StartStream(
        MakeRequest(kEventsStream,
            R"({"name":"incident.created","arguments":{"severity":"P1"}})"),
        "alice", callbacks, token);
    EXPECT_EQ(result.Find("resultType")->GetString(), "complete");
    EXPECT_TRUE(notifications.empty());
    EXPECT_EQ(server.ActiveStreamCount(), 0u);
}

TEST(EventsServerTest, SubscribeCursorIsReplayStartAndReportsTruncation) {
    EventsOptions options = EnabledOptions();
    options.max_buffered_events = 3;
    EventsServer server(options);
    server.RegisterEventType(MakeDescriptor("incident.created", {"webhook", "poll"}));
    auto subscribe = [&](const std::string& cursor) {
        std::string body =
            std::string("{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},") +
            "\"delivery\":{\"mode\":\"webhook\",\"url\":\"https://hooks.example.com/hook\"," +
            "\"secret\":\"" + ValidSecret() + "\"}";
        if (!cursor.empty()) body += ",\"cursor\":\"" + cursor + "\"";
        body += "}";
        return server.HandleRequest(MakeRequest(kEventsSubscribe, body), "alice");
    };
    for (int i = 0; i < 5; ++i) {
        (void)server.Emit("incident.created", JsonValue::Parse(R"({"id":"x"})"),
            "evt_" + std::to_string(i));
    }

    const auto first = subscribe("");
    EXPECT_FALSE(first.Find("truncated")->GetBool());
    const std::string cursor = first.Find("cursor")->GetString();

    for (int i = 5; i < 8; ++i) {
        (void)server.Emit("incident.created", JsonValue::Parse(R"({"id":"x"})"),
            "evt_" + std::to_string(i));
    }
    const auto replay = subscribe(cursor);
    EXPECT_EQ(replay.Find("cursor")->GetString(), cursor);
    EXPECT_FALSE(replay.Find("truncated")->GetBool());

    (void)server.Emit("incident.created", JsonValue::Parse(R"({"id":"x"})"), "evt_8");
    const auto stale = subscribe(cursor);
    EXPECT_TRUE(stale.Find("truncated")->GetBool());
    EXPECT_NE(stale.Find("cursor")->GetString(), cursor);
}

TEST(EventsServerTest, ArgumentsFilteringIsOptInForStreamsAndPoll) {
    EventsOptions options = EnabledOptions();
    EXPECT_FALSE(options.filter_arguments.has_value());
    EventsServer default_server(options);
    default_server.RegisterEventType(MakeDescriptor("incident.created", {"push"}));
    std::vector<JsonValue> default_notifications;
    EventsStreamCallbacks default_callbacks{[&](const JsonValue& notification) {
        default_notifications.push_back(notification);
        return true;
    }};
    CancelToken default_token;
    (void)default_server.StartStream(
        MakeRequest(kEventsStream,
            R"({"name":"incident.created","arguments":{"severity":"P1"}})"),
        "alice", default_callbacks, default_token);
    (void)default_server.Emit("incident.created", JsonValue::Parse(R"({"id":"x"})"), "evt_1");
    EXPECT_EQ(default_notifications.size(), 2u);

    options.filter_arguments = true;
    EventsServer filtered(options);
    filtered.RegisterEventType(MakeDescriptor("incident.created", {"push", "poll"}));
    ASSERT_TRUE(filtered.CapabilitySettings().has_value());
    EXPECT_TRUE(filtered.CapabilitySettings()->Find("argumentsFiltering")->GetBool());
    std::vector<JsonValue> filtered_notifications;
    EventsStreamCallbacks filtered_callbacks{[&](const JsonValue& notification) {
        filtered_notifications.push_back(notification);
        return true;
    }};
    CancelToken filtered_token;
    (void)filtered.StartStream(
        MakeRequest(kEventsStream,
            R"({"name":"incident.created","arguments":{"severity":"P1"}})"),
        "alice", filtered_callbacks, filtered_token);
    ASSERT_EQ(filtered_notifications.size(), 1u);
    const std::string active_cursor =
        filtered_notifications[0].Find("params")->Find("cursor")->GetString();
    (void)filtered.Emit("incident.created",
        JsonValue::Parse(R"({"severity":"P2","id":"a"})"), "evt_1");
    (void)filtered.Emit("incident.created",
        JsonValue::Parse(R"({"severity":"P1","id":"b"})"), "evt_2");
    ASSERT_EQ(filtered_notifications.size(), 2u);
    EXPECT_EQ(filtered_notifications[1].Find("params")->Find("eventId")->GetString(), "evt_2");

    auto poll = filtered.HandleRequest(MakeRequest(kEventsPoll,
        std::string("{\"name\":\"incident.created\",\"arguments\":{\"severity\":\"P1\"},") +
        "\"cursor\":\"" + active_cursor + "\"}"), "alice");
    const auto& events = poll.Find("events")->GetArray();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].Find("eventId")->GetString(), "evt_2");
}
