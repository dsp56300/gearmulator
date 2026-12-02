#include "board.h"
#include <algorithm>
#include <cmath>
#include "custom_chips/mb654119/mb654119.h"

namespace candyVerbLib
{
	Board::Board(const Rom& _rom, const BatteryRam* _ram) : m_chorus(std::make_unique<mb654119Lib::MB654119>())
	{
		auto& bus = m_machine.bus();
		bus.map_rom(0, Rom::Size);
		bus.load(0, _rom.data().data(), _rom.data().size());
		bus.map_ram(0xc000, 0x2000);
		if (_ram)
			bus.load(0xc000, _ram->data(), _ram->size());
		bus.map_device(0xff80, 0x80, this);
		setHostRate(SampleRate);
		// With LONG low and K64 high, the sweep reverses at 4096 samples of total delay.
		m_chorus->reset(false, true);
		m_machine.cpu().set_sfr_block(this);
		m_machine.periph().set_port_output_hook(1, [this](uint8_t _v) { port1Write(_v); });
		m_machine.periph().set_port_output_hook(2, [this](uint8_t _v)
												{ m_reverb.setControlPins((_v & 0x20) != 0, (_v & 0x80) != 0); });
		reset();
	}

	Board::~Board() = default;

	void Board::reset()
	{
		m_powered = true;
		m_reverb.reset();
		m_chorus->reset(false, true);
		m_chorusRegisters.fill(0);
		m_chorusLeft = m_chorusRight = 0;
		m_inputPeak = 0;
		m_analogIo.reset();
		m_hostLink.reset();
		m_dacCodes = {};
		updateAnalogControls();
		m_stretchEnabled = false;
		m_frameAccumulator = m_frameClocks = FrameClocks;
		m_panel = {};
		m_parameters = {};
		m_buttonSelect = m_displaySelect = 7;
		m_segments = m_displayPort = 0;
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
		m_chorus->clearMemory();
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
				m_machine.periph().receive_serial(m_midiInput.front());
				m_midiInput.pop_front();
				m_nextMidiByte += MidiByteStates;
			}
		}
	}

	void Board::setButton(Button _button, bool _down)
	{
		const auto index = unsigned(_button);
		if (index < ButtonMatrix.size())
			setButton(ButtonMatrix[index][0], ButtonMatrix[index][1], _down);
	}

	void Board::setButton(unsigned _row, unsigned _column, bool _down)
	{
		if (_row >= m_keys.size() || _column >= 2)
			return;
		const auto mask = uint8_t(1u << _column);
		m_keys[_row] = _down ? uint8_t(m_keys[_row] | mask) : uint8_t(m_keys[_row] & ~mask);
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
		if (_address == 0x0e)
			return (m_keys[m_buttonSelect] & 1) << 7;
		if (_address == 0x0f)
			return m_mono ? 2 : 0;
		if (_address == 0x10)
		{
			m_busy = !m_busy;
			const bool key = (m_keys[m_buttonSelect] & 2) != 0;
			m_machine.periph().set_external_interrupt_input(0, key);
			// Jack normal contacts ground both pins with no pedal attached.
			// Firmware 1ead..1ef5: P2.3 rising edge shifts the preset; P2.4
			// high disables the effect.
			return uint8_t((m_shiftPedal ? 8 : 0) | (m_effectPedal ? 16 : 0) | (m_busy ? 64 : 0) | (key ? 4 : 0));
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
		return 0xff;
	}

	void Board::write8(uint32_t _address, uint8_t _value)
	{
		if (onHostAccess)
			onHostAccess(uint16_t(_address), true, _value, m_machine.cpu().current_pc());
		if (_address == 0xffe8)
			displayWrite(_value);
		else if (_address == 0xffea)
			selectWrite(_value);
		else if (_address == 0xffe0)
			m_stretchLow = _value;
		else if (_address == 0xffe2)
			m_stretchHigh = _value;
		else if (_address == 0xffe6)
			m_stretchEnabled = (_value & 1) != 0;
		else if (_address == 0xfff0 || _address == 0xfff2 || _address == 0xfff4)
		{
			const unsigned reg = (_address - 0xfff0) / 2;
			m_chorusRegisters[reg] = _value;
			if (reg == 0)
				m_chorus->writeRate(_value);
			else if (reg == 1)
				m_chorus->writeDepth(_value);
			else
				m_chorus->writeDelay(_value);
		}
	}

	void Board::selectWrite(uint8_t _value)
	{
		captureDisplay();
		m_displaySelect = 7; // Grid blanking must not erase the previous scan.
		if (_value == 0)
			m_buttonSelect = 7;
		for (unsigned bit = 0; bit < 7; ++bit)
		{
			if (_value == (1u << bit))
				m_buttonSelect = uint8_t(6 - bit);
			if ((_value & 0x7f) == (1u << bit))
				m_displaySelect = uint8_t(bit);
		}
		captureDisplay();
	}

	void Board::displayWrite(uint8_t _value)
	{
		++m_displayWrites;
		m_segments = _value;
		captureDisplay();
	}

	void Board::captureDisplay()
	{
		if (m_displaySelect >= 7)
			return;
		// P1.4/5 pass through inverting transistor drivers. ROM 0527..0571
		// blanks the grids, updates both segment buses, then enables one grid.
		const uint16_t extra = uint16_t(((m_displayPort ^ 0x30) & 0x3c) << 5);
		m_panel.grids[m_displaySelect] = (m_segments & 0x7f) | extra;
		constexpr int digits[] = {4, 3, 2, -1, 1, 0, -1};
		const int digit = digits[m_displaySelect];
		if (digit >= 0)
			m_panel.digits[digit] = uint8_t((m_segments & 0x7f) | (extra & 0x80));
	}

	void Board::port1Write(uint8_t _value)
	{
		m_displayPort = _value;
		captureDisplay();
		if (!m_reverb.writeSerialPins((_value & 0x40) != 0, (_value & 0x80) != 0))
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
		m_analogIo.setControls({m_inputAttenuator / 1023.0, m_balance / 1023.0, m_lowLevel});
	}
	void Board::configureAnalog(const AnalogIo::Calibration& calibration)
	{
		m_analogIo.configure(calibration);
		m_hostLink.reset();
		m_dacCodes = {};
		m_stretchEnabled = false;
		m_frameAccumulator = m_frameClocks = FrameClocks;
	}
	void Board::setHostRate(uint32_t rate)
	{
		m_analogIo.setHostRate(rate);
		m_hostLink.setRate(rate);
	}
	AnalogIo::Stereo Board::processHostFrame(AnalogIo::Stereo volts)
	{
		if (!m_powered)
			return volts; // physical relay bypass
		const auto head = m_analogIo.hostHead(volts);
		const auto wet = m_hostLink.process(AnalogIo::feedVolts(head),
											[&](double feed)
											{
												m_analogIo.feedTick(feed);
												clockTick();
												return m_analogIo.wetTick();
											});
		return m_analogIo.hostOutput(m_hostLink.delayDry(head), wet, outputMuted(), false);
	}
	void Board::clockTick()
	{
		if (m_frameAccumulator >= m_frameClocks)
		{
			m_frameAccumulator -= m_frameClocks;
			const double back = double(m_frameAccumulator) / TickClocks;
			const auto adc = m_analogIo.sampleAdc(back);
			m_inputPeak = uint16_t(std::max(int(m_inputPeak) * 32760 / 32768, std::abs(int(adc))));
			m_audioClocks += m_frameClocks;
			const auto wet = m_dacCodes = processDspFrame(adc);
			m_analogIo.writeDac(wet.first, wet.second, back);
			m_frameClocks = FrameClocks + (m_stretchEnabled ? 0x10000u - (uint32_t(m_stretchHigh) << 8 | m_stretchLow) : 0u);
		}
		m_frameAccumulator += TickClocks;
	}
	std::pair<int16_t, int16_t> Board::processDspFrame(int16_t adc)
	{
		++m_audioFrames;
		const auto target = m_audioStart + m_audioClocks * CpuStateRate / (uint64_t(SampleRate) * FrameClocks);
		if (target > m_machine.now())
			advanceCpu(target);
		using Reverb = mb87126_002Lib::MB87126;
		Reverb::Inputs inputs;
		inputs.adc = Reverb::busWord(adc);
		// The return bus carries the chip output minus one. Step 15 reads channel 1 for the current period,
		// while step 159 reads channel 0 for the next. Advance the chorus before supplying this frame's send.
		const auto step15 = m_chorusRight;
		m_chorus->processFrame(0, m_chorusLeft, m_chorusRight);
		inputs.chorusReturn = {step15 - 1, m_chorusLeft - 1};
		const auto effects = m_reverb.processFrame(inputs);
		const auto send = int16_t(m_reverb.chorusSend());
		m_chorus->patchInput(2, send);
		return {int16_t(effects.first), int16_t(effects.second)};
	}
} // namespace candyVerbLib
