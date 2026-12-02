#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace synthLib
{
	// A fixed-length delay, one sample frame of Channels at a time. Changing the length
	// restarts it from silence, so do that between blocks, not inside one.
	template<size_t Channels, typename T = float>
	class DelayLine
	{
	public:
		using Frame = std::array<T, Channels>;

		void setLength(const uint32_t _samples)
		{
			if (_samples == m_length)
				return;
			m_length = _samples;
			m_pos = 0;
			for (auto& ch : m_buffer)
				ch.assign(_samples, T());
		}

		uint32_t getLength() const { return m_length; }

		// Replaces the frame with the one written _samples frames ago
		void process(Frame& _frame)
		{
			if (!m_length)
				return;
			for (size_t c = 0; c < Channels; ++c)
				std::swap(_frame[c], m_buffer[c][m_pos]);
			if (++m_pos == m_length)
				m_pos = 0;
		}

	private:
		std::array<std::vector<T>, Channels> m_buffer;
		uint32_t m_length = 0;
		uint32_t m_pos = 0;
	};
}
