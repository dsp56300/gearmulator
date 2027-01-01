#pragma once
#include <array>
#include <deque>
#include <functional>
#include <span>
#include <utility>
#include "cpu/mcs96/machine.hpp"
#include "custom_chips/mb87126_002/mb87126.h"
#include "synthLib/hostRateBridge.h"
#include "analogIo.h"
#include "rom.h"

namespace digiSpaceLib
{
	class Board final : public emu::DeviceLE, public mcs96::SfrBlock
	{
	public:
		using AnalogIo = digiSpaceLib::AnalogIo;
		using HostLink = synthLib::HostRateBridge<1>; // mono ADC feed, stereo DAC return
		static constexpr uint32_t SampleRate = 32000;
		static constexpr uint32_t CpuStateRate = 12000000 / 3; // baud_rate 0005 -> 31250 baud at 12 MHz
		static constexpr size_t DspParameterCount = mb87126_002Lib::MB87126::ParameterCount;
		static constexpr size_t AnalogCount = 8;
		using BatteryRam = std::array<uint8_t, 0x1000>;
		// Rows of the ffea scan (bit n selects row n), read back on P1.7, active low.
		enum class Button
		{
			Mode,
			Memory,
			Write,
			Midi,
			Count
		};
		struct Parameter
		{
			uint16_t offset = 0, coefficient = 0;
			uint8_t control = 0;
			bool seen = false;
		};

		explicit Board(const Rom& _rom, const BatteryRam* _ram = nullptr);
		~Board() override;
		Board(const Board&) = delete;
		Board& operator=(const Board&) = delete;
		void setButton(Button _button, bool _down);
		void setButtonRow(unsigned _row, bool _down);
		void setAnalog(unsigned _channel, uint16_t _value);
		void reset(); // power-on reset, preserving battery RAM and physical controls
		// The reverb's delay memory, silent: the echo and reverb tails are gone. Everything else stays, the analog path
		// keeps its operating point
		void clearDram();
		// The firmware's own factory initialisation, as a technician runs it: power on holding MIDI
		// (TEST-1), answer SW TEST, step through to FACT PSET (2d72: settings, program map and the 25
		// preset memories), then the unit restarts. A blank battery RAM is otherwise taken as valid
		// (the firmware only initialises on a low battery reading) and program changes recall
		// garbage. About 40 s of emulated time. Returns whether the RAM is initialised.
		void factoryReset();
		BatteryRam batteryRam() const;
		void setInputAttenuator(uint16_t _value);
		void setBalance(uint16_t _value);
		void setPowered(bool _on);
		bool powered() const { return m_powered; }
		// The level meter's six LEDs: how many the highest level since the last call lit.
		uint8_t takeMeterLeds() { return m_powered ? uint8_t(m_analogIo.takeMeterLeds()) : 0; }
		// Native MIDI at 31.25 kbaud; CPU execution drains the queue.
		void receiveMidi(uint8_t _byte);
		void receiveMidi(std::span<const uint8_t> _bytes);
		size_t pendingMidiBytes() const { return m_midiInput.size(); }
		void runStates(uint64_t _states);
		// One host sample in volts at the rate set with setHostRate (32 kHz until then). The direct signal stays at
		// that rate; the converter side runs at 256 kHz behind HostLink, which delays the output by its latency().
		void setHostRate(uint32_t _rate);
		AnalogIo::Stereo processHostFrame(AnalogIo::Stereo _volts);
		uint64_t audioFrames() const { return m_audioFrames; } // DSP frames since the last runStates
		void configureAnalog(const AnalogIo::Calibration& _calibration);
		const AnalogIo& analogIo() const { return m_analogIo; }
		uint32_t frameClocks() const { return m_frameClocks; } // 640 = 32 kHz
		const std::array<Parameter, DspParameterCount>& parameters() const { return m_parameters; }
		uint64_t parameterWrites() const { return m_parameterWrites; }
		mcs96::Machine& machine() { return m_machine; }
		const mb87126_002Lib::MB87126& reverb() const { return m_reverb; }
		std::function<void(const std::array<uint8_t, 5>&)> onReverbCommand;
		std::function<void(uint16_t, bool, uint8_t, uint16_t)> onHostAccess;

		uint8_t read8(uint32_t _address) override;
		void write8(uint32_t _address, uint8_t _value) override;
		uint8_t read_sfr(uint8_t _address) override;
		void write_sfr(uint8_t _address, uint8_t _value) override;
		void reset_sfrs() override { m_machine.periph().reset_sfrs(); }
		uint16_t aux_psw() const override { return m_machine.periph().aux_psw(); }
		void set_aux_psw(uint16_t _value) override { m_machine.periph().set_aux_psw(_value); }
		bool arbitrate(Interrupt& _irq) const override { return m_machine.periph().arbitrate(_irq); }
		void acknowledge(const Interrupt& _irq) override { m_machine.periph().acknowledge(_irq); }
		void on_power_down(bool _entering) override { m_machine.periph().on_power_down(_entering); }

	private:
		void advanceCpu(uint64_t _target);
		void updateAnalogControls();
		void clockTick(); // one 256 kHz tick of the sample clock: a DSP frame when one is due
		std::pair<int16_t, int16_t> processDspFrame(int16_t _adc);
		void port1Write(uint8_t _value);
		AnalogIo m_analogIo;
		HostLink m_hostLink;
		// Sample clock: 640 master clocks per frame, plus 0x10000 - count when the timer at ffe0-ffe6 is gated on
		static constexpr uint32_t FrameClocks = 640, TickClocks = FrameClocks / AnalogIo::Factor;
		uint32_t m_frameClocks = FrameClocks, m_frameAccumulator = FrameClocks;
		uint64_t m_audioClocks = 0;
		mcs96::Machine m_machine{mcs96::Variant::I8x9x};
		mb87126_002Lib::MB87126 m_reverb;
		uint8_t m_keys = 0, m_keySelect = 0, m_outputLatch = 0;
		std::array<uint8_t, 4> m_timer{};
		std::array<Parameter, DspParameterCount> m_parameters{};
		std::array<uint16_t, AnalogCount> m_analog{};
		bool m_busy = false, m_powered = true;
		uint16_t m_inputAttenuator = 512, m_balance = 512;
		uint64_t m_parameterWrites = 0, m_audioFrames = 0, m_audioStart = 0;
		std::deque<uint8_t> m_midiInput;
		uint64_t m_nextMidiByte = 0;
		static constexpr uint64_t MidiByteStates = CpuStateRate * 10 / 31250;
	};
} // namespace digiSpaceLib
