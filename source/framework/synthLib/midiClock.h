#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace synthLib
{
	class Plugin;

	class MidiClock
	{
	public:
		// The host's position jumped while it plays, to _ppqPos on the sample _offset of the block: a seek or a loop wrap
		struct Jump
		{
			uint32_t offset;
			double ppqPos;
		};

		explicit MidiClock(Plugin& _plugin) : m_plugin(_plugin) {}

		// At a jump the clock stops and starts again from the new position, so that what the firmware syncs to it
		// follows the host there. Running on, its clocks fell off the host's grid and its count of them was wrong
		void process(float _bpm, double _ppqPos, bool _isPlaying, size_t _sampleCount, const std::vector<Jump>& _jumps);

		void restart();

	private:
		void stop(uint32_t _offset = 0);
		void start(double _ppqPos, uint32_t _offset = 0);

		Plugin& m_plugin;

		bool m_isPlaying = false;
		double m_clockTickPos = 0.0;
	};
}
