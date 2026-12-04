#include "mb87126.h"

#include <algorithm>

namespace mb87126_002Lib
{
	MB87126::MB87126() : m_dram(DramWords, 0) {}

	void MB87126::reset()
	{
		m_serial = {};
		m_serialBits = 0;
		m_serialClock = m_inck = m_ercl = true;
		m_dc.fill(0);
		m_dd.fill(0);
		m_multiplier.fill(0);
		m_minMantissa.fill(false);
		std::fill(m_dram.begin(), m_dram.end(), 0);
		m_base = 0;
		m_wetA = m_wetB = 0;
		m_r157 = m_r158 = m_bus159 = 0;
		m_sar = 1;
		m_chorusSend = 0;
	}

	void MB87126::clearMemory()
	{
		std::fill(m_dram.begin(), m_dram.end(), 0);
	}

	bool MB87126::writeSerialPins(const bool _clock, const bool _data)
	{
		bool committed = false;
		if (_clock && !m_serialClock)
		{
			auto& byte = m_serial[m_serialBits / 8];
			byte = uint8_t((byte >> 1) | (_data ? 0x80 : 0));
			if (++m_serialBits == 40)
			{
				m_serialBits = 0;
				// Selector and DC arrive complemented, of DD only the 12-bit mantissa: its two
				// range bits arrive as they are.
				writeParameter(uint8_t(~m_serial[0]), uint16_t(~(m_serial[1] | (uint16_t(m_serial[2]) << 8))),
							   uint16_t((m_serial[3] | ((m_serial[4] & 0x3f) << 8)) ^ 0x0fff));
				committed = true;
			}
		}
		m_serialClock = _clock;
		return committed;
	}

	void MB87126::writeParameter(const uint8_t _selector, const uint16_t _delayOperand, const uint16_t _coefficient)
	{
		if (_selector >= ParameterCount)
			return;
		m_dc[_selector] = _delayOperand;
		m_dd[_selector] = _coefficient & 0x3fff;
		m_multiplier[_selector] = multiplier(m_dd[_selector]);
		m_minMantissa[_selector] = (m_dd[_selector] & 0xfff) == 0x800;
	}

	// The accumulator is 28 bits wide and wraps; a write saturates it symmetrically to +-7FFFFF.
	int64_t MB87126::wrap28(const int64_t _value)
	{
		constexpr int64_t range = int64_t(1) << 28;
		return ((_value + range / 2) & (range - 1)) - range / 2;
	}

	int32_t MB87126::clip24(const int64_t _value)
	{
		constexpr int64_t limit = (int64_t(1) << 23) - 1;
		if (_value > limit)
			return static_cast<int32_t>(limit);
		if (_value < -limit - 1)
			return static_cast<int32_t>(-limit);
		return static_cast<int32_t>(_value);
	}

	// Serial ranges 0..3 divide the mantissa by 128, 512, 2048, 2^21.
	int64_t MB87126::multiplier(const uint16_t _dd)
	{
		const int32_t mantissa = static_cast<int16_t>(static_cast<int16_t>(_dd << 4) >> 4);
		const uint32_t range = 3 - ((_dd >> 12) & 3);
		return int64_t(mantissa) * (range == 0 ? 1 : (int64_t(256) << (2 * range)));
	}

	// -2^23 x -2048 does not fit the 24 x 12 bit multiplier and comes out negative.
	int64_t MB87126::term(const int32_t _operand, const uint16_t _dd)
	{
		const int64_t p = int64_t(_operand) * multiplier(_dd);
		return round21(_operand == -(1 << 23) && (_dd & 0xfff) == 0x800 ? -p : p);
	}

	MB87126::SampleFrame MB87126::processFrame(const Inputs& _inputs)
	{
		// Step k uses slot k - 1: its DD for the multiply, its DC for the DRAM address.
		const auto rd = [&](const uint32_t _slot) { return m_dram[(m_base + m_dc[_slot]) & (DramWords - 1)]; };
		const auto wr = [&](const uint32_t _slot, const int32_t _word)
		{ m_dram[(m_base + m_dc[_slot]) & (DramWords - 1)] = _word; };
		const auto t = [&](const int32_t _x, const uint32_t _slot) { return slotTerm(_x, _slot); };
		const auto start = [&](const int32_t _x, const uint32_t _slot, const int32_t _preload = 0)
		{ return wrap28(t(_x, _slot) + _preload); };
		const auto add = [&](int64_t& _acc, const int32_t _x, const uint32_t _slot)
		{ _acc = wrap28(_acc + t(_x, _slot)); };
		// The word a write stores two steps later: the accumulator saturated, which it keeps.
		const auto store = [](int64_t& _acc)
		{
			_acc = clip24(_acc);
			return static_cast<int32_t>(_acc);
		};

		// Steps 0-5: the wet sums of the last frame end; W4 stores its step-159 chorus return.
		add(m_wetA, m_r157, 0x9f);
		const int32_t r1 = rd(0x00);
		const int32_t r2 = rd(0x01);
		const int32_t w4 = clip24(start(m_bus159, 0x01));
		const int32_t r3 = rd(0x02);
		add(m_wetB, m_r157, 0x02);
		wr(0x03, w4);
		add(m_wetA, m_r158, 0x03);
		const int32_t w6 = store(m_wetA);
		const int32_t r5 = rd(0x04);
		add(m_wetB, m_r158, 0x04);
		const int32_t w7 = store(m_wetB);

		// Steps 6-10: input DC blocker, W10 = 05 x SAR + 06 x W8[n-1] + 07 x W10[n-1].
		wr(0x05, w6);
		int64_t in = start(m_sar, 0x05);
		const int32_t w8 = store(in);
		wr(0x06, w7);
		add(in, r5, 0x06);
		wr(0x07, w8);
		add(in, r2, 0x07);
		const int32_t w10 = store(in);
		const int32_t r9 = rd(0x08);
		int64_t high = start(r3, 0x08);
		wr(0x09, w10);

		// Steps 10-25: input scale and low shelf (W13, W18, W22), low mix (W25), step-15 chorus return (W23).
		int64_t eq = start(r1, 0x09);
		add(eq, w10, 0x0a);
		const int32_t w13 = store(eq);
		const int32_t r12 = rd(0x0b);
		add(eq, r9, 0x0b);
		wr(0x0c, w13);
		add(eq, r9, 0x0c);
		int64_t lowMix = start(w13, 0x0d);
		// Step 15: the return's 16 bits over the low byte the bus still holds from step 13.
		const int32_t bus15 = static_cast<int32_t>(static_cast<uint32_t>(_inputs.chorusReturn[0]) << 8) | (w13 & 0xff);
		add(eq, r12, 0x0e);
		add(eq, r12, 0x0f);
		const int32_t w18 = store(eq);
		const int32_t r17 = rd(0x10);
		add(eq, r12, 0x10);
		wr(0x11, w18);
		add(eq, r12, 0x11);
		const int32_t r19 = rd(0x12);
		add(eq, r17, 0x12);
		const int32_t r20 = rd(0x13);
		add(eq, r17, 0x13);
		const int32_t w22 = store(eq);
		const int32_t r21 = rd(0x14);
		const int32_t w23 = clip24(start(bus15, 0x14));
		wr(0x15, w22);
		add(high, r20, 0x15);
		wr(0x16, w23);
		add(lowMix, w22, 0x16);
		const int32_t w25 = store(lowMix);
		add(high, r21, 0x17);
		wr(0x18, w25);

		// Steps 25-48: high biquad (W28), high mix (W31), middle biquad (W41), EQ output (W48).
		add(high, r19, 0x18);
		const int32_t r26 = rd(0x19);
		add(high, w25, 0x19);
		const int32_t w28 = store(high);
		int64_t highMix = start(w25, 0x1a);
		wr(0x1b, w28);
		int64_t mid = start(r26, 0x1b);
		const int32_t r29 = rd(0x1c);
		add(highMix, w28, 0x1c);
		const int32_t w31 = store(highMix);
		add(mid, r26, 0x1d);
		wr(0x1e, w31);
		add(mid, r29, 0x1e);
		add(mid, w31, 0x1f);
		add(mid, w31, 0x20);
		const int32_t r34 = rd(0x21);
		int64_t midMix = start(w31, 0x21);
		add(mid, r29, 0x22);
		const int32_t r36 = rd(0x23);
		add(mid, r34, 0x23);
		add(mid, r34, 0x24);
		const int32_t r38 = rd(0x25);
		add(mid, r36, 0x25);
		add(mid, r36, 0x26);
		const int32_t w41 = store(mid);

		// Steps 40-55: plate input (W42) and filter (W52), pre-delay (W43, W55), EQ output (W48).
		const int32_t w42 = clip24(start(r38, 0x27));
		wr(0x28, w41);
		const int32_t w43 = clip24(start(r38, 0x28));
		wr(0x29, w42);
		add(midMix, w41, 0x29);
		wr(0x2a, w43);
		int64_t plateHp = start(w42, 0x2a);
		const int32_t r44 = rd(0x2b);
		int64_t pre2 = start(w43, 0x2b);
		const int32_t r45 = rd(0x2c);
		// Step 45 scales the EQ output on its own (saturated); the chorus send takes it from here.
		const int32_t eqOut = clip24(t(clip24(midMix), 0x2c));
		midMix = eqOut;
		add(midMix, r44, 0x2d);
		const int32_t w48 = store(midMix);
		const int32_t r47 = rd(0x2e);
		add(plateHp, r45, 0x2e);
		wr(0x2f, w48);
		const int32_t r49 = rd(0x30);
		const int32_t apIn = clip24(start(w48, 0x30, r44));
		const int32_t r50 = rd(0x31);
		add(plateHp, r47, 0x31);
		const int32_t w52 = store(plateHp);
		const int32_t r51 = rd(0x32);
		add(pre2, r49, 0x32);
		wr(0x33, w52);
		int64_t ap1 = start(apIn, 0x33);
		const int32_t r53 = rd(0x34);
		add(pre2, r50, 0x34);
		const int32_t w55 = store(pre2);
		const int32_t r54 = rd(0x35);
		int64_t refl = start(apIn, 0x35);
		wr(0x36, w55);

		// Steps 55-63: the four plate combs (W60-W63) and their sum P.
		int64_t pSum = start(r53, 0x36, r50);
		const int32_t r56 = rd(0x37);
		add(pSum, r54, 0x37);
		const int32_t r57 = rd(0x38);
		add(pSum, r51, 0x38);
		const int32_t r58 = rd(0x39);
		const int32_t w60 = clip24(start(r56, 0x39, r47));
		const int32_t r59 = rd(0x3a);
		const int32_t w61 = clip24(start(r54, 0x3a, r47));
		wr(0x3b, w60);
		const int32_t w62 = clip24(start(r51, 0x3b, r47));
		wr(0x3c, w61);
		const int32_t w63 = clip24(start(r59, 0x3c, r47));
		wr(0x3d, w62);
		add(pSum, r59, 0x3d);
		wr(0x3e, w63);

		// Steps 65-79: the diffuser's four allpasses (W69, W72, W75, W78), the chorus send.
		const int32_t p = clip24(pSum);
		const int32_t r65 = rd(0x40);
		int64_t lateLvl = start(p, 0x40);
		const int32_t r66 = rd(0x41);
		add(ap1, p, 0x41);
		const int32_t r67 = rd(0x42);
		add(ap1, r65, 0x42);
		const int32_t w69 = store(ap1);
		const int32_t r68 = rd(0x43);
		m_chorusSend = outputWord(t(eqOut, 0x2f) + t(r57, 0x3e) + t(r58, 0x3f) + t(r66, 0x43));
		wr(0x44, w69);
		const int32_t w72 = clip24(wrap28(start(r67, 0x44, r65) + t(w69, 0x45)));
		const int32_t r71 = rd(0x46);
		wr(0x47, w72);
		const int32_t r73 = rd(0x48);
		const int32_t w75 = clip24(wrap28(start(r68, 0x47, r67) + t(w72, 0x48)));
		wr(0x4a, w75);
		const int32_t r76 = rd(0x4b);
		const int32_t w78 = clip24(wrap28(start(r73, 0x4a, r68) + t(w75, 0x4b)));
		const int32_t r77 = rd(0x4c);
		const int32_t dacA = outputWord(t(clip24(t(r58, 0x46) + t(r71, 0x49)), 0x4c));
		wr(0x4d, w78);

		// Steps 79-87: late reverb input (W84), reflection buffer (W85), the wet sums start.
		const int32_t r79 = rd(0x4e);
		const int32_t lateIn = clip24(start(w78, 0x4e, r73));
		const int32_t r80 = rd(0x4f);
		m_wetB = start(r77, 0x4f);
		const int32_t r81 = rd(0x50);
		add(m_wetB, r79, 0x50);
		const int32_t r82 = rd(0x51);
		add(lateLvl, lateIn, 0x51);
		const int32_t w84 = store(lateLvl);
		const int32_t r83 = rd(0x52);
		add(refl, lateIn, 0x52);
		const int32_t w85 = store(refl);
		wr(0x53, w84);
		wr(0x54, w85);
		m_wetA = start(r80, 0x54);
		const int32_t r86 = rd(0x55);
		add(m_wetA, r81, 0x55);
		const int32_t r87 = rd(0x56);
		const int32_t dacB = outputWord(t(clip24(t(r76, 0x4d) + t(r82, 0x53)), 0x56));

		// Steps 88-119: four late sections of two damped loops, each fed back with R83. Section k
		// spans steps s..s+7, s = 88 + 8k; its dampers take R86 / R88, then the previous section's
		// loop taps. Its first step stores the previous section's second loop (section 0 reads R88).
		int32_t tapA = r86, tapB = 0, rLast = r87, wLoopB = 0;
		for (uint32_t s = 88; s < 120; s += 8)
		{
			if (s == 88)
				tapB = rd(s - 1);
			else
				wr(s - 1, wLoopB);
			int64_t dampA = start(tapA, s - 1);
			const int32_t rA = rd(s);
			add(dampA, rLast, s);
			const int32_t wDampA = clip24(dampA);
			const int32_t rB = rd(s + 1);
			int64_t dampB = start(tapB, s + 1);
			wr(s + 2, wDampA);
			add(dampB, rA, s + 2);
			const int32_t wDampB = clip24(dampB);
			const int32_t rLoop = rd(s + 3);
			const int32_t wLoopA = clip24(start(wDampA, s + 3, r83));
			wr(s + 4, wDampB);
			add(m_wetA, rLast, s + 4);
			wr(s + 5, wLoopA);
			wLoopB = clip24(start(wDampB, s + 5, r83));
			rLast = rd(s + 6);
			add(m_wetB, rA, s + 6);
			tapA = rLoop;
			tapB = rB;
		}
		wr(0x77, wLoopB);
		add(m_wetB, tapA, 0x77);
		const int32_t r121 = rd(0x78);
		add(m_wetB, rLast, 0x78);

		// Steps 122-159 (reads only): the wet sums collect the taps, both from every even step's read.
		int32_t tap = rd(0x79);
		add(m_wetA, tapB, 0x79);
		add(m_wetA, r121, 0x7a);
		for (uint32_t s = 124; s < 160; s += 2)
		{
			const int32_t r = rd(s - 1);
			add(m_wetA, tap, s - 1);
			add(m_wetB, tap, s);
			tap = r;
		}
		m_r157 = rd(0x9c);
		m_r158 = tap;
		// Step 159: the chorus return over the low byte of R158.
		m_bus159 = static_cast<int32_t>(static_cast<uint32_t>(_inputs.chorusReturn[1]) << 8) | (m_r158 & 0xff);

		// This frame's conversion is the SAR register of the next: code << 8 | 0x01.
		m_sar = (_inputs.adc & ~0xff) | 0x01;
		m_base = (m_base + 1) & (DramWords - 1);
		return {dacA, dacB};
	}
} // namespace mb87126_002Lib
