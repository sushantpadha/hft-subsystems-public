#pragma once
#include <thread>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#endif

namespace hft::common {

    /**
     * Pins the current thread to a specific CPU core.
     * Returns true on success, false on failure.
     */
    inline bool pin_thread([[maybe_unused]] int core_id) {
#if defined(__linux__)
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(core_id, &cpuset);
        
        pthread_t current_thread = pthread_self();
        return pthread_setaffinity_np(current_thread, sizeof(cpu_set_t), &cpuset) == 0;

#elif defined(__APPLE__)
        // macOS does not support standard pthread affinity APIs.
        // Instead, it uses Mach thread affinity affinity tags.
        // Threads with the same tag share L2/L3 caches. Setting a unique tag
        // hints to the kernel scheduler to keep the thread pinned.
        thread_affinity_policy_data_t policy = { core_id };
        thread_port_t mach_thread = pthread_mach_thread_np(pthread_self());
        
        kern_return_t kr = thread_policy_set(
            mach_thread,
            THREAD_AFFINITY_POLICY,
            reinterpret_cast<thread_policy_t>(&policy),
            THREAD_AFFINITY_POLICY_COUNT
        );
        return kr == KERN_SUCCESS;

#else
        // Fallback for unsupported platforms
        return false;
#endif
    }
}
