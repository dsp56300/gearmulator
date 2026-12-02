#pragma once
#include "analogIo.h"
#include "synthLib/hostRateBridge.h"

namespace candyVerbLib
{
	// Mono ADC feed, stereo DAC return, at the board's 256 kHz analog clock.
	class HostLink : public synthLib::HostRateBridge<1>
	{
	public:
		void setRate(uint32_t _hostRate) { HostRateBridge::setRate(_hostRate, AnalogIo::Rate); }
		template<typename TTick> Stereo process(double _feed, TTick&& _tick)
		{
			return HostRateBridge::process({_feed}, [&](const Feed& _input) { return _tick(_input[0]); });
		}
	};
}
