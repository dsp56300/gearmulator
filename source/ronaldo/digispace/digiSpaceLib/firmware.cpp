#include "firmware.h"

#include <array>
#include <utility>

#include "board.h"
#include "patch.h"

namespace digiSpaceLib
{
	namespace
	{
		// RAM
		constexpr uint16_t MemoryAddress = 0xc000, ModeAddress = 0xc001, ProgramMapAddress = 0xc4f7,
						   ChannelAddress = 0xc577;
		constexpr std::array<uint16_t, KnobCount> KnobValueAddress{0xc6ae, 0xc6ac, 0xc6a2, 0xc6a4, 0xc6a6};
		constexpr std::array<std::pair<uint16_t, uint16_t>, 2> RechoShadows{{{0xc852, 8}, {0xc8e0, 8}}}; // address, bytes

		// The serial interrupt writes received bytes to a ring through one CPU register, the main loop's parser
		// reads it through another
		constexpr uint16_t MidiRingAddress = 0xc579, MidiRingSize = 256;
		constexpr uint8_t MidiReadPointer = 0xe8, MidiWritePointer = 0xea;

		// The pot scan compares each 10-bit reading with a baseline, per ADC channel, and takes it once they
		// differ by 55 counts, or 10 once picked up. Both are words in the CPU's register file
		constexpr uint8_t AdcReadingRegister = 0xba, AdcBaselineRegister = 0xca;

		// The stack, and where the main loop's edit dispatch returns to. The timer interrupt unwinds to that
		// address when it abandons a handler, so the firmware itself takes it on the stack as "a handler runs"
		constexpr uint8_t StackPointerRegister = 0x18;
		constexpr uint32_t StackTop = 0xd000;
		constexpr uint16_t HandlerReturnAddress = 0x48a5;
	} // namespace

	uint8_t Firmware::ram(const uint16_t _address) const { return m_board.machine().bus().read8(_address); }

	uint16_t Firmware::register16(const uint8_t _register) const
	{
		const auto& cpu = m_board.machine().cpu();
		return uint16_t(cpu.reg8(_register) | cpu.reg8(uint8_t(_register + 1)) << 8);
	}

	void Firmware::setRegister16(const uint8_t _register, const uint16_t _value)
	{
		auto& cpu = m_board.machine().cpu();
		cpu.set_reg8(_register, uint8_t(_value));
		cpu.set_reg8(uint8_t(_register + 1), uint8_t(_value >> 8));
	}

	unsigned Firmware::mode() const { return ram(ModeAddress); }

	unsigned Firmware::memory() const { return ram(MemoryAddress); }

	uint8_t Firmware::channel() const
	{
		const auto channel = ram(ChannelAddress); // 1..16
		return uint8_t((channel < 1 ? 1 : channel > 16 ? 16 : channel) - 1);
	}

	int Firmware::programFor(const uint8_t _mapEntry) const
	{
		for (unsigned program = 0; program < 128; ++program)
		{
			if (ram(uint16_t(ProgramMapAddress + program)) == _mapEntry)
				return int(program);
		}
		return -1;
	}

	uint8_t Firmware::knobValue(const size_t _knob) const { return ram(KnobValueAddress[_knob]); }

	uint16_t Firmware::knobBaseline(const size_t _knob) const
	{
		return register16(uint8_t(AdcBaselineRegister + 2 * knobChannel(_knob)));
	}

	bool Firmware::handlerRunning() const
	{
		auto& bus = m_board.machine().bus();
		for (uint32_t a = register16(StackPointerRegister); a + 1 < StackTop; a += 2)
		{
			if ((bus.read8(uint16_t(a)) | bus.read8(uint16_t(a + 1)) << 8) == HandlerReturnAddress)
				return true;
		}
		return false;
	}

	bool Firmware::midiRingEmpty() const { return register16(MidiReadPointer) == register16(MidiWritePointer); }

	void Firmware::settleKnob(const size_t _knob, const uint16_t _adc)
	{
		const auto channel = knobChannel(_knob);
		setRegister16(uint8_t(AdcReadingRegister + 2 * channel), _adc);
		setRegister16(uint8_t(AdcBaselineRegister + 2 * channel), _adc);
	}

	void Firmware::armKnob(const size_t _knob, const uint16_t _adc)
	{
		setRegister16(uint8_t(AdcBaselineRegister + 2 * knobChannel(_knob)), uint16_t(_adc >= 512 ? _adc - 64 : _adc + 64));
	}

	void Firmware::clearRechoShadows()
	{
		auto& bus = m_board.machine().bus();
		for (const auto& [address, size] : RechoShadows)
		{
			for (uint16_t i = 0; i < size; ++i)
				bus.write8(uint16_t(address + i), 0);
		}
	}

	void Firmware::clearMidiRing()
	{
		auto& bus = m_board.machine().bus();
		for (uint16_t i = 0; i < MidiRingSize; ++i)
			bus.write8(uint16_t(MidiRingAddress + i), 0); // data bytes without a status byte: dropped
	}
} // namespace digiSpaceLib
