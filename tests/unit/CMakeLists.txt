add_executable(unit_tests
    test_smoke.cpp
    test_subsystems.cpp
    test_matching_engine.cpp
    test_smart_order_router.cpp
    test_md_publisher.cpp
    test_order_entry_gateway.cpp
)
target_link_libraries(unit_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_feed_handler
    trading_firm_risk
    trading_firm_sor
    exchange_matching
    exchange_md_publisher
    exchange_order_gateway
)
gtest_discover_tests(unit_tests)

add_executable(momentum_tests test_momentum_strategy.cpp)
target_link_libraries(momentum_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_strategy
)
gtest_discover_tests(momentum_tests)

add_executable(mean_reversion_tests test_mean_reversion.cpp)
target_link_libraries(mean_reversion_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_strategy
)
gtest_discover_tests(mean_reversion_tests)

add_executable(crossvenue_tests test_crossvenue_strategy.cpp)
target_link_libraries(crossvenue_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_strategy
)
target_compile_options(crossvenue_tests PRIVATE -Wno-deprecated-copy -Wno-unused-parameter -Wno-array-bounds)
gtest_discover_tests(crossvenue_tests)

# Order-book imbalance strategy tests. Test code is AI-allowed.
add_executable(imbalance_tests test_imbalance_strategy.cpp)
target_link_libraries(imbalance_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_strategy
)
gtest_discover_tests(imbalance_tests)

add_executable(feed_event_loop_tests test_feed_event_loop.cpp)
target_link_libraries(feed_event_loop_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_feed_event_loop
)
gtest_discover_tests(feed_event_loop_tests)

# RiskFeedTap market-data tap. Test code is AI-allowed (plumbing, not graded).
add_executable(risk_feed_tap_tests test_risk_feed_tap.cpp)
target_link_libraries(risk_feed_tap_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_risk
)
gtest_discover_tests(risk_feed_tap_tests)
