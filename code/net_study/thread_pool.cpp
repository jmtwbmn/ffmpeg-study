// ============================================================
// 线程池 thread_pool.cpp
// 编译: g++ -std=c++17 -pthread thread_pool.cpp -o thread_pool
// 运行: ./thread_pool
//
// 固定数量 worker + 任务队列 + 条件变量的经典实现。
// 服务器版（tcp_server_v6.cpp）内嵌了同一实现，
// epoll 主循环收数据、广播发送丢给 worker 执行。
// ============================================================
#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <set>
#include <chrono>
#include <atomic>

class ThreadPool {
public:
    explicit ThreadPool(size_t n);
    ~ThreadPool();
    void submit(std::function<void()> task);

private:
    std::vector<std::thread> workers;
    std::queue<std::function<void()>> tasks;
    std::mutex mtx;
    std::condition_variable cond;
    bool stop = false;
};

// 构造：起 n 个 worker，每个 worker 跑「取任务 → 解锁 → 执行」循环。
// 执行任务时不持锁，否则 submit 和其他 worker 取任务都会被堵住。
ThreadPool::ThreadPool(size_t n) {
    for (size_t i = 0; i < n; i++) {
        workers.emplace_back([this] {
            while (true) {
                std::function<void()> task;
                {
                    std::unique_lock<std::mutex> lock(mtx);
                    cond.wait(lock, [&] { return !tasks.empty() || stop; });
                    if (tasks.empty() && stop)
                        return;
                    task = std::move(tasks.front());
                    tasks.pop();
                }
                task();
            }
        });
    }
}

// 析构：优雅退出。顺序必须是
//   ① stop = true（持锁）  ② notify_all 唤醒所有 worker  ③ 逐个 join
// 队列里剩余任务会先执行完，worker 才在 tasks 为空时退出。
ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lock(mtx);
        stop = true;
    }
    cond.notify_all();
    for (auto& w : workers)
        w.join();
}

// 提交任务：参数用 std::function<void()>，才能接带捕获的 lambda。
void ThreadPool::submit(std::function<void()> task) {
    {
        std::unique_lock<std::mutex> lock(mtx);
        tasks.push(std::move(task));
    }
    cond.notify_one();
}

// 计时实验：n 个 worker 跑 1000 个 sleep 1ms 的任务，返回总耗时(ms)
long long run(size_t n) {
    auto t0 = std::chrono::steady_clock::now();
    {
        ThreadPool pool(n);
        for (size_t i = 0; i < 1000; i++) {
            pool.submit([] {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            });
        }
    }  // 析构等待全部任务完成
    auto t1 = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
}

int main() {
    // 验收：4 个 worker 跑 1000 个任务，计数应为 1000，参与线程数应为 4
    std::atomic<int> cnt{0};
    std::mutex m;
    std::set<std::thread::id> ids;
    {
        ThreadPool pool(4);
        for (int i = 0; i < 1000; i++) {
            pool.submit([&] {
                cnt++;
                std::lock_guard<std::mutex> lock(m);
                ids.insert(std::this_thread::get_id());
            });
        }
    }
    std::cout << "count = " << cnt << ", threads = " << ids.size() << std::endl;

    // 对比实验：1000 个 sleep 1ms 任务，1 线程约 1000ms，4 线程约 250ms。
    // 实际略高，差值来自任务调度与条件变量唤醒开销。
    std::cout << "run(1) = " << run(1) << " ms" << std::endl;
    std::cout << "run(4) = " << run(4) << " ms" << std::endl;

    return 0;
}
