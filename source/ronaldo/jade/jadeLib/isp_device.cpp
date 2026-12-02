#include "isp_device.h"

#include <algorithm>
#include <cstring>

#include "jade.h"

namespace jadeLib
{
	namespace
	{
		constexpr uint16_t kSramScanBank = 0xff90, kSramPrevBank = 0xff98;
		constexpr uint16_t kSramScanSuspend = 0xf9f3;	// bit 0: firmware has suspended the scanner
		constexpr uint16_t kSramFxmColor = 0xfb78;		// one word per voice
		constexpr uint16_t kSramSoloSync = 0xfba8;		// 6-byte descriptors
		constexpr unsigned kVoices = 24;
	}

	ISPDevice::ISPDevice(Jade& _mcu) : m_mcu(_mcu) {}

	ISPDevice::~ISPDevice()
	{
		if (m_event)
			m_mcu.machine().sched().cancel(m_event);
	}

	uint64_t ISPDevice::now() const { return m_mcu.machine().now(); }
	uint8_t ISPDevice::sramRead(const uint16_t _off) { return m_mcu.read8(JadeBus::kSramBase | _off); }
	void ISPDevice::sramWrite(const uint16_t _off, const uint8_t _value) { m_mcu.write8(JadeBus::kSramBase | _off, _value); }
	void ISPDevice::epWrite(const uint32_t _off, const uint8_t _value) { m_mcu.write8(JadeBus::kEpBase | _off, _value); }
	void ISPDevice::raiseIsf(const unsigned _n) { m_mcu.machine().isp_regs().raise_isf(_n); }
	bool ISPDevice::isfPending(const unsigned _n) const { return m_mcu.machine().isp_regs().isf_pending(_n); }

	void ISPDevice::reset()
	{
		std::memset(m_dr, 0, sizeof m_dr);
		m_ibe = true;
		const uint64_t t = now();
		m_masterTick = t;
		m_lfoTick = t;
		m_masterPhase = 0;
		m_dr[4] = 0x00c0;
		m_dr[6] = 0x3500;
		panelInitRam();
		m_lcd = {};
		reschedule();
	}

	// ---- scheduling ------------------------------------------------------------

	uint64_t ISPDevice::nextDeadline(const uint64_t _now) const
	{
		uint64_t next = m_masterTick + kTickStates;
		if (m_ibe)
		{
			next = std::min(next, m_lfoTick + kLfoStates);
			next = std::min(next, m_panelNext);
			if (m_lcd.active)
				next = std::min(next, m_lcd.completeAt);
		}
		if (m_dr12.pulseActive)
		{
			if (_now < m_dr12.highAt)
				next = std::min(next, m_dr12.highAt);
			else if (m_dr12.highObserved)
				next = std::min(next, m_dr12.lowAt);
		}
		return next;
	}

	void ISPDevice::reschedule()
	{
		auto& sched = m_mcu.machine().sched();
		if (m_event)
			sched.cancel(m_event);
		const uint64_t t = now();
		m_event = sched.schedule(std::max(nextDeadline(t), t), &ISPDevice::onEvent, this);
	}

	void ISPDevice::onEvent(void* _self, uint64_t /*_when*/, const uint64_t _now)
	{
		auto* isp = static_cast<ISPDevice*>(_self);
		isp->m_event = 0;
		isp->service(_now);
		isp->reschedule();
	}

	void ISPDevice::kick()
	{
		service(now());
		reschedule();
	}

	void ISPDevice::service(const uint64_t _now)
	{
		dr12Update(_now);
		lfoPass();
		panelScan(_now);
		if (m_ibe && m_lcd.active && _now >= m_lcd.completeAt)
			lcdDmaComplete();
		if (_now < m_masterTick)
			m_masterTick = _now;
		while (_now - m_masterTick >= kTickStates)
		{
			m_masterTick += kTickStates;
			masterTick();
		}
	}

	// ---- master tick: prescaler, watchdog, FXM, periodic ISFs -----------------------

	void ISPDevice::masterTick()
	{
		const uint32_t t = m_masterPhase++;

		// DR0: L = limit, H = up-counter; ISF4 on the wrap.  Free-runs.
		const uint8_t limit0 = uint8_t(m_dr[0]);
		bool isf4 = false;
		if (uint8_t(m_dr[0] >> 8) >= limit0)
		{
			m_dr[0] = limit0;
			isf4 = true;
		}
		else
		{
			m_dr[0] = uint16_t(m_dr[0] + 0x0100);
		}

		// DR4: MIDI silence watchdog, armed while DR6H.4 is clear; ISF8 at 200 ms.
		bool isf8 = false;
		if (!(m_dr[6] & 0x1000))
		{
			const uint8_t count = uint8_t(m_dr[4] >> 8);
			if (count < 0xc8)
			{
				m_dr[4] = uint16_t(m_dr[4] + 0x0100);
				isf8 = (count + 1 == 0xc8);
			}
		}

		if (m_ibe)
		{
			m_dr[2] = 0xfba7;	// FXM scan pointer rests at the end of the colour table
			// FXM DDS: per armed voice, count down and toggle the selected pitch bound.
			for (unsigned voice = 0; voice < kVoices; ++voice)
			{
				const uint16_t addr = uint16_t(kSramFxmColor + voice * 2);
				const uint16_t word = sramWord(addr);
				const uint8_t step = uint8_t(word >> 8);
				if (!step)
					continue;
				uint8_t sel = uint8_t((word >> 7) & 1);
				uint8_t count = uint8_t(word & 0x7f);
				if (count == 0)
				{
					count = uint8_t((step - 1) & 0x7f);
					sel ^= 1;
					const uint16_t bound = sel ? sramWord(uint16_t(0xffa0 + voice * 2)) : sramWord(uint16_t(0xffd0 + voice * 2));
					if (m_epBegin) m_epBegin();
					epWrite(0x7d, uint8_t(voice));
					epWrite(0x2e, uint8_t(bound >> 8));
					epWrite(0x2f, uint8_t(bound));
					if (m_epEnd) m_epEnd();
				}
				else
				{
					--count;
				}
				sramWrite(uint16_t(addr + 1), uint8_t((sel << 7) | count));
			}
		}

		raiseIsf(9);
		raiseIsf(5);
		if (isf4) raiseIsf(4);
		if (isf8) raiseIsf(8);
		if (t % 2 == 0) raiseIsf(6);
		if (t % 5 == 2) raiseIsf(7);
		if (t % 10 == 1 && m_ibe) raiseIsf(1);
	}

	void ISPDevice::onSciRxActivity()
	{
		// RXD activity resets the silence count while the watchdog is armed.
		if (!(m_dr[6] & 0x1000) && uint8_t(m_dr[4] >> 8) < 0xc8)
			m_dr[4] &= 0x00ff;
	}

	// ---- LFO phase accumulation ----------------------------------------------------

	void ISPDevice::lfoPass()
	{
		if (!m_ibe)
			return;
		const uint64_t t = now();
		if (t < m_lfoTick)
			m_lfoTick = t;
		while (t - m_lfoTick >= kLfoStates)
		{
			m_lfoTick += kLfoStates;
			for (unsigned voice = 0; voice < kVoices; ++voice)
			{
				for (unsigned lfo = 0; lfo < 2; ++lfo)
				{
					const uint16_t phaseAddr = uint16_t((lfo ? 0xfbf0 : 0xfbc0) + voice * 2);
					const uint16_t rateAddr = uint16_t((lfo ? 0xfdd0 : 0xfda0) + voice * 2);
					const uint16_t phase = sramWord(phaseAddr);
					const uint16_t rate = uint16_t(sramWord(rateAddr) & 0x7fff);
					const uint32_t next = uint32_t(phase & 0x7fff) + rate;
					const uint16_t wrap = uint16_t((phase & 0x8000) | (next >= 0x8000 ? 0x8000 : 0));	// sticky
					const uint16_t value = uint16_t(wrap | (next & 0x7fff));
					sramWrite(phaseAddr, uint8_t(value >> 8));
					sramWrite(uint16_t(phaseAddr + 1), uint8_t(value));
				}
			}
		}
	}

	// ---- front panel ---------------------------------------------------------------

	void ISPDevice::panelInitRam()
	{
		std::memset(m_panelState, 0, sizeof m_panelState);
		m_panelNext = now();
		m_panelRow = 0;
		dr12Reset();
		for (int i = 0; i < 8; ++i)
		{
			sramWrite(uint16_t(kSramScanBank + i), m_panelState[i]);
			sramWrite(uint16_t(kSramPrevBank + i), m_panelState[i]);
			// Task 4's own current/previous copies, so its first edge compare is not against 0.
			sramWrite(uint16_t(0x7e60 + i), m_panelState[i]);
			sramWrite(uint16_t(0x7e68 + i), m_panelState[i]);
		}
	}

	void ISPDevice::panelScanOne(const int _row)
	{
		const uint8_t current = m_panelState[_row];
		const uint8_t previous = sramRead(uint16_t(kSramPrevBank + _row));
		sramWrite(uint16_t(kSramScanBank + _row), current);
		if (current != previous)
		{
			if (isfPending(3))
				return;	// the previous edge has not been taken yet
			m_dr[5] = uint16_t((m_dr[5] & 0x00ff) | (_row << 8));
			raiseIsf(3);
		}
		else if (!isfPending(3))
		{
			// Repairs firmware-cleared scan SRAM once the edge has been acknowledged.
			sramWrite(uint16_t(kSramPrevBank + _row), current);
		}
	}

	void ISPDevice::onISFClear(const int _number)
	{
		if (_number != 3 || !m_ibe)
			return;
		// The acknowledged row's sample becomes the previous-scan bank.
		const int row = (m_dr[5] >> 8) & 0xff;
		if (row < 5)
			sramWrite(uint16_t(kSramPrevBank + row), sramRead(uint16_t(kSramScanBank + row)));
	}

	void ISPDevice::panelScan(const uint64_t _now)
	{
		if (!m_ibe || _now < m_panelNext)
			return;
		m_panelNext += kPanelRowStates;
		if (m_panelNext <= _now)
			m_panelNext = _now + kPanelRowStates;
		if (sramRead(kSramScanSuspend) & 0x01)
			return;	// scanner suspended by the firmware
		panelScanOne(m_panelRow);
		m_panelRow = (m_panelRow + 1) % 5;
	}

	void ISPDevice::panelSetBit(const int _row, const int _col, const bool _press)
	{
		if (_row < 0 || _row >= 8 || _col < 0 || _col >= 8)
			return;
		if (_press) m_panelState[_row] |= uint8_t(1u << _col);
		else        m_panelState[_row] &= uint8_t(~(1u << _col));
		if (m_ibe && _row < 5)
			panelScanOne(_row);
	}

	void ISPDevice::encoderDelta(const int8_t _delta)
	{
		m_dr[31] = uint16_t((m_dr[31] & 0x00ff) | (uint8_t(_delta) << 8));
		raiseIsf(10);
	}

	bool ISPDevice::encoderDeltaPending() const { return isfPending(10); }

	// ---- LCD block transfer --------------------------------------------------------

	void ISPDevice::lcdDmaStart(const uint64_t _now)
	{
		m_lcd.active = true;
		m_lcd.completeAt = _now + kLcdSetupStates + uint64_t(m_dr[10]) * kLcdStatesPerByte;
		m_dr[18] |= 0x0100;	// DR18H.0 busy
	}

	void ISPDevice::lcdDmaComplete()
	{
		const uint16_t source = m_dr[7];
		const uint16_t count = m_dr[10];
		m_mcu.write8(JadeBus::kLcdCommand, 0x42);	// MWRITE
		for (uint32_t i = 0; i < count; ++i)
			m_mcu.write8(JadeBus::kLcdData, sramRead(uint16_t((source + i) & 0xffff)));
		m_lcd.active = false;
		m_dr[18] &= uint16_t(~0x0100);
		raiseIsf(0);
	}

	// ---- DR12 handshake --------------------------------------------------------------

	void ISPDevice::dr12Reset()
	{
		m_dr12 = {};
		m_dr[12] &= 0x00ff;
	}

	void ISPDevice::onCtrl5Write(const uint8_t _p6dr)
	{
		const bool high = (_p6dr & 1) != 0;
		if (high && (sramRead(kSramScanSuspend) & 1))
			m_dr12.resumeArmed = true;
		if (m_dr12.ctrl5High && !high && m_dr12.resumeArmed && !(sramRead(kSramScanSuspend) & 1))
		{
			m_dr12.pulseActive = true;
			m_dr12.highObserved = false;
			m_dr12.resumeArmed = false;
			m_dr12.highAt = now() + kDr12EdgeStates;
			m_dr12.lowAt = 0;
			m_dr[12] &= 0x00ff;
		}
		m_dr12.ctrl5High = high;
		kick();
	}

	void ISPDevice::dr12Update(const uint64_t _now)
	{
		if (!m_dr12.pulseActive)
			return;
		if (_now < m_dr12.highAt)
			m_dr[12] &= 0x00ff;
		else if (!m_dr12.highObserved || _now < m_dr12.lowAt)
			m_dr[12] = uint16_t((m_dr[12] & 0x00ff) | 0x0100);
		else
		{
			m_dr[12] &= 0x00ff;
			m_dr12.pulseActive = false;
		}
	}

	void ISPDevice::dr12ObserveHighRead(const uint64_t _now)
	{
		if (!m_dr12.pulseActive || m_dr12.highObserved || _now < m_dr12.highAt)
			return;
		m_dr12.highObserved = true;
		m_dr12.lowAt = _now + kDr12EdgeStates;
		m_dr[12] = uint16_t((m_dr[12] & 0x00ff) | 0x0100);
	}

	// ---- Solo Sync -------------------------------------------------------------------

	void ISPDevice::onPWMCompare0()
	{
		const auto& pwm = m_mcu.machine().pwm();
		const uint8_t tcr = pwm.tcr(), tmsr = pwm.tmsr();
		const unsigned count = m_dr[6] & 0xff;
		if (!(tcr & 0x80) || !(tcr & 0x40) || !(tmsr & 0x40) || !count)
			return;

		uint32_t descriptorMask = 0;
		for (unsigned i = 0; i < count && i < 4; ++i)
		{
			const unsigned context = sramWord(uint16_t(kSramSoloSync + i * 6));
			if (context < 32)
				descriptorMask |= 1u << context;
		}
		const uint32_t slaveMask = descriptorMask & (uint32_t(m_dr[24]) | (uint32_t(m_dr[25]) << 16));

		if (m_epBegin) m_epBegin();
		for (unsigned i = 0; i < count && i < 4; ++i)
		{
			const uint16_t record = uint16_t(kSramSoloSync + i * 6);
			const unsigned context = sramWord(record);
			if (context >= 32 || !(slaveMask & (1u << context)))
				continue;
			epWrite(0x7d, uint8_t(context));	// voice select
			for (unsigned b = 0; b < 4; ++b)
				epWrite(0x18 + b, sramRead(uint16_t(record + 2 + b)));	// playback current addr
		}
		if (m_epEnd) m_epEnd();
	}

	void ISPDevice::setBusMasterEnabled(const bool _ibe)
	{
		if (_ibe && !m_ibe)
		{
			const uint64_t t = now();
			m_lfoTick = t;
			m_panelNext = t;
		}
		m_ibe = _ibe;
		kick();
	}

	// ---- DR file ---------------------------------------------------------------------

	uint8_t ISPDevice::read8(const uint32_t _addr)
	{
		const uint32_t off = _addr - kDrBase;
		if (off >= 64)
			return 0xff;
		if (off == 0x18)	// DR12H
		{
			dr12ObserveHighRead(now());
			reschedule();
		}
		const uint16_t v = m_dr[off >> 1];
		return (off & 1) ? uint8_t(v) : uint8_t(v >> 8);
	}

	void ISPDevice::write8(const uint32_t _addr, const uint8_t _value)
	{
		const uint32_t off = _addr - kDrBase;
		if (off >= 64)
			return;
		const bool dr6hBit0Was = (m_dr[6] & 0x0100) != 0;
		uint16_t& r = m_dr[off >> 1];
		r = (off & 1) ? uint16_t((r & 0xff00) | _value) : uint16_t((r & 0x00ff) | (_value << 8));
		if (off == 0x0c && dr6hBit0Was && !(_value & 1))	// DR6H.0 falling edge: LCD kick
			lcdDmaStart(now());
		reschedule();
	}
}
