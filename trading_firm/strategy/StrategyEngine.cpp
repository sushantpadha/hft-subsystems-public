#include "StrategyEngine.hpp"

namespace trading::strategy {

StrategyEngine::StrategyEngine(hft::ISmartOrderRouter& sor) : sor_(sor) {}

void StrategyEngine::add_strategy(hft::IStrategy* strategy) {
    if (!strategies_.full()) {
        strategies_.push_back(strategy);
    }
}

void StrategyEngine::on_book_update(const hft::BookUpdate& update) {
    for (auto* strat : strategies_) {
        strat->on_update(update, sor_);
    }
}

}  // namespace trading::strategy
