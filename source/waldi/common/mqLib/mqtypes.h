#pragma once

#include <array>
#include <vector>

#include "dsp56kEmu/types.h"

namespace mqLib
{
	enum PortBits
	{
		// Port E
		Encoders0CS = 0,
		Encoders1CS = 1,
		Buttons0CS = 2,
		Buttons1CS = 3,
		BtPower = 5,						// Power Button
		LedPower = 6,

		// Port F
		LcdRS = 1,
		LcdRW = 2,
		LcdLatch = 3,
		LedWriteLatch = 7,

		// Port QS
		DspNMI = 6,
	};

	template<size_t Count> using TAudioBuffer = std::array<std::vector<dsp56k::TWord>, Count>;

	using TAudioOutputs = TAudioBuffer<6>;
	using TAudioInputs = TAudioBuffer<2>;

	enum class BootMode
	{
		Default,
		FactoryTest,
		EraseFlash,
		WaitForSystemDump,
		DspClockResetAndServiceMode,
		ServiceMode,
		MemoryGame
	};

	enum class DeviceModel
	{
		mQ,			// microQ, single DSP
		mQVE,		// microQ with voice expansion (3 DSPs)
		Q			// Q (keyboard/rack), 3 DSPs
	};

	// True for models that run more than one DSP (voice-expanded microQ and the Q).
	inline bool usesMultipleDsps(const DeviceModel _model)
	{
		return _model == DeviceModel::mQVE || _model == DeviceModel::Q;
	}

	inline const char* toString(const DeviceModel _model)
	{
		switch (_model)
		{
		case DeviceModel::mQ:	return "microQ";
		case DeviceModel::mQVE:	return "microQ VE";
		case DeviceModel::Q:	return "Q";
		default:				return "?";
		}
	}
}
