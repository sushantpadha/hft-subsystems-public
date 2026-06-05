add_executable(integration_tests test_scenarios.cpp)
target_link_libraries(integration_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_feed_handler
)
gtest_discover_tests(integration_tests)
