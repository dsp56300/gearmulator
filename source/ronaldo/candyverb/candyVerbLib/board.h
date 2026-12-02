#pragma once
#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <utility>
#include "analogIo.h"
#include "hostLink.h"
#include "cpu/mcs96/machine.hpp"
#include "custom_chips/mb87126_002/mb87126.h"
#include "rom.h"
#include "sysex.h"

namespace mb654119Lib
{
	class MB654119;
}

namespace candyVerbLib
{
	class Board final : public emu::DeviceLE, public mcs96::SfrBlock
	{
	public:
		static constexpr uint32_t SampleRate = 32000; // nominal board audio clock
		uint32_t frameClocks() const { return m_frameClocks; } // 640 = 32 kHz
		static constexpr uint32_t CpuStateRate = 12000000 / 3;
		static constexpr size_t DspParameterCount = mb87126_002Lib::MB87126::ParameterCount;
		using BatteryRam = std::array<uint8_t, 0x2000>;
		enum class Button
		{
			MemoryUp,
			MemoryDown,
			ReverbUp,
			ReverbDown,
			Write,
			ChorusEq,
			OutputLevel,
			ParametricEq,
			Midi,
			Value,
			Count
		};
		static constexpr std::array<std::array<unsigned, 2>, 10> ButtonMatrix{
			{{2, 0}, {2, 1}, {3, 0}, {3, 1}, {4, 0}, {4, 1}, {5, 0}, {5, 1}, {6, 0}, {6, 1}}};
		struct Parameter
		{
			uint16_t offset = 0, coefficient = 0;
			uint8_t control = 0;
			bool seen = false;
		};
		struct Panel
		{
			std::array<uint8_t, 5> digits{};
			// Seven multiplexed FIP grids, right to left. Bits a..g, dp, h, i, j.
			// Grids 3 and 6 carry legends rather than numeric digits.
			std::array<uint16_t, 7> grids{};
			bool indicator(unsigned _grid, unsigned _segment) const
			{
				return _grid < grids.size() && _segment < 11 && (grids[_grid] & (1u << _segment));
			}
		};

		explicit Board(const Rom& _rom, const BatteryRam* _ram = nullptr);
		~Board() override;
		Board(const Board&) = delete;
		Board& operator=(const Board&) = delete;
		void setButton(unsigned _row, unsigned _column, bool _down);
		void setButton(Button _button, bool _down);
		void setAnalog(unsigned _channel, uint16_t _value);
		void reset(); // Power-on reset, preserving battery RAM and physical controls.
		// The reverb's and the chorus' delay memories, silent: their tails are gone. Everything else stays, the
		// analog path keeps its operating point
		void clearDram();
		BatteryRam batteryRam() const;
		void setInputAttenuator(uint16_t _value)
		{
			m_inputAttenuator = std::min<uint16_t>(_value, 1023);
			updateAnalogControls();
		}
		void setBalance(uint16_t _value)
		{
			m_balance = std::min<uint16_t>(_value, 1023);
			updateAnalogControls();
		}
		void setLowLevel(bool _low)
		{
			m_lowLevel = _low;
			updateAnalogControls();
		} // Rear UNIGAIN: -20 / +4 dBm.
		void setPowered(bool _on);
		bool powered() const { return m_powered; }
		uint16_t inputPeak() const { return m_inputPeak; }
		// Queue native MIDI at 31.25 kbaud (10 bits/byte). CPU execution drains the queue.
		// Like other board operations, call these on the emulation thread or under its lock.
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
		const Panel& panel() const { return m_panel; }
		const std::array<Parameter, DspParameterCount>& parameters() const { return m_parameters; }
		uint64_t parameterWrites() const { return m_parameterWrites; }
		mcs96::Machine& machine() { return m_machine; }
		const mcs96::Machine& machine() const { return m_machine; }
		const mb87126_002Lib::MB87126& reverb() const { return m_reverb; }
		std::function<void(const std::array<uint8_t, 5>&)> onReverbCommand;
		// CPU-originated port/MMIO traffic, including every BUSY read and serial pin write.
		// Observational only: the ROM remains responsible for all host accesses.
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
		bool outputMuted() { return (m_machine.periph().port_output(1) & 1) == 0; }
		std::pair<int16_t, int16_t> processDspFrame(int16_t _adc);
		AnalogIo m_analogIo;
		HostLink m_hostLink;
		std::pair<int16_t, int16_t> m_dacCodes{};
		// Modulated algorithms extend the 640-clock frame by 0x10000 minus the timer count at 0xffe0–0xffe6.
		static constexpr uint32_t FrameClocks = 640, TickClocks = FrameClocks / AnalogIo::Factor;
		uint32_t m_frameClocks = FrameClocks, m_frameAccumulator = FrameClocks;
		uint64_t m_audioClocks = 0;
		uint8_t m_stretchLow = 0xff, m_stretchHigh = 0xff;
		bool m_stretchEnabled = false;
		void port1Write(uint8_t _value);
		void selectWrite(uint8_t _value);
		void displayWrite(uint8_t _value);
		void captureDisplay();
		mcs96::Machine m_machine{mcs96::Variant::I8x9x};
		std::unique_ptr<mb654119Lib::MB654119> m_chorus;
		mb87126_002Lib::MB87126 m_reverb;
		Panel m_panel;
		std::array<uint8_t, 8> m_keys{};
		std::array<Parameter, DspParameterCount> m_parameters{};
		std::array<uint8_t, 3> m_chorusRegisters{};
		int16_t m_chorusLeft = 0, m_chorusRight = 0;
		uint8_t m_buttonSelect = 7, m_displaySelect = 7, m_segments = 0, m_displayPort = 0;
		std::array<uint16_t, 7> m_analog{};
		bool m_busy = false, m_mono = false;
		bool m_effectPedal = false, m_shiftPedal = false;
		bool m_powered = true, m_lowLevel = true;
		uint16_t m_inputAttenuator = 512, m_balance = 512, m_inputPeak = 0;
		uint64_t m_parameterWrites = 0, m_displayWrites = 0, m_audioFrames = 0, m_audioStart = 0;
		std::deque<uint8_t> m_midiInput;
		uint64_t m_nextMidiByte = 0;
		static constexpr uint64_t MidiByteStates = CpuStateRate * 10 / 31250;
	};
} // namespace candyVerbLib
