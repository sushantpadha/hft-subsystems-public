add_executable(golden_tests test_replay.cpp)
target_link_libraries(golden_tests PRIVATE hft_common GTest::gtest_main)
gtest_discover_tests(golden_tests)
