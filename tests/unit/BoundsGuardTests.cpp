#include <mcp/JsonValue.hpp>
#include <mcp/Log.hpp>
#include <mcp/McpError.hpp>
#include <mcp/McpTypes.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

using namespace mcp;

namespace {

JsonValue MultiSelectContent(size_t count) {
    JsonValue content(JsonValue::object_tag);
    JsonValue items(JsonValue::array_tag);
    for (size_t i = 0; i < count; ++i)
        items.PushBack(JsonValue("opt-" + std::to_string(i)));
    content["colors"] = JsonValue(std::move(items));
    return content;
}

class LogCaptureGuard {
public:
    LogCaptureGuard() : previous_(GetLogLevel()), previous_handler_(GetLogHandler()) {
        SetLogHandler([this](const LogRecord& rec) { messages_.emplace_back(rec.message); });
    }
    ~LogCaptureGuard() {
        SetLogHandler(previous_handler_);
        SetLogLevel(previous_);
    }
    const std::vector<std::string>& Messages() const { return messages_; }
private:
    LogLevel previous_;
    LogHandler previous_handler_;
    std::vector<std::string> messages_;
};

} // namespace

TEST(BoundsGuardTest, ElicitResultMultiSelectAccepts999And1000) {
    for (size_t count : {size_t{999}, size_t{1000}}) {
        ElicitResult result;
        result.action = "accept";
        result.content = MultiSelectContent(count);
        JsonValue wire = SerializeElicitResult(result);
        auto back = DeserializeElicitResult(wire);
        ASSERT_TRUE(back.content.has_value());
        EXPECT_EQ(back.content->At("colors").Size(), count);
    }
}

TEST(BoundsGuardTest, ElicitResultMultiSelectRejects1001OnSerializeAndDeserialize) {
    ElicitResult result;
    result.action = "accept";
    result.content = MultiSelectContent(1001);
    try {
        (void)SerializeElicitResult(result);
        FAIL() << "serialize accepted 1001 multi-select options";
    } catch (const McpError& e) {
        EXPECT_EQ(e.Code(), McpErrorCode::InvalidParams);
        EXPECT_NE(std::string(e.what()).find("1000"), std::string::npos);
    }

    JsonValue wire(JsonValue::object_tag);
    wire["action"] = JsonValue("accept");
    wire["content"] = MultiSelectContent(1001);
    try {
        (void)DeserializeElicitResult(wire);
        FAIL() << "deserialize accepted 1001 multi-select options";
    } catch (const McpError& e) {
        EXPECT_EQ(e.Code(), McpErrorCode::InvalidParams);
        EXPECT_NE(std::string(e.what()).find("1000"), std::string::npos);
    }
}

TEST(BoundsGuardTest, LogWriteTruncatesAt4096Utf8Boundary) {
    LogCaptureGuard guard;
    SetLogLevel(LogLevel::Info);

    std::string leading(4093, 'A');
    const std::string han = "\xE4\xB8\xAD";
    LogWrite(LogLevel::Info, "tag", leading + han);
    ASSERT_EQ(guard.Messages().size(), size_t{1});
    EXPECT_EQ(guard.Messages()[0], leading + han);

    std::string nearly_full(4094, 'A');
    LogWrite(LogLevel::Info, "tag", nearly_full + han);
    ASSERT_EQ(guard.Messages().size(), size_t{2});
    EXPECT_EQ(guard.Messages()[1], nearly_full);
    EXPECT_EQ(guard.Messages()[1].size(), size_t{4094});

    std::string full(4096, 'B');
    LogWrite(LogLevel::Info, "tag", full + han);
    ASSERT_EQ(guard.Messages().size(), size_t{3});
    EXPECT_EQ(guard.Messages()[2], full);
    EXPECT_EQ(guard.Messages()[2].size(), size_t{4096});
}

TEST(BoundsGuardTest, LogMessageTruncatesUtf8WithoutSplitting) {
    LogCaptureGuard guard;
    SetLogLevel(LogLevel::Info);
    LogContext ctx;
    ctx.request_id = "req-1";
    std::string leading(4094, 'C');
    const std::string han = "\xE4\xB8\xAD";
    LogMessage(LogLevel::Info, "file.cpp", 1, ctx, leading + han);
    ASSERT_EQ(guard.Messages().size(), size_t{1});
    EXPECT_EQ(guard.Messages()[0], leading);
}

TEST(BoundsGuardTest, LogDefaultOffEmitsNothing) {
    LogCaptureGuard guard;
    SetLogLevel(LogLevel::Off);
    LogWrite(LogLevel::Error, "tag", "secret-token");
    LogContext ctx;
    LogMessage(LogLevel::Error, "file.cpp", 1, ctx, "secret-token");
    EXPECT_TRUE(guard.Messages().empty());
}

TEST(BoundsGuardTest, JsonDepth999And1000Accepted1001Rejected) {
    for (int depth : {999, 1000}) {
        std::string json(static_cast<size_t>(depth), '[');
        json.append(static_cast<size_t>(depth), ']');
        EXPECT_NO_THROW((void)JsonValue::Parse(json)) << depth;
    }
    std::string over(1001, '[');
    over.append(1001, ']');
    EXPECT_THROW((void)JsonValue::Parse(over), McpError);
}

TEST(BoundsGuardTest, NonAsciiContextRoundTripsUtf8) {
    const std::string han = "\xE4\xB8\xAD\xE6\x96\x87\xE6\xB5\x8B\xE8\xAF\x95\xF0\x9F\x94\xA5";
    const std::string payload = "{\"text\":\"" + han + "\"}";
    JsonValue parsed = JsonValue::Parse(JsonValue::SanitizeUtf8(payload));
    EXPECT_EQ(parsed.At("text").GetString(), han);

    LogCaptureGuard guard;
    SetLogLevel(LogLevel::Info);
    LogContext ctx;
    ctx.request_id = han;
    std::string leading(4095, 'E');
    LogMessage(LogLevel::Info, "file.cpp", 1, ctx, leading + "\xE4\xB8\xAD");
    ASSERT_EQ(guard.Messages().size(), size_t{1});
    EXPECT_EQ(guard.Messages()[0], leading);
}

TEST(BoundsGuardTest, LogTruncationBoundary4095To4097) {
    LogCaptureGuard guard;
    SetLogLevel(LogLevel::Info);
    for (size_t length : {size_t{4095}, size_t{4096}, size_t{4097}}) {
        LogWrite(LogLevel::Info, "tag", std::string(length, 'D'));
        ASSERT_EQ(guard.Messages().size(), length - 4094);
        EXPECT_EQ(guard.Messages().back().size(), (std::min)(length, size_t{4096}));
    }
}
