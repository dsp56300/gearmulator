#include "PatchManager.h"

#include <algorithm>

#include "VirusController.h"
#include "VirusProcessor.h"

#include "jucePluginLib/filetype.h"
#include "jucePluginLib/patchdb/datasource.h"

#include "virusLib/microcontroller.h"
#include "virusLib/device.h"
#include "virusLib/midiFileToRomData.h"

#include "synthLib/midiToSysex.h"

#include "juce_cryptography/hashing/juce_MD5.h"

#include "synthLib/sounddiverLibLoader.h"

namespace virus
{
	class Controller;
}

namespace genericVirusUI
{
	namespace
	{
		// The firmware upgrades a single of an older version when it is sent to it and keeps the upgraded one in its edit
		// buffer: the version and the values below change, those of a version 6 single are set to fixed defaults. Measured
		// on the A, B and C firmwares with all of their ROM singles. The values of the older versions are partly
		// converted, and fewer singles of them were measured. The TI firmware converts most of pages 6E and 6F of its
		// singles of versions 8 and 9 and changes six values of pages A and B.
		constexpr uint8_t g_upgradedFromVersion6B[] = {45, 46, 51, 52, 93, 94, 103, 104, 105, 106, 107, 108, 109, 110, 111,
			126};

		constexpr uint8_t g_upgradedFromOlderA[] = {4, 11, 21, 38, 39, 71, 83, 104, 109, 112, 119};
		constexpr uint8_t g_upgradedFromOlderB[] = {2, 5, 17, 20, 25, 42, 43, 44, 45, 46, 51, 52, 58, 62, 79, 80, 81, 82, 83,
			84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 103, 104, 105, 106, 107, 108, 109, 110, 111, 123,
			124, 126};

		constexpr uint8_t g_upgradedTiA[] = {50, 103, 104};
		constexpr uint8_t g_upgradedTiB[] = {0, 15, 127};

		template<size_t N> bool contains(const uint8_t (&_values)[N], const uint8_t _value)
		{
			return std::find(std::begin(_values), std::end(_values), _value) != std::end(_values);
		}

		// whether the firmware may change this value when it upgrades a single of version _olderVersion
		bool isChangedByUpgrade(const uint8_t _page, const uint8_t _index, const uint8_t _olderVersion)
		{
			if (_olderVersion >= virusLib::PresetVersion::D2)
				return false;

			if (_olderVersion >= virusLib::PresetVersion::D)
			{
				switch (_page)
				{
				case virusLib::PAGE_A:	return contains(g_upgradedTiA, _index);
				case virusLib::PAGE_B:	return contains(g_upgradedTiB, _index);
				case virusLib::PAGE_6E:
				case virusLib::PAGE_6F:	return true;
				default:				return false;
				}
			}

			if (_olderVersion >= virusLib::PresetVersion::C)
				return false;

			if (_olderVersion >= virusLib::PresetVersion::B)
				return _page == virusLib::PAGE_B && contains(g_upgradedFromVersion6B, _index);

			if (_page == virusLib::PAGE_A)
				return contains(g_upgradedFromOlderA, _index);
			return _page == virusLib::PAGE_B && contains(g_upgradedFromOlderB, _index);
		}

		// Arrangement detection: scan for a DUMP_MULTI immediately followed by
		// 16 consecutive DUMP_SINGLE messages and merge each such sequence into
		// one compound patch. Works for single-arrangement files AND user-bank
		// files that store multiple patches (and possibly multiple arrangements)
		// as concatenated sysex messages.
		bool mergeArrangements(pluginLib::patchDB::DataList& _results)
		{
			auto isMulti = [](const pluginLib::patchDB::Data& _d)
			{
				return _d.size() >= 10 && _d[6] == virusLib::SysexMessageType::DUMP_MULTI;
			};
			auto isSingle = [](const pluginLib::patchDB::Data& _d)
			{
				return _d.size() >= 10 && _d[6] == virusLib::SysexMessageType::DUMP_SINGLE;
			};

			pluginLib::patchDB::DataList merged;
			merged.reserve(_results.size());

			for (size_t i = 0; i < _results.size();)
			{
				if (isMulti(_results[i]) && i + 16 < _results.size())
				{
					bool allSingles = true;
					for (size_t j = 1; j <= 16; ++j)
					{
						if (!isSingle(_results[i + j]))
						{
							allSingles = false;
							break;
						}
					}

					if (allSingles)
					{
						pluginLib::patchDB::Data compound = _results[i];
						for (size_t j = 1; j <= 16; ++j)
							compound.insert(compound.end(), _results[i + j].begin(), _results[i + j].end());
						merged.emplace_back(std::move(compound));
						i += 17;
						continue;
					}
				}
				merged.emplace_back(std::move(_results[i]));
				++i;
			}

			_results = std::move(merged);

			return !_results.empty();
		}
	}

	PatchManager::PatchManager(virus::VirusProcessor& _processor)
		: jucePluginEditorLib::patchManager::PatchManager(_processor)
		, m_controller(static_cast<virus::Controller&>(_processor.getController()))
		, m_processor(_processor)
		, m_onRomChanged(_processor.evFirmwareChanged)
	{
		setTagTypeName(pluginLib::patchDB::TagType::CustomA, "Virus Model");
		setTagTypeName(pluginLib::patchDB::TagType::CustomB, "Virus Features");
		setTagTypeName(pluginLib::patchDB::TagType::CustomC, "Type");

		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomA);
		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomB);
		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomC);

		startLoaderThread();

		// RAM banks are populated via MIDI when the controller receives them
		m_controller.onRomPatchReceived = [this](const virusLib::BankNumber _bank, const uint32_t _program)
		{
			if (_bank == virusLib::BankNumber::EditBuffer)
				return;

			const auto index = virusLib::toArrayIndex(_bank);

			// Only handle RAM banks (A and B = indices 0 and 1)
			if (index >= 2)
				return;

			const auto& banks = m_controller.getSinglePresets();

			if (index < banks.size() && _program == banks[index].size() - 1)
			{
				updateRamBank(index);
				// a refresh keeps the data source, with the MIDI bank number the user gave it
				const auto ds = createDataSource(index);
				if (const auto existing = getDataSource(ds))
					refreshDataSource(existing);
				else
					addDataSource(ds);
			}
		};

		// Add RAM banks that were already populated before the PatchManager was created
		{
			const auto& banks = m_controller.getSinglePresets();
			for (uint32_t i = 0; i < 2 && i < banks.size(); ++i)
			{
				if (!banks[i][0].data.empty())
				{
					updateRamBank(i);
					addDataSource(createDataSource(i));
				}
			}
		}

		if (virusLib::isTIFamily(m_processor.getModel()))
		{
			addRomPatches();
		}
		else
		{
			// Initial ROM patches are added by the retained event, subsequent changes refresh
			m_onRomChanged = [this](uint32_t)
			{
				addRomPatches();
			};
		}
	}

	PatchManager::~PatchManager()
	{
		m_controller.onRomPatchReceived = {};
	}

	bool PatchManager::loadRomData(pluginLib::patchDB::DataList& _results, const uint32_t _bank, const uint32_t _program)
	{
		if (_bank == g_arrangementBank)
			return loadRomArrangements(_results, _program);

		// RAM banks (0, 1) are loaded from live controller data (populated via MIDI)
		if (_bank < 2)
			return loadRamBankData(_results, _bank, _program);

		// ROM banks (2+) are loaded directly from ROM
		return loadRomBankData(_results, _bank - 2, _program);
	}

	bool PatchManager::loadRamBankData(pluginLib::patchDB::DataList& _results, const uint32_t _bank, const uint32_t _program)
	{
		if (_bank >= m_ramBanks.size())
			return false;

		std::lock_guard lock(m_ramBanksMutex);

		const auto& bank = m_ramBanks[_bank];

		if (_program != pluginLib::patchDB::g_invalidProgram)
		{
			if (_program >= bank.size())
				return false;
			const auto& s = bank[_program];
			if (s.empty())
				return false;
			_results.push_back(s);
		}
		else
		{
			_results.reserve(bank.size());
			for (const auto& patch : bank)
			{
				if (!patch.empty())
					_results.push_back(patch);
			}
		}
		return !_results.empty();
	}

	void PatchManager::updateRamBank(const uint32_t _bank)
	{
		if (_bank >= m_ramBanks.size())
			return;

		const auto& singles = m_controller.getSinglePresets();

		std::vector<pluginLib::patchDB::Data> bank;

		if (_bank < singles.size())
		{
			bank.reserve(singles[_bank].size());
			for (const auto& patch : singles[_bank])
				bank.push_back(patch.data);
		}

		std::lock_guard lock(m_ramBanksMutex);
		m_ramBanks[_bank] = std::move(bank);
	}

	bool PatchManager::loadRomBankData(pluginLib::patchDB::DataList& _results, const uint32_t _romBank, const uint32_t _program)
	{
		const auto* rom = m_processor.getSelectedRom();
		if (!rom)
			return false;

		const auto bankNumber = virusLib::fromArrayIndex(_romBank + 2);

		if (_program != pluginLib::patchDB::g_invalidProgram)
		{
			virusLib::ROMFile::TPreset preset;
			if (!rom->getSingle(static_cast<int>(_romBank), static_cast<int>(_program), preset))
				return false;
			if (virusLib::ROMFile::getSingleName(preset).size() != 10)
				return false;
			_results.push_back(virusLib::Microcontroller::createSingleDump(*rom, bankNumber, static_cast<uint8_t>(_program), preset));
		}
		else
		{
			_results.reserve(virusLib::ROMFile::getSinglesPerBank());
			for (uint8_t p = 0; p < virusLib::ROMFile::getSinglesPerBank(); ++p)
			{
				virusLib::ROMFile::TPreset preset;
				if (!rom->getSingle(static_cast<int>(_romBank), p, preset))
					continue;
				if (virusLib::ROMFile::getSingleName(preset).size() != 10)
					continue;
				_results.push_back(virusLib::Microcontroller::createSingleDump(*rom, bankNumber, p, preset));
			}
		}
		return !_results.empty();
	}

	bool PatchManager::loadRomArrangements(pluginLib::patchDB::DataList& _results, const uint32_t _program)
	{
		const auto* rom = m_processor.getSelectedRom();
		if (!rom)
			return false;

		auto tryAdd = [&](uint32_t _multiIndex)
		{
			auto compound = buildRomArrangement(*rom, _multiIndex);
			if (!compound.empty())
				_results.push_back(std::move(compound));
		};

		if (_program != pluginLib::patchDB::g_invalidProgram)
		{
			tryAdd(_program);
		}
		else
		{
			for (uint32_t i = 0; i < 128; ++i)
			{
				virusLib::ROMFile::TPreset multi;
				if (!rom->getMulti(static_cast<int>(i), multi))
					break;
				if (virusLib::ROMFile::getMultiName(multi).empty())
					break;
				tryAdd(i);
			}
		}

		return !_results.empty();
	}

	pluginLib::patchDB::Data PatchManager::buildRomArrangement(const virusLib::ROMFile& _rom, const uint32_t _multiIndex)
	{
		virusLib::ROMFile::TPreset multi;
		if (!_rom.getMulti(static_cast<int>(_multiIndex), multi))
			return {};
		if (virusLib::ROMFile::getMultiName(multi).empty())
			return {};

		// Build the Multi dump sysex; use bank A and program = multi index so the
		// dump's identifiers reflect its ROM location.
		auto multiSysex = virusLib::Microcontroller::createMultiDump(_rom, virusLib::BankNumber::A, static_cast<uint8_t>(_multiIndex), multi);
		if (multiSysex.empty())
			return {};

		pluginLib::patchDB::Data compound(multiSysex.begin(), multiSysex.end());

		// Resolve each of the 16 referenced singles and append their dumps
		for (uint8_t part = 0; part < 16; ++part)
		{
			const auto partBank = multi[virusLib::MultiDump::MD_PART_BANK_NUMBER + part];
			const auto partProgram = multi[virusLib::MultiDump::MD_PART_PROGRAM_NUMBER + part];

			// bank in the multi uses array-index form; skip empty/disabled parts
			virusLib::ROMFile::TPreset single;
			if (!_rom.getSingle(partBank, partProgram, single))
				continue;
			if (virusLib::ROMFile::getSingleName(single).empty())
				continue;

			const auto singleBank = virusLib::fromArrayIndex(partBank);
			auto singleSysex = virusLib::Microcontroller::createSingleDump(_rom, singleBank, partProgram, single);
			compound.insert(compound.end(), singleSysex.begin(), singleSysex.end());
		}

		// Only treat as a valid arrangement if all 16 singles were resolved; the
		// detection in parseFileData/initializePatch expects the 1-multi+16-singles
		// pattern. If any are missing, keep it as a plain Multi.
		synthLib::SysexBufferList msgs;
		synthLib::MidiToSysex::splitMultipleSysex(msgs, compound);
		if (msgs.size() == 17)
			return compound;

		// Fall back to just the multi
		return pluginLib::patchDB::Data(multiSysex.begin(), multiSysex.end());
	}

	PatchManager::PatchType PatchManager::detectPatchType(const pluginLib::patchDB::Data& _sysex)
	{
		if (_sysex.size() < 10)
			return PatchType::Invalid;

		const auto cmd = _sysex[6];

		if (cmd == virusLib::SysexMessageType::DUMP_SINGLE)
			return PatchType::Single;

		if (cmd != virusLib::SysexMessageType::DUMP_MULTI)
			return PatchType::Invalid;

		// Multi or Arrangement — split and count components
		synthLib::SysexBufferList msgs;
		synthLib::MidiToSysex::splitMultipleSysex(msgs, _sysex);

		if (msgs.size() == 1)
			return PatchType::Multi;

		if (msgs.size() == 17 && msgs.front()[6] == virusLib::SysexMessageType::DUMP_MULTI)
		{
			for (size_t i = 1; i < msgs.size(); ++i)
			{
				if (msgs[i].size() < 10 || msgs[i][6] != virusLib::SysexMessageType::DUMP_SINGLE)
					return PatchType::Invalid;
			}
			return PatchType::Arrangement;
		}

		return PatchType::Invalid;
	}

	std::shared_ptr<pluginLib::patchDB::Patch> PatchManager::initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName)
	{
		const auto patchType = detectPatchType(_sysex);

		if (patchType == PatchType::Multi || patchType == PatchType::Arrangement)
		{
			// Multi dump: name is 10 chars at offset 9 (sysex header) + 4 (MD_NAME_CHAR_0)
			constexpr size_t multiNameOffset = 9 + virusLib::MultiDump::MD_NAME_CHAR_0;
			constexpr size_t multiNameLength = 10;

			if (_sysex.size() < multiNameOffset + multiNameLength)
				return nullptr;

			auto patch = std::make_shared<pluginLib::patchDB::Patch>();

			std::string name(reinterpret_cast<const char*>(_sysex.data()) + multiNameOffset, multiNameLength);
			// trim trailing spaces
			while (!name.empty() && name.back() == ' ')
				name.pop_back();
			patch->name = name.empty() ? _defaultPatchName : name;

			patch->bank = _sysex[7];
			patch->program = _sysex[8];

			// Hash: skip sysex headers/footers so a renamed or relocated dump still matches
			{
				synthLib::SysexBufferList msgs;
				synthLib::MidiToSysex::splitMultipleSysex(msgs, _sysex);
				std::vector<uint8_t> temp;
				constexpr size_t frontOffset = 9;	// sysex header + bank + program
				constexpr size_t backOffset = 2;	// checksum + f7
				for (const auto& m : msgs)
				{
					if (m.size() > frontOffset + backOffset)
					{
						for (size_t i = frontOffset; i < m.size() - backOffset; ++i)
							temp.push_back(m[i]);
					}
				}
				memcpy(patch->hash.data(), juce::MD5(temp.data(), static_cast<int>(temp.size())).getChecksumDataArray(), std::size(patch->hash));
			}

			patch->tags.add(pluginLib::patchDB::TagType::CustomC,
				patchType == PatchType::Arrangement ? "Arrangement" : "Multi");

			patch->sysex = std::move(_sysex);
			return patch;
		}

		if (_sysex.size() < 267)
			return nullptr;

		const auto& c = static_cast<const virus::Controller&>(m_controller);

		pluginLib::MidiPacket::Data data;
		pluginLib::MidiPacket::AnyPartParamValues parameterValues;

		if (!c.parseSingle(data, parameterValues, _sysex))
			return nullptr;

		const auto idxVersion = c.getParameterIndexByName("Version");
		const auto idxCategory1 = c.getParameterIndexByName("Category1");
		const auto idxCategory2 = c.getParameterIndexByName("Category2");
		const auto idxUnison = c.getParameterIndexByName("Unison Mode");
//		const auto idxTranspose = c.getParameterIndexByName("Transpose");
		const auto idxArpMode = c.getParameterIndexByName("Arp Mode");
		const auto idxPhaserMix = c.getParameterIndexByName("Phaser Mix");
		const auto idxChorusMix = c.getParameterIndexByName("Chorus Mix");

		auto patch = std::make_shared<pluginLib::patchDB::Patch>();

		{
			const auto it = data.find(pluginLib::MidiDataType::Bank);
			if (it != data.end())
				patch->bank = it->second;
		}
		{
			const auto it = data.find(pluginLib::MidiDataType::Program);
			if (it != data.end())
				patch->program = it->second;
		}

		{
			constexpr auto frontOffset = 9;			// remove bank number, program number and other stuff that we don't need, first index is the patch version
			constexpr auto backOffset = 2;			// remove f7 and checksum
			const juce::MD5 md5(_sysex.data() + frontOffset, _sysex.size() - frontOffset - backOffset);

			static_assert(sizeof(juce::MD5) >= sizeof(pluginLib::patchDB::PatchHash));
			memcpy(patch->hash.data(), md5.getChecksumDataArray(), std::size(patch->hash));
		}

		patch->sysex = std::move(_sysex);

		patch->name = m_controller.getSinglePresetName(parameterValues);

		const auto version = virusLib::Microcontroller::getPresetVersion(*parameterValues[idxVersion]);
		const auto unison = *parameterValues[idxUnison];
//		const auto transpose = parameterValues.find(std::make_pair(pluginLib::MidiPacket::AnyPart, idxTranspose))->second;
		const auto arpMode = *parameterValues[idxArpMode];

		const auto category1 = *parameterValues[idxCategory1];
		const auto category2 = *parameterValues[idxCategory2];

		const auto* paramCategory1 = c.getParameter(idxCategory1, 0);
		const auto* paramCategory2 = c.getParameter(idxCategory2, 0);

		auto addCategory = [&patch, version](const uint8_t _value, const pluginLib::Parameter* _param)
		{
			if(!_value)
				return;
			const auto& values = _param->getDescription().valueList;
			if(_value >= values.texts.size())
				return;

			// Virus < TI had less categories
			if(version < virusLib::D && _value > 16)
				return;

			const auto t = _param->getDescription().valueList.valueToText(_value);
			patch->tags.add(pluginLib::patchDB::TagType::Category, t);
		};

		addCategory(category1, paramCategory1);
		addCategory(category2, paramCategory2);

		switch (version)
		{
		case virusLib::A:	patch->tags.add(pluginLib::patchDB::TagType::CustomA, "A");		break;
		case virusLib::B:	patch->tags.add(pluginLib::patchDB::TagType::CustomA, "B");		break;
		case virusLib::C:	patch->tags.add(pluginLib::patchDB::TagType::CustomA, "C");		break;
		case virusLib::D:	patch->tags.add(pluginLib::patchDB::TagType::CustomA, "TI");		break;
		case virusLib::D2:	patch->tags.add(pluginLib::patchDB::TagType::CustomA, "TI2");		break;
		}

		if(arpMode)
			patch->tags.add(pluginLib::patchDB::TagType::CustomB, "Arp");
		if(unison)
			patch->tags.add(pluginLib::patchDB::TagType::CustomB, "Unison");
		if(*parameterValues[idxPhaserMix] > 0)
			patch->tags.add(pluginLib::patchDB::TagType::CustomB, "Phaser");
		if(*parameterValues[idxChorusMix] > 0)
			patch->tags.add(pluginLib::patchDB::TagType::CustomB, "Chorus");

		patch->tags.add(pluginLib::patchDB::TagType::CustomC, "Single");
		return patch;
	}

	pluginLib::patchDB::Data PatchManager::applyModificationsSingle(const pluginLib::patchDB::PatchPtr& _patch) const
	{
		if (_patch->sysex.size() < 267)
			return _patch->sysex;

		auto result = _patch->sysex;

		// apply name
		if (!_patch->getName().empty())
		{
			for (size_t i=0; i<10; ++i)
				result[i + 249] = i >= _patch->getName().size() ? ' ' : _patch->getName()[i];
		}

		auto& bank = result[7];
		auto& program = result[8];

		// apply program
		if (_patch->program != pluginLib::patchDB::g_invalidProgram)
		{
			const auto bankOffset = _patch->program / 128;
			program = static_cast<uint8_t>(_patch->program - bankOffset * 128);
			bank += static_cast<uint8_t>(bankOffset);
		}

		// apply categories
		const uint32_t indicesCategory[] = {
			m_controller.getParameterIndexByName("Category1"),
			m_controller.getParameterIndexByName("Category2")
		};

		const pluginLib::Parameter* paramsCategory[] = {
			m_controller.getParameter(indicesCategory[0], 0),
			m_controller.getParameter(indicesCategory[1], 0)
		};

		uint8_t val0 = 0;
		uint8_t val1 = 0;

		const auto& tags = _patch->getTags(pluginLib::patchDB::TagType::Category);

		size_t i = 0;
		for (const auto& tag : tags.getAdded())
		{
			const auto categoryValue = paramsCategory[i]->getDescription().valueList.textToValue(tag);
			if(categoryValue != 0)
			{
				auto& v = i ? val1 : val0;
				v = static_cast<uint8_t>(categoryValue);
				++i;
				if (i == 2)
					break;
			}
		}

		result[249 + 11] = val0;
		result[249 + 12] = val1;

		result[265] = virusLib::Microcontroller::calcChecksum(result, 5, 265);

		if (result.size() > 267)
			result[result.size() - 2] = virusLib::Microcontroller::calcChecksum(result, 5, result.size() - 2);

		return result;
	}

	pluginLib::patchDB::Data PatchManager::applyModificationsMulti(const pluginLib::patchDB::Data& _multi, const pluginLib::patchDB::PatchPtr& _patch)
	{
		// Multi dump name is 10 chars at offset 9 (header) + 4 (MD_NAME_CHAR_0)
		constexpr size_t nameOffset = 9 + virusLib::MultiDump::MD_NAME_CHAR_0;
		constexpr size_t nameLength = 10;

		if (_multi.size() < nameOffset + nameLength + 2)
			return _multi;

		auto result = _multi;

		if (!_patch->getName().empty())
		{
			for (size_t i = 0; i < nameLength; ++i)
				result[nameOffset + i] = i >= _patch->getName().size() ? ' ' : _patch->getName()[i];
		}

		// apply bank/program at offsets 7/8
		if (_patch->program != pluginLib::patchDB::g_invalidProgram)
		{
			const auto bankOffset = _patch->program / 128;
			result[8] = static_cast<uint8_t>(_patch->program - bankOffset * 128);
			result[7] = static_cast<uint8_t>(result[7] + bankOffset);
		}

		// A multi is 256 bytes on every model, TI included, so its only checksum is the trailing one
		result[result.size() - 2] = virusLib::Microcontroller::calcChecksum(result, 5, result.size() - 2);

		return result;
	}

	pluginLib::patchDB::Data PatchManager::applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const
	{
		const auto patchType = detectPatchType(_patch->sysex);

		if (patchType == PatchType::Single)
			return applyModificationsSingle(_patch);

		if (patchType == PatchType::Multi)
			return applyModificationsMulti(_patch->sysex, _patch);

		if (patchType == PatchType::Arrangement)
		{
			// Apply name/bank/program to the Multi dump. The 16 Singles that
			// follow carry their own names/bank/program — they get sent into
			// parts on activation so they keep their original identifiers.
			synthLib::SysexBufferList msgs;
			synthLib::MidiToSysex::splitMultipleSysex(msgs, _patch->sysex);

			if (msgs.size() != 17 || msgs.front()[6] != virusLib::SysexMessageType::DUMP_MULTI)
				return _patch->sysex;

			auto multi = applyModificationsMulti(pluginLib::patchDB::Data(msgs.front().begin(), msgs.front().end()), _patch);

			pluginLib::patchDB::Data result(multi.begin(), multi.end());
			for (size_t i = 1; i < msgs.size(); ++i)
				result.insert(result.end(), msgs[i].begin(), msgs[i].end());
			return result;
		}

		return _patch->sysex;
	}

	bool PatchManager::parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data, const std::string& _filename)
	{
		// Convert SysexBuffer to std::vector<uint8_t> for SounddiverLibLoader
		std::vector<uint8_t> dataVec(_data.begin(), _data.end());
		
		if (synthLib::SounddiverLibLoader::isValidData(dataVec))
		{
			synthLib::SounddiverLibLoader sd2s(dataVec);

			const auto& results = sd2s.getResults();

			if (!results.empty())
			{
				uint8_t prog = 0;

				for (const auto & res : results)
				{
					if (res.data.size() != 250)
						continue;

					// preset, pack into sysex

					synthLib::SysexBuffer& sysex = _results.emplace_back(
						synthLib::SysexBuffer{0xf0, 0x00, 0x20, 0x33, 0x01, virusLib::OMNI_DEVICE_ID, 0x10,
							static_cast<uint8_t>(prog >> 7), static_cast<uint8_t>(prog & 0x7f)}
					);

					sysex.insert(sysex.end(), res.data.begin(), res.data.begin() + 240);

					for (size_t i=0; i<10; ++i)
						sysex.push_back(i < res.name.size() ? res.name[i] : ' ');

					sysex.insert(sysex.end(), res.data.begin() + 240, res.data.end() - 4);

					sysex.push_back(virusLib::Microcontroller::calcChecksum(sysex));
					sysex.push_back(0xf7);

					++prog;
				}

				return true;
			}
		}

		{
			std::vector<synthLib::SMidiEvent> events;
			virusLib::Device::parseTIcontrolPreset(events, _data);

			for (const auto& e : events)
			{
				if (!e.sysex.empty())
					_results.push_back(e.sysex);
			}

			if (!_results.empty())
				return mergeArrangements(_results);
		}

		if (virusLib::Device::parseVTIBackup(_results, _data))
			return true;

		bool res = virusLib::Device::parsePowercorePreset(_results, _data);
		res |= synthLib::MidiToSysex::extractSysexFromData(_results, _data);

		if(!res)
		{
			// Attempt to extract TDM plugin presets

			if (!virusLib::Device::parseTDMPreset(_results, _data, _filename))
				return false;
		}

		if(!_results.empty())
		{
			if(_data.size() > 500000)
			{
				virusLib::MidiFileToRomData romLoader;

				for (const auto& result : _results)
				{
					if(!romLoader.add(result))
						break;
				}
				if(romLoader.isComplete())
				{
					const auto& data = romLoader.getData();

					if(data.size() > 0x10000)
					{
						// presets are written to ROM address 0x50000, the second half of an OS update is therefore at 0x10000
						constexpr ptrdiff_t startAddr = 0x10000;
						ptrdiff_t addr = startAddr;
						uint32_t index = 0;

						while(addr + 0x100 <= static_cast<ptrdiff_t>(data.size()))
						{
							std::vector<uint8_t> chunk(data.begin() + addr, data.begin() + addr + 0x100);

							// validate
//							const auto idxH = chunk[2];
							const auto idxL = chunk[3];

							if(/*idxH != (index >> 7) || */idxL != (index & 0x7f))
								break;

							bool validName = true;
							for(size_t i=240; i<240+10; ++i)
							{
								if(chunk[i] < 32 || chunk[i] > 128)
								{
									validName = false;
									break;
								}
							}

							// the presets are contiguous, an invalid name ends them
							if(!validName)
								break;

							addr += 0x100;
							++index;
						}

						if(index > 0)
						{
							_results.clear();

							for(uint32_t i=0; i<index; ++i)
							{
								// pack into sysex
								synthLib::SysexBuffer& sysex = _results.emplace_back(synthLib::SysexBuffer
									{0xf0, 0x00, 0x20, 0x33, 0x01, virusLib::OMNI_DEVICE_ID, 0x10, static_cast<uint8_t>(0x01 + (i >> 7)), static_cast<uint8_t>(i & 0x7f)}
								);
								sysex.insert(sysex.end(), data.begin() + i * 0x100 + startAddr, data.begin() + i * 0x100 + 0x100 + startAddr);
								sysex.push_back(virusLib::Microcontroller::calcChecksum(sysex));
								sysex.push_back(0xf7);
							}
						}
					}
				}
			}

		}

		return mergeArrangements(_results);
	}

	bool PatchManager::requestPatchForPart(pluginLib::patchDB::Data& _data, const uint32_t _part, const uint64_t _userData)
	{
		if (_userData == g_userDataArrangement)
		{
			// Build an Arrangement compound from the cached multi edit buffer +
			// 16 part edit-buffer singles. The multi is pre-requested in
			// VirusEditor::savePreset so the cache is up to date by the time
			// the user picks a save target.
			const auto& multiBuf = m_controller.getMultiEditBuffer().data;
			if (multiBuf.empty())
				return false;

			_data.assign(multiBuf.begin(), multiBuf.end());
			for (uint8_t i = 0; i < 16; ++i)
			{
				const auto single = m_controller.createSingleDump(i, virusLib::toMidiByte(virusLib::BankNumber::EditBuffer), i);
				_data.insert(_data.end(), single.begin(), single.end());
			}
			return true;
		}

		_data = m_controller.createSingleDump(static_cast<uint8_t>(_part), virusLib::toMidiByte(virusLib::BankNumber::A), 0);
		return !_data.empty();
	}

	std::string PatchManager::verifyDropOntoPart(const pluginLib::patchDB::PatchPtr& _patch, uint32_t) const
	{
		switch (detectPatchType(_patch->sysex))
		{
		case PatchType::Arrangement:
			return "The dropped file contains an Arrangement patch. Loading it will "
				"replace the full device state: the Multi setup and all 16 Single "
				"patches in the parts will be overwritten.\n\nDo you want to load it?";
		case PatchType::Multi:
			return "The dropped file contains a Multi patch. Loading it will replace "
				"the Multi setup (part volumes, MIDI channels, FX routing, etc.) "
				"but the Single patches currently loaded in the parts will be kept."
				"\n\nDo you want to load it?";
		default:
			return {};
		}
	}

	bool PatchManager::equals(const pluginLib::patchDB::PatchPtr& _a, const pluginLib::patchDB::PatchPtr& _b) const
	{
		pluginLib::MidiPacket::Data dataA, dataB;
		pluginLib::MidiPacket::AnyPartParamValues parameterValuesA, parameterValuesB;

		if (!m_controller.parseSingle(dataA, parameterValuesA, _a->sysex) || !m_controller.parseSingle(dataB, parameterValuesB, _b->sysex))
			return false;

		if(parameterValuesA.size() != parameterValuesB.size())
			return false;

		// a single read back from the device is the upgraded one if the stored one is older: compare what both versions have
		const auto idxVersion = m_controller.getParameterIndexByName("Version");
		bool versionsDiffer = false;
		uint8_t olderVersion = 0;
		if (idxVersion < parameterValuesA.size() && parameterValuesA[idxVersion] && parameterValuesB[idxVersion])
		{
			const auto vA = *parameterValuesA[idxVersion];
			const auto vB = *parameterValuesB[idxVersion];
			versionsDiffer = vA != vB;
			olderVersion = std::min(vA, vB);
		}

		for(uint32_t i=0; i<parameterValuesA.size(); ++i)
		{
			if (versionsDiffer)
			{
				if (i == idxVersion)
					continue;
				if (const auto* p = m_controller.getParameter(i))
				{
					if (isChangedByUpgrade(p->getDescription().page, p->getDescription().index, olderVersion))
						continue;
				}
			}

			const auto& itA = parameterValuesA[i];
			const auto& itB = parameterValuesB[i];

			if(!itA)
			{
				if(itB)
					return false;
				continue;
			}

			if(!itB)
				return false;

			auto vA = *itA;
			auto vB = *itB;

			if(vA != vB)
			{
				// parameters might be out of range because some dumps have values that are out of range indeed, clamp to valid range and compare again
				const auto* param = m_controller.getParameter(i);
				if(!param)
					return false;

				if(param->getDescription().isNonPartSensitive())
					continue;

				vA = static_cast<uint8_t>(param->getDescription().range.clipValue(vA));
				vB = static_cast<uint8_t>(param->getDescription().range.clipValue(vB));

				if(vA != vB)
					return false;
			}
		}
		return true;
	}

	bool PatchManager::activatePatch(const pluginLib::patchDB::PatchPtr& _patch, const uint32_t _part)
	{
		const auto sysex = applyModifications(_patch, pluginLib::FileType::Empty, pluginLib::ExportType::EmuHardware);
		const auto type = detectPatchType(sysex);

		switch (type)
		{
		case PatchType::Multi:
			return activateMulti(sysex);
		case PatchType::Arrangement:
			return activateArrangement(sysex);
		case PatchType::Single:
			return activateSingle(sysex, _part);
		default:
			return false;
		}
	}

	bool PatchManager::activateSingle(const pluginLib::patchDB::Data& _sysex, const uint32_t _part)
	{
		return m_controller.activatePatch(_sysex, _part);
	}

	bool PatchManager::createProgramChangeEvents(std::vector<synthLib::SMidiEvent>& _events, const pluginLib::patchDB::PatchPtr&, const pluginLib::patchDB::Data& _data, const uint32_t _part) const
	{
		// a multi or an arrangement switches the play mode, which happens on the message thread
		if (detectPatchType(_data) != PatchType::Single)
			return false;

		uint8_t program;

		if (!virus::Controller::getSingleEditBufferProgram(_part, m_controller.isMultiModeAnyThread(), program))
			return false;

		synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor);
		ev.sysex = m_controller.modifySingleDump(_data, virusLib::BankNumber::EditBuffer, program);

		if (ev.sysex.empty())
			return false;

		_events.push_back(std::move(ev));
		return true;
	}

	void PatchManager::onProgramChangeLoaded(const pluginLib::patchDB::PatchPtr&, const uint32_t _part)
	{
		uint8_t program;

		if (virus::Controller::getSingleEditBufferProgram(_part, m_controller.isMultiMode(), program))
			m_controller.onSingleActivated(program);
	}

	pluginLib::patchDB::Data PatchManager::retargetMultiToEditBuffer(const pluginLib::patchDB::Data& _multi)
	{
		// Multi dump: offset 7 = bank, offset 8 = program. The microcontroller
		// only applies the multi if bank == EditBuffer; otherwise it's just
		// stored (or ignored for RAM/ROM writes).
		auto data = _multi;
		if (data.size() > 8)
		{
			data[7] = virusLib::toMidiByte(virusLib::BankNumber::EditBuffer);
			data[8] = 0;
		}
		return data;
	}

	bool PatchManager::activateMulti(const pluginLib::patchDB::Data& _multi)
	{
		m_controller.setPlayMode(virusLib::PlayMode::PlayModeMulti);
		m_controller.sendSysEx(retargetMultiToEditBuffer(_multi));
		// the parts play what the patch manager loaded, as after activateArrangement()
		for (uint8_t i = 0; i < 16; ++i)
			m_controller.setCurrentPartPresetSource(i, virus::Controller::PresetSource::Browser);
		m_controller.requestArrangement();
		return true;
	}

	bool PatchManager::activateArrangement(const pluginLib::patchDB::Data& _compound)
	{
		synthLib::SysexBufferList msgs;
		synthLib::MidiToSysex::splitMultipleSysex(msgs, _compound);

		if (msgs.size() != 17 || msgs.front()[6] != virusLib::SysexMessageType::DUMP_MULTI)
			return false;

		m_controller.setPlayMode(virusLib::PlayMode::PlayModeMulti);
		m_controller.sendSysEx(retargetMultiToEditBuffer(msgs.front()));

		for (uint8_t i = 0; i < 16; ++i)
		{
			const auto& single = msgs[i + 1];
			m_controller.modifySingleDump(single, virusLib::BankNumber::EditBuffer, i);
			m_controller.activatePatch(single, i);
		}

		m_controller.requestArrangement();
		return true;
	}

	void PatchManager::removeRomPatches()
	{
		for (const auto& ds : m_romDataSources)
			removeDataSource(ds);
		m_romDataSources.clear();
	}

	void PatchManager::addRomPatches()
	{
		removeRomPatches();

		const auto* rom = m_processor.getSelectedRom();
		if (!rom)
			return;

		const auto bankCount = rom->getNumSingleBanks();

		for (uint32_t b = 0; b < bankCount; ++b)
		{
			// Validate entire bank — stop at first invalid bank (matches Microcontroller behavior)
			bool valid = true;
			for (uint8_t p = 0; p < virusLib::ROMFile::getSinglesPerBank(); ++p)
			{
				virusLib::ROMFile::TPreset preset;
				if (!rom->getSingle(static_cast<int>(b), p, preset) || virusLib::ROMFile::getSingleName(preset).size() != 10)
				{
					valid = false;
					break;
				}
			}
			if (!valid)
				break;

			auto ds = createDataSource(b + 2);  // +2: controller index (0=RAM A, 1=RAM B, 2+=ROM)
			addDataSource(ds);
			m_romDataSources.push_back(std::move(ds));
		}

		// Add a data source for ROM arrangements if the ROM has any multis.
		// TI family ROMs only contain an "Init Multi" template (replicated 128
		// times by the loader) — not useful as factory arrangements, so skip.
		if (!rom->isTIFamily())
		{
			virusLib::ROMFile::TPreset firstMulti;
			if (rom->getMulti(0, firstMulti) && !virusLib::ROMFile::getMultiName(firstMulti).empty())
			{
				auto ds = createArrangementDataSource();
				addDataSource(ds);
				m_romDataSources.push_back(std::move(ds));
			}
		}
	}

	pluginLib::patchDB::DataSource PatchManager::createDataSource(const uint32_t _controllerBank) const
	{
		pluginLib::patchDB::DataSource ds;
		ds.type = pluginLib::patchDB::SourceType::Rom;
		ds.bank = _controllerBank;
		ds.name = m_controller.getBankName(_controllerBank);
		ds.midiBankNumber = _controllerBank;
		// the RAM banks (0 and 1) belong to the device, the others to the ROM: their MIDI bank numbers are kept per ROM
		if (_controllerBank >= 2)
			ds.romName = m_processor.getRomName();
		return ds;
	}

	pluginLib::patchDB::DataSource PatchManager::createArrangementDataSource() const
	{
		pluginLib::patchDB::DataSource ds;
		ds.type = pluginLib::patchDB::SourceType::Rom;
		ds.bank = g_arrangementBank;
		ds.name = "ROM Arrangements";
		// no MIDI bank number unless the user assigns one, g_arrangementBank is out of reach of a bank select
		ds.romName = m_processor.getRomName();
		return ds;
	}

}
