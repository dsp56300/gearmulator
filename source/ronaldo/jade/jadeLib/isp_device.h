#pragma once

// The H8/570 ISP as wired on the JD-990: the services its microprogram
// provides, modelled from the CPU's point of view.
//
// The ISP is a bus-mastering microengine inside the H8/570 whose program
// store the CPU cannot read, so what is emulated is the observable contract:
// the 32 data registers DR0-DR31 (H'FEC0-H'FEFF, high byte at the even
// address), the ISF interrupts it posts, and the memory traffic of its
// services, all of which reach SRAM, the EP tone generator and the LCD as
// ordinary bus-master accesses.  Every periodic service is a divider of one
// 1 kHz master tick; RAMCR.IBE gates all of the ISP's bus traffic.  The
// services run on the machine's scheduler (one event, at the earliest
// deadline), so the CPU never polls them.

#include <cstdint>
#include <functional>

#include "common/device.hpp"
#include "common/sched.hpp"

namespace h8500
{
	class Bus;
	class IspRegs;
	class Pwm;
}

namespace jadeLib
{
	namespace JadeBus
	{
		constexpr uint32_t kSramBase   = 0x080000;	// page-8 battery SRAM
		constexpr uint32_t kEpBase     = 0x0e0000;	// EP sample player register file
		constexpr uint32_t kLcdData    = 0x0fa000;	// SED1335 data port
		constexpr uint32_t kLcdCommand = 0x0fa002;	// SED1335 command port
	}

	class Jade;

	class ISPDevice final : public emu::Device
	{
	public:
		static constexpr uint32_t kDrBase = 0xfec0;
		static constexpr uint64_t kTickStates = 10000;		// 1 kHz master tick at 10 MHz
		static constexpr uint64_t kLfoStates = 100000;		// 100 Hz LFO phase pass
		static constexpr uint64_t kPanelRowStates = 2000;	// one sense row per 200 us
		static constexpr uint64_t kDr12EdgeStates = 200;	// handshake latencies: guessed
		static constexpr uint64_t kLcdSetupStates = 200;
		static constexpr uint64_t kLcdStatesPerByte = 4;

		explicit ISPDevice(Jade& _mcu);
		~ISPDevice() override;

		void reset();

		// DR file, H'FEC0-H'FEFF (mapped into the register field by Jade).
		uint8_t read8(uint32_t _addr) override;
		void write8(uint32_t _addr, uint8_t _value) override;

		// Events from the rest of the chip / board.
		void onSciRxActivity();				// a byte landed on RXD
		void onCtrl5Write(uint8_t _p6dr);	// P6DR written (bit 0 = CTRL5)
		void onPWMCompare0();				// OCR0 match routed to ICFH6 (Solo Sync)
		void onISFClear(int _number);		// the CPU acknowledged ISFn
		void setBusMasterEnabled(bool _ibe);

		// Front panel.
		void panelSetBit(int _row, int _col, bool _press);
		void encoderDelta(int8_t _delta);
		bool encoderDeltaPending() const;

		// The EP's host port is shared with the CPU; Jade saves and restores it
		// around an ISP burst so the ISP's writes cannot redirect a CPU write
		// sequence (the firmware's ICFL0 exclusion is not modelled).
		void setEpBurstHooks(std::function<void()> _begin, std::function<void()> _end)
		{
			m_epBegin = std::move(_begin);
			m_epEnd = std::move(_end);
		}

		uint16_t dr(unsigned _n) const { return m_dr[_n & 31]; }

	private:
		static void onEvent(void* _self, uint64_t _when, uint64_t _now);
		void service(uint64_t _now);
		uint64_t nextDeadline(uint64_t _now) const;
		void reschedule();
		void kick();	// run the services now and recompute the deadline

		uint64_t now() const;
		uint8_t sramRead(uint16_t _off);
		void sramWrite(uint16_t _off, uint8_t _value);
		uint16_t sramWord(uint16_t _off) { return uint16_t((sramRead(_off) << 8) | sramRead(uint16_t(_off + 1))); }
		void epWrite(uint32_t _off, uint8_t _value);
		void raiseIsf(unsigned _n);
		bool isfPending(unsigned _n) const;

		void masterTick();
		void lfoPass();
		void panelInitRam();
		void panelScanOne(int _row);
		void panelScan(uint64_t _now);
		void lcdDmaStart(uint64_t _now);
		void lcdDmaComplete();
		void dr12Reset();
		void dr12Update(uint64_t _now);
		void dr12ObserveHighRead(uint64_t _now);

		Jade& m_mcu;
		std::function<void()> m_epBegin, m_epEnd;

		uint16_t m_dr[32] = {};
		bool m_ibe = true;

		uint64_t m_masterTick = 0;	// state of the last master tick
		uint32_t m_masterPhase = 0;
		uint64_t m_lfoTick = 0;
		uint64_t m_panelNext = 0;
		int m_panelRow = 0;
		uint8_t m_panelState[8] = {};

		struct { bool active = false; uint64_t completeAt = 0; } m_lcd;
		struct
		{
			bool resumeArmed = false, pulseActive = false, highObserved = false, ctrl5High = false;
			uint64_t highAt = 0, lowAt = 0;
		} m_dr12;

		emu::Scheduler::EventId m_event = 0;
	};
}
