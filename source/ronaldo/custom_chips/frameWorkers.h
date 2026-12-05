#pragma once

// Worker threads that run some of a board's chips in parallel, one frame at a time.
//
// This works for boards whose chips only exchange data between frames. During a frame, each chip reads only
// the inputs that were set up before the frame started, and nothing reads its outputs until the frame is over,
// so the chips can run at the same time.
//
// For each frame, the board calls start(), runs its own chips on the calling thread, then calls finish().
// Everything else, such as the MCU and the copying of data between chips, happens while the workers are idle.
// As a result, every chip computes exactly what it would compute on a single thread.
//
// A frame takes a few microseconds, which is much less than the time it takes to wake up a sleeping thread.
// So when a worker has finished its part of a frame, it keeps spinning, waiting for the next one. If no frame
// arrives within SpinTime (for example between audio blocks, or when the host is stopped), the worker goes to
// sleep, and the next start() wakes it up.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "dsp56kBase/audioworkgroup.h"
#include "dsp56kBase/threadtools.h"

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace chips
{
	class FrameWorkers
	{
	public:
		// Runs worker _index's part of one frame. _index goes from 0 to count - 1.
		using Work = std::function<void(size_t _index)>;

		FrameWorkers(const size_t _count, Work _work, const std::string& _threadName) : m_work(std::move(_work))
		{
			m_workers.reserve(_count);
			for (size_t i = 0; i < _count; ++i)
			{
				m_workers.emplace_back(std::make_unique<Worker>());
				m_workers.back()->thread = std::thread([this, i, _threadName] { threadFunc(i, _threadName + std::to_string(i + 1)); });
			}
		}

		~FrameWorkers()
		{
			{
				std::lock_guard lock(m_mutex);
				m_exit.store(true);
			}
			m_cv.notify_all();
			for (auto& worker : m_workers)
				worker->thread.join();
		}

		FrameWorkers(const FrameWorkers&) = delete;
		FrameWorkers& operator=(const FrameWorkers&) = delete;

		size_t size() const { return m_workers.size(); }

		// Tells every worker to start its part of the next frame.
		void start()
		{
			m_frame.fetch_add(1);

			// A worker that is about to sleep either sees the new frame number first, or has already incremented
			// m_sleepers, in which case we notify it below. Both atomics use sequentially consistent ordering,
			// which guarantees that one of the two happens, so a worker can't miss the frame.
			if (m_sleepers.load() == 0)
				return;
			{
				std::lock_guard lock(m_mutex);
			}
			m_cv.notify_all();
		}

		// Waits until every worker has finished the current frame.
		void finish() const
		{
			const auto frame = m_frame.load(std::memory_order_relaxed);
			for (const auto& worker : m_workers)
			{
				while (worker->done.load(std::memory_order_acquire) != frame)
					relax();
			}
		}

	private:
		using Clock = std::chrono::steady_clock;

		static constexpr std::chrono::microseconds SpinTime{500};
		static constexpr uint32_t SpinsPerClockRead = 256;

		// macOS moves a realtime thread off the performance cores if it runs for too long without ever waiting
		// (see BoardThread::MaxTimeWithoutWait). During an offline bounce a worker may spin continuously, so it
		// sleeps briefly at this interval to avoid that.
		static constexpr std::chrono::milliseconds MaxTimeWithoutWait{250};

		// Keeps counters written by different threads on separate cache lines. 128 bytes covers the cache lines of
		// Apple Silicon and the line pairs that x86 prefetches together. We use padding rather than alignas because
		// the oldest macOS version the plugins support cannot allocate over-aligned types.
		using Padding = char[128];

		struct Worker
		{
			Padding before;
			std::atomic<uint32_t> done{0};
			Padding after;
			std::thread thread;
		};

		static void relax()
		{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
			_mm_pause();
#elif defined(_MSC_VER) && (defined(_M_ARM64) || defined(_M_ARM))
			__yield();
#elif defined(__x86_64__) || defined(__i386__)
			__builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
			__asm__ __volatile__("yield");
#endif
		}

		void threadFunc(const size_t _index, const std::string& _name)
		{
			dsp56k::ThreadTools::setCurrentThreadName(_name);
			dsp56k::ThreadTools::setCurrentThreadPriority(dsp56k::ThreadPriority::Highest);

			dsp56k::AudioWorkgroup::Member workgroup;

			auto& done = m_workers[_index]->done;
			auto lastWait = Clock::now();
			uint32_t frame = 0;

			while (true)
			{
				uint32_t spins = 0;
				bool idle = false;
				Clock::time_point idleSince;

				while (m_frame.load(std::memory_order_acquire) == frame)
				{
					if (m_exit.load(std::memory_order_relaxed))
						return;

					relax();

					if (++spins < SpinsPerClockRead)
						continue;
					spins = 0;

					const auto now = Clock::now();
					if (!idle)
					{
						idle = true;
						idleSince = now;
					}
					if (now - idleSince < SpinTime)
						continue;

					std::unique_lock lock(m_mutex);
					m_sleepers.fetch_add(1);
					m_cv.wait(lock, [&] { return m_exit.load() || m_frame.load() != frame; });
					m_sleepers.fetch_sub(1);
					lock.unlock();

					lastWait = Clock::now();
				}

#ifdef __APPLE__
				if ((frame & 0xfff) == 0 && Clock::now() - lastWait > MaxTimeWithoutWait)
				{
					std::this_thread::sleep_for(std::chrono::microseconds(1));
					lastWait = Clock::now();
				}
#endif

				// Joins the host's audio workgroup when it is set or changes. A worker that never sleeps must still join
				workgroup.update();

				++frame;
				m_work(_index);
				done.store(frame, std::memory_order_release);
			}
		}

		const Work m_work;
		std::vector<std::unique_ptr<Worker>> m_workers;

		Padding m_paddingFrame;
		std::atomic<uint32_t> m_frame{0};
		Padding m_paddingSleepers;
		std::atomic<uint32_t> m_sleepers{0};
		std::atomic<bool> m_exit{false};

		std::mutex m_mutex;
		std::condition_variable m_cv;
	};
}
