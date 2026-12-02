#pragma once

#include <cstdint>
#include <functional>

#include "cpu/v55/machine.hpp"

namespace sxxLib
{
	// ---------------------------------------------------------------------
	// SDE-330 / SRV-330 / SDX-330 board wiring
	// ---------------------------------------------------------------------
	//
	// The uPD70433 core (cpu/v55, as a v55::Machine) has no idea what is on
	// its bus or its ports. This is the 330-series board around it: the two
	// CSP effect DSPs, the character LCD, the gate-array meter latches and
	// the panel port latches.
	//
	// Memory map:
	//
	//   0x00000 - 0x1ffff   SRAM                (bus RAM)
	//   0x60000 - 0x67fff   CSP0, 16 KiB window
	//   0x68000 - 0x6ffff   CSP1, 16 KiB window
	//   0x70000 - 0x70001   LCD, A0 = register select
	//   0x78000 - 0x78001   gate-array meter LED latches, L and R
	//   0x80000 - 0xfffff   EPROM               (bus ROM)
	//
	// Ports. On the SDE/SRV the panel row select is written to P0 and the
	// columns read back from P0; the SDX moves that pair to P7 and shifts
	// what P0/P5 carry, which is the only difference between the two.
	class Board
	{
	public:
		// Peripherals, owned by the caller.
		std::function<uint8_t(size_t)> csp0Read;
		std::function<uint8_t(size_t)> csp1Read;
		std::function<void(size_t, uint8_t, bool /*fromDma*/)> csp0Write;
		std::function<void(size_t, uint8_t, bool /*fromDma*/)> csp1Write;

		std::function<uint8_t(size_t /*registerSelect*/)> lcdRead;
		std::function<void(size_t /*registerSelect*/, uint8_t)> lcdWrite;

		// Front panel switch matrix. Called with the row currently selected by
		// the firmware; returns the column byte, active low.
		std::function<uint8_t(uint8_t /*row*/)> switchRead;

		// Invoked whenever a panel output changes: the P4 LED byte or either
		// gate-array meter latch.
		std::function<void()> onOutputsChanged;

		// Maps the RAM, the ROM (already loaded into the machine's memory) and
		// the peripherals, installs the port handlers and resets the machine.
		// The board keeps a pointer so fireEncoder() can reach the core.
		void install(v55::Machine& _machine);

		void setSdx(const bool _sdx) { m_sdx = _sdx; }
		bool isSdx() const { return m_sdx; }

		uint8_t getLedPort() const { return m_p4; }
		uint8_t getRelayPort() const { return m_p5; }
		uint16_t getMeterLeds() const { return static_cast<uint16_t>(m_gaLed1 | (m_gaLed2 << 8)); }

	private:
		struct BoardDevice final : emu::DeviceLE
		{
			explicit BoardDevice(Board& _board) : board(_board) {}
			uint8_t read8(uint32_t _address) override { return board.busRead(_address); }
			void write8(uint32_t _address, uint8_t _value) override { board.busWrite(_address, _value); }
			Board& board;
		};

		uint8_t busRead(size_t _address) const;
		void busWrite(size_t _address, uint8_t _value);

		uint8_t portRead(int _port) const;
		void portWrite(int _port, uint8_t _value);

		v55::Machine* m_machine = nullptr;
		BoardDevice m_device{*this};
		bool m_sdx = false;

		uint8_t m_p0 = 0;		// panel row select
		uint8_t m_p2 = 0;
		uint8_t m_p4 = 0;		// panel LEDs
		uint8_t m_p5 = 0;		// relays
		uint8_t m_p8 = 0;		// encoder direction
		uint8_t m_gaLed1 = 0;	// meter LEDs, left
		uint8_t m_gaLed2 = 0;	// meter LEDs, right
	};
}
