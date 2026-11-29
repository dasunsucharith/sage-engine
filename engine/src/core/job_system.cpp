#include "sage/core/job_system.h"

#include <algorithm>
#include <exception>
#include <iostream>

namespace sage {

JobSystem::JobSystem(unsigned threadCount) {
    if (threadCount == 0) {
        const unsigned hw = std::thread::hardware_concurrency();
        threadCount = hw > 1 ? hw - 1 : 1;
    }
    threadCount = std::clamp(threadCount, 1u, 32u);
    m_threads.reserve(threadCount);
    for (unsigned i = 0; i < threadCount; ++i) m_threads.emplace_back([this] { workerLoop(); });
}

JobSystem::~JobSystem() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stopping = true;
    }
    m_wake.notify_all();
    for (std::thread& t : m_threads) {
        if (t.joinable()) t.join();
    }
}

void JobSystem::submit(std::function<void()> job) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.push_back(std::move(job));
    }
    m_wake.notify_one();
}

void JobSystem::waitIdle() {
    std::unique_lock<std::mutex> lock(m_mutex);
    m_idle.wait(lock, [this] { return m_queue.empty() && m_running == 0; });
}

std::size_t JobSystem::pendingCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_queue.size() + m_running;
}

void JobSystem::workerLoop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
            if (m_queue.empty()) return; // Stopping and nothing left to do
            job = std::move(m_queue.front());
            m_queue.pop_front();
            ++m_running;
        }
        try {
            job();
        } catch (const std::exception& e) {
            std::cerr << "[SAGE][Jobs] A background job threw an exception: " << e.what() << "\n";
        } catch (...) {
            std::cerr << "[SAGE][Jobs] A background job threw an unknown exception\n";
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            --m_running;
            if (m_queue.empty() && m_running == 0) m_idle.notify_all();
        }
    }
}

} // namespace sage
