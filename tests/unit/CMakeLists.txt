include(McpDiscoverTests)

add_executable(mcp-core-tests
    JsonRpcTests.cpp
    McpTypesTests.cpp
    JsonParserTests.cpp
    LogTests.cpp
    ResponseCacheTests.cpp
    AppsHostBridgeTests.cpp)

target_link_libraries(mcp-core-tests PRIVATE mcp-core mcp-ext mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-core-tests)

add_executable(mcp-schema-tests JsonSchema2020Tests.cpp)
target_link_libraries(mcp-schema-tests PRIVATE mcp-core mcp-test-support GTest::gtest_main)
if(DEFINED MCP_JSON_SCHEMA_SUITE_DIR)
    target_compile_definitions(mcp-schema-tests PRIVATE
        MCP_JSON_SCHEMA_SUITE_DIR="${MCP_JSON_SCHEMA_SUITE_DIR}")
endif()
mcp_discover_tests(mcp-schema-tests)

add_executable(mcp-wire-codec-tests
    WireCodecTests.cpp
    SessionHandlerTests.cpp
    SpanHookTests.cpp)
target_link_libraries(mcp-wire-codec-tests PRIVATE mcp-protocol mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-wire-codec-tests)

add_executable(mcp-server-tests McpServerTests.cpp)
target_link_libraries(mcp-server-tests PRIVATE mcp-client mcp-server mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-server-tests)

add_executable(mcp-client-tests McpClientTests.cpp SkillSafetyTests.cpp CacheSemanticsTests.cpp BoundsGuardTests.cpp)
target_link_libraries(mcp-client-tests PRIVATE mcp-client mcp-server mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-client-tests)

add_executable(mcp-oauth-tests OAuthTests.cpp)
target_link_libraries(mcp-oauth-tests PRIVATE mcp-client mcp-http mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-oauth-tests RESOURCE_LOCK mcp_bind_ports)

add_executable(mcp-stdio-test-helper StdioTestHelper.cpp)
target_link_libraries(mcp-stdio-test-helper PRIVATE mcp-transport)

add_executable(mcp-transport-tests TransportTests.cpp MessageChannelTests.cpp)
target_link_libraries(mcp-transport-tests PRIVATE mcp-transport mcp-test-support GTest::gtest_main)
target_compile_definitions(mcp-transport-tests PRIVATE
    MCP_STDIO_TEST_HELPER_PATH="${CMAKE_CURRENT_BINARY_DIR}/mcp-stdio-test-helper${CMAKE_EXECUTABLE_SUFFIX}")
mcp_discover_tests(mcp-transport-tests RESOURCE_LOCK mcp_bind_ports)

add_executable(mcp-process-test-helper ProcessTestHelper.cpp)
target_link_libraries(mcp-process-test-helper PRIVATE mcp-transport)

add_executable(mcp-process-tests ProcessTests.cpp)
target_link_libraries(mcp-process-tests PRIVATE mcp-transport mcp-test-support GTest::gtest_main)
target_compile_definitions(mcp-process-tests PRIVATE
    MCP_PROCESS_TEST_HELPER_PATH="${CMAKE_CURRENT_BINARY_DIR}/mcp-process-test-helper${CMAKE_EXECUTABLE_SUFFIX}")
mcp_discover_tests(mcp-process-tests)

add_executable(mcp-net-tests
    NetStackTests.cpp
    WebSocketClientTests.cpp)
target_link_libraries(mcp-net-tests PRIVATE mcp-transport mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-net-tests RESOURCE_LOCK mcp_bind_ports)

add_executable(mcp-http-tests HttpServerTests.cpp ServerCardClientTests.cpp)
target_link_libraries(mcp-http-tests PRIVATE mcp-http mcp-protocol mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-http-tests RESOURCE_LOCK mcp_bind_ports)

add_executable(mcp-message-filter-tests MessageFilterTests.cpp)
target_link_libraries(mcp-message-filter-tests PRIVATE mcp-protocol mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-message-filter-tests)

add_executable(mcp-token-cache-tests FileTokenCacheTests.cpp)
target_link_libraries(mcp-token-cache-tests PRIVATE mcp-client mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-token-cache-tests)

add_executable(mcp-task-store-tests FileTaskStoreTests.cpp)
target_link_libraries(mcp-task-store-tests PRIVATE mcp-server mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-task-store-tests)

add_executable(mcp-event-store-tests FileEventStoreTests.cpp)
target_link_libraries(mcp-event-store-tests PRIVATE mcp-http mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-event-store-tests)

add_executable(mcp-streamable-http-tests StreamableHttpTransportTests.cpp SessionStoreTests.cpp)
target_link_libraries(mcp-streamable-http-tests PRIVATE mcp-http mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-streamable-http-tests RESOURCE_LOCK mcp_bind_ports)

add_executable(mcp-websocket-tests WebSocketTransportTests.cpp)
target_link_libraries(mcp-websocket-tests PRIVATE mcp-transport mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-websocket-tests)

add_executable(mcp-stress-tests StressTests.cpp)
target_link_libraries(mcp-stress-tests PRIVATE
    mcp-core mcp-transport mcp-http mcp-server mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-stress-tests)

add_executable(mcp-uri-template-tests UriTemplateTests.cpp)
target_link_libraries(mcp-uri-template-tests PRIVATE mcp-core mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-uri-template-tests)

add_executable(mcp-events-tests EventsServerTests.cpp)
target_link_libraries(mcp-events-tests PRIVATE mcp-core mcp-ext mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-events-tests)

add_executable(mcp-events-webhook-tests EventsWebhookTests.cpp)
target_link_libraries(mcp-events-webhook-tests PRIVATE mcp-core mcp-ext mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-events-webhook-tests)

add_executable(mcp-extension-registry-tests ExtensionRegistryTests.cpp)
target_link_libraries(mcp-extension-registry-tests PRIVATE mcp-core mcp-ext mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-extension-registry-tests)

add_executable(mcp-middleware-tests MiddlewareTests.cpp)
target_link_libraries(mcp-middleware-tests PRIVATE mcp-core mcp-ext mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-middleware-tests)

add_executable(mcp-task-extension-tests TaskExtensionTests.cpp)
target_link_libraries(mcp-task-extension-tests PRIVATE mcp-core mcp-ext mcp-server mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-task-extension-tests)

add_executable(mcp-skills-directory-tests SkillsDirectoryTests.cpp)
target_link_libraries(mcp-skills-directory-tests PRIVATE mcp-core mcp-client mcp-ext mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-skills-directory-tests)

add_executable(mcp-apps-final-tests AppsFinalTests.cpp)
target_link_libraries(mcp-apps-final-tests PRIVATE mcp-core mcp-ext mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-apps-final-tests)

add_executable(mcp-oauth-client-tests OAuthClientTests.cpp)
target_link_libraries(mcp-oauth-client-tests PRIVATE mcp-core mcp-client mcp-http mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-oauth-client-tests)

add_executable(mcp-dpop-wif-tests DPoPWifTests.cpp)
target_link_libraries(mcp-dpop-wif-tests PRIVATE mcp-core mcp-client mcp-ext mcp-http mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-dpop-wif-tests)

add_executable(mcp-oauth-recovery-tests OAuthRecoveryTests.cpp)
target_link_libraries(mcp-oauth-recovery-tests PRIVATE
    mcp-core mcp-client mcp-server mcp-http mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-oauth-recovery-tests)

add_executable(mcp-parallel-wiring-tests ParallelWiringTests.cpp)
target_link_libraries(mcp-parallel-wiring-tests PRIVATE
    mcp-core mcp-client mcp-server mcp-ext mcp-test-support GTest::gtest_main)
mcp_discover_tests(mcp-parallel-wiring-tests)

