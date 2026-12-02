#pragma once
#include "board.h"

namespace candyVerbLib
{
	// Host clicks can begin and end between two MCU scans. Hold them through
	// at least 50 ms of emulated time, while preserving chords and auto-repeat.
	// Keyboard and mouse own separate sources, so releasing one cannot release
	// a key still held by the other. Board::setButton remains the raw pin API.
	class PanelInput
	{
	  public:
		enum class Source
		{
			Keyboard,
			Mouse
		};
		explicit PanelInput(Board &_board) : m_board(_board)
		{
		}
		void set(Board::Button _button, Source _source, bool _down)
		{
			const auto i = unsigned(_button);
			if (i >= m_keys.size())
				return;
			auto &key = m_keys[i];
			const auto mask = uint8_t(1u << unsigned(_source));
			const bool wasDown = key.sources != 0;
			key.sources = _down ? uint8_t(key.sources | mask) : uint8_t(key.sources & ~mask);
			if (!wasDown && key.sources)
			{
				key.until = m_board.machine().now() + Board::CpuStateRate / 20;
				key.active = true;
				m_board.setButton(_button, true);
			}
			advance();
		}
		void advance()
		{
			for (unsigned i = 0; i < m_keys.size(); ++i)
			{
				auto &key = m_keys[i];
				if (key.active && !key.sources && (!m_board.powered() || m_board.machine().now() >= key.until))
				{
					key.active = false;
					m_board.setButton(Board::Button(i), false);
				}
			}
		}
		void clear()
		{
			m_keys = {};
			for (unsigned i = 0; i < m_keys.size(); ++i)
				m_board.setButton(Board::Button(i), false);
		}
		bool active(unsigned _index) const
		{
			return _index < m_keys.size() && m_keys[_index].active;
		}

	  private:
		struct Key
		{
			uint8_t sources = 0;
			bool active = false;
			uint64_t until = 0;
		};
		Board &m_board;
		std::array<Key, unsigned(Board::Button::Count)> m_keys{};
	};
} // namespace candyVerbLib
