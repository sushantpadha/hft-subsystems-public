#include "StrategyEngine.hpp"
#include <cassert>

namespace trading::strategy {

void StrategyEngine::init_from(std::span<const hft::IVenueState*> venue_states) {
    ctx_.init(venue_states);
}

void StrategyEngine::on_book_update(const hft::BookUpdate& update) {
    const auto vid = update.venue_id;
    assert(vid < MAX_VENUES);
    
    ctx_.update(update); // update internal state
    
    for (auto* s : strategies_) {
        s->on_update(update); // call back to each strategy
    }
}

}  // namespace trading::strategy
