#include "mqPatchManager.h"

#include "mqController.h"
#include "mqXphorm.h"
#include "jucePluginEditorLib/pluginProcessor.h"
#include "jucePluginLib/filetype.h"
#include "juceRmlUi/rmlMenu.h"
#include "mqLib/mqstate.h"
#include "mqLib/mqmiditypes.h"
#include "wLib/wMidiTypes.h"

namespace mqJucePlugin
{
	static constexpr size_t g_multiNameOffset = mqLib::IdxMultiParamFirst + static_cast<size_t>(mqLib::MultiParameter::Name00);

	PatchManager::PatchManager(jucePluginEditorLib::Processor& _processor)
		: wJucePlugin::PatchManager(_processor, static_cast<Controller&>(_processor.getController()), g_multiNameOffset)
		, m_controller(static_cast<Controller&>(_processor.getController()))
	{
		setTagTypeName(pluginLib::patchDB::TagType::CustomC, "Type");
		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomC);

		// The Q reads microQ single dumps too, so a Q patch bank can contain both. Tag each single with
		// the model it came from and show a "Model" group so they can be told apart. The microQ only reads
		// its own dumps, so this is Q only.
		if (m_controller.getModel() == mqLib::DeviceModel::Q)
		{
			setTagTypeName(pluginLib::patchDB::TagType::CustomA, "Model");
			addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomA);
		}

		startLoaderThread();
	}

	namespace
	{
		constexpr size_t g_patternNameOffset = 15;	// PATD header (7) + PDAT name index (8)
		constexpr size_t g_patternNameLength = 16;

		bool isPatternDump(const pluginLib::patchDB::Data& _sysex)
		{
			return _sysex.size() > g_patternNameOffset + g_patternNameLength
				&& mqLib::State::getCommand(_sysex) == mqLib::SysexCommand::PatternDump;
		}

		// A microQ single dump carries machine id 0x10, a Q single 0x0f. The two formats differ only
		// slightly (392 vs 393 bytes, the name sits at offset 370 vs 371) and the Q reads both.
		bool isMicroQSingle(const pluginLib::patchDB::Data& _sysex)
		{
			return _sysex.size() > wLib::IdxIdMachine && _sysex[wLib::IdxIdMachine] == mqLib::IdMicroQ;
		}

		// Read a single's name directly from the raw dump. Used for a foreign single (a microQ dump loaded
		// into the Q) that the running model's parser does not understand.
		std::string readSingleName(const pluginLib::patchDB::Data& _sysex)
		{
			const auto offset = isMicroQSingle(_sysex) ? mqLib::mq::g_singleNameOffset : mqLib::q::g_singleNameOffset;

			if (_sysex.size() < offset + mqLib::mq::g_singleNameLength)
				return {};

			std::string name(reinterpret_cast<const char*>(_sysex.data()) + offset, mqLib::mq::g_singleNameLength);

			while (!name.empty() && (name.back() == ' ' || name.back() == 0))
				name.pop_back();

			return name;
		}

		// Goldfinger saved its singles as sound format version 1, the microQ's, although their data is in
		// the Q's current format (BUG-10340). The Q converts a single in an older format when it receives
		// it, which changed dozens of values of such a sound. The oldest Q factory bank, from 1998, is
		// already version 2, so a version 1 Q single is one of those saves: mark it as the current format.
		void fixSingleVersion(pluginLib::patchDB::Data& _sysex)
		{
			if (_sysex.size() == std::tuple_size_v<mqLib::State::SingleQ>
				&& _sysex[wLib::IdxIdMachine] == mqLib::IdQ
				&& _sysex[mqLib::IdxSingleParamFirst] == 1)
			{
				_sysex[mqLib::IdxSingleParamFirst] = mqLib::q::g_singleVersion;
			}
		}

		bool isSingleMessage(const pluginLib::patchDB::Data& _sysex)
		{
			return _sysex.size() >= 8 && static_cast<mqLib::SysexCommand>(_sysex[wLib::IdxCommand]) == mqLib::SysexCommand::SingleDump;
		}

		// A Q single is saved with the sound it blends toward (Xphorm) after it, addressed to a location that the Q ignores
		bool isXphormTarget(const pluginLib::patchDB::Data& _sysex)
		{
			return _sysex.size() == std::tuple_size_v<mqLib::State::SingleQ>
				&& isSingleMessage(_sysex)
				&& _sysex[wLib::IdxIdMachine] == mqLib::IdQ
				&& (_sysex[wLib::IdxBuffer] & 0x0f) == Xphorm::g_bank
				&& _sysex[wLib::IdxLocation] == Xphorm::g_presetTargetLocation;
		}

		void append(pluginLib::patchDB::Data& _dst, const pluginLib::patchDB::Data& _src)
		{
			_dst.insert(_dst.end(), _src.begin(), _src.end());
		}

		void appendXphormTarget(pluginLib::patchDB::Data& _dst, const Controller& _controller, const uint8_t _part)
		{
			if (auto* xphorm = _controller.getXphorm())
				append(_dst, xphorm->getPresetTarget(_part));
		}
	}

	bool PatchManager::requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t _part, const uint64_t _userData)
	{
		if (_userData == g_userDataArrangement)
			return requestArrangement(_data);

		if (_userData == SaveTypePattern)
		{
			_data = m_controller.createPatternDump(static_cast<uint8_t>(_part));
			return !_data.empty();
		}

		_data = m_controller.createSingleDump(mqLib::MidiBufferNum::SingleBankA, static_cast<mqLib::MidiSoundLocation>(0), _part, _part);

		if (_data.empty())
			return false;

		appendXphormTarget(_data, m_controller, static_cast<uint8_t>(_part));
		return true;
	}

	pluginLib::patchDB::PatchPtr PatchManager::initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName)
	{
		if (isPatternDump(_sysex))
		{
			auto p = std::make_shared<pluginLib::patchDB::Patch>();

			std::string name(reinterpret_cast<const char*>(_sysex.data()) + g_patternNameOffset, g_patternNameLength);
			while (!name.empty() && (isspace(static_cast<unsigned char>(name.back())) || name.back() == 0))
				name.pop_back();
			p->name = name.empty() ? _defaultPatchName : name;

			p->sysex = std::move(_sysex);
			p->tags.add(pluginLib::patchDB::TagType::Category, "Pattern");

			p->setHashFromMessages(wLib::IdxLocation + 1, 2);
			return p;
		}

		const auto patchType = detectPatchType(_sysex);

		if (patchType == PatchType::Multi || patchType == PatchType::Arrangement)
			return initializeMultiPatch(std::move(_sysex), _defaultPatchName, patchType);

		if (patchType == PatchType::Drum)
		{
			auto patch = std::make_shared<pluginLib::patchDB::Patch>();
			patch->sysex = std::move(_sysex);

			patch->name = extractName(patch->sysex, mqLib::mq::g_drumMapNameOffset, mqLib::mq::g_drumMapNameLength);
			if (patch->name.empty())
				patch->name = _defaultPatchName.empty() ? "Drum Map" : _defaultPatchName;
			patch->tags.add(pluginLib::patchDB::TagType::CustomC, "Drum");

			patch->setHashFromMessages(wLib::IdxLocation + 1, 2);
			return patch;
		}

		if (patchType != PatchType::Single)
			return {};

		// the sound may be followed by its Xphorm target
		std::vector<Sound> sounds;
		const auto& single = getSounds(sounds, _sysex, 0) && sounds.size() == 1 ? sounds.front().single : _sysex;

		// parseSingle only understands the running model's own format. A microQ single loaded into the Q
		// does not parse, but the Q reads it natively - keep the raw sysex, read the name by offset and let
		// the device convert it on load (it is re-requested afterwards to sync the editor).
		pluginLib::MidiPacket::Data data;
		pluginLib::MidiPacket::AnyPartParamValues parameters;
		const bool parsed = m_controller.parseSingle(data, parameters, single);

		auto p = std::make_shared<pluginLib::patchDB::Patch>();

		p->name = parsed ? m_controller.getSingleName(parameters) : readSingleName(single);
		p->tags.add(pluginLib::patchDB::TagType::CustomC, "Single");

		if (m_controller.getModel() == mqLib::DeviceModel::Q)
			p->tags.add(pluginLib::patchDB::TagType::CustomA, isMicroQSingle(single) ? "microQ" : "Q");

		if (parsed)
		{
			auto category = m_controller.getCategory(parameters);

			while(!category.empty() && isspace(static_cast<unsigned char>(category.back())))
				category.pop_back();
			while(!category.empty() && isspace(static_cast<unsigned char>(category.front())))
				category.erase(0);

			if(!category.empty())
				p->tags.add(pluginLib::patchDB::TagType::Category, category);
		}

		p->sysex = std::move(_sysex);

		p->setHashFromMessages(wLib::IdxLocation + 1, 2);
		return p;
	}

	bool PatchManager::parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data, const std::string& _filename)
	{
		if (!wJucePlugin::PatchManager::parseFileData(_results, _data, _filename))
			return false;

		mergeArrangements(_results);
		return !_results.empty();
	}

	pluginLib::patchDB::Data PatchManager::applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const
	{
		const auto patchType = detectPatchType(_patch->sysex);

		if (patchType == PatchType::Multi || patchType == PatchType::Arrangement)
			return applyMultiModifications(_patch, patchType);

		if (patchType == PatchType::Drum)
		{
			// a renamed Drum map exports and saves with the updated name
			auto result = _patch->sysex;
			writeName(result, mqLib::mq::g_drumMapNameOffset, mqLib::mq::g_drumMapNameLength, _patch->getName());
			mqLib::State::updateChecksum(result);
			return result;
		}

		auto result = _patch->sysex;

		if (isPatternDump(result))
		{
			const auto& name = _patch->getName();
			for (size_t i = 0; i < g_patternNameLength; ++i)
				result[g_patternNameOffset + i] = i < name.size() ? static_cast<uint8_t>(name[i]) : ' ';

			if (_patch->program != pluginLib::patchDB::g_invalidProgram)
			{
				result[5] = 0x40;	// pattern 001..100
				result[6] = static_cast<uint8_t>(std::clamp(_patch->program, 0u, 99u));
			}

			uint8_t& checksum = result[result.size() - 2];
			checksum = 0;
			for (size_t i = wLib::IdxCommand; i < result.size() - 2; ++i)
				checksum += result[i];
			checksum &= 0x7f;

			return result;
		}

		// the sound may be followed by its Xphorm target, which is kept as it is
		std::vector<Sound> sounds;

		if (!getSounds(sounds, _patch->sysex, 0) || sounds.size() != 1)
			return result;

		auto& single = sounds.front().single;

		if (single.size() != std::tuple_size_v<mqLib::State::Single> &&
			single.size() != std::tuple_size_v<mqLib::State::SingleQ>)
			return result;

		if (!_patch->getName().empty())
			mqLib::State::setSingleName(single, _patch->getName());

		// first set tag is category
		const auto& tags = _patch->getTags(pluginLib::patchDB::TagType::Category).getAdded();

		std::string category;

		if(!tags.empty())
			category = *tags.begin();

		if (!category.empty())
			mqLib::State::setCategory(single, category);

		// apply program
		uint32_t program = 0;
		uint32_t bank = 0;
		if(_patch->program != pluginLib::patchDB::g_invalidProgram)
		{
			program = std::clamp(_patch->program, 0u, 299u);

			bank = program / 100;
			program -= bank * 100;
		}

		single[mqLib::IdxSingleBank] = static_cast<uint8_t>(bank);
		single[mqLib::IdxSingleProgram] = static_cast<uint8_t>(program);

		finishDump(single, DumpType::Single);

		append(single, sounds.front().attached);

		return single;
	}

	bool PatchManager::activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t _part)
	{
		// patterns are Q specific and not covered by detectPatchType, check them first
		if (isPatternDump(_patch->sysex))
			return m_controller.sendPattern(applyModifications(_patch, pluginLib::FileType::Empty, pluginLib::ExportType::EmuHardware), static_cast<uint8_t>(_part));

		const auto sysex = applyModifications(_patch, pluginLib::FileType::Empty, pluginLib::ExportType::EmuHardware);
		const auto type = detectPatchType(sysex);

		switch (type)
		{
		case PatchType::Single:
			return activateSingle(sysex, _part);
		case PatchType::Multi:
			return activateMulti(sysex);
		case PatchType::Drum:
			return activateDrum(sysex);
		case PatchType::Arrangement:
			return activateArrangement(sysex);
		default:
			return false;
		}
	}

	bool PatchManager::activateSingle(const pluginLib::patchDB::Data& _sysex, uint32_t _part)
	{
		std::vector<Sound> sounds;

		if (!getSounds(sounds, _sysex, 0) || sounds.size() != 1)
			return false;

		activateSound(sounds.front(), static_cast<uint8_t>(_part));
		return true;
	}

	void PatchManager::activateSound(Sound& _sound, const uint8_t _part)
	{
		if (auto* xphorm = m_controller.getXphorm(); xphorm && !_sound.attached.empty())
			xphorm->applyPresetTarget(_part, _sound.single, _sound.attached);

		m_controller.sendSingle(_sound.single, _part);
	}

	void PatchManager::addPatchMenuEntries(juceRmlUi::Menu& _menu, const pluginLib::patchDB::PatchPtr& _patch)
	{
		if (!m_controller.getXphorm() || detectPatchType(_patch->sysex) != PatchType::Single)
			return;

		const auto part = m_controller.getCurrentPart();

		std::string name = "Use as Xphorm target";
		if (m_controller.isMultiMode())
			name += " of Part " + std::to_string(part + 1);

		_menu.addEntry(name, [this, _patch, part]
		{
			// a target that the sound was saved with is not used, the Q blends toward one sound only
			std::vector<Sound> sounds;

			if (getSounds(sounds, applyModifications(_patch, pluginLib::FileType::Empty, pluginLib::ExportType::EmuHardware), 0) && sounds.size() == 1)
				m_controller.getXphorm()->setTarget(part, sounds.front().single);
		});
	}

	bool PatchManager::createProgramChangeEvents(std::vector<synthLib::SMidiEvent>& _events, const pluginLib::patchDB::PatchPtr&, const pluginLib::patchDB::Data& _data, const uint32_t _part) const
	{
		// a multi or an arrangement switches the play mode, which happens on the message thread. So does a sound with an
		// Xphorm target, which the editor's Xphorm applies
		std::vector<Sound> sounds;

		if (!getSounds(sounds, _data, 0) || sounds.size() != 1 || !sounds.front().attached.empty() || _part >= m_controller.getPartCount())
			return false;

		// in Multi mode, Controller::sendSingle() may first point the Q instrument away from a drum map, a parameter change
		if (m_controller.getModel() == mqLib::DeviceModel::Q && m_controller.isMultiModeAnyThread())
			return false;

		synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor);

		if (!m_controller.createSingleEditBufferDump(ev.sysex, sounds.front().single, static_cast<uint8_t>(_part), m_controller.isMultiModeAnyThread()))
			return false;

		_events.push_back(std::move(ev));
		return true;
	}

	void PatchManager::onProgramChangeLoaded(const pluginLib::patchDB::PatchPtr&, const uint32_t _part)
	{
		m_controller.onSingleSent(static_cast<uint8_t>(_part));
	}

	bool PatchManager::activateDrum(const pluginLib::patchDB::Data& _drum)
	{
		m_controller.sendDrum(_drum);
		return true;
	}

	PatchManager::DumpType PatchManager::getDumpType(const pluginLib::patchDB::Data& _dump) const
	{
		// getCommand validates the F0/F7 framing and the Waldorf manufacturer/model id, returning
		// SysexCommand::Invalid otherwise - so a coincidental F0..F7 run in a scanned binary (e.g.
		// the raw bytes of a .zip) with a plausible command byte is rejected instead of being
		// loaded as garbage (a bogus "drum map" that plays as static).
		switch (mqLib::State::getCommand(_dump))
		{
		case mqLib::SysexCommand::SingleDump:	return DumpType::Single;
		case mqLib::SysexCommand::MultiDump:	return DumpType::Multi;
		case mqLib::SysexCommand::DrumDump:		return DumpType::Drum;
		default:								return DumpType::Invalid;
		}
	}

	bool PatchManager::isAttachedToSound(const pluginLib::patchDB::Data& _dump) const
	{
		return isXphormTarget(_dump);
	}

	void PatchManager::finishDump(pluginLib::patchDB::Data& _dump, const DumpType _type) const
	{
		// a Q multi is as long as a Q single
		if (_type == DumpType::Single)
			fixSingleVersion(_dump);

		mqLib::State::updateChecksum(_dump);
	}

	pluginLib::patchDB::Data PatchManager::createPartSound(const uint8_t _part) const
	{
		auto sound = m_controller.createSingleDump(mqLib::MidiBufferNum::SingleEditBufferMultiMode, mqLib::MidiSoundLocation::EditBufferFirstMultiSingle, _part, _part);
		appendXphormTarget(sound, m_controller, _part);
		return sound;
	}
}
