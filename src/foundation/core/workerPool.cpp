#include "foundation/core/workerPool.h"

#include <algorithm>
#ifdef __APPLE__
#include <pthread.h>
#endif

WorkerPool::WorkerPool() {
  // More are slower (measured posing 400 characters): what is split is small, and the cores past the first four are
  // often the slow ones
  constexpr unsigned kMostThreads = 3;
  const unsigned cores = std::thread::hardware_concurrency();
  const unsigned threads = cores > 1 ? std::min(cores - 1, kMostThreads) : 0;
  for (unsigned i = 0; i < threads; ++i)
    m_threads.emplace_back([this, i] { loop(i + 1); });
}

WorkerPool::~WorkerPool() {
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stop = true;
  }
  m_wake.notify_all();
  for (std::thread &thread : m_threads)
    thread.join();
}

void WorkerPool::run(size_t count, size_t grain, const std::function<void(size_t, size_t)> &work) {
  grain = std::max<size_t>(grain, 1);
  if (m_threads.empty() || count <= grain) {
    for (size_t item = 0; item < count; ++item)
      work(item, 0);
    return;
  }
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_work = &work;
    m_count = count;
    m_grain = grain;
    m_next = 0;
    ++m_run;
  }
  m_wake.notify_all();
  takeItems(work, count, grain, 0);
  // Every item is taken; those who took some finish them, and nobody else may join
  std::unique_lock<std::mutex> lock(m_mutex);
  m_work = nullptr;
  m_idle.wait(lock, [this] { return m_joined == 0; });
}

void WorkerPool::takeItems(const std::function<void(size_t, size_t)> &work, size_t count, size_t grain,
                           size_t worker) {
  for (size_t first; (first = m_next.fetch_add(grain)) < count;)
    for (size_t item = first; item < std::min(first + grain, count); ++item)
      work(item, worker);
}

void WorkerPool::loop(size_t worker) {
#ifdef __APPLE__
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0); // the fast cores: a frame waits for this
#endif
  size_t last = 0;
  std::unique_lock<std::mutex> lock(m_mutex);
  while (true) {
    m_wake.wait(lock, [&] { return m_stop || (m_work && m_run != last); });
    if (m_stop)
      return;
    last = m_run;
    const auto &work = *m_work;
    const size_t count = m_count, grain = m_grain;
    ++m_joined;
    lock.unlock();
    takeItems(work, count, grain, worker);
    lock.lock();
    if (--m_joined == 0)
      m_idle.notify_one();
  }
}
