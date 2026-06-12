add_library(trading_firm_feed_handler STATIC feed_handler/FeedHandler.hpp feed_handler/FeedHandler.cpp)
target_link_libraries(trading_firm_feed_handler PUBLIC hft_common)
target_compile_options(trading_firm_feed_handler PRIVATE
    -Wno-deprecated-copy -Wno-unused-parameter -Wno-array-bounds)

add_library(trading_firm_exec_router STATIC
    execution_report_router/ExecutionReportRouter.hpp
    execution_report_router/ExecutionReportRouter.cpp)
target_link_libraries(trading_firm_exec_router PUBLIC hft_common)

add_library(trading_firm_feed_event_loop STATIC feed_handler/FeedEventLoop.hpp feed_handler/FeedEventLoop.cpp)
target_link_libraries(trading_firm_feed_event_loop PUBLIC hft_common)

add_library(trading_firm_risk STATIC risk_gateway/RiskGateway.hpp risk_gateway/RiskGateway.cpp)
target_link_libraries(trading_firm_risk PUBLIC hft_common)

add_library(trading_firm_sor STATIC sor/SmartOrderRouter.hpp sor/SmartOrderRouter.cpp)
target_link_libraries(trading_firm_sor PUBLIC hft_common)

add_library(trading_firm_strategy STATIC
    strategy/SEContext.hpp
    strategy/StrategyEngine.hpp strategy/StrategyEngine.cpp
    strategy/strategies/MomentumStrategy.hpp strategy/strategies/MomentumStrategy.cpp
    strategy/strategies/MeanReversion.hpp strategy/strategies/MeanReversion.cpp
    strategy/strategies/CrossVenue.hpp strategy/strategies/CrossVenue.cpp

    strategy/strategies/OrderBookImbalance.hpp strategy/strategies/OrderBookImbalance.cpp)
target_link_libraries(trading_firm_strategy PUBLIC hft_common trading_firm_sor)

add_library(trading_firm_execution_report_router STATIC
    execution_report_router/ExecutionReportRouter.hpp
    execution_report_router/ExecutionReportRouter.cpp
)
target_link_libraries(trading_firm_execution_report_router PUBLIC hft_common)

add_executable(trading_firm_node main.cpp)
target_include_directories(trading_firm_node PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(trading_firm_node PRIVATE
    hft_common
    trading_firm_feed_handler
    trading_firm_feed_event_loop
    trading_firm_exec_router
    trading_firm_risk
    trading_firm_sor
    trading_firm_strategy
    trading_firm_execution_report_router
)
