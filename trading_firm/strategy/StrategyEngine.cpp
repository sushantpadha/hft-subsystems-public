#include "StrategyEngine.hpp"

namespace trading::strategy {

void StrategyEngine::init_from(std::span<const hft::IVenueState*> venue_states) {
    ctx_.init(venue_states);
}

void StrategyEngine::on_book_update(const hft::BookUpdate& update) {
    ctx_.update(update);
    for (auto* s : strategies_)
        s->on_update(update);
}

}  // namespace trading::strategy
