#pragma once

// SE-70's H8/510 MCU.
//
// This is the chip-level half of the SE-70 board: ROM2 + battery-backed
// SRAM mapped onto the external bus, the page-0 0x8000-0xBFFF window
// routed at the CSP DSP, port 5/6 reads serving the front-panel
// buttons/encoder, port 4 writes driving the LED bank and the converter
// clock select, port 1 writes driving the (cosmetic) LCD contrast DAC,
// port 3 writes driving the analog effects switches, the rotary-encoder
// IRQ pulses on IRQ1/IRQ2, the HD44780 LCD at page-8 0x8000/0x8001, and
// the SCI2 → MIDI connection.
//
// All of this is owned by the public-facing `boss::Ol3s` (the
// synthLib::Device wrapping it). Hosts wire CSP / LCD / MIDI through
// std::function callbacks set on this class — `Ol3s` installs
// them at construction.

#include "cpu/h8500/machine.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace boss
{
	// Analog effects routing matrix written by the firmware to port 3
	// (0xFE86, "P3DR"). Each bit drives one of the SE-70's external
	// analog switches/relays — they're physical paths on the PCB, not
	// CSP DSP routing. Two pairs (b2/b3 and b4/b5) act as muxes where
	// only one of each pair should be high in normal operation; the
	// other two bits are independent gain / enable lines.
	//
	// Bit layout:
	//   b0  dsGain      DS GAIN switch (todo: distortion-stage gain mode)
	//   b1  odOn        OD ON         (todo: overdrive enable)
	//   b2  odDsOff     route raw audio-in R into the ADC R channel
	//   b3  odDsOn      route OD/DS output into the ADC R channel
	//   b4  effectOff   route raw input L/R direct to the output jacks
	//   b5  effectOn    route the main DAC L/R out to the output jacks
	struct AnalogRouting
	{
		bool dsGain    {false};
		bool odOn      {false};
		bool odDsOff   {false};
		bool odDsOn    {false};
		bool effectOff {false};
		bool effectOn  {false};
	};

	class Ol3sMcu
	{
	public:
		// ---- Sizes ----
		static constexpr uint32_t Rom2Size  = 0x100000;	// 1 MiB max (auto-detected on load)
		static constexpr uint32_t SramSize  = 0x10000;	// 64 KiB battery-backed
		static constexpr uint32_t CspWindow = 0x4000;	// 16 KiB at page-0 0x8000-0xBFFF

		// The H8/510 runs in expanded maximum mode with an 8-bit external
		// bus (mode 3): the board needs the 24-bit page addressing for its
		// ROM banks, and port 1 is a GPIO here (the LCD contrast DAC), so it
		// cannot be the data bus of a 16-bit mode.
		static constexpr uint8_t McuMode = 3;

		// ---- Storage ----
		std::vector<uint8_t> rom2 {std::vector<uint8_t>(Rom2Size, 0)};
		std::vector<uint8_t> sram {std::vector<uint8_t>(SramSize, 0)};
		uint32_t rom2Mask {0x7FFFF};	// updated on loadRom

		// ---- Front-panel state (driven from Ol3s) ----
		// Bit map (active-high in `buttons`; the port pins are active-low):
		//   0  Pedal CONTROL2     (port 5 bit 0)
		//   1  Pedal CONTROL3     (port 5 bit 1)
		//   2  CONTROL1           (port 5 bit 2)
		//   3  UTILITY            (port 5 bit 3)
		//   4  PARAM_R            (port 5 bit 4)
		//   5  PARAM_L            (port 5 bit 5)
		//   6  WRITE              (port 5 bit 6)
		//   7  EXIT               (port 5 bit 7)
		//   8  ENTER (encoder push)  (port 6 bit 0)
		uint16_t buttons {0};
		uint8_t  leds    {0};	// port 4 bits 0..2

		// ---- ADC channel inputs (host-driven) ----
		// 10-bit values 0..0x3FF — the H8 ADC packs these per the chip spec.
		uint16_t pedalAdc   {0};	// AN0 — expression pedal / remote
		uint16_t batteryAdc {0x2A0};	// AN2 — healthy default

		// ---- Host hooks ----
		// Set by Ol3s at construction; LCD reads/writes flow to the
		// host's HD44780 model, the CSP window flows to the dispatcher,
		// and SCI2 TX bytes flow to the host's MIDI sink.
		std::function<void(uint8_t /*rs*/, uint8_t /*data*/)> lcdWrite;
		std::function<uint8_t(uint8_t /*rs*/)>                lcdRead;
		std::function<uint8_t(uint16_t /*off*/)>              cspReadCb;
		std::function<void(uint16_t /*off*/, uint8_t /*val*/)> cspWriteCb;

		// SCI2 → MIDI OUT. Each byte the firmware latches into TDR2 is
		// forwarded here. The board owner reassembles them into events.
		std::function<void(uint8_t /*byte*/)> midiOutCallback;

		Ol3sMcu()
		{
			auto& bus = m_machine.bus();

			// Page 0: ROM2 low 32 KiB (mapped by mapRom once the image is
			// known), the CSP window, then the SRAM mirror up to the register
			// field. 0xFF20-0xFFFF is SRAM too — the H8/510 decodes the whole
			// register field on-chip, so that part reaches the board only
			// through the bytes no peripheral claims.
			bus.map_device(0x008000, CspWindow, &m_cspDevice, h8500::BusClass::W8_S3);
			bus.map_device(0x00c000, 0xfe80 - 0xc000, &m_sramDevice, h8500::BusClass::W8_S3);
			m_machine.io().set_fallback(&m_regFieldTail);

			// Page 8: the same SRAM in its own page, then the HD44780.
			bus.map_device(0x080000, 0x8000, &m_sramDevice, h8500::BusClass::W8_S3);
			bus.map_device(0x088000, 0x8000, &m_lcdDevice, h8500::BusClass::W8_S3);

			// Ports: 1 = LCD contrast DAC, 3 = analog switches, 4 = LEDs. The
			// pins mirror the output latch so a BSET/BCLR read-modify-write
			// sees the bits it did not touch even where DDR reads as input.
			m_machine.ports().set_write_hook([this](const unsigned _port, const uint8_t _dr, uint8_t)
			{
				switch(_port)
				{
				case 1:	// LCD contrast DAC on bits 4..7 (cosmetic)
					m_lcdContrast = static_cast<uint8_t>(_dr >> 4);
					break;
				case 3:	// analog effects switches (DS/OD/EFFECT toggles)
					m_analog.odOn      = (_dr & (1u << 0)) != 0;
					m_analog.dsGain    = (_dr & (1u << 1)) != 0;
					m_analog.odDsOff   = (_dr & (1u << 2)) != 0;
					m_analog.odDsOn    = (_dr & (1u << 3)) != 0;
					m_analog.effectOff = (_dr & (1u << 4)) != 0;
					m_analog.effectOn  = (_dr & (1u << 5)) != 0;
					m_machine.ports().set_pins(3, _dr);
					break;
				case 4:	// front-panel LEDs in bits 0..2, converter clock select in bit 3
					leds = static_cast<uint8_t>(_dr & 0x07);
					m_sampleClock32 = (_dr & (1u << 3)) != 0;
					m_sampleClockKnown = true;
					// pin 5: midi out/thru
					m_machine.ports().set_pins(4, _dr);
					break;
				default:
					break;
				}
			});

			// AN0 = expression pedal / remote, AN2 = battery sense; the other
			// two channels float.
			m_machine.adc().set_sampler([this](const unsigned _channel) -> uint16_t
			{
				switch(_channel & 3)
				{
				case 0:  return pedalAdc;
				case 2:  return batteryAdc;
				default: return 0;
				}
			});

			// SCI2 is the MIDI UART (RX is fed by uart2Receive()).
			m_machine.sci(1).set_tx_sink([this](const uint8_t _byte, uint64_t)
			{
				if(midiOutCallback) midiOutCallback(_byte);
			});
		}

		// Load `boss_se-70_v1.01.ic29` (or any .ic29 of size 256 KiB / 512
		// KiB / 1 MiB). Returns true on success. Sets rom2Mask based on the
		// actual file size so the page-byte → ROM offset mapping is correct.
		bool loadRom(const std::string& _path)
		{
			std::FILE* f = std::fopen(_path.c_str(), "rb");
			if(!f) { std::fprintf(stderr, "Ol3sMcu: cannot open ROM '%s'\n", _path.c_str()); return false; }
			std::fseek(f, 0, SEEK_END);
			const auto sz = static_cast<size_t>(std::ftell(f));
			std::fseek(f, 0, SEEK_SET);
			const size_t toRead = sz > rom2.size() ? rom2.size() : sz;
			std::fread(rom2.data(), 1, toRead, f);
			std::fclose(f);
			setRomMask(toRead);
			std::printf("Ol3sMcu: loaded %zu bytes of ROM (mask 0x%05x)\n", toRead, rom2Mask);
			mapRom();
			return true;
		}

		// Load ROM from an in-memory buffer (used by the synthLib::Device
		// path when the host already has the ROM bytes).
		void loadRom(const uint8_t* _data, size_t _size)
		{
			const size_t toRead = std::min(_size, rom2.size());
			std::memcpy(rom2.data(), _data, toRead);
			setRomMask(toRead);
			mapRom();
		}

		// Pulse an encoder direction IRQ (auto-clears after ~3000 states via
		// a scheduled event). `_dir = true` = CW (IRQ1), `_dir = false` = CCW
		// (IRQ2). The H8 only takes these once IRQCR (0xFF1D) bits 1 and 2
		// are set by the firmware. Steps arriving faster than the firmware's
		// debounce takes them are queued and sent kEncoderStepStates apart.
		void encoderTrigger(bool _dir)
		{
			m_encoderPending += _dir ? 1 : -1;
			if(!m_encoderEvent)
				startEncoderPulse();
		}

		// An edge on the FTI pin of the given free-running timer — the pitch
		// comparator's output, which the firmware's tuner input-captures.
		void frtSignalCapture(unsigned _frt, bool _rising) { m_machine.frt(_frt).capture_edge(_rising); }

		// One MIDI byte arriving on the SCI2 RXD pin.
		void uart2Receive(uint8_t _byte) { m_machine.sci(1).receive_byte(_byte); }

		// ---- Reset ----
		// SRAM is battery-backed in real hardware; preserved across reset.
		void reset()
		{
			m_machine.reset();
			m_encoderEvent = 0;
			m_encoderPending = 0;
			m_sampleClockKnown = false;
			m_machine.ports().set_pins(3, 0);
			m_machine.ports().set_pins(4, 0);
		}

		// Advance the machine by `_states` phi cycles, honouring every
		// scheduled peripheral event. Front-panel levels are refreshed first:
		// the host only changes them between slices.
		void run(uint64_t _states, uint32_t _stopAddress = 0)
		{
			m_machine.ports().set_pins(5, static_cast<uint8_t>(~(buttons & 0xff)));
			m_machine.ports().set_pins(6, static_cast<uint8_t>(~((buttons >> 8) & 0x01)));
			if (_stopAddress)
				m_machine.run_until(_states, _stopAddress);
			else
				m_machine.run(_states);
		}

		uint64_t cycles() const { return m_machine.now(); }

		uint8_t  read8 (uint32_t _addr)                { return m_machine.bus().read8(_addr); }
		void     write8(uint32_t _addr, uint8_t _val)  { m_machine.bus().write8(_addr, _val); }
		uint16_t read16(uint32_t _addr)                { return m_machine.bus().read16(_addr); }
		void     write16(uint32_t _addr, uint16_t _v)  { m_machine.bus().write16(_addr, _v); }

		const AnalogRouting& analogRouting() const { return m_analog; }

		// The converter clock the firmware selects on port 4 bit 3: 1 = 32 kHz, 0 = 48 kHz. Every 32 kHz algorithm
		// sets it and every 48 kHz one clears it, right after muting the CSP and before uploading the program.
		// Unknown until the firmware first writes port 4.
		bool sampleClockKnown() const { return m_sampleClockKnown; }
		bool sampleClock32() const    { return m_sampleClock32; }

		h8500::Machine&       machine()       { return m_machine; }
		const h8500::Machine& machine() const { return m_machine; }
		const h8500::Cpu::Regs& state() const { return m_machine.cpu().regs(); }

	private:
		// The encoder's direction line is a pulse, not a level: the firmware
		// only needs an edge, and the real quadrature signal is gone long
		// before the next scan.
		static constexpr uint64_t kEncoderPulseStates = 3000;
		// The IRQ1/2 handlers drop a pulse in the same direction as the last
		// counted one until a periodic timer has ticked three times since (26 ms
		// dropped, 28 ms counted, measured on v1.03). 40 ms at 8 MHz.
		static constexpr uint64_t kEncoderStepStates = 320000;

		void setRomMask(size_t _size)
		{
			if(_size <= 0x40000)      rom2Mask = 0x3FFFF;	// 256 KiB
			else if(_size <= 0x80000) rom2Mask = 0x7FFFF;	// 512 KiB
			else                      rom2Mask = 0xFFFFF;	// 1 MiB
		}

		// The firmware ROM is immutable once loaded (H8-side writes to ROM
		// pages are ignored) — map it as ROM so the core's fetch path and its
		// instruction cache can read it directly. Page 0 maps only the low 32
		// KiB (0x8000+ is the CSP window / SRAM mirror); pages 1-7 map rom2
		// with the board's own aliasing for images smaller than 512 KiB.
		void mapRom()
		{
			auto& bus = m_machine.bus();
			bus.map_rom(0x000000, 0x8000, h8500::BusClass::W8_S3);
			bus.load(0x000000, rom2.data(), 0x8000);
			for(uint32_t page = 1; page < 8; ++page)
			{
				bus.map_rom(page << 16, 0x10000, h8500::BusClass::W8_S3);
				bus.load(page << 16, rom2.data() + ((page << 16) & rom2Mask), 0x10000);
			}
			m_machine.cpu().invalidate_all();
		}

		void startEncoderPulse()
		{
			const bool cw = m_encoderPending > 0;
			m_encoderPending += cw ? -1 : 1;
			m_machine.intc().set_irq_pin(cw ? 1 : 2, true);
			m_encoderEvent = m_machine.sched().schedule(cycles() + kEncoderPulseStates,
				[](void* _self, uint64_t, uint64_t) { static_cast<Ol3sMcu*>(_self)->releaseEncoderIrq(); }, this);
		}

		void releaseEncoderIrq()
		{
			m_machine.intc().set_irq_pin(1, false);
			m_machine.intc().set_irq_pin(2, false);
			m_encoderEvent = 0;
			if(!m_encoderPending)
				return;
			m_encoderEvent = m_machine.sched().schedule(cycles() + kEncoderStepStates - kEncoderPulseStates,
				[](void* _self, uint64_t, uint64_t) { static_cast<Ol3sMcu*>(_self)->startEncoderPulse(); }, this);
		}

		// The CSP DSP window at page-0 0x8000-0xBFFF.
		struct CspDevice final : h8500::Device
		{
			explicit CspDevice(Ol3sMcu& _m) : mcu(_m) {}
			uint8_t read8(uint32_t _a) override
			{
				return mcu.cspReadCb ? mcu.cspReadCb(static_cast<uint16_t>(_a - 0x8000)) : 0xff;
			}
			void write8(uint32_t _a, uint8_t _v) override
			{
				if(mcu.cspWriteCb) mcu.cspWriteCb(static_cast<uint16_t>(_a - 0x8000), _v);
			}
			Ol3sMcu& mcu;
		};

		// The battery SRAM: 32 KiB of it, decoded in page 0 and in page 8.
		struct SramDevice final : h8500::Device
		{
			explicit SramDevice(std::vector<uint8_t>& _mem) : mem(_mem) {}
			uint8_t read8(uint32_t _a) override { return mem[_a & 0x7fff]; }
			void write8(uint32_t _a, uint8_t _v) override { mem[_a & 0x7fff] = _v; }
			std::vector<uint8_t>& mem;
		};

		// Register-field bytes no peripheral claims. Above 0xFF20 the board
		// decodes SRAM there; the reserved registers below it read as ones.
		struct RegFieldTail final : h8500::Device
		{
			explicit RegFieldTail(SramDevice& _s) : sram(_s) {}
			uint8_t read8(uint32_t _a) override { return (_a & 0xffff) >= 0xff20 ? sram.read8(_a) : 0xff; }
			void write8(uint32_t _a, uint8_t _v) override { if((_a & 0xffff) >= 0xff20) sram.write8(_a, _v); }
			SramDevice& sram;
		};

		// Page-8 upper half: the HD44780 at 0x8000 (instruction) / 0x8001
		// (data). Reads report the busy flag clear — the LCD model processes
		// commands synchronously, so by the time the firmware polls, the work
		// is done.
		struct LcdDevice final : h8500::Device
		{
			explicit LcdDevice(Ol3sMcu& _m) : mcu(_m) {}
			uint8_t read8(uint32_t _a) override
			{
				return (_a & 0xffff) == 0x8000 ? 0x00 : 0xff;
			}
			void write8(uint32_t _a, uint8_t _v) override
			{
				const uint16_t off = static_cast<uint16_t>(_a);
				if((off == 0x8000 || off == 0x8001) && mcu.lcdWrite)
					mcu.lcdWrite(static_cast<uint8_t>(off & 1), _v);
			}
			Ol3sMcu& mcu;
		};

		h8500::Machine m_machine {h8500::ChipModel::H8_510, McuMode};
		CspDevice      m_cspDevice {*this};
		SramDevice     m_sramDevice {sram};
		RegFieldTail   m_regFieldTail {m_sramDevice};
		LcdDevice      m_lcdDevice {*this};

		emu::Scheduler::EventId m_encoderEvent {0};
		int           m_encoderPending {0};	// queued steps, + = CW
		uint8_t       m_lcdContrast {0};
		AnalogRouting m_analog {};
		bool          m_sampleClockKnown {false};
		bool          m_sampleClock32 {false};
	};
}
