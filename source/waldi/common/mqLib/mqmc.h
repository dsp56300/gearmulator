#pragma once

#include <memory>

#include "buttons.h"
#include "lcd.h"
#include "leds.h"
#include "mqtypes.h"

#include "hardwareLib/am29f.h"

#include "mc68k/mc68k.h"
#include "mc68k/hdi08periph.h"

#define SUPPORT_NMI_INTERRUPT 0

namespace mqLib
{
	class ROM;

	// HDI08 peripheral with wide address decoding.
	// The Q accesses HDI08 registers at various offsets within the chip select block.
	// We use modulo 8 to map any address in the block to the 8 HDI08 registers.
	// This is also transparent for the microQ which only accesses offsets 0-7.
	template<uint32_t Base, uint32_t Size>
	class Hdi08PeriphWide : public mc68k::PeripheralBase<Base, Size>
	{
	public:
		uint8_t read8(const mc68k::PeriphAddress _addr) override	{ return m_hdi08.read8(toLocal(_addr)); }
		uint16_t read16(const mc68k::PeriphAddress _addr) override	{ return m_hdi08.read16(toLocal(_addr)); }
		void write8(const mc68k::PeriphAddress _addr, const uint8_t _val) override	{ m_hdi08.write8(toLocal(_addr), _val); }
		void write16(const mc68k::PeriphAddress _addr, const uint16_t _val) override	{ m_hdi08.write16(toLocal(_addr), _val); }

		mc68k::Hdi08& getHdi08() { return m_hdi08; }
		void exec(const uint32_t _deltaCycles) override	{ m_hdi08.exec(_deltaCycles); }

	private:
		static mc68k::PeriphAddress toLocal(mc68k::PeriphAddress _addr)
		{
			return static_cast<mc68k::PeriphAddress>((static_cast<uint32_t>(_addr) - Base) & 0x7);
		}
		mc68k::Hdi08 m_hdi08;
	};

	// HDI08 peripherals for both microQ and Q.
	// Both use absolute long addressing: $FD000 (DSP A), $FB000 (DSP B), $FC000 (DSP C).
	// Note: addresses $FFBxx/$FFCxx/$FFDxx via absolute short are QSM internal registers,
	// NOT HDI08. The Q's chip select blocks at $FFB000/$FFC000/$FFD000 are decoded
	// externally but the overlapping $FFxxx range is internal QSM on the MC68331.
	using MqHdi08A = mc68k::Hdi08Periph<0xfd000>;
	using MqHdi08B = mc68k::Hdi08Periph<0xfb000>;
	using MqHdi08C = mc68k::Hdi08Periph<0xfc000>;
	// The voice expansion board adds two more voice DSPs, on the chip selects the Q leaves unused. They must not
	// answer on a Q without it: its firmware decides between 16 and 32 voices by probing exactly these two ports.
	using MqHdi08D = mc68k::Hdi08Periph<0xf9000>;
	using MqHdi08E = mc68k::Hdi08Periph<0xfa000>;


	class MqMc final : public mc68k::Mc68k
	{
	public:
		explicit MqMc(const ROM& _rom, DeviceModel _model = DeviceModel::mQ, bool _expansionDsps = false);
		~MqMc() override;

		uint32_t exec() override;

		Buttons& getButtons() { return m_buttons; }
		Leds& getLeds() { return m_leds; }
		LCD& getLcd() { return m_lcd; }
		const std::vector<uint8_t>& getMemory() const { return m_memory; }

		// direct access to the runtime flash image (patch region experiments, EMU-83)
		std::vector<uint8_t>& getRomRuntimeData() { return m_romRuntimeData; }

		MqHdi08A& getHdi08A() { return m_hdi08a; }
		MqHdi08B& getHdi08B() { return m_hdi08b; }
		MqHdi08C& getHdi08C() { return m_hdi08c; }

		mc68k::Hdi08& getHdi08(uint32_t _index)
		{
			switch (_index)
			{
			case 0: return m_hdi08a.getHdi08();
			case 1: return m_hdi08b.getHdi08();
			case 2: return m_hdi08c.getHdi08();
			case 3: return m_hdi08d.getHdi08();
			default: return m_hdi08e.getHdi08();
			}
		}

		bool requestDSPReset() const { return m_dspResetRequest; }
		bool requestStartDspThreads()
		{
			if (!m_startDspThreads)
				return false;
			m_startDspThreads = false;
			return true;
		}
		void notifyDSPBooted();

#if SUPPORT_NMI_INTERRUPT
		uint8_t requestDSPinjectNMI() const { return m_dspInjectNmiRequest; }
#endif

		void dumpMemory(const char* _filename) const;
		void dumpROM(const char* _filename) const;
		void dumpAssembly(uint32_t _first, uint32_t _count);

		uint16_t readImm16(uint32_t _addr) override;
		uint16_t read16(uint32_t addr) override;
		uint8_t read8(uint32_t addr) override;
		void write16(uint32_t addr, uint16_t val) override;
		void write8(uint32_t addr, uint8_t val) override;

	private:
		void onReset() override;
		uint32_t onIllegalInstruction(uint32_t opcode) override;

		void onPortEWritten();
		void onPortFWritten();
		void onPortGPWritten();
		void onPortQSWritten();

		void processLCDandLEDs();

		const ROM& m_rom;
		const DeviceModel m_model;
		const bool m_useMultipleDsps;
		const bool m_expansionDsps;	// the Q's voice DSPs D and E answer on their host ports
		uint8_t m_gp3State = 0;	// GP3→QS6 wire state for DSP56362 detection
		std::vector<uint8_t> m_romRuntimeData;
		std::unique_ptr<hwLib::Am29f> m_flash;	// Its a MX 29F400TTC-70 which is a 4MBit (512kx8) AM29 compatible flash with top boot block
		LCD m_lcd;
		Buttons m_buttons;
		Leds m_leds;

		MqHdi08A m_hdi08a;
		MqHdi08B m_hdi08b;
		MqHdi08C m_hdi08c;
		MqHdi08D m_hdi08d;
		MqHdi08E m_hdi08e;

		std::vector<uint8_t> m_memory;
		bool m_dspResetRequest = false;
		bool m_dspResetCompleted = false;
		bool m_startDspThreads = false;

#if SUPPORT_NMI_INTERRUPT
		uint8_t m_dspInjectNmiRequest = 0;
#endif
	};
}
