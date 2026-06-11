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

# Standalone target for the momentum strategy (isolated so it builds
# independently of the currently-broken unit_tests). Test code is AI-allowed.
add_executable(momentum_tests test_momentum_strategy.cpp)
target_link_libraries(momentum_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_strategy
)
gtest_discover_tests(momentum_tests)

# Order-book imbalance strategy tests. Test code is AI-allowed.
add_executable(imbalance_tests test_imbalance_strategy.cpp)
target_link_libraries(imbalance_tests PRIVATE
    hft_common
    GTest::gtest_main
    trading_firm_strategy
)
gtest_discover_tests(imbalance_tests)
