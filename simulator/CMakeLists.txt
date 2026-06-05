add_executable(feed_publisher feed_publisher.cpp)
target_link_libraries(feed_publisher PRIVATE hft_common)

add_executable(signal_generator signal_generator.cpp)
target_link_libraries(signal_generator PRIVATE hft_common)

add_executable(scenario_player scenario_player.cpp)
target_link_libraries(scenario_player PRIVATE hft_common nlohmann_json::nlohmann_json)

add_executable(feed_tui feed_tui.cpp)
target_link_libraries(feed_tui PRIVATE hft_common)

add_executable(exchange_gateway exchange_gateway.cpp)
target_link_libraries(exchange_gateway PRIVATE hft_common)

add_executable(ouch_client ouch_client.cpp)
target_link_libraries(ouch_client PRIVATE hft_common)

add_executable(ouch_exchange ouch_exchange.cpp)
target_link_libraries(ouch_exchange PRIVATE hft_common)

if(PCAP_LIBRARY)
    add_executable(pcap_exchange pcap_exchange.cpp)
    target_link_libraries(pcap_exchange PRIVATE hft_common ${PCAP_LIBRARY})
endif()
