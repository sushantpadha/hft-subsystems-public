#include "MeanReversion.hpp"

namespace trading::strategy {
    void MeanReversionStrategy::on_update(const hft::BookUpdate &update) {
        (void)update;
    }
}