#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

namespace pluginManager
{
	// Runs _func(i) for every i below _count on a few threads at once and returns when all are done.
	// For requests to the server: each one spends nearly all of its time waiting for the answer, and
	// one after the other a catalog of thirty of them took eight seconds to load. Whatever the calls
	// produce goes into a slot of its own per index, so the caller can use it in order afterwards.
	template<typename Func>
	void parallelFor(const size_t _count, Func&& _func, const size_t _maxThreads = 8)
	{
		if (_count == 0)
			return;

		if (_count == 1)
		{
			_func(size_t{0});
			return;
		}

		std::atomic<size_t> next{0};

		const auto work = [&]
		{
			for (auto i = next++; i < _count; i = next++)
				_func(i);
		};

		const auto threadCount = std::min(_count, _maxThreads);

		std::vector<std::thread> threads;
		threads.reserve(threadCount - 1);

		for (size_t t = 1; t < threadCount; ++t)
			threads.emplace_back(work);

		// This thread does its share rather than only waiting.
		work();

		for (auto& thread : threads)
			thread.join();
	}
}
