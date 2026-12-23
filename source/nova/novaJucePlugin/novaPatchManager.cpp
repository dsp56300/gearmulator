#include "novaPatchManager.h"

#include <array>
#include <map>

#include "novaController.h"
#include "novaControlPresets.h"

#include "jucePluginLib/filetype.h"

#include "juce_cryptography/hashing/juce_MD5.h"

#include "novaLib/novamiditypes.h"
#include "novaPluginProcessor.h"
#include "synthLib/midiToSysex.h"

namespace novaJucePlugin
{
	static constexpr std::initializer_list<jucePluginEditorLib::patchManager::GroupType> g_groupTypes =
	{
		jucePluginEditorLib::patchManager::GroupType::Favourites,
		jucePluginEditorLib::patchManager::GroupType::MidiBanks,
		jucePluginEditorLib::patchManager::GroupType::LocalStorage,
		jucePluginEditorLib::patchManager::GroupType::Factory,
		jucePluginEditorLib::patchManager::GroupType::DataSources,
	};

	static constexpr size_t g_sysexHeaderSize = 9;		// F0 + 8 header bytes
	static constexpr size_t g_programDumpSize = 296;	// SN2 program dump size
	static constexpr size_t g_programDumpMinSize = 100;	// minimum to accept (older models may differ)
	static constexpr size_t g_nameOffset = 9;			// first name byte in sysex
	static constexpr size_t g_nameLength = 16;
	static constexpr size_t g_categoryOffset = 26;		// sysex[26] = data byte 17 = category

	static bool isValidNovaModel(const uint8_t _model)
	{
		return _model == static_cast<uint8_t>(nova::SysexByte::SynthSn1)
			|| _model == static_cast<uint8_t>(nova::SysexByte::SynthNova)
			|| _model == static_cast<uint8_t>(nova::SysexByte::SynthSn2Keyboard5Oct)
			|| _model == static_cast<uint8_t>(nova::SysexByte::SynthNovaKeyboard4Oct)
			|| _model == static_cast<uint8_t>(nova::SysexByte::SynthSn2Rack);
	}

	static bool isValidNovaHeader(const pluginLib::patchDB::Data& _data, const size_t _offset = 0)
	{
		if(_offset + 6 > _data.size())
			return false;

		return _data[_offset] == 0xf0
			&& _data[_offset + 1] == static_cast<uint8_t>(nova::SysexByte::ManufacturerIdA)
			&& _data[_offset + 2] == static_cast<uint8_t>(nova::SysexByte::ManufacturerIdB)
			&& _data[_offset + 3] == static_cast<uint8_t>(nova::SysexByte::ManufacturerIdC)
			&& _data[_offset + 4] == static_cast<uint8_t>(nova::SysexByte::NovaFamily)
			&& isValidNovaModel(_data[_offset + 5]);
	}

	static std::string romBankName(const nova::Rom::PresetBank& _bank)
	{
		switch(_bank.type)
		{
		case nova::Rom::PresetBankType::Performance: return std::string("Performance Bank ") + _bank.letter;
		case nova::Rom::PresetBankType::DrumMap:     return std::string("Drum Map ") + _bank.letter;
		case nova::Rom::PresetBankType::Program:
		default:                                     return std::string("Program Bank ") + _bank.letter;
		}
	}

	PatchManager::PatchManager(NovaAudioProcessor& _processor)
	: jucePluginEditorLib::patchManager::PatchManager(_processor, g_groupTypes)
	, m_processor(_processor)
	, m_controller(static_cast<Controller&>(_processor.getController()))
	{
		startLoaderThread();

		// Group patches by their kind (Program / Performance / Arrangement) under a "Type" filter.
		setTagTypeName(pluginLib::patchDB::TagType::CustomC, "Type");
		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomC);

		// Expose the factory presets stored in the ROM flash as read-only Factory banks: those of the ROM the device
		// runs, and those of another ROM once it gets selected.
		m_onRomChanged.set(m_processor.evFirmwareChanged, [this](uint32_t)
		{
			addRomPatches(m_processor.getSelectedRom());
		});
	}

	void PatchManager::addRomPatches(const nova::Rom* _rom)
	{
		// As Osirus does: the banks of the previous ROM go first. Adding a bank that exists already does nothing, it
		// would keep the presets of the other ROM.
		for(const auto& ds : m_romDataSources)
			removeDataSource(ds);
		m_romDataSources.clear();

		std::vector<nova::Rom::PresetBank> banks;
		if(!_rom || !_rom->isValid() || !_rom->getPresets(banks))
			banks.clear();

		for(uint32_t bank = 0; bank < static_cast<uint32_t>(banks.size()); ++bank)
		{
			const auto& romBank = banks[bank];

			pluginLib::patchDB::DataSource ds;
			ds.type = pluginLib::patchDB::SourceType::Rom;
			ds.bank = bank;
			// Drum-map banks carry the device's real Bank Select LSB (CC32 18-25) so program-change
			// routing lines up with the hardware; program/performance banks keep the sequential index.
			ds.midiBankNumber = romBank.type == nova::Rom::PresetBankType::DrumMap
				? static_cast<uint32_t>(nova::BankSelectLsb::DrumMapA) + (romBank.letter - 'A')
				: bank;
			ds.name = romBankName(romBank);
			m_romDataSources.push_back(ds);
		}

		{
			// Removing and adding data sources is queued on the loader thread, so loadRomData sees these banks by
			// the time it loads the ones added below
			std::lock_guard lock(m_romBanksMutex);
			m_romBanks = std::move(banks);
		}

		for(const auto& ds : m_romDataSources)
			addDataSource(ds);
	}

	bool PatchManager::requestPatchForPart(pluginLib::patchDB::Data& _data, const uint32_t _part, const uint64_t _userData)
	{
		if(_userData == g_userDataArrangement)
		{
			// Arrangement = the current performance (multi setup) followed by all 8 part programs.
			const auto perf = m_controller.getPerformanceEditBuffer();
			if(perf.empty())
				return false;

			_data.assign(perf.begin(), perf.end());
			for(uint8_t i = 0; i < m_controller.getPartCount(); ++i)
			{
				const auto prog = m_controller.createProgramDump(i);
				_data.insert(_data.end(), prog.begin(), prog.end());
			}
			return true;
		}

		// Hand the current program (main + extended dump) to the save flow so the Write button can
		// store the edit buffer into a user bank. initializePatch() accepts this main(+ext) layout.
		_data = m_controller.createProgramDump(static_cast<uint8_t>(_part));
		return !_data.empty();
	}

	bool PatchManager::loadRomData(pluginLib::patchDB::DataList& _results, uint32_t _bank, uint32_t _program)
	{
		std::lock_guard lock(m_romBanksMutex);

		if(_bank >= m_romBanks.size())
			return false;

		for(const auto& preset : m_romBanks[_bank].presets)
			_results.emplace_back(preset.begin(), preset.end());

		return true;
	}

	pluginLib::patchDB::PatchPtr PatchManager::initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName)
	{
		// Accept main-only (296) or main+extended (296+98=394) or other Nova sizes
		if(_sysex.size() < g_programDumpMinSize)
			return {};

		if(!isValidNovaHeader(_sysex))
			return {};

		const auto patchType = detectPatchType(_sysex);

		// Performance / Arrangement: name lives in the performance header (no buffer byte). Tag by kind.
		if(patchType == PatchType::Performance || patchType == PatchType::Arrangement)
		{
			auto patch = std::make_shared<pluginLib::patchDB::Patch>();
			patch->name = nova::readName(_sysex.data(), _sysex.size(), nova::Sysex::PerfDataStart);
			if(patch->name.empty())
				patch->name = _defaultPatchName.empty() ? "Performance" : _defaultPatchName;
			patch->tags.add(pluginLib::patchDB::TagType::CustomC,
				patchType == PatchType::Performance ? "Performance" : "Arrangement");
			patch->sysex = std::move(_sysex);

			const auto dataSize = patch->sysex.size() - g_sysexHeaderSize - 1;
			const juce::MD5 md5(patch->sysex.data() + g_sysexHeaderSize, dataSize);
			static_assert(sizeof(juce::MD5) >= sizeof(pluginLib::patchDB::PatchHash));
			memcpy(patch->hash.data(), md5.getChecksumDataArray(), std::size(patch->hash));
			return patch;
		}

		// Anything that is not a program dump (0x00) is rejected here.
		if(patchType != PatchType::Program)
			return {};

		auto name = nova::readName(_sysex.data(), _sysex.size(), g_nameOffset);

		if(name.empty())
			name = _defaultPatchName;

		auto patch = std::make_shared<pluginLib::patchDB::Patch>();
		patch->sysex = std::move(_sysex);
		patch->name = name;
		patch->tags.add(pluginLib::patchDB::TagType::CustomC, "Program");

		// Extract program number from buffer byte
		patch->program = patch->sysex[8];

		// Compute hash over the data portion (skip header and trailing F7)
		const auto dataSize = patch->sysex.size() - g_sysexHeaderSize - 1;
		const juce::MD5 md5(patch->sysex.data() + g_sysexHeaderSize, dataSize);
		static_assert(sizeof(juce::MD5) >= sizeof(pluginLib::patchDB::PatchHash));
		memcpy(patch->hash.data(), md5.getChecksumDataArray(), std::size(patch->hash));

		return patch;
	}

	pluginLib::patchDB::Data PatchManager::applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const
	{
		auto sysex = _patch->sysex;

		// Write the (possibly renamed) patch name into the first dump message. Programs store it at offset 9
		// (after the buffer byte), performances at offset 8 (no buffer byte). Nova dumps carry no checksum.
		const auto name = _patch->getName();
		if(!name.empty())
		{
			const auto type = detectPatchType(sysex);
			const size_t nameOffset = (type == PatchType::Performance || type == PatchType::Arrangement)
				? nova::Sysex::PerfDataStart
				: g_nameOffset;

			if(sysex.size() >= nameOffset + g_nameLength)
				nova::writeName(sysex.data(), sysex.size(), nameOffset, name);
		}

		return sysex;
	}

	bool PatchManager::activatePatch(const pluginLib::patchDB::PatchPtr& _patch, const uint32_t _part)
	{
		if(!_patch || _patch->sysex.empty())
			return false;

		// A patch from a factory drum-map bank selects that whole drum map on the device (bank select +
		// program change) so all 50 sounds play, one per key - instead of loading its single sound into the
		// edit buffer, which would play that one sound across the entire keyboard. In a performance the map is
		// assigned to the target part only (drums on that part's channel), leaving the other parts untouched.
		if(const auto src = _patch->source.lock())
		{
			char drumMapLetter = 0;

			if(src->type == pluginLib::patchDB::SourceType::Rom)
			{
				std::lock_guard lock(m_romBanksMutex);
				if(src->bank < m_romBanks.size() && m_romBanks[src->bank].type == nova::Rom::PresetBankType::DrumMap)
					drumMapLetter = m_romBanks[src->bank].letter;
			}

			if(drumMapLetter)
			{
				const auto mapIndex = static_cast<uint8_t>(drumMapLetter - 'A');
				const auto slot = static_cast<uint8_t>(_patch->program);
				if(m_controller.isPerformanceMode())
				{
					// The part keeps the program it holds when the performance names a map for it, so it gets the
					// sound shown for the map first, as on the synth
					const auto part = static_cast<uint8_t>(_part);
					m_controller.sendProgramToDevice(applyModifications(_patch, pluginLib::FileType::Empty, pluginLib::ExportType::EmuHardware), part);
					m_controller.selectDrumMapForPart(mapIndex, slot, part);
				}
				else
				{
					m_controller.selectDrumMap(mapIndex, slot);
				}
				// Re-fetch so the editor panel reflects the now-focused drum program, exactly as loading a
				// normal program does - otherwise the panel keeps showing the previous program's values.
				m_controller.requestCurrentProgramDump();
				return true;
			}
		}

		const auto sysex = applyModifications(_patch, pluginLib::FileType::Empty, pluginLib::ExportType::EmuHardware);

		switch(detectPatchType(sysex))
		{
		case PatchType::Performance:
		case PatchType::Arrangement:
			return activateArrangement(sysex);
		case PatchType::Program:
		default:
			return activateProgram(sysex, _part);
		}
	}

	bool PatchManager::parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data, const std::string& _filename)
	{
		if(parseNovaControlPresets(_results, _data, m_controller))
			return true;

		// Split file into individual sysex messages
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::extractSysexFromData(messages, _data);

		auto isNova = [](const pluginLib::patchDB::Data& _m)
		{
			return _m.size() > nova::SysexIndex::MessageType && isValidNovaHeader(_m);
		};
		auto msgType = [](const pluginLib::patchDB::Data& _m)
		{
			return _m[nova::SysexIndex::MessageType];
		};
		// The arp and extended blocks that complete a performance
		auto isPerformanceBlock = [&](const pluginLib::patchDB::Data& _m)
		{
			return msgType(_m) == static_cast<uint8_t>(nova::SysexMessageType::PerformanceArpDump) ||
				msgType(_m) == static_cast<uint8_t>(nova::SysexMessageType::PerformanceDumpExtended);
		};
		auto isPartProgram = [&](const pluginLib::patchDB::Data& _m)
		{
			if(!isNova(_m) || _m.size() <= nova::SysexIndex::Buffer)
				return false;
			if(_m[nova::SysexIndex::Buffer] >= nova::Sysex::PerfPartCount)
				return false;
			const auto type = msgType(_m);
			return type == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpToBuffer)
				|| type == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpExtended);
		};

		// Decided before the slot dumps below take the edit buffer form: a backup has programs next to its performances
		// too, but they are not those of its parts
		std::vector<bool> partProgram(messages.size());
		for(size_t i = 0; i < messages.size(); ++i)
			partProgram[i] = isPartProgram(messages[i]);

		// The program dumps for the parts of one performance that start at _first: the parts come in ascending order, a main
		// with its extended dump. What follows belongs to something else, a program of its own for example. Returns the
		// index behind the last one, and in _parts how many parts there are
		auto findPartPrograms = [&](const size_t _first, size_t& _parts)
		{
			_parts = 0;
			int part = -1;
			auto i = _first;
			while(i < messages.size() && partProgram[i] && msgType(messages[i]) == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpToBuffer))
			{
				const auto p = messages[i][nova::SysexIndex::Buffer];
				if(p <= part)
					break;
				part = p;
				++_parts;
				++i;
				if(i < messages.size() && partProgram[i] && messages[i][nova::SysexIndex::Buffer] == p &&
					msgType(messages[i]) == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpExtended))
					++i;
			}
			return i;
		};

		auto isPerformance = [&](const size_t _index)
		{
			return isNova(messages[_index]) && msgType(messages[_index]) == static_cast<uint8_t>(nova::SysexMessageType::PerformanceDump);
		};

		// The programs in front of a performance if they are those of its parts: all of them (the Nova II has six). A
		// hardware dump carries them that way. Returns the index of the first one, _performance if there are none
		auto findProgramsBefore = [&](const size_t _performance)
		{
			for(auto first = _performance; first > 0 && partProgram[first - 1];)
			{
				--first;
				size_t parts;
				if(messages[first][nova::SysexIndex::Buffer] == 0 && findPartPrograms(first, parts) == _performance && parts >= 6)
					return first;
			}
			return _performance;
		};

		// The hardware dumps a performance as the programs of its parts followed by the performance, while an
		// arrangement of ours - exported, or from the ROM - puts the performance first. A file is of the first kind if its
		// first performance has the programs of its parts in front and none follow its last one.
		bool programsFirst = false;
		{
			size_t first = messages.size(), last = 0;
			for(size_t i = 0; i < messages.size(); ++i)
			{
				if(!isPerformance(i))
					continue;
				first = std::min(first, i);
				last = i;
			}
			if(first < messages.size() && findProgramsBefore(first) < first)
			{
				auto next = last + 1;
				while(next < messages.size() && isNova(messages[next]) && isPerformanceBlock(messages[next]))
					++next;
				programsFirst = next >= messages.size() || !partProgram[next];
			}
		}

		// Hardware bank / soundset dumps address a memory slot rather than the edit buffer: they use their own
		// message type and carry the slot address in front of the data. A program dump is one byte longer (the
		// destination type at [8], the program number at [9]); a performance dump is two (bank at [8], slot at
		// [9]) because its edit-buffer form has no address byte at all. Retype them to the edit-buffer form the
		// rest of the pipeline understands and drop the address bytes. Each row is gated on the exact size so a
		// genuine arp-pattern dump (also type 0x02, different length) is never touched - this is what makes
		// third-party soundset and performance-bank .syx/.mid load.
		struct SlotDump
		{
			uint8_t slotType;
			nova::SysexMessageType bufferType;
			size_t bufferSize;
			size_t addressBytes;
		};

		static constexpr SlotDump g_slotDumps[] =
		{
			{0x02, nova::SysexMessageType::ProgramDumpToBuffer    , nova::Sysex::ProgramMainSysexSize, 1},
			{0x1f, nova::SysexMessageType::ProgramDumpExtended    , nova::Sysex::ProgramExtSysexSize , 1},
			{0x07, nova::SysexMessageType::PerformanceDump        , nova::Sysex::PerfMainSysexSize   , 2},
			{0x1c, nova::SysexMessageType::PerformanceArpDump     , nova::Sysex::PerfArpSysexSize    , 2},
			{0x21, nova::SysexMessageType::PerformanceDumpExtended, nova::Sysex::PerfExtSysexSize    , 2},
		};

		// The programs of a backup by the slot they come from, bank byte << 7 | slot -> message index. The bank byte
		// counts the way a performance part names the bank of its program, from BankSelectLsb::ProgBankA. Drum maps are
		// dumped as programs too, from DrumMapA on; a part playing one does not play that single sound.
		std::map<uint32_t, size_t> programSlots;

		for(size_t i = 0; i < messages.size(); ++i)
		{
			auto& m = messages[i];

			if(!isValidNovaHeader(m) || m.size() <= nova::SysexIndex::Buffer)
				continue;

			for(const auto& slot : g_slotDumps)
			{
				if(m[nova::SysexIndex::MessageType] != slot.slotType || m.size() != slot.bufferSize + slot.addressBytes)
					continue;

				const auto bank = m[nova::SysexIndex::Buffer];
				const bool programBank = bank >= static_cast<uint8_t>(nova::BankSelectLsb::ProgBankA) &&
					bank < static_cast<uint8_t>(nova::BankSelectLsb::DrumMapA);
				if(slot.bufferType == nova::SysexMessageType::ProgramDumpToBuffer && programBank)
					programSlots[bank << 7 | m[nova::SysexIndex::Buffer + 1]] = i;

				m[nova::SysexIndex::MessageType] = static_cast<uint8_t>(slot.bufferType);
				m.erase(m.begin() + nova::SysexIndex::Buffer, m.begin() + nova::SysexIndex::Buffer + slot.addressBytes);
				break;
			}
		}

		bool found = false;

		for(size_t i = 0; i < messages.size(); ++i)
		{
			const auto& msg = messages[i];

			if(!isNova(msg))
				continue;

			const auto type = msgType(msg);

			// Performance main: gather the performance (arp/ext) and the programs of its parts into one compound
			// patch, the performance first whatever order the file has them in.
			if(type == static_cast<uint8_t>(nova::SysexMessageType::PerformanceDump))
			{
				// Only what belongs to this performance: its arp and extended blocks, plus the programs of its parts that
				// make it an arrangement. A performance bank ends with blocks that belong to nobody here (arp patterns, the
				// globals), and a user bank goes on with other patches.
				const auto perfIndex = i;

				pluginLib::patchDB::Data sysex(msg.begin(), msg.end());
				const auto add = [&](const size_t _begin, const size_t _end)
				{
					for(auto j = _begin; j < _end; ++j)
						sysex.insert(sysex.end(), messages[j].begin(), messages[j].end());
				};

				while(i + 1 < messages.size() && isNova(messages[i + 1]) && isPerformanceBlock(messages[i + 1]))
					++i;
				add(perfIndex + 1, i + 1);

				bool hasPrograms;
				if(programsFirst)
				{
					const auto first = findProgramsBefore(perfIndex);
					hasPrograms = first < perfIndex;
					add(first, perfIndex);
				}
				else
				{
					size_t parts;
					const auto end = findPartPrograms(i + 1, parts);
					hasPrograms = parts > 0;
					add(i + 1, end);
					i = end - 1;
				}

				// A backup of the whole synth holds the programs its performances name. Add them, each addressed to
				// its part, so the performance plays what it played on the synth it came from. Parts left without one
				// get the program at the same slot of the ROM when the performance loads (activateArrangement).
				const bool addPrograms = !hasPrograms && msg.size() >= nova::Sysex::PerfMainSysexSize;

				for(uint8_t part = 0; addPrograms && part < nova::Sysex::PerfPartCount; ++part)
				{
					const auto* p = &msg[nova::Sysex::PerfDataStart + nova::Sysex::PerfHdrSize +
						part * nova::Sysex::PerfPartSize];
					const auto it = programSlots.find(
						p[nova::PerfPartOffset::ProgramBank] << 7 | p[nova::PerfPartOffset::ProgramNumber]);
					if(it == programSlots.end())
						continue;

					auto addToPart = [&](const synthLib::SysexBuffer& _dump)
					{
						const auto start = sysex.size();
						sysex.insert(sysex.end(), _dump.begin(), _dump.end());
						sysex[start + nova::SysexIndex::Buffer] = part;
					};

					addToPart(messages[it->second]);

					const auto ext = it->second + 1;
					if(ext < messages.size() && isNova(messages[ext]) &&
					   msgType(messages[ext]) == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpExtended))
						addToPart(messages[ext]);
				}

				_results.push_back(std::move(sysex));
				found = true;
				continue;
			}

			if(type != static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpToBuffer))
				continue;

			// Main program dump — concatenate with following extended block if present
			pluginLib::patchDB::Data sysex(msg.begin(), msg.end());

			if(i + 1 < messages.size() && isNova(messages[i + 1]) &&
			   msgType(messages[i + 1]) == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpExtended))
			{
				const auto& ext = messages[i + 1];
				sysex.insert(sysex.end(), ext.begin(), ext.end());
				++i;
			}

			_results.push_back(std::move(sysex));
			found = true;
		}

		if(found)
			return true;

		return jucePluginEditorLib::patchManager::PatchManager::parseFileData(_results, _data, _filename);
	}

	bool PatchManager::step(const uint32_t _part, const int _offset)
	{
		if(_offset < 0 ? selectPrevPreset(_part) : selectNextPreset(_part))
			return true;

		// Nothing selected to step from - a new instance, a restored project, a patch from a search that found only it:
		// continue from what the display shows, as the hardware does, wrapping within the bank like the bank's list
		const auto& shown = m_controller.getDisplayedPatch();
		if(!shown)
			return false;

		size_t bank = m_romDataSources.size();
		int count = 0;
		{
			std::lock_guard lock(m_romBanksMutex);
			for(size_t b = 0; b < m_romBanks.size() && b < m_romDataSources.size(); ++b)
			{
				if(m_romBanks[b].type == shown->type && m_romBanks[b].letter == shown->bank)
				{
					bank = b;
					count = static_cast<int>(m_romBanks[b].presets.size());
					break;
				}
			}
		}
		if(bank >= m_romDataSources.size() || !count)
			return false;

		// found by the MIDI bank of the bank's data source, which the user may have changed
		const auto ds = getDataSource(m_romDataSources[bank]);
		if(!ds || ds->midiBankNumber == pluginLib::patchDB::g_invalidMidiBankNumber)
			return false;

		const auto program = ((shown->number + _offset) % count + count) % count;
		return loadProgramChange(_part, ds->midiBankNumber, static_cast<uint32_t>(program));
	}

	PatchManager::PatchType PatchManager::detectPatchType(const pluginLib::patchDB::Data& _sysex) const
	{
		if(_sysex.size() <= nova::SysexIndex::MessageType || !isValidNovaHeader(_sysex))
			return PatchType::Invalid;

		const auto type = _sysex[nova::SysexIndex::MessageType];

		if(type == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpToBuffer))
			return PatchType::Program;

		if(type != static_cast<uint8_t>(nova::SysexMessageType::PerformanceDump))
			return PatchType::Invalid;

		// Performance main present: an Arrangement if any per-part program dump follows, else a Performance.
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, _sysex);

		for(const auto& m : messages)
		{
			if(m.size() > nova::SysexIndex::MessageType && isValidNovaHeader(m) &&
			   m[nova::SysexIndex::MessageType] == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpToBuffer))
				return PatchType::Arrangement;
		}

		return PatchType::Performance;
	}

	bool PatchManager::activateProgram(const pluginLib::patchDB::Data& _sysex, const uint32_t _part)
	{
		// If a drum map is active, leave it first - otherwise the device (in performance mode the part) stays in
		// drum mode and the program we send is never heard.
		m_controller.exitDrumMode(static_cast<uint8_t>(_part));
		m_controller.sendProgramToDevice(_sysex, static_cast<uint8_t>(_part));
		// Refresh the editor parameters from the device: request the current dump (the single program, or
		// in performance mode the whole performance which the device answers with all 8 part programs) so
		// the controller's parameters update to the just-loaded patch.
		m_controller.requestCurrentProgramDump();
		return true;
	}

	bool PatchManager::activateArrangement(const pluginLib::patchDB::Data& _compound)
	{
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, _compound);

		if(messages.empty())
			return false;

		// Switch to performance mode first: sendProgramToDevice only routes to a specific part while in
		// performance mode (program mode addresses the single active program via AutoDetect).
		m_controller.setPlayMode(true);

		auto isProgramMain = [](const pluginLib::patchDB::Data& _m)
		{
			return _m.size() > nova::SysexIndex::MessageType && isValidNovaHeader(_m) &&
				_m[nova::SysexIndex::MessageType] == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpToBuffer);
		};

		// Leading messages (performance main + arp/ext) make up the performance; send them together.
		pluginLib::patchDB::Data perf;
		size_t i = 0;
		for(; i < messages.size() && !isProgramMain(messages[i]); ++i)
			perf.insert(perf.end(), messages[i].begin(), messages[i].end());

		if(!perf.empty())
			m_controller.sendPerformance(perf);

		// A performance names a program for every part but carries none of them, so loading the dump alone leaves
		// the parts on whatever they played before - it does not sound like the performance at all (BUG-10333). On
		// the hardware a part pulls the program it names out of the synth's own memory. The parts the patch brings
		// no program for do the same here, from the ROM.
		const auto* rom = m_processor.getSelectedRom();

		if(rom && rom->isValid() && messages[0].size() >= nova::Sysex::PerfMainSysexSize &&
		   messages[0][nova::SysexIndex::MessageType] == static_cast<uint8_t>(nova::SysexMessageType::PerformanceDump))
		{
			std::vector<uint8_t> romPrograms;
			rom->appendPerformancePartPrograms(romPrograms, messages[0].data() + nova::Sysex::PerfDataStart);
			synthLib::MidiToSysex::splitMultipleSysex(messages,
				pluginLib::patchDB::Data(romPrograms.begin(), romPrograms.end()));
		}

		// Program dumps (main 0x00 [+ extended 0x1E]) load into the part their buffer byte names. A part that plays
		// no program, a drum map for one, leaves a gap, and loading the rest into consecutive parts would shift them.
		// Programs not addressed to a part fill the parts in order.
		std::array<bool, nova::Sysex::PerfPartCount> loaded{};
		uint8_t next = 0;
		for(; i < messages.size(); ++i)
		{
			if(!isProgramMain(messages[i]))
				continue;

			const auto buffer = messages[i][nova::SysexIndex::Buffer];
			const auto part = buffer < loaded.size() ? buffer : next;

			pluginLib::patchDB::Data prog(messages[i].begin(), messages[i].end());

			if(i + 1 < messages.size() && messages[i + 1].size() > nova::SysexIndex::MessageType &&
			   isValidNovaHeader(messages[i + 1]) &&
			   messages[i + 1][nova::SysexIndex::MessageType] == static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpExtended))
			{
				const auto& ext = messages[i + 1];
				prog.insert(prog.end(), ext.begin(), ext.end());
				++i;
			}

			if(part >= loaded.size() || loaded[part])
				continue;

			m_controller.sendProgramToDevice(prog, static_cast<uint8_t>(part));
			loaded[part] = true;
			next = static_cast<uint8_t>(part + 1);
		}

		// Refresh the editor parameters once the whole arrangement is in place.
		m_controller.requestCurrentProgramDump();
		return true;
	}
}
