#pragma once

// JobSystem: a small pool of worker threads for work that must not stall a frame
// (voxel generation and meshing today; asset decoding, pathfinding, saving later).
//
// Rules for jobs (they run on other threads!):
//   * Never touch World, Lua, the renderer or OpenGL from a job.
//   * Give a job its own copy of the data it needs (or data nothing else writes), and hand
//     results back through a thread-safe queue that the main thread drains.
//   * Jobs must not wait for other jobs (no deadlocks).
// See docs/knowledge-base/033-job-system-and-greedy-meshing.md.

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace sage {

class JobSystem {
public:
    // threadCount 0 = one per CPU core minus one (leaving the main thread a core), at least 1.
    explicit JobSystem(unsigned threadCount = 0);
    ~JobSystem(); // Finishes queued jobs, then joins the workers
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    void submit(std::function<void()> job);
    // Blocks until every submitted job has finished (tests, shutdown, loading screens).
    void waitIdle();

    unsigned threadCount() const { return static_cast<unsigned>(m_threads.size()); }
    std::size_t pendingCount() const;

private:
    void workerLoop();

    std::vector<std::thread> m_threads;
    std::deque<std::function<void()>> m_queue;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::condition_variable m_idle;
    std::size_t m_running = 0;
    bool m_stopping = false;
};

} // namespace sage
