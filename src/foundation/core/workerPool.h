#pragma once
// Threads that wait for work to be split among them: a frame's worth of independent items (characters to pose), done
// by the time run() returns.

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

class WorkerPool {
public:
  // As many threads as the machine has use for besides the one that calls run; none on a single core
  WorkerPool();
  ~WorkerPool();
  WorkerPool(const WorkerPool &) = delete;
  WorkerPool &operator=(const WorkerPool &) = delete;

  // Who may be running items at once, the caller of run included: a worker's number is below this
  size_t size() const { return m_threads.size() + 1; }

  // Calls work(item, worker) once for every item below `count`, in no order, from the calling thread (worker 0) and the
  // others; a thread takes `grain` items at a time. Returns when all are done. `work` must not throw, nor call run.
  void run(size_t count, size_t grain, const std::function<void(size_t item, size_t worker)> &work);

private:
  void loop(size_t worker);
  void takeItems(const std::function<void(size_t, size_t)> &work, size_t count, size_t grain, size_t worker);

  std::vector<std::thread> m_threads;
  std::mutex m_mutex;
  std::condition_variable m_wake, m_idle;
  // What is being run, under the mutex: null when nothing is, so a thread that wakes late finds nothing to join
  const std::function<void(size_t, size_t)> *m_work = nullptr;
  size_t m_count = 0, m_grain = 1;
  size_t m_run = 0;    // the number of the run, so a thread joins each one once
  size_t m_joined = 0; // threads in it now
  bool m_stop = false;
  std::atomic<size_t> m_next{0};
};
