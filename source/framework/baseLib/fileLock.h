#pragma once

#include <cstdint>
#include <string>

namespace baseLib
{
	// An exclusive lock on a file, between processes and between the threads of one process: each FileLock opens the
	// file on its own. The lock file goes into a folder that exists, so there is nothing two processes could race to
	// create first. juce::InterProcessLock has such a race on macOS: its lock files live in
	// ~/Library/Caches/com.juce.locks, and a process that loses the race to create that folder silently locks a file
	// in /tmp instead, which excludes nobody.
	// The OS releases the lock if the process dies while holding it.
	class FileLock
	{
	public:
		FileLock(const std::string& _file, uint32_t _timeoutMs);
		~FileLock();

		FileLock(const FileLock&) = delete;
		FileLock& operator=(const FileLock&) = delete;

		bool isLocked() const { return m_locked; }

	private:
#ifdef _WIN32
		void* m_handle = nullptr;
#else
		int m_fd = -1;
#endif
		bool m_locked = false;
	};
}
