#include "state.h"

namespace jadeLib
{
	std::vector<State::Dump> State::createEssentialRequests()
	{
		// The temp performance / part patches stay gated with the rest of
		// performance mode (sysex::g_performanceMode).
		std::vector<Dump> requests;
		requests.push_back(sysex::buildRQ1(sysex::makeAddress(sysex::AreaSystem,   0, 0, 0), sysex::SystemSize));
		if (sysex::g_performanceMode)
		{
			requests.push_back(sysex::buildRQ1(sysex::makeAddress(sysex::AreaTempPerf, 0, 0, 0), sysex::PerfSize));
			for (uint8_t part = 0; part < sysex::PerfPartCount; ++part)
				requests.push_back(sysex::buildRQ1(sysex::makeAddress(sysex::AreaTempPerfPatch, part, 0, 0), sysex::PatchSize));
		}
		requests.push_back(sysex::buildRQ1(sysex::makeAddress(sysex::AreaTempPatch,0, 0, 0), sysex::PatchSize));
		return requests;
	}

	bool State::receive(const std::vector<synthLib::SMidiEvent>& _events)
	{
		bool any = false;
		for (const auto& e : _events)
			any |= receive(e);
		return any;
	}

	bool State::receive(const synthLib::SMidiEvent& _event)
	{
		if (_event.sysex.empty())
			return false;
		return receive(_event.sysex);
	}

	bool State::receive(const synthLib::SysexBuffer& _sysex)
	{
		if (!sysex::isDt1(_sysex))
			return false;

		sysex::Dt1View view;
		if (!sysex::parseDT1(_sysex, view) || view.dataLen == 0)
			return false;

		// Only mirror what we actually save. The device also emits DT1s for the
		// user and card banks (e.g. while browsing patches); storing those would
		// bloat the savestate with the device's permanent memory.
		const auto area = sysex::areaOf(view.address);
		if (area != sysex::AreaSystem && area != sysex::AreaTempPerf && area != sysex::AreaTempPerfPatch &&
		    area != sysex::AreaTempPatch && area != sysex::AreaTempRhythm)
			return false;

		const std::vector<uint8_t> data(view.data, view.data + view.dataLen);
		return m_storage.write(rLib::Storage::fromLinearAddress(view.address), data);
	}

	bool State::readBlock(std::vector<uint8_t>& _data, const sysex::StateBlock& _block) const
	{
		_data.clear();
		// Storage::read stops at the first byte never written, so a short read
		// means this block was only partially received.
		return m_storage.read(_data, rLib::Storage::fromLinearAddress(_block.address), _block.size) == _block.size;
	}

	void State::createDumps(std::vector<synthLib::SMidiEvent>& _results) const
	{
		std::vector<uint8_t> data;

		for (const auto& block : sysex::stateBlocks())
		{
			if (!readBlock(data, block))
				continue;

			// Split the block the same way the firmware does on the way out, so
			// no single DT1 exceeds what it is known to accept.
			for (uint32_t offset = 0; offset < block.size; offset += sysex::MaxDumpChunk)
			{
				const uint32_t n = std::min(sysex::MaxDumpChunk, block.size - offset);
				auto& e = _results.emplace_back(synthLib::MidiEventSource::Device);
				e.sysex = sysex::buildDT1(block.address + offset, data.data() + offset, n);
			}
		}
	}

	uint32_t State::readBytes(const uint32_t _address, std::vector<uint8_t>& _out, const uint32_t _count) const
	{
		_out.clear();
		return m_storage.read(_out, rLib::Storage::fromLinearAddress(_address), _count);
	}

}
