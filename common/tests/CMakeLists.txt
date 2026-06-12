add_executable(common_unit_tests
    test_types.cpp
    test_fixed_vector.cpp
    test_object_pool.cpp
    test_spsc_ring_buffer.cpp
    test_socket_handle.cpp
    test_codec.cpp
    test_rolling_buffer.cpp
    test_symbol.cpp
    test_order_token.cpp
)
target_link_libraries(common_unit_tests PRIVATE hft_common GTest::gtest_main)
gtest_discover_tests(common_unit_tests)
