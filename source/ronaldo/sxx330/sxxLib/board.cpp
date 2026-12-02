#include "board.h"

namespace sxxLib
{
	void Board::install(v55::Machine& _machine)
	{
		m_machine = &_machine;

		auto& bus = _machine.bus();
		bus.map_ram(0x00000, 0x20000);
		bus.map_device(0x60000, 0x10000, &m_device);	// CSP0, CSP1
		bus.map_device(0x70000, 0x80, &m_device);		// LCD
		bus.map_device(0x78000, 0x80, &m_device);		// meter LED latches
		bus.map_rom(0x80000, 0x80000);

		auto& periph = _machine.periph();
		periph.set_port_read_hook([this](const unsigned _p) { return portRead(static_cast<int>(_p)); });
		periph.set_port_write_hook([this](const unsigned _p, const uint8_t _v) { portWrite(static_cast<int>(_p), _v); });

		_machine.reset();
	}

	uint8_t Board::busRead(const size_t _address) const
	{
		if (_address >= 0x60000 && _address <= 0x67fff)
			return csp0Read(_address & 0x3fff);

		if (_address >= 0x68000 && _address <= 0x6ffff)
			return csp1Read(_address & 0x3fff);

		if (_address == 0x70000 || _address == 0x70001)
			return lcdRead(_address & 1);

		return 0xff;
	}

	void Board::busWrite(const size_t _address, const uint8_t _value)
	{
		// The CSP host writes distinguish a DMA block upload (all but its last
		// byte) from ordinary writes.
		const bool fromDma = m_machine->periph().dma_writing();

		if (_address >= 0x60000 && _address <= 0x67fff)
		{
			csp0Write(_address & 0x3fff, _value, fromDma);
			return;
		}

		if (_address >= 0x68000 && _address <= 0x6ffff)
		{
			csp1Write(_address & 0x3fff, _value, fromDma);
			return;
		}

		if (_address == 0x70000 || _address == 0x70001)
		{
			lcdWrite(_address & 1, _value);
			return;
		}

		if (_address == 0x78000)
		{
			m_gaLed1 = _value;
			if (onOutputsChanged)
				onOutputsChanged();
			return;
		}

		if (_address == 0x78001)
		{
			m_gaLed2 = _value;
			if (onOutputsChanged)
				onOutputsChanged();
			return;
		}
	}

	uint8_t Board::portRead(const int _port) const
	{
		switch (_port)
		{
		// The panel columns come back on the same port the row select went
		// out on: P0 for SDE/SRV, P7 for the SDX.
		case 0:
			// On the SDX-330 P0 is not the panel at all, it drives the relays - and the
			// firmware reads it back: it decides which way to flip bypass by testing a
			// bit it previously wrote, and it sets the lines with read-modify-write
			// (and/or) instructions. Answering 0xff made every one of those reads see
			// the same state, so bypass flipped the same way every time and each write
			// discarded the bit before it. Give it the output latch back.
			return m_sdx ? m_p5 : switchRead(m_p0);
		case 7:
			return m_sdx ? switchRead(m_p0) : 0xff;

		case 2: return m_p2;
		case 4: return m_p4;
		case 5: return m_p5;
		case 8: return m_p8;

		default: return 0xff;
		}
	}

	void Board::portWrite(const int _port, const uint8_t _value)
	{
		switch (_port)
		{
		case 0:
			// SDX: P0 carries what P5 carries elsewhere.
			if (m_sdx)
				m_p5 = _value;
			else
				m_p0 = _value;
			return;

		case 2:
			if (!m_sdx)
				m_p2 = _value;
			return;

		case 4:
			m_p4 = _value;
			if (onOutputsChanged)
				onOutputsChanged();
			return;

		case 5:
			if (!m_sdx)
				m_p5 = _value;
			return;

		case 7:
			if (m_sdx)
				m_p0 = _value;
			return;

		default:
			return;
		}
	}

}
