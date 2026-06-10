#pragma once

#include "hft/interfaces/execution_listener.hpp"
#include "hft/fixed_vector.hpp"

namespace limits {
    const int kMaxExecutionListeners = 8;
}

namespace trading::exec_listener {

    class ExecutionReportRouter : public hft::IExecutionListener {
    public:
        bool add_listener(hft::IExecutionListener& listener);

    private:
        hft::FixedVector<
            std::reference_wrapper<hft::IExecutionListener>,
            limits::kMaxExecutionListeners
        > listeners_;
    };
}