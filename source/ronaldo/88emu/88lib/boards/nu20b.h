#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

#include "cpu/sh2/machine7034.hpp"
#include "custom_chips/csp/csp.h"
#include "custom_chips/xp/xp.h"
#include "hardwareLib/sed1335.h"
#include "synthLib/midiBufferParser.h"
#include "synthLib/midiRateLimiter.h"

namespace emu88Lib
{
	// JV-2080 mainboard, run as a GM module.
	//
	// The JV-1080's SH7034, XP tone generator, wave ROMs and gate array (see Nu10b), with a 2 MiB program ROM, four
	// times the DRAM, a SED1335 graphic display, and a CSP effects DSP that runs the three insert effects. The CSP
	// hangs off the XP as an insert loop on its serial ports: the XP's program sends on SDOA, the CSP returns on
	// SDIA. The gate array is IRQ7 and the XP IRQ6, the other way round from the JV-1080, and the panel matrix has a
	// fifth row.
	//
	//   00000000  on-chip ROM                 04000000  XP registers
	//   01000000  DRAM, 512 KiB, repeating    04200000  CSP host interface
	//   02000000  battery SRAM, 64 KiB        04280000  SED1335
	//   03000000  not identified, 64 KiB      04380000  gate array
	//   05000000  not identified, 64 KiB      06000000  program ROM, 2 MiB
	//
	// Areas 1-6 repeat at +08000000, the 16-bit shadow most accesses use. The two selects nobody has identified, and
	// the rest of area 4 where the card and wave expansion selects are, are plain RAM, so a poke there neither faults
	// nor reads back a constant.
	//
	// The display is driven but not shown here. Construction boots the board and presses its keys on a fixed
	// timeline instead: the firmware's own factory reset when asked for, then SHIFT + PERFORM, which selects GM mode.
	class Nu20b
	{
	public:
		using SampleFrame = std::pair<int32_t, int32_t>;

		static constexpr uint32_t CpuRomSize = 0x10000;
		static constexpr uint32_t ProgramRomSize = 0x200000;
		static constexpr uint32_t WaveRomSize = 0x800000;
		static constexpr uint32_t CpuClockHz = 20000000;
		// The XP divides its 24.576 MHz crystal by 768.
		static constexpr uint32_t SampleRate = 32000;

		// _waveRom is the JV-1080's four wave ROMs de-scrambled into one flat image.
		Nu20b(const std::vector<uint8_t>& _cpuRom, const std::vector<uint8_t>& _programRom,
		      std::vector<uint8_t> _waveRom, bool _factoryReset = true);
		~Nu20b();

		Nu20b(const Nu20b&) = delete;
		Nu20b& operator=(const Nu20b&) = delete;

		bool isValid() const { return m_valid; }
		SampleFrame renderSample();
		void addMidiEvent(const synthLib::SMidiEvent& _event);
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _events);
		void transportDiscontinuity(uint32_t _generation);

		// For probes: the display, and whether the firmware has started the effects DSP.
		const hwLib::SED1335& lcd() const { return m_lcd; }
		bool cspRunning() const { return m_cspReady; }

	private:
		struct XpDevice final : emu::Device
		{
			explicit XpDevice(xpLib::XP& _xp) : xp(_xp) {}
			uint8_t read8(uint32_t _a) override { return xp.hostRead8(uint16_t(_a & 0x3fff)); }
			void write8(uint32_t _a, uint8_t _v) override { xp.hostWrite8(uint16_t(_a & 0x3fff), _v); }
			uint16_t read16(uint32_t _a) override { return xp.hostRead(uint16_t(_a & 0x3fff)); }
			void write16(uint32_t _a, uint16_t _v) override { xp.hostWrite(uint16_t(_a & 0x3fff), _v); }
			xpLib::XP& xp;
		};
		struct GaDevice final : emu::Device
		{
			explicit GaDevice(Nu20b& _board) : board(_board) {}
			uint8_t read8(uint32_t _a) override { return board.gateArrayRead(uint8_t(_a & 0x3f)); }
			void write8(uint32_t _a, uint8_t _v) override { board.m_gaRegisters[_a & 0x3f] = _v; }
			Nu20b& board;
		};
		struct CspDevice final : emu::Device
		{
			explicit CspDevice(Nu20b& _board) : board(_board) {}
			uint8_t read8(uint32_t _a) override { return board.m_csp.hostRead(_a & 0x3fff); }
			void write8(uint32_t _a, uint8_t _v) override { board.cspWrite(uint16_t(_a & 0x3fff), _v); }
			Nu20b& board;
		};
		// The same two addresses are status and data when read, data and command when written.
		struct LcdDevice final : emu::Device
		{
			explicit LcdDevice(hwLib::SED1335& _lcd) : lcd(_lcd) {}
			uint8_t read8(uint32_t _a) override { return (_a & 1) ? lcd.readData() : uint8_t(0); }
			void write8(uint32_t _a, uint8_t _v) override
			{
				if(_a & 1) lcd.writeCommand(_v);
				else lcd.writeData(_v);
			}
			hwLib::SED1335& lcd;
		};

		void reset();
		void boot(bool _factoryReset);
		void run(uint32_t _samples);
		void setKey(uint8_t _code, bool _pressed);
		void tap(uint8_t _code, uint32_t _hold, uint32_t _gap);

		uint8_t gateArrayRead(uint8_t _reg);
		void deliverIrq();
		void acknowledgeIrq();
		bool lcdDmaWanted();
		void cancelEvents();
		static void onTimerTick(void* _self, uint64_t _when, uint64_t _now);
		static void onControlTick(void* _self, uint64_t _when, uint64_t _now);
		static void onLcdDma(void* _self, uint64_t _when, uint64_t _now);

		void cspWrite(uint16_t _offset, uint8_t _value);
		void setCspReady(bool _ready);
		void runInsertLoop();

		// SH7034 in MCU mode 2, on-chip ROM enabled.
		sh2::Machine7034 m_machine{2};
		xpLib::XP m_xp;
		CSPDispatcher<CSPVariantJv2080> m_csp;
		// 54 cells of six dots by 80 lines, as the firmware sets the panel up.
		hwLib::SED1335 m_lcd{54 * 6, 80, 0x10000};
		XpDevice m_xpDevice{m_xp};
		GaDevice m_gaDevice{*this};
		CspDevice m_cspDevice{*this};
		LcdDevice m_lcdDevice{m_lcd};
		std::vector<uint8_t> m_waveRom;
		std::unique_ptr<synthLib::MidiRateLimiter> m_midiIn;
		synthLib::MidiBufferParser m_midiOut{synthLib::MidiEventSource::Device};

		std::array<uint8_t, 64> m_gaRegisters{};
		// Key codes waiting for the gate array's interrupt, and the ones held down: the five
		// switch-matrix rows can be read directly.
		std::deque<uint8_t> m_keyEvents;
		uint64_t m_heldKeys = 0;
		bool m_irqPending = false;
		bool m_timerTickPending = false;
		bool m_controlTickPending = false;
		emu::Scheduler::EventId m_timerTickEvent = 0;
		emu::Scheduler::EventId m_controlTickEvent = 0;
		emu::Scheduler::EventId m_lcdDmaEvent = 0;

		// The CSP runs only once the firmware has put it in run mode, so a half-loaded program never reaches the
		// audio. A program write that changes the compiled program is compiled at the next sample.
		bool m_cspReady = false;
		bool m_cspDirty = false;
		uint8_t m_cspMode = 0;
		uint64_t m_cspStructuralWrites = 0;

		uint64_t m_cycleTarget = 0;
		bool m_valid = false;
	};
}
