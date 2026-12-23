#include "mqmc.h"

#include <array>
#include <fstream>

#include "rom.h"

#include <cstring>	// memcpy

#include "mc68k/logging.h"

#define MC68K_CLASS mqLib::MqMc
#include "mc68k/musashiEntry.h"

namespace mqLib
{
	constexpr uint32_t g_romAddress = 0x80000;
	constexpr uint32_t g_pcInitial = 0x80130;
	constexpr uint32_t g_memorySize = 0x40000;

	static std::string logChar(char _val)
	{
		std::stringstream ss;
		if(_val > 32 && _val < 127)
			ss << _val;
		else
			ss << "[" << MCHEXN(static_cast<uint8_t>(_val), 2) << "]";
		return ss.str();
	}

	MqMc::MqMc(const ROM& _rom, const DeviceModel _model, const bool _expansionDsps)
		: m_rom(_rom)
		, m_model(_model)
		, m_useMultipleDsps(usesMultipleDsps(_model))
		, m_expansionDsps(_model == DeviceModel::Q && _expansionDsps)
	{
		if(!_rom.isValid())
			return;
		m_romRuntimeData.resize(ROM::size());
		memcpy(m_romRuntimeData.data(), m_rom.getData().data(), ROM::size());

		m_flash.reset(new hwLib::Am29f(m_romRuntimeData.data(), m_romRuntimeData.size(), false, true));

		m_memory.resize(g_memorySize, 0);

		reset();

		const auto pc = _rom.getInitialPC() != 0 ? _rom.getInitialPC() : g_pcInitial;
		setPC(pc);

		// Note: for Q, we always use boot ROM entry. The boot ROM sets up function
		// tables, data structures, and hardware that the OS depends on.

		MCLOG("MqMc init: model=" << toString(_model)
			<< " initialPC=" << MCHEXN(pc, 5) << " multiDsp=" << m_useMultipleDsps);

		// No ROM patches — run the firmware unmodified.

		// 56362 voice table selection: no patch needed.
		// The GP3->QS6 board connection is emulated in the PortQS readRX callback.
		// The OS detection at $0B14D4 toggles GP3, reads QS6, and writes $DC2A
		// to $3B474 when QS6 follows GP3 (= 56362 board).

		getPortGP().setWriteTXCallback([this](const mc68k::Port&)
		{
			onPortGPWritten();
		});

		getPortE().setWriteTXCallback([this](const mc68k::Port&)
		{
			onPortEWritten();
		});

		getPortF().setWriteTXCallback([this](const mc68k::Port&)
		{
			onPortFWritten();
		});

		getPortQS().setDirectionChangeCallback([this](const mc68k::Port&)
		{
			onPortQSWritten();
		});

		getPortQS().setWriteTXCallback([this](const mc68k::Port&)
		{
			onPortQSWritten();
		});

		// Q hardware: GP3 is wired to QS6 on 56362 boards. The boot ROM
		// drives GP3 (via PortGP writes) and reads QS6 (via PortQS) to
		// detect DSP type. Mirror GP3→QS6 at read time.
		if (_model == DeviceModel::Q)
		{
			getPortQS().setReadRXCallback([this](const mc68k::Port& _port, uint8_t _data) -> uint8_t
			{
				// Mirror GP3 state to QS6 (bit 6)
				if (m_gp3State)
					_data |= (1 << 6);
				else
					_data &= ~(1 << 6);
				return _data;
			});
		}
	}

	MqMc::~MqMc() = default;

	uint32_t MqMc::exec()
	{
		// No runtime patches — run the firmware unmodified.

		// Note: the boot ROM's delay counters ($0000/$0002 and $1880) are
		// incremented by the QSPI interrupt handler. With fast QSPI transfer
		// emulation (m_spiDelay=1), the ISR fires frequently enough to
		// service all timing loops without manual counter hacks.


		const uint32_t deltaCycles = Mc68k::exec();

		// Mc68k::exec() already advances the GPT/SIM/QSM peripherals once per CPU
		// step. Do NOT exec them again here: doing so ran them at 2x the CPU rate,
		// throwing off the GPT/PIT timers and the QSM/SCI (MIDI) + QSPI timing.
		// Q master VOLUME ($1163) is delivered by the emulated front-panel PIC:
		// qpic.cpp reports it as word[3] ($FF = max) of the $A8 frame, which the
		// firmware parses ($809BE) into $1163 -> level curve $97468 -> DSP A's
		// master output level Y:$50 (gates ALL output, dry and FX).

		m_hdi08a.exec(deltaCycles);
		if (m_useMultipleDsps)
		{
			m_hdi08b.exec(deltaCycles);
			m_hdi08c.exec(deltaCycles);
			if (m_expansionDsps)
			{
				m_hdi08d.exec(deltaCycles);
				m_hdi08e.exec(deltaCycles);
			}
		}

		m_buttons.processButtons(getPortGP(), getPortE());

		return deltaCycles;
	}

	void MqMc::notifyDSPBooted()
	{
		if(!m_dspResetCompleted)
			MCLOG("DSP has booted");
		m_dspResetCompleted = true;
	}

	uint16_t MqMc::readImm16(uint32_t addr)
	{
		if(addr < g_memorySize)
		{
			return mc68k::memoryOps::readU16(m_memory, addr);
		}

		if(addr >= g_romAddress && addr < g_romAddress + ROM::size())
		{
			return mc68k::memoryOps::readU16(m_romRuntimeData, addr - g_romAddress);
		}
		return 0;
	}

	uint16_t MqMc::read16(uint32_t addr)
	{
		if(addr < g_memorySize)
		{
			return mc68k::memoryOps::readU16(m_memory, addr);
		}

		if(addr >= g_romAddress && addr < g_romAddress + ROM::size())
		{
			const auto r = mc68k::memoryOps::readU16(m_romRuntimeData, addr - g_romAddress);
//			LOG("read16 from ROM addr=" << HEXN(addr, 8) << " val=" << HEXN(r, 4));
			return r;
		}

		const auto pa = static_cast<mc68k::PeriphAddress>(addr & mc68k::g_peripheralMask);

		if (m_hdi08a.isInRange(pa))
			return m_hdi08a.read16(pa);

		if (m_useMultipleDsps)
		{
			if (m_hdi08b.isInRange(pa))
				return m_hdi08b.read16(pa);
			if (m_hdi08c.isInRange(pa))
				return m_hdi08c.read16(pa);
			if (m_expansionDsps)
			{
				if (m_hdi08d.isInRange(pa))
					return m_hdi08d.read16(pa);
				if (m_hdi08e.isInRange(pa))
					return m_hdi08e.read16(pa);
			}
		}

		return Mc68k::read16(addr);
	}

	uint8_t MqMc::read8(uint32_t addr)
	{
		if(addr < g_memorySize)
			return m_memory[addr];

		if(addr >= g_romAddress && addr < g_romAddress + ROM::size())
			return m_romRuntimeData[addr - g_romAddress];

		const auto pa = static_cast<mc68k::PeriphAddress>(addr & mc68k::g_peripheralMask);
		if (m_hdi08a.isInRange(pa))
			return m_hdi08a.read8(pa);
		if (m_useMultipleDsps)
		{
			if (m_hdi08b.isInRange(pa))
				return m_hdi08b.read8(pa);
			if (m_hdi08c.isInRange(pa))
				return m_hdi08c.read8(pa);
			if (m_expansionDsps)
			{
				if (m_hdi08d.isInRange(pa))
					return m_hdi08d.read8(pa);
				if (m_hdi08e.isInRange(pa))
					return m_hdi08e.read8(pa);
			}
		}

		return Mc68k::read8(addr);
	}

	void MqMc::write16(uint32_t addr, uint16_t val)
	{
#ifdef _DEBUG
		// Dump memory if DSP test reaches error state
		if(addr == 0x384A8)
		{
			if(val > 0 && val <= 0xff)
				dumpMemory((std::string("DSPTest_Error_") + std::to_string(val)).c_str());
		}
#endif

		if(addr < g_memorySize)
		{
				mc68k::memoryOps::writeU16(m_memory, addr, val);
			return;
		}

		if(addr >= g_romAddress && addr < g_romAddress + ROM::size())
		{
			MCLOG("write16 TO ROM addr=" << MCHEXN(addr, 8) << ", value=" << MCHEXN(val,4) << ", pc=" << MCHEXN(getPC(), 8));
			m_flash->write(addr - g_romAddress, val);
			return;
		}

		const auto pa = static_cast<mc68k::PeriphAddress>(addr & mc68k::g_peripheralMask);

		if (m_hdi08a.isInRange(pa))	{ m_hdi08a.write16(pa, val); return; }
		if (m_useMultipleDsps)
		{
			if (m_hdi08b.isInRange(pa))    { m_hdi08b.write16(pa, val); return; }
			if (m_hdi08c.isInRange(pa))    { m_hdi08c.write16(pa, val); return; }
			if (m_expansionDsps)
			{
				if (m_hdi08d.isInRange(pa)) { m_hdi08d.write16(pa, val); return; }
				if (m_hdi08e.isInRange(pa)) { m_hdi08e.write16(pa, val); return; }
			}
		}

		Mc68k::write16(addr, val);
	}

	void MqMc::write8(uint32_t addr, uint8_t val)
	{
#ifdef _DEBUG
		// Dump memory if DSP test reaches error state
		if(addr == 0x384A8)
		{
			if(val > 0)
				dumpMemory((std::string("DSPTest_Error_") + std::to_string(val)).c_str());
		}
#endif

		if(addr < g_memorySize)
		{
			m_memory[addr] = val;
			return;
		}

		if(addr >= g_romAddress && addr < g_romAddress + ROM::size())
		{
			MCLOG("write8 TO ROM addr=" << MCHEXN(addr, 8) << ", value=" << MCHEXN(val,2) << " char=" << logChar(val) << ", pc=" << MCHEXN(getPC(), 8));
			m_flash->write(addr - g_romAddress, val);
			return;
		}

//		LOG("write8 addr=" << HEXN(addr, 8) << ", value=" << HEXN(val,2) << " char=" << logChar(val) << ", pc=" << HEXN(getPC(), 8));

		const auto pa = static_cast<mc68k::PeriphAddress>(addr & mc68k::g_peripheralMask);
		if (m_hdi08a.isInRange(pa))	{ m_hdi08a.write8(pa, val); return; }
		if (m_useMultipleDsps)
		{
			if (m_hdi08b.isInRange(pa))	{ m_hdi08b.write8(pa, val); return; }
			if (m_hdi08c.isInRange(pa))	{ m_hdi08c.write8(pa, val); return; }
			if (m_expansionDsps)
			{
				if (m_hdi08d.isInRange(pa))	{ m_hdi08d.write8(pa, val); return; }
				if (m_hdi08e.isInRange(pa))	{ m_hdi08e.write8(pa, val); return; }
			}
		}

		Mc68k::write8(addr, val);
	}

	void MqMc::dumpMemory(const char* _filename) const
	{
		FILE* hFile = fopen((std::string(_filename) + ".bin").c_str(), "wb");
		if(!hFile)
			return;
		fwrite(m_memory.data(), 1, m_memory.size(), hFile);
		fclose(hFile);
	}

	void MqMc::dumpROM(const char* _filename) const
	{
		FILE* hFile = fopen((std::string(_filename) + ".bin").c_str(), "wb");
		if(!hFile)
			return;
		fwrite(m_romRuntimeData.data(), 1, ROM::size(), hFile);
		fclose(hFile);
	}

	void MqMc::dumpAssembly(const uint32_t _first, const uint32_t _count)
	{
		std::stringstream ss;
		ss << "mq_68k_" << _first << '-' << (_first + _count) << ".asm";

		std::ofstream f(ss.str(), std::ios::out);

		for(uint32_t i=_first; i<_first + _count;)
		{
			char disasm[64];
			const auto opSize = disassemble(i, disasm);
			f << MCHEXN(i,5) << ": " << disasm << std::endl;
			if(!opSize)
				++i;
			else
				i += opSize;
		}
		f.close();
	}

	void MqMc::onReset()
	{
	}

	uint32_t MqMc::onIllegalInstruction(uint32_t opcode)
	{
		// BGND ($4AFA) is handled as a proper instruction in Musashi
		// (m68k_op_bgnd), so it no longer reaches onIllegalInstruction.

		static uint32_t illegalCount = 0;
		if (++illegalCount <= 10)
			MCLOG("ILLEGAL INSTRUCTION at PC=" << MCHEXN(getPC(), 6) << " opcode=" << MCHEXN(opcode, 8) << " #" << std::dec << illegalCount);

		if (m_model == DeviceModel::Q)
		{
			return 0;
		}

#ifdef _DEBUG
		std::stringstream ss;
		ss << "illegalInstruction_" << MCHEXN(getPC(), 8) << "_op" << MCHEXN(opcode,8);
		dumpMemory(ss.str().c_str());
#endif

		return Mc68k::onIllegalInstruction(opcode);
	}

	void MqMc::onPortEWritten()
	{
		processLCDandLEDs();
	}

	void MqMc::onPortFWritten()
	{
		processLCDandLEDs();
	}

	void MqMc::onPortGPWritten()
	{
		processLCDandLEDs();

		// Q hardware: GP3 is connected to QS6 on 56362 boards.
		if (m_model == DeviceModel::Q)
			m_gp3State = (getPortGP().read() >> 3) & 1;
	}

	void MqMc::onPortQSWritten()
	{
		const bool resetIsOutput = getPortQS().getDirection() & (1<<3);
		if(resetIsOutput)
		{
			if(!(getPortQS().read() & (1<<3)))
			{
				if(!m_dspResetRequest)
				{
#ifdef _DEBUG
					MCLOG("Request DSP RESET");
#endif
					m_dspResetRequest = true;
					m_dspResetCompleted = false;
				}
			}
		}
		else
		{
			if(m_dspResetCompleted)
			{
				m_dspResetRequest = false;
				getPortQS().writeRX(1<<3);
			}
		}
#if SUPPORT_NMI_INTERRUPT
		if(getPortQS().getDirection() & (1<<6))
		{
			m_dspInjectNmiRequest = (getPortQS().read() >> 6) & 1;
			if(m_dspInjectNmiRequest)
				int debug=0;
		}
#endif
	}

	void MqMc::processLCDandLEDs()
	{
		if(m_lcd.exec(getPortGP(), getPortF()))
		{
//			const std::string s(&m_lcd.getDdRam().front());
//			if(s.find("SIG") != std::string::npos)
//				dumpMemory("SIG");
		}
		else
		{
			m_leds.exec(getPortF(), getPortGP(), getPortE());
		}
	}
}
