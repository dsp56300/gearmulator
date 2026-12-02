#include "jadeSysex.h"

#include "firmwareHacks.h"	// fw::PlayMode

#include <algorithm>
#include <cstring>

namespace jadeLib::sysex
{
	bool isPatchArea(const uint8_t _area)
	{
		return _area == AreaTempPatch || _area == AreaIntPatch || _area == AreaCardPatch;
	}

	bool isPerfArea(const uint8_t _area)
	{
		return _area == AreaTempPerf || _area == AreaIntPerf || _area == AreaCardPerf;
	}

	bool isRhythmArea(const uint8_t _area)
	{
		return _area == AreaTempRhythm || _area == AreaIntRhythm || _area == AreaCardRhythm;
	}

	uint32_t recordSizeForArea(const uint8_t _area)
	{
		if (isPatchArea(_area))
			return PatchSize;
		if (isPerfArea(_area))
			return PerfSize;
		if (isRhythmArea(_area))
			return RhythmSize;
		return 0;
	}

	synthLib::SysexBuffer buildDT1(const uint32_t _address, const uint8_t* _data, const size_t _n, const uint8_t _device)
	{
		return rLib::sysex::buildDT1<synthLib::SysexBuffer>(RolandModel, _device, _address, _data, _n);
	}

	synthLib::SysexBuffer buildRQ1(const uint32_t _address, const uint32_t _size, const uint8_t _device)
	{
		return rLib::sysex::buildRQ1<synthLib::SysexBuffer>(RolandModel, _device, _address, _size);
	}

	void buildTempPatchDumps(const uint8_t* _patch, std::vector<synthLib::SysexBuffer>& _out)
	{
		const auto base = makeAddress(AreaTempPatch, 0, 0, 0);
		constexpr uint32_t offs[] = {0, 0x76, 0x176};
		constexpr uint32_t lens[] = {0x76, 0x100, 0x70};
		static_assert(offs[2] + lens[2] == PatchSize, "temp patch chunking must cover the record");
		for (size_t i = 0; i < 3; ++i)
			_out.push_back(buildDT1(base + offs[i], _patch + offs[i], lens[i]));
	}

	synthLib::SysexBuffer buildCardRef(const uint8_t _kind, const std::string& _name)
	{
		// F0 7D 7E <version> <kind> <nameLen> <name...> F7 (see jadeSysex.h).
		// Names are ASCII filenames, so a byte length and 7-bit truncation are
		// safe; clamp to the 7-bit field just in case.
		const auto nameLen = static_cast<uint8_t>(std::min<size_t>(_name.size(), 0x7F));
		synthLib::SysexBuffer msg = {0xF0, 0x7D, CardRefSubId, CardRefVersion, _kind, nameLen};
		for (uint8_t i = 0; i < nameLen; ++i)
			msg.push_back(static_cast<uint8_t>(_name[i]) & 0x7F);
		msg.push_back(0xF7);
		return msg;
	}

	std::vector<CardRef> findCardRefs(const synthLib::SysexBuffer& _groupedDump)
	{
		std::vector<CardRef> refs;
		size_t i = 0;
		while (i < _groupedDump.size())
		{
			if (_groupedDump[i] != 0xF0)
			{
				++i;
				continue;
			}
			size_t end = i + 1;
			while (end < _groupedDump.size() && _groupedDump[end] != 0xF7)
				++end;
			if (end >= _groupedDump.size())
				break;

			// Frozen prefix: F0 7D 7E <version> <kind> <nameLen> then nameLen
			// name bytes. Anything between the name and F7 is a future field and
			// is ignored. Skip a frame that is not ours or is truncated.
			const size_t len = end - i;	// excludes the F7
			if (len >= 6 && _groupedDump[i + 1] == 0x7D && _groupedDump[i + 2] == CardRefSubId)
			{
				const uint8_t nameLen = _groupedDump[i + 5];
				if (6 + nameLen <= len)
				{
					CardRef r;
					r.version = _groupedDump[i + 3];
					r.kind    = _groupedDump[i + 4];
					r.name.assign(_groupedDump.begin() + static_cast<long>(i) + 6,
					              _groupedDump.begin() + static_cast<long>(i) + 6 + nameLen);
					refs.push_back(std::move(r));
				}
			}
			i = end + 1;
		}
		return refs;
	}

	bool parseDT1(const synthLib::SysexBuffer& _msg, Dt1View& _out)
	{
		rLib::sysex::Dt1View v;
		if (!rLib::sysex::parseDT1(_msg.data(), _msg.size(), RolandModel, v))
			return false;
		_out.address = rLib::sysex::fromDigits(v.address, 4);
		_out.data    = v.data;
		_out.dataLen = v.dataSize;
		return true;
	}

	std::vector<synthLib::SysexBuffer> groupRecords(const std::vector<synthLib::SysexBuffer>& _messages)
	{
		std::vector<synthLib::SysexBuffer> records;

		synthLib::SysexBuffer current;
		uint8_t  currentArea = 0xFF;
		uint32_t currentSize = 0;
		uint32_t accumulated = 0;

		const auto flush = [&]()
		{
			if (!current.empty())
				records.push_back(std::move(current));
			current.clear();
			currentArea = 0xFF;
			currentSize = 0;
			accumulated = 0;
		};

		for (const auto& msg : _messages)
		{
			// A card reference is saved right behind the record it belongs to, so it is
			// read back as part of that one, or a reloaded patch no longer refits its card
			if (msg.size() >= 3 && msg[0] == 0xF0 && msg[1] == 0x7D && msg[2] == CardRefSubId)
			{
				if (!current.empty())
					current.insert(current.end(), msg.begin(), msg.end());
				else if (!records.empty())
					records.back().insert(records.back().end(), msg.begin(), msg.end());
				continue;
			}

			Dt1View v;
			if (!parseDT1(msg, v))
				continue;

			const auto area = areaOf(v.address);
			const auto size = recordSizeForArea(area);
			if (size == 0)
				continue;	// system / rhythm etc. — not browsable patches

			if (!current.empty() && area != currentArea)
				flush();

			if (current.empty())
			{
				currentArea = area;
				currentSize = size;
				accumulated = 0;
			}

			current.insert(current.end(), msg.begin(), msg.end());
			accumulated += static_cast<uint32_t>(v.dataLen);

			if (accumulated >= currentSize)
				flush();
		}

		flush();	// trailing partial record (best effort)
		return records;
	}

	namespace
	{
		// Iterate the DT1 messages inside a grouped dump.
		template <typename Fn>
		void forEachDt1(const synthLib::SysexBuffer& _dump, Fn&& _fn)
		{
			size_t i = 0;
			while (i < _dump.size())
			{
				if (_dump[i] != 0xF0)
				{
					++i;
					continue;
				}
				size_t end = i + 1;
				while (end < _dump.size() && _dump[end] != 0xF7)
					++end;
				if (end >= _dump.size())
					break;
				synthLib::SysexBuffer msg(_dump.begin() + i, _dump.begin() + end + 1);
				Dt1View v;
				if (parseDT1(msg, v))
					_fn(v);
				i = end + 1;
			}
		}
	}

	bool isPerformanceDump(const synthLib::SysexBuffer& _groupedDump)
	{
		bool perf = false;
		bool found = false;
		forEachDt1(_groupedDump, [&](const Dt1View& _v)
		{
			if (!found)
			{
				perf = isPerfArea(areaOf(_v.address));
				found = true;
			}
		});
		return perf;
	}

	std::string patchName(const synthLib::SysexBuffer& _groupedDump)
	{
		std::string name;
		forEachDt1(_groupedDump, [&](const Dt1View& _v)
		{
			if (!name.empty())
				return;
			if (offsetOf(_v.address) == 0 && _v.dataLen >= 16)
				name.assign(reinterpret_cast<const char*>(_v.data), 16);
		});
		while (!name.empty() && (name.back() == ' ' || name.back() == '\0'))
			name.pop_back();
		return name;
	}

	void patchNameBytes(const std::string& _name, uint8_t _out[NameLength])
	{
		for (uint32_t i = 0; i < NameLength; ++i)
		{
			const auto c = i < _name.size() ? static_cast<uint8_t>(_name[i]) : static_cast<uint8_t>(' ');
			_out[i] = (c >= 0x20 && c < 0x7f) ? c : static_cast<uint8_t>(' ');
		}
	}

	synthLib::SysexBuffer withPatchName(const synthLib::SysexBuffer& _groupedDump, const std::string& _name)
	{
		uint8_t nameBytes[NameLength];
		patchNameBytes(_name, nameBytes);

		synthLib::SysexBuffer out;
		out.reserve(_groupedDump.size());

		bool patched = false;

		// Walk the frames by hand rather than via forEachDt1: non-DT1 frames (the
		// card reference) must survive verbatim, and only the FIRST DT1 that
		// covers the name is rewritten - the same one patchName() reads back.
		size_t i = 0;
		while (i < _groupedDump.size())
		{
			if (_groupedDump[i] != 0xF0)
			{
				++i;
				continue;
			}

			size_t end = i + 1;
			while (end < _groupedDump.size() && _groupedDump[end] != 0xF7)
				++end;
			if (end >= _groupedDump.size())
				break;

			const synthLib::SysexBuffer msg(_groupedDump.begin() + static_cast<ptrdiff_t>(i), _groupedDump.begin() + static_cast<ptrdiff_t>(end) + 1);
			i = end + 1;

			Dt1View v;
			const auto offset = parseDT1(msg, v) ? offsetOf(v.address) : NameLength;

			// The name occupies offsets [0, NameLength) of the record; a DT1
			// chunk may cover all or part of it.
			if (patched || offset >= NameLength || v.dataLen == 0)
			{
				out.insert(out.end(), msg.begin(), msg.end());
				continue;
			}

			const auto count = std::min(static_cast<size_t>(NameLength - offset), v.dataLen);

			std::vector<uint8_t> data(v.data, v.data + v.dataLen);
			std::memcpy(data.data(), nameBytes + offset, count);

			const auto dt1 = buildDT1(v.address, data.data(), data.size());
			out.insert(out.end(), dt1.begin(), dt1.end());

			patched = offset + count >= NameLength;
		}

		return patched ? out : _groupedDump;
	}

	const std::vector<StateBlock>& stateBlocks()
	{
		// System + temp patch + temp rhythm. The rhythm block only appears in a
		// dump when the mirror actually holds one (createDumps skips blocks
		// never received), so patch-only sessions still save ~700 bytes. On
		// restore the blob's SetPlayMode frame warm-boots the firmware into
		// the saved mode BEFORE the temp blocks replay, so each block arrives
		// in the one mode that accepts it without re-initialising anything.
		//
		// The temp performance and its 7 part patches stay gated on
		// g_performanceMode until performance mode is wired up.
		static const std::vector<StateBlock> blocks = []
		{
			std::vector<StateBlock> b;
			b.push_back({makeAddress(AreaSystem,     0, 0, 0), SystemSize});
			if (g_performanceMode)
			{
				b.push_back({makeAddress(AreaTempPerf,   0, 0, 0), PerfSize  });
				for (uint8_t part = 0; part < PerfPartCount; ++part)
					b.push_back({makeAddress(AreaTempPerfPatch, part, 0, 0), PatchSize});
			}
			b.push_back({makeAddress(AreaTempPatch,  0, 0, 0), PatchSize });
			b.push_back({makeAddress(AreaTempRhythm, 0, 0, 0), RhythmSize});
			return b;
		}();
		return blocks;
	}

	namespace
	{
		bool isCardRefFrame(const synthLib::SysexBuffer& _d, const size_t _f0, const size_t _f7)
		{
			return _f7 - _f0 >= 3 && _d[_f0] == 0xF0 && _d[_f0 + 1] == 0x7D && _d[_f0 + 2] == CardRefSubId;
		}
	}

	void stripCardRefs(synthLib::SysexBuffer& _groupedDump)
	{
		synthLib::SysexBuffer out;
		out.reserve(_groupedDump.size());
		size_t i = 0;
		while (i < _groupedDump.size())
		{
			if (_groupedDump[i] != 0xF0)
			{
				out.push_back(_groupedDump[i++]);
				continue;
			}
			size_t end = i + 1;
			while (end < _groupedDump.size() && _groupedDump[end] != 0xF7)
				++end;
			const size_t frameEnd = end < _groupedDump.size() ? end : _groupedDump.size() - 1;
			if (!isCardRefFrame(_groupedDump, i, frameEnd))
				out.insert(out.end(), _groupedDump.begin() + static_cast<long>(i),
				           _groupedDump.begin() + static_cast<long>(end < _groupedDump.size() ? end + 1 : end));
			i = end < _groupedDump.size() ? end + 1 : end;
		}
		_groupedDump.swap(out);
	}

	bool extractTempPatch(const synthLib::SysexBuffer& _groupedDump, uint8_t _out[PatchSize])
	{
		std::fill(_out, _out + PatchSize, uint8_t(0));
		bool any = false;
		forEachDt1(_groupedDump, [&](const Dt1View& _v)
		{
			if (areaOf(_v.address) != AreaTempPatch)
				return;
			const auto off = offsetOf(_v.address);
			for (size_t k = 0; k < _v.dataLen && off + k < PatchSize; ++k)
				_out[off + k] = _v.data[k];
			any = true;
		});
		return any;
	}

	CardUsage cardUsage(const synthLib::SysexBuffer& _groupedDump)
	{
		CardUsage u;
		uint8_t patch[PatchSize];
		if (!extractTempPatch(_groupedDump, patch))
			return u;

		constexpr uint32_t toneBase = 0x76, toneSize = 0x5C;
		for (uint32_t t = 0; t < 4; ++t)
		{
			const uint8_t source = patch[toneBase + t * toneSize];	// 0=INT 1=CARD 2=EXP
			if (source == 2) u.usesExp = true;
			else if (source == 1) u.usesCard = true;
		}
		return u;
	}

	bool isDt1(const synthLib::SysexBuffer& _msg)
	{
		return _msg.size() >= 7 && _msg[0] == 0xf0 && _msg[1] == Roland &&
		       _msg[3] == Model && _msg[4] == CmdDT1;
	}

	bool isSystemDt1(const synthLib::SysexBuffer& _msg)
	{
		return isDt1(_msg) && _msg[5] == AreaSystem;
	}

	bool belongsToPlayMode(const synthLib::SysexBuffer& _msg, const fw::PlayMode _mode)
	{
		if (!isDt1(_msg))
			return true;	// transport frames etc. — nothing to gate

		switch (_msg[5])
		{
		case AreaTempPatch:		return _mode == fw::PlayMode::Patch;
		case AreaTempRhythm:	return _mode == fw::PlayMode::Rhythm;
		case AreaTempPerf:
		case AreaTempPerfPatch:	return _mode == fw::PlayMode::Performance;
		default:				return true;	// System and everything else
		}
	}

	bool isRhythmDump(const synthLib::SysexBuffer& _groupedDump)
	{
		bool rhythm = false;
		bool found = false;
		forEachDt1(_groupedDump, [&](const Dt1View& _v)
		{
			if (!found)
			{
				rhythm = isRhythmArea(areaOf(_v.address));
				found = true;
			}
		});
		return rhythm;
	}

	synthLib::SysexBuffer reAddressToTemp(const synthLib::SysexBuffer& _groupedDump)
	{
		const uint32_t tempBase =
			isPerformanceDump(_groupedDump) ? makeAddress(AreaTempPerf,   0, 0, 0) :
			isRhythmDump(_groupedDump)      ? makeAddress(AreaTempRhythm, 0, 0, 0) :
			                                  makeAddress(AreaTempPatch,  0, 0, 0);

		synthLib::SysexBuffer out;
		forEachDt1(_groupedDump, [&](const Dt1View& _v)
		{
			const uint32_t newAddr = tempBase | offsetOf(_v.address);
			const auto dt1 = buildDT1(newAddr, _v.data, _v.dataLen);
			out.insert(out.end(), dt1.begin(), dt1.end());
		});
		return out;
	}
}
