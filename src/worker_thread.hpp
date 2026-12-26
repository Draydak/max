/* Copyright (c) 2025 M.A.X. Port Team
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef WORKER_THREAD_HPP
#define WORKER_THREAD_HPP

#include <SDL3/SDL.h>

#include <condition_variable>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

/* Executes jobs one after the other on a background thread. The main thread submits the jobs and polls the completed
 * ones with their results. TJob has an Execute() method that returns TResult.
 */
template <typename TJob, typename TResult>
class WorkerThread {
public:
    struct CompletedJob {
        std::unique_ptr<TJob> job;
        TResult result;

        CompletedJob(std::unique_ptr<TJob> j, TResult r) : job(std::move(j)), result(std::move(r)) {}
    };

    WorkerThread() = default;

    ~WorkerThread() { Stop(); }

    WorkerThread(const WorkerThread&) = delete;
    WorkerThread& operator=(const WorkerThread&) = delete;
    WorkerThread(WorkerThread&&) = delete;
    WorkerThread& operator=(WorkerThread&&) = delete;

    /* Starts the worker thread, returns false if the system could not create it.
     */
    bool Start() {
        bool result = true;

        if (!m_thread.joinable()) {
            m_exit_requested = false;

            try {
                m_thread = std::thread(&WorkerThread::Run, this);

            } catch (const std::system_error& e) {
                SDL_Log("WorkerThread: cannot start the thread, \"%s\".", e.what());

                result = false;
            }
        }

        return result;
    }

    /* Stops the worker thread once its current job is done. The jobs not started yet are discarded, the completed ones
     * stay for polling.
     */
    void Stop() {
        if (m_thread.joinable()) {
            {
                std::lock_guard<std::mutex> lock(m_mutex);

                m_exit_requested = true;
                m_pending_jobs.clear();
            }

            m_wake.notify_one();
            m_thread.join();
        }
    }

    void Submit(std::unique_ptr<TJob> job) {
        {
            std::lock_guard<std::mutex> lock(m_mutex);

            m_pending_jobs.push_back(std::move(job));
        }

        m_wake.notify_one();
    }

    /* Takes the oldest completed job, returns false if there is none.
     */
    bool PollResult(CompletedJob& completed) {
        bool result = false;
        std::lock_guard<std::mutex> lock(m_mutex);

        if (!m_completed_jobs.empty()) {
            completed = std::move(m_completed_jobs.front());
            m_completed_jobs.pop_front();

            result = true;
        }

        return result;
    }

private:
    void Run() {
        std::unique_lock<std::mutex> lock(m_mutex);

        while (!m_exit_requested) {
            if (m_pending_jobs.empty()) {
                m_wake.wait(lock);

            } else {
                std::unique_ptr<TJob> job = std::move(m_pending_jobs.front());
                TResult result{};

                m_pending_jobs.pop_front();
                lock.unlock();

                /* An exception that leaves the thread function calls std::terminate. Failing the one job keeps the
                 * game running, and the submitter still gets its completion.
                 */
                try {
                    result = job->Execute();

                } catch (const std::exception& e) {
                    SDL_Log("WorkerThread: job threw \"%s\", result discarded.", e.what());

                } catch (...) {
                    SDL_Log("WorkerThread: job threw an unknown exception, result discarded.");
                }

                lock.lock();
                m_completed_jobs.emplace_back(std::move(job), std::move(result));
            }
        }
    }

    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<std::unique_ptr<TJob>> m_pending_jobs;
    std::deque<CompletedJob> m_completed_jobs;
    bool m_exit_requested{false};
};

#endif /* WORKER_THREAD_HPP */
