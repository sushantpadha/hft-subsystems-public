add_library(exchange_matching STATIC matching/MatchingEngine.hpp matching/MatchingEngine.cpp)
target_link_libraries(exchange_matching PUBLIC hft_common)

add_library(exchange_order_gateway STATIC
    gateway/OrderEntryGateway.hpp
    gateway/OrderEntryGateway.cpp
    gateway/OrderExitGateway.hpp
    gateway/OrderExitGateway.cpp
    gateway/ConnRegistry.hpp)
target_link_libraries(exchange_order_gateway PUBLIC hft_common exchange_matching)

add_library(exchange_md_publisher STATIC publisher/MarketDataPublisher.hpp publisher/MarketDataPublisher.cpp)
target_link_libraries(exchange_md_publisher PUBLIC hft_common)

add_executable(exchange_node main.cpp)
target_include_directories(exchange_node PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(exchange_node PRIVATE
    hft_common
    exchange_matching
    exchange_order_gateway
    exchange_md_publisher
)


