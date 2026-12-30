#include "novavoicefeed.h"

#include <cassert>

#include "novadsp.h"
#include "novahardware.h"	// ReduceTxFrameSse

namespace nova
{
	namespace
	{
		// Without an access of the H8 and without sound for this long, a DSP has nothing to play. The firmware asks for a
		// sounding voice's envelope every 25 ms, this leaves plenty of room.
		constexpr uint32_t g_idleFrames = g_samplerate / 5;

		constexpr uint32_t g_measureFrames = 1024;
		static_assert(g_measureFrames * 2 < g_idleFrames);

		constexpr uint32_t g_voiceStride = 0x3b;	// Y memory of one voice
		constexpr uint32_t g_lfoStride = 5;			// phase, then the held random value and three waveforms
		constexpr uint32_t g_phaseWrap = 1 << 24;

		// Where the voice program has its LFOs. A DSP with a program that is not listed is fed all the time
		uint32_t getLfoPhaseAddr(const uint32_t _programHash)
		{
			switch(_programHash)
			{
			case 0x50b41f9d:	return 0x86;	// OS 2.0, all models
			case 0x411d15ae:	return 0x85;	// OS 1.5
			case 0x715a7338:	return 0x80;	// OS 1.3
			default:			return 0;
			}
		}

		// A voice that ended can leave a constant of one LSB behind
		bool isSilent(const dsp56k::TWord _sample)
		{
			return ((_sample + 1) & 0xffffff) <= 2;
		}
	}

	uint32_t IdleLfos::getPhaseAddr(const uint32_t _lfo) const
	{
		return m_phaseAddr + (_lfo >> 1) * g_voiceStride + (_lfo & 1) * g_lfoStride;
	}

	void IdleLfos::restartMeasurement()
	{
		m_measuredFrames = 0;
		m_ratesValid = false;
	}

	void IdleLfos::measure(const dsp56k::Memory& _memory)
	{
		if(!m_phaseAddr)
			return;

		for(uint32_t i = 0; i < LfoCount; ++i)
		{
			const auto phase = _memory.get(dsp56k::MemArea_Y, getPhaseAddr(i));

			if(m_measuredFrames)
				m_travel[i] += (phase - m_lastPhase[i]) & (g_phaseWrap - 1);
			else
				m_travel[i] = 0;

			m_lastPhase[i] = phase;
		}

		if(m_measuredFrames++ < g_measureFrames)
			return;

		m_rate = m_travel;
		m_ratesValid = true;
		m_measuredFrames = 0;
	}

	void IdleLfos::advance(dsp56k::Memory& _memory, const uint64_t _frames)
	{
		if(!m_ratesValid)
			return;

		for(uint32_t i = 0; i < LfoCount; ++i)
		{
			const auto addr = getPhaseAddr(i);

			// the phase is signed, as an unsigned number it wraps where the LFO starts its next cycle
			constexpr uint32_t sign = g_phaseWrap >> 1;

			// split so that it does not overflow, however long the DSP was idle
			const auto travel = m_rate[i] * (_frames / g_measureFrames)
				+ m_rate[i] * (_frames % g_measureFrames) / g_measureFrames;

			const auto phase = (_memory.get(dsp56k::MemArea_Y, addr) ^ sign) + travel;

			_memory.set(dsp56k::MemArea_Y, addr, static_cast<dsp56k::TWord>(phase & (g_phaseWrap - 1)) ^ sign);

			if(phase < g_phaseWrap)
				continue;

			// each cycle takes a new random value for sample & hold, from 0 to 1
			m_random = m_random * 1664525 + 1013904223;
			_memory.set(dsp56k::MemArea_Y, addr + 1, (m_random >> 8) & 0x7fffff);
		}
	}

	VoiceFeed::VoiceDsp::VoiceDsp(Dsp& _dsp)
		: dsp(_dsp)
		, consumer(input.addConsumer())
		, lfos(getLfoPhaseAddr(_dsp.getProgramHash()))
	{
	}

	size_t VoiceFeed::addDsp(Dsp& _dsp)
	{
		m_voiceDsps.emplace_back(std::make_unique<VoiceDsp>(_dsp));
		m_fed.push_back(1);
		return m_voiceDsps.size() - 1;
	}

	void VoiceFeed::push(const RxFrame& _frame)
	{
		std::lock_guard lock(m_mutex);

		assert(m_inputWrite - m_sumRead < Capacity);
		m_inputs[m_inputWrite++ % Capacity] = _frame;

		feedFrames();
	}

	void VoiceFeed::setConsumedFrames(const uint64_t _count)
	{
		// each FX DSP reports, a late one must not take it back
		auto consumed = m_consumedFrames.load(std::memory_order_relaxed);
		while(consumed < _count && !m_consumedFrames.compare_exchange_weak(consumed, _count))
			;

		// With less room than that there are frames left for the FX DSPs to take, so this is called again
		if(m_consumedFrames.load() + MaxLead < m_fedFrames.load() + MinBatch)
			return;

		std::lock_guard lock(m_mutex);
		feedFrames();
	}

	void VoiceFeed::feedFrames()
	{
		if(m_terminated.load(std::memory_order_relaxed))
			return;

		while(m_fedFrames.load() < m_inputWrite && m_fedFrames.load() < m_consumedFrames.load() + MaxLead)
			feedFrame(m_inputs[m_fedFrames.load() % Capacity]);
	}

	void VoiceFeed::feedFrame(const RxFrame& _frame)
	{
		const auto frameIndex = m_fedFrames.load();
		const auto pauseIdle = m_pauseIdle.load(std::memory_order_relaxed);

		auto& sum = m_sums[frameIndex % Capacity];
		sum.pending = 0;
		sum.frame.resize(16);
		for(uint32_t s = 0; s < sum.frame.size(); ++s)
			sum.frame[s].fill(0);

		for(size_t i = 0; i < m_voiceDsps.size(); ++i)
		{
			auto& d = *m_voiceDsps[i];

			m_fed[i] = !pauseIdle || !d.idle.load(std::memory_order_acquire)
				|| d.idleHostAccessCount.load(std::memory_order_relaxed) != d.dsp.getHostAccessCount();

			if(!m_fed[i])
				continue;

			if(d.earlyCount)
			{
				ReduceTxFrameSse()(sum.frame, d.early[0]);
				--d.earlyCount;
				for(uint32_t e = 0; e < d.earlyCount; ++e)
					d.early[e] = d.early[e + 1];
				continue;
			}

			assert(d.owedWrite - d.owedRead < Capacity);
			d.owed[d.owedWrite++ % Capacity] = frameIndex;
			++sum.pending;
		}

		m_fedFrames.store(frameIndex + 1);

		for(size_t i = 0; i < m_voiceDsps.size(); ++i)
		{
			auto& d = *m_voiceDsps[i];

			if(!m_fed[i])
			{
				++d.skippedFrames;
				d.totalSkipped.fetch_add(1, std::memory_order_relaxed);
				continue;
			}

			if(d.skippedFrames)
			{
				// a DSP is fed for g_idleFrames before it can be idle again, so there is never a second one under way
				d.wakeSkippedFrames.store(d.skippedFrames, std::memory_order_relaxed);
				d.wakeFrame.store(d.input.writeCount(), std::memory_order_release);
				d.skippedFrames = 0;
			}

			d.input.push(_frame);
		}

		completeFrames();
	}

	VoiceFeed::RxFrame VoiceFeed::pop(const size_t _index)
	{
		auto& d = *m_voiceDsps[_index];

		const auto frameIndex = d.input.readCount(d.consumer);
		const auto frame = d.input.pop(d.consumer);

		if(m_terminated.load(std::memory_order_relaxed))
			return frame;

		auto& memory = d.dsp.getMemory();

		if(d.wakeFrame.load(std::memory_order_acquire) == frameIndex)
		{
			d.wakeFrame.store(~0ull, std::memory_order_relaxed);
			d.lfos.advance(memory, d.wakeSkippedFrames.load(std::memory_order_relaxed));
			d.lfos.restartMeasurement();
		}

		const auto hostAccessCount = d.dsp.getHostAccessCount();

		if(hostAccessCount != d.hostAccessCount)
		{
			d.hostAccessCount = hostAccessCount;
			d.quietFrames = 0;
			d.idle.store(false, std::memory_order_relaxed);
			return frame;
		}

		if(d.quietFrames < g_idleFrames)
			++d.quietFrames;

		// what the H8 wrote last has taken effect in the first half
		if(d.quietFrames < g_idleFrames / 2)
		{
			d.lfos.restartMeasurement();
			return frame;
		}

		d.lfos.measure(memory);

		const auto idle = d.quietFrames >= g_idleFrames && d.silentFrames >= g_idleFrames && d.lfos.ratesValid();

		if(idle)
			d.idleHostAccessCount.store(hostAccessCount, std::memory_order_relaxed);
		d.idle.store(idle, std::memory_order_release);

		return frame;
	}

	void VoiceFeed::addFrame(const size_t _index, const TxFrame& _frame)
	{
		if(m_terminated.load(std::memory_order_relaxed))
			return;

		auto& d = *m_voiceDsps[_index];

		bool silent = true;
		for(uint32_t s = 0; s < _frame.size() && silent; ++s)
			silent = isSilent(_frame[s][0]);

		if(!silent)
			d.silentFrames = 0;
		else if(d.silentFrames < g_idleFrames)
			++d.silentFrames;

		std::lock_guard lock(m_mutex);

		if(d.owedRead == d.owedWrite)
		{
			assert(d.earlyCount < d.early.size());
			if(d.earlyCount < d.early.size())
				d.early[d.earlyCount++] = _frame;
			return;
		}

		auto& sum = m_sums[d.owed[d.owedRead++ % Capacity] % Capacity];
		ReduceTxFrameSse()(sum.frame, _frame);
		--sum.pending;

		completeFrames();
	}

	void VoiceFeed::completeFrames()
	{
		// A frame that waits for a DSP holds back later ones that do not
		while(m_sumRead != m_fedFrames.load())
		{
			const auto& sum = m_sums[m_sumRead % Capacity];
			if(sum.pending)
				break;
			m_sumCallback(sum.frame);
			++m_sumRead;
		}
	}

	void VoiceFeed::terminate()
	{
		m_terminated = true;
		for(const auto& d : m_voiceDsps)
			d->input.terminate();
	}
}
