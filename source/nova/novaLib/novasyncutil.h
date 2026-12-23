#pragma once

#include <condition_variable>
#include <mutex>

namespace nova
{
	// Prevents lost notifications when using a condition_variable where the
	// producer (notifier) does not modify shared state under the same mutex.
	//
	// The consumer side does:
	//     unique_lock lock(mutex);
	//     cv.wait(lock, predicate);
	//
	// cv.wait atomically releases the mutex and enters the wait state.
	// If the producer calls notify_one() without synchronizing against this
	// mutex, there is a window between the predicate check and entering
	// wait where the notification can be lost, causing a permanent stall.
	//
	// By locking and immediately unlocking the same mutex before notifying,
	// the producer is forced to wait until the consumer has either not yet
	// acquired the mutex (predicate will be rechecked) or has entered
	// cv.wait (which released the mutex). Either way the notification
	// cannot be lost.
	inline void notifyOne(std::mutex& _mutex, std::condition_variable& _cv)
	{
		_mutex.lock();
		_mutex.unlock();
		_cv.notify_one();
	}

	inline void notifyAll(std::mutex& _mutex, std::condition_variable& _cv)
	{
		_mutex.lock();
		_mutex.unlock();
		_cv.notify_all();
	}
}
