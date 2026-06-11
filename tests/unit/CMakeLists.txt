add_executable(unit_tests
    test_smoke.cpp
    test_subsystems.cpp
    test_matching_engine.cpp
    test_smart_order_router.cpp
    test_md_publisher.cpp
)
target_link_libraries(unit_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_feed_handler
    trading_firm_risk
    trading_firm_sor
    exchange_matching
    exchange_md_publisher
)
gtest_discover_tests(unit_tests)

add_executable(feed_event_loop_tests test_feed_event_loop.cpp)
target_link_libraries(feed_event_loop_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_feed_event_loop
)
gtest_discover_tests(feed_event_loop_tests)
