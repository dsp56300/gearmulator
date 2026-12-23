#pragma once

#include <array>
#include <unordered_set>
#include <vector>

#include "novaflash.h"
#include "novafrontpanel.h"
#include "novamidi.h"
#include "novapal.h"

#include "cpu/h8300h/adc.hpp"
#include "cpu/h8300h/machine.hpp"

namespace nova
{
	class Hardware;
	class Hdi08;

	// The host interfaces of the DSPs: register r of the DSP in slot n is at g_dsp0Addr + (r << g_addrShift) +
	// n * g_dspOffset. A slot without a DSP (e.g. the optional voice DSPs a 12-voice Nova II lacks - see
	// DeviceProps<Nova2>) reads 0. The firmware boots each DSP with a timeout, so an unpopulated OPTIONAL slot simply
	// times out and is dropped. Quiet: these accesses are expected on a reduced config, not bugs.
	class DspBus final : public emu::Device
	{
	public:
		static constexpr uint32_t Size = 0x100000;

		void setHdi08(uint32_t _slot, Hdi08* _hdi08);
		void clear() { m_slots.fill(nullptr); }

		uint8_t read8(uint32_t _addr) override;
		void write8(uint32_t _addr, uint8_t _val) override;

	private:
		Hdi08* find(uint32_t _addr) const;

		std::array<Hdi08*, 16> m_slots{};
	};

	// The port registers the front panel does not model. Each reads what the firmware last wrote to it, 0 until then,
	// as the old H8 core held them in plain memory: an output's data register reads back its latch, and the inputs
	// nothing is wired to keep reading what the firmware has run with all along
	class PortLatches final : public emu::Device
	{
	public:
		static constexpr uint32_t Base = 0xffffc0;
		static constexpr uint32_t Size = 0x20;

		uint8_t read8(const uint32_t _addr) override { return m_latches[(_addr - Base) & (Size - 1)]; }
		void write8(const uint32_t _addr, const uint8_t _val) override { m_latches[(_addr - Base) & (Size - 1)] = _val; }

	private:
		std::array<uint8_t, Size> m_latches{};
	};

	// Everything nothing is mapped at. Reports each address once
	class CatchAll final : public emu::Device
	{
	public:
		uint8_t read8(uint32_t _addr) override;
		void write8(uint32_t _addr, uint8_t _val) override;

	private:
		void report(const char* _access, uint32_t _addr);

		std::unordered_set<uint32_t> m_reported;
	};

	class Mc
	{
	public:
		Mc(Hardware& _hardware);

		void exec();

		uint64_t getCycles() const { return m_machine.now(); }

		auto& getMidi() { return m_midi; }
		auto& getFrontPanel() { return m_frontPanel; }
		auto& getFlash() { return m_flash; }
		auto& getDspBus() { return m_dspBus; }

	private:
		void syncToDSPs();

		Hardware& m_hardware;
		h8300h::Machine m_machine;
		FrontPanel m_frontPanel;
		PortLatches m_portLatches;
		h8300h::Adc m_adc;
		Flash m_flash;
		Pal m_pal;
		Midi m_midi;
		DspBus m_dspBus;
		CatchAll m_catchAll;
		int64_t m_remainingCycles = 0x100000;
		int64_t m_lastTotalFrameCount = 0;

		// the panel LEDs as the editor gets them, under the rack's key codes
		std::vector<bool> m_leds;
	};
}
