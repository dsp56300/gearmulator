#pragma once

#include <array>
#include <cstdint>

namespace mb654119Lib
{
	// 
	// Roland/Boss/Fujitsu MB654119 chorus/delay gate array, R15229844 (DEP-5, RCE-10 and more).
	//
	class MB654119
	{
	public:
		void reset(const bool _pinLong = false, const bool _pinK64 = true)
		{
			m_delayStep = _pinLong ? (_pinK64 ? 16u : 64u) : 8u;
			m_mask = (_pinK64 ? 16384u : 4096u) - 1u;
			m_buf.fill(0);
			m_w = 0;
			// Where the sweep is cut short. S29 carries an extra term when a
			// 64K DRAM is fitted, which makes it fire at 4096 samples of total
			// delay; with a 16K part it only fires when the 14 bit offset
			// field itself wraps, so the sweep is free to run the whole
			// (4096 sample) buffer and wrap the address.
			m_limit = (_pinK64 ? 4096u : 16384u) << 8;
			m_ticksPerHalf = 32768u - rateToTicks(0);
			m_baseDelay = 2u << 8;
			m_depth = 0;
			initPulse();
			m_ramp = 0;
			m_par = false;
		}

		// The delay memory silent; the registers and the sweep stay
		void clearMemory()
		{
			m_buf.fill(0);
		}

		void writeRate(const uint8_t _v)
		{
			m_ticksPerHalf = 32768u - rateToTicks(_v);
		}

		void writeDelay(const uint8_t _v)
		{
			m_baseDelay = (uint32_t(_v) * m_delayStep + 2) << 8;
		}

		void writeDepth(const uint8_t _v)
		{
			m_depth = _v;
		}

		void initPulse()
		{
			m_acc = 0;
			m_peak = 0;
			m_ticks = 0;
			m_dir = false;
		}

		void processFrame(const int16_t _in, int16_t& _ch0, int16_t& _ch1)
		{
			m_buf[m_w] = _in;

			const uint32_t up = (m_acc >> 4) + 1;

			const uint32_t a = (m_acc >> 10) > (m_peak >> 10) ? 0 : ((m_peak >> 10) - (m_acc >> 10)) & 0xffff;
			const uint32_t down = (a << 6) + 64 - ((m_acc >> 4) & 0x3f);

			_ch0 = int16_t(read(m_baseDelay + (m_dir ? up : down)));
			_ch1 = int16_t(read(m_baseDelay + (m_dir ? down : up)));
			m_w = (m_w + 1) & m_mask;

			advanceLfo(m_baseDelay >= (2u << 8) ? m_baseDelay - (2u << 8) + up : up);
		}

		void patchInput(const uint32_t _periodsBack, const int16_t _in)
		{
			m_buf[(m_w - _periodsBack) & m_mask] = _in;
		}

	private:
		static bool bit(const uint32_t _v, const uint32_t _n)
		{
			return (_v >> _n) & 1;
		}

		static uint16_t rateToTicks(const uint8_t _r)
		{
			const bool k99 = !((!bit(_r, 7) && bit(_r, 6) && bit(_r, 2)) || bit(_r, 7));
			const bool k78 = bit(_r, 3) ? k99 : !k99;
			const bool k77 = !(k99 || !bit(_r, 3));
			const bool k82 = bit(_r, 4) ? !k77 : k77;
			const bool k84 = !(!k77 || !bit(_r, 4));
			const bool j89 = bit(_r, 5) ? !k84 : k84;
			const bool j88 = !(!k84 || !bit(_r, 5));
			const bool j85 = bit(_r, 6) ? !j88 : j88;
			const bool j74 = !(!j88 || !bit(_r, 6));
			const bool g104 = !bit(_r, 7) && bit(_r, 6);   // 2nd segment
			const bool k101 = !(bit(_r, 7) || bit(_r, 6)); // 1st segment
			const bool g103 = !(!g104 && bit(_r, 2));
			const bool g101 = !((!g104 && g103) || (g103 && bit(_r, 2)));

			uint16_t t = 0;
			t |= uint16_t(!(bit(_r, 7) && j74)) << 14;
			t |= uint16_t(!(bit(_r, 7) && j85)) << 13;
			t |= uint16_t(!(bit(_r, 7) && j89)) << 12;
			t |= uint16_t(!(bit(_r, 7) && k82)) << 11;
			t |= uint16_t(!((j88 && g104) || (k78 && bit(_r, 7)))) << 10;
			t |= uint16_t(!((j89 && g104) || (g101 && bit(_r, 7)))) << 9;
			t |= uint16_t(!((k82 && g104) || (bit(_r, 1) && bit(_r, 7)))) << 8;
			t |= uint16_t(!((k78 && g104) || (bit(_r, 0) && bit(_r, 7)))) << 7;
			t |= uint16_t(!(g104 && g101)) << 6;
			t |= uint16_t(!((j89 && k101) || (bit(_r, 1) && g104))) << 5;
			t |= uint16_t(!((k82 && k101) || (bit(_r, 0) && g104))) << 4;
			t |= uint16_t(!(k101 && k78)) << 3;
			t |= uint16_t(!(k101 && g101)) << 2;
			t |= uint16_t(!(k101 && bit(_r, 1))) << 1;
			t |= uint16_t(!(k101 && bit(_r, 0))) << 0;
			return t;
		}

		int32_t read(const uint32_t _d256) const
		{
			const uint32_t d = (_d256 - 1) >> 8; // integer taps d, d+1
			const uint32_t lt = ((d + 1) << 8) - _d256; // 0..255
			const int32_t near_ = m_buf[(m_w - d) & m_mask];
			const int32_t far_ = m_buf[(m_w - d - 1) & m_mask];
			int32_t sum = 0;
			for (int k = 0; k < 8; ++k)
			{
				const int32_t tap = bit(lt, k) ? near_ : far_;
				sum = ((sum >> 1) + (tap >> 1)) + ((sum | tap) & 1);
			}
			return sum;
		}

		void advanceLfo(const uint32_t _risingOffset)
		{
			m_par = !m_par;
			if (m_par)
				m_acc += m_depth;

			++m_ramp;
			if ((m_ramp & 127) == 0)
				++m_ticks;

			const bool underflow = !m_dir && (m_acc >> 10) > (m_peak >> 10);
			if (2 * m_ticks + ((m_ramp >> 6) & 1) >= m_ticksPerHalf || underflow || _risingOffset > m_limit)
			{
				m_ticks = 0;
				m_peak = m_acc & ~0x3ffu; // the snapshot drops the low bits
				m_acc = 0;
				m_dir = !m_dir;
			}
		}

		// parameters
		uint32_t m_baseDelay = 0; // 1/256 sample units
		uint32_t m_depth = 0;
		uint32_t m_ticksPerHalf = 1u << 20;
		uint32_t m_limit = 0xffffffff;
		uint32_t m_delayStep = 8; // samples per DELAY count

		// LFO
		uint32_t m_acc = 0;   // phase, 1/4096 sample units
		uint32_t m_peak = 0;  // phase at the previous turnaround
		uint32_t m_ramp = 0;  // free running sample counter
		uint32_t m_ticks = 0; // reset at each turnaround
		bool m_dir = false;   // which channel is currently rising
		bool m_par = false;   // slope accumulator ticks every 2nd sample

		// delay line
		std::array<int16_t, 16384> m_buf{};
		uint32_t m_w = 0;
		uint32_t m_mask = 0;
	};
}
