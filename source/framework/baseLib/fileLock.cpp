#include "fileLock.h"

#include <chrono>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "filesystem.h"
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace baseLib
{
	FileLock::FileLock(const std::string& _file, const uint32_t _timeoutMs)
	{
		const auto start = std::chrono::steady_clock::now();

		const auto timedOut = [&]
		{
			return std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(_timeoutMs);
		};

#ifdef _WIN32
		const auto handle = CreateFileW(filesystem::utf8ToWide(_file).c_str(), GENERIC_READ | GENERIC_WRITE,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

		if (handle == INVALID_HANDLE_VALUE)
			return;

		m_handle = handle;

		for (;;)
		{
			OVERLAPPED overlapped{};
			if (LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &overlapped))
			{
				m_locked = true;
				return;
			}
			if (GetLastError() != ERROR_LOCK_VIOLATION || timedOut())
				return;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
#else
		// O_CLOEXEC: a child process must not inherit the lock and keep it held after we let go
		m_fd = open(_file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);

		if (m_fd < 0)
			return;

		for (;;)
		{
			if (flock(m_fd, LOCK_EX | LOCK_NB) == 0)
			{
				m_locked = true;
				return;
			}
			if ((errno != EWOULDBLOCK && errno != EINTR) || timedOut())
				return;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
#endif
	}

	FileLock::~FileLock()
	{
#ifdef _WIN32
		if (!m_handle)
			return;
		if (m_locked)
		{
			OVERLAPPED overlapped{};
			UnlockFileEx(m_handle, 0, 1, 0, &overlapped);
		}
		CloseHandle(m_handle);
#else
		if (m_fd >= 0)
			close(m_fd);
#endif
	}
}
