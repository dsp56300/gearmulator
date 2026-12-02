#include "board.h"
#include <algorithm>
#include <cmath>

namespace digiSpaceLib
{
	namespace
	{
		// Port 1, from firmware 1.0.0
		constexpr uint8_t P1Sck = 0x01; // MB87126 SCK (5ea0)
		constexpr uint8_t P1Sxd = 0x02; // MB87126 SXD
		// 0x04, 0x08 and 0x10 drive the display, which is not modelled
		constexpr uint8_t P1Key = 0x80; // button return, active low (2e9c)
		// Port 2
		constexpr uint8_t P2Inck = 0x20; // 5ec9
		constexpr uint8_t P2Busy = 0x40; // 5e5a
		constexpr uint8_t P2Ercl = 0x80; // 5ebc
	} // namespace

	Board::Board(const Rom& _rom, const BatteryRam* _ram)
	{
		auto& bus = m_machine.bus();
		bus.map_rom(0, Rom::Size);
		bus.load(0, _rom.data().data(), _rom.data().size());
		bus.map_ram(0xc000, uint32_t(sizeof(BatteryRam)));
		if (_ram)
			bus.load(0xc000, _ram->data(), _ram->size());
		bus.map_device(0xff80, 0x80, this);
		setHostRate(SampleRate);
		m_machine.cpu().set_sfr_block(this);
		m_machine.periph().set_port_output_hook(1, [this](uint8_t _v) { port1Write(_v); });
		m_machine.periph().set_port_output_hook(2, [this](uint8_t _v)
												{ m_reverb.setControlPins((_v & P2Inck) != 0, (_v & P2Ercl) != 0); });
		reset();
	}

	Board::~Board() = default;

	void Board::reset()
	{
		m_powered = true;
		m_reverb.reset();
		m_inputPeak = 0;
		m_analogIo.reset();
		m_hostLink.reset();
		updateAnalogControls();
		m_frameAccumulator = m_frameClocks = FrameClocks;
		m_audioClocks = 0;
		m_parameters = {};
		m_keySelect = m_outputLatch = 0;
		m_timer.fill(0);
		m_busy = false;
		m_midiInput.clear();
		m_nextMidiByte = 0;
		m_machine.reset();
		for (unsigned i = 0; i < m_analog.size(); ++i)
			setAnalog(i, m_analog[i]);
		m_audioStart = m_machine.now();
		m_audioFrames = 0;
		m_audioClocks = 0;
	}

	void Board::clearDram()
	{
		m_reverb.clearMemory();
	}

	void Board::factoryReset()
	{
		const auto press = [this](Button _button)
		{
			setButton(_button, true);
			runStates(CpuStateRate / 10);
			setButton(_button, false);
			runStates(3 * CpuStateRate);
		};
		setButton(Button::Midi, true);
		reset();
		runStates(CpuStateRate);
		setButton(Button::Midi, false);
		runStates(4 * CpuStateRate);
		// SW TEST asks for each button in order; MODE then leaves VR TEST, FSW TEST, FIP TEST,
		// BATTERY and LSI and runs FACT PSET.
		for (const auto button : {Button::Mode, Button::Memory, Button::Write, Button::Midi})
			press(button);
		for (int i = 0; i < 5; ++i)
			press(Button::Mode);
		runStates(6 * CpuStateRate);
	}

	void Board::setPowered(bool _on)
	{
		if (_on && !m_powered)
			reset();
		m_powered = _on;
		if (!_on)
		{
			m_inputPeak = 0;
			m_midiInput.clear();
		}
	}

	Board::BatteryRam Board::batteryRam() const
	{
		BatteryRam ram;
		for (unsigned i = 0; i < ram.size(); ++i)
			ram[i] = m_machine.bus().read8(0xc000 + i);
		return ram;
	}

	void Board::setInputAttenuator(uint16_t _value)
	{
		m_inputAttenuator = std::min<uint16_t>(_value, 1023);
		updateAnalogControls();
	}

	void Board::setBalance(uint16_t _value)
	{
		m_balance = std::min<uint16_t>(_value, 1023);
		updateAnalogControls();
	}

	void Board::receiveMidi(uint8_t _byte)
	{
		if (!m_powered)
			return;
		if (m_midiInput.empty())
			m_nextMidiByte = std::max(m_machine.now() + MidiByteStates, m_nextMidiByte);
		m_midiInput.push_back(_byte);
	}

	void Board::receiveMidi(std::span<const uint8_t> _bytes)
	{
		for (const auto byte : _bytes)
			receiveMidi(byte);
	}

	void Board::advanceCpu(uint64_t _target)
	{
		while (m_machine.now() < _target)
		{
			const auto next = m_midiInput.empty() ? _target : std::min(_target, m_nextMidiByte);
			if (next > m_machine.now())
				m_machine.run(next - m_machine.now());
			if (!m_midiInput.empty() && m_machine.now() >= m_nextMidiByte)
			{
				// Held while SBUF still holds the previous byte: a recall's upload runs with interrupts off for longer
				// than a byte, and the next one would overrun the first (a program change lost its status byte). The
				// only MIDI here stands in for the panel, which loses nothing.
				if (m_machine.periph().serial_receive_full())
				{
					m_nextMidiByte = m_machine.now() + MidiByteStates / 8;
					continue;
				}
				m_machine.periph().receive_serial(m_midiInput.front());
				m_midiInput.pop_front();
				m_nextMidiByte = std::max(m_nextMidiByte, m_machine.now()) + MidiByteStates;
			}
		}
	}

	void Board::setButton(Button _button, bool _down)
	{
		if (_button < Button::Count)
			setButtonRow(unsigned(_button), _down);
	}

	void Board::setButtonRow(unsigned _row, bool _down)
	{
		if (_row >= 8)
			return;
		const auto mask = uint8_t(1u << _row);
		m_keys = _down ? uint8_t(m_keys | mask) : uint8_t(m_keys & ~mask);
	}

	void Board::setAnalog(unsigned _channel, uint16_t _value)
	{
		if (_channel >= m_analog.size())
			return;
		m_analog[_channel] = std::min<uint16_t>(_value, 1023);
		m_machine.periph().set_analog_input(_channel, m_analog[_channel]);
	}

	uint8_t Board::read_sfr(uint8_t _address)
	{
		if (onHostAccess && (_address == 0x0f || _address == 0x10))
			onHostAccess(_address, false, 0, m_machine.cpu().current_pc());
		if (_address == 0x0f)
		{
			const bool pressed = (m_keys & m_keySelect) != 0;
			return uint8_t((m_machine.periph().port_output(1) & ~P1Key) | (pressed ? 0 : P1Key));
		}
		if (_address == 0x10)
		{
			// the firmware waits for BUSY low after each word (5e8a)
			// and pulses ERCL when it finds it high before one (5e5a)
			m_busy = !m_busy;
			return uint8_t((m_machine.periph().port_output(2) & ~P2Busy) | (m_busy ? P2Busy : 0));
		}
		return m_machine.periph().read_sfr(_address);
	}

	void Board::write_sfr(uint8_t _address, uint8_t _value)
	{
		if (onHostAccess && (_address == 0x0f || _address == 0x10))
			onHostAccess(_address, true, _value, m_machine.cpu().current_pc());
		m_machine.periph().write_sfr(_address, _value);
	}

	uint8_t Board::read8(uint32_t _address)
	{
		if (onHostAccess)
			onHostAccess(uint16_t(_address), false, 0, m_machine.cpu().current_pc());
		// The firmware read-modify-writes ffe8 (56bd, 5b63), so it reads back.
		if (_address == 0xffe8)
			return m_outputLatch;
		return 0xff;
	}

	void Board::write8(uint32_t _address, uint8_t _value)
	{
		if (onHostAccess)
			onHostAccess(uint16_t(_address), true, _value, m_machine.cpu().current_pc());
		switch (_address)
		{
		case 0xffe0:
		case 0xffe2:
		case 0xffe4:
		case 0xffe6:
			// The sample-clock timer: ffe0 count low, ffe2 count high
			// (always ff), ffe4 = 1 start, ffe6 gate. Read at the next frame boundary.
			m_timer[(_address - 0xffe0) / 2] = _value;
			break;
		case 0xffe8:
			// Output latch: bit 4 = modulation direction (5651), bit 5 = MIDI activity, pulsed for 8.6 ms on
			// every received status byte except fe/f8 (5b59). Recorded only.
			m_outputLatch = _value;
			break;
		case 0xffea:
			m_keySelect = _value;
			break;
		default:
			break;
		}
	}

	void Board::port1Write(uint8_t _value)
	{
		if (!m_reverb.writeSerialPins((_value & P1Sck) != 0, (_value & P1Sxd) != 0))
			return;
		const auto& serial = m_reverb.serialCommand();
		const auto selector = uint8_t(~serial[0]);
		if (selector < DspParameterCount)
		{
			auto& parameter = m_parameters[selector];
			parameter.offset = uint16_t(~(serial[1] | (uint16_t(serial[2]) << 8)));
			parameter.coefficient = uint16_t((serial[3] | ((serial[4] & 15) << 8)) ^ 0x0fff);
			parameter.control = serial[4] >> 4;
			parameter.seen = true;
		}
		++m_parameterWrites;
		if (onReverbCommand)
			onReverbCommand(serial);
	}

	void Board::runStates(uint64_t _states)
	{
		if (!m_powered)
			return;
		advanceCpu(m_machine.now() + _states);
		m_audioStart = m_machine.now();
		m_audioFrames = 0;
		m_audioClocks = 0;
	}

	void Board::updateAnalogControls()
	{
		m_analogIo.setControls({m_inputAttenuator / 1023.0, m_balance / 1023.0, true});
	}

	void Board::configureAnalog(const AnalogIo::Calibration& _calibration)
	{
		m_analogIo.configure(_calibration);
		m_hostLink.reset();
		m_frameAccumulator = m_frameClocks = FrameClocks;
	}

	void Board::setHostRate(const uint32_t _rate)
	{
		m_analogIo.setHostRate(_rate);
		m_hostLink.setRate(_rate);
	}

	Board::AnalogIo::Stereo Board::processHostFrame(const AnalogIo::Stereo _volts)
	{
		if (!m_powered)
			return _volts;
		const auto head = m_analogIo.hostHead(_volts);
		const auto wet = m_hostLink.process(AnalogIo::feedVolts(head),
											[&](const double _feed)
											{
												m_analogIo.feedTick(_feed);
												clockTick();
												return m_analogIo.wetTick();
											});
		return m_analogIo.hostOutput(m_hostLink.delayDry(head), wet, false, false);
	}

	void Board::clockTick()
	{
		if (m_frameAccumulator >= m_frameClocks)
		{
			// The frame boundary falls inside this tick; the converters see its position.
			m_frameAccumulator -= m_frameClocks;
			const double back = double(m_frameAccumulator) / TickClocks;
			const auto adc = m_analogIo.sampleAdc(back);
			m_inputPeak = uint16_t(std::max(int(m_inputPeak) * 32760 / 32768, std::abs(int(adc))));
			m_audioClocks += m_frameClocks;
			const auto wet = processDspFrame(adc);
			m_analogIo.writeDac(wet.first, wet.second, back);
			const bool stretch = (m_timer[3] & 1) != 0;
			m_frameClocks = FrameClocks + (stretch ? 0x10000u - (uint32_t(m_timer[1]) << 8 | m_timer[0]) : 0u);
		}
		m_frameAccumulator += TickClocks;
	}

	std::pair<int16_t, int16_t> Board::processDspFrame(int16_t _adc)
	{
		++m_audioFrames;
		const auto target = m_audioStart + m_audioClocks * CpuStateRate / (uint64_t(SampleRate) * FrameClocks);
		if (target > m_machine.now())
			advanceCpu(target);
		using Reverb = mb87126_002Lib::MB87126;
		Reverb::Inputs inputs;
		inputs.adc = Reverb::busWord(_adc);
		// No chorus chip: nothing drives the return words.
		inputs.chorusReturn = {0, 0};
		const auto out = m_reverb.processFrame(inputs);
		return {int16_t(out.first), int16_t(out.second)};
	}
} // namespace digiSpaceLib
