#include "wPatchManager.h"

#include "wController.h"

#include "wLib/wMidiTypes.h"

#include "synthLib/midiToSysex.h"

namespace wJucePlugin
{
	namespace
	{
		constexpr size_t g_multiNameLength = 16;

		constexpr std::initializer_list<jucePluginEditorLib::patchManager::GroupType> g_groupTypes =
		{
			jucePluginEditorLib::patchManager::GroupType::Favourites,
			jucePluginEditorLib::patchManager::GroupType::MidiBanks,
			jucePluginEditorLib::patchManager::GroupType::LocalStorage,
			jucePluginEditorLib::patchManager::GroupType::DataSources,
		};

		void append(pluginLib::patchDB::Data& _dst, const pluginLib::patchDB::Data& _src)
		{
			_dst.insert(_dst.end(), _src.begin(), _src.end());
		}
	}

	PatchManager::PatchManager(jucePluginEditorLib::Processor& _processor, Controller& _controller, const size_t _multiNameOffset)
		: jucePluginEditorLib::patchManager::PatchManager(_processor, g_groupTypes)
		, m_controller(_controller)
		, m_multiNameOffset(_multiNameOffset)
	{
	}

	PatchManager::PatchType PatchManager::detectPatchType(const pluginLib::patchDB::Data& _sysex) const
	{
		if (_sysex.size() < 8)
			return PatchType::Invalid;

		switch (getDumpType(_sysex))
		{
		case DumpType::Single:	return PatchType::Single;
		case DumpType::Drum:	return PatchType::Drum;
		case DumpType::Multi:	break;
		default:				return PatchType::Invalid;
		}

		synthLib::SysexBufferList msgs;
		synthLib::MidiToSysex::splitMultipleSysex(msgs, _sysex);

		if (msgs.size() == 1)
			return PatchType::Multi;

		// the multi and the sounds of all parts
		std::vector<Sound> sounds;

		if (getDumpType(msgs.front()) == DumpType::Multi && getSounds(sounds, msgs, 1) && sounds.size() == m_controller.getPartCount())
			return PatchType::Arrangement;

		return PatchType::Invalid;
	}

	std::string PatchManager::verifyDropOntoPart(const pluginLib::patchDB::PatchPtr& _patch, uint32_t) const
	{
		switch (detectPatchType(_patch->sysex))
		{
		case PatchType::Arrangement:
			return "The dropped file contains an Arrangement patch. Loading it will "
				"replace the full device state: the Multi setup and all Single "
				"patches in the parts will be overwritten.\n\nDo you want to load it?";
		case PatchType::Multi:
			return "The dropped file contains a Multi patch. Loading it will replace "
				"the Multi setup (part volumes, MIDI channels, FX, etc.) but the "
				"Single patches currently loaded in the parts will be kept."
				"\n\nDo you want to load it?";
		default:
			return {};
		}
	}

	bool PatchManager::getSounds(std::vector<Sound>& _sounds, const synthLib::SysexBufferList& _msgs, const size_t _first) const
	{
		for (size_t i = _first; i < _msgs.size(); ++i)
		{
			const auto& msg = _msgs[i];

			if (!isDump(msg, DumpType::Single))
				return false;

			if (!isAttachedToSound(msg))
			{
				_sounds.push_back({msg, {}});
				continue;
			}

			if (_sounds.empty() || !_sounds.back().attached.empty())
				return false;

			_sounds.back().attached = msg;
		}
		return true;
	}

	bool PatchManager::getSounds(std::vector<Sound>& _sounds, const pluginLib::patchDB::Data& _sysex, const size_t _first) const
	{
		synthLib::SysexBufferList msgs;
		synthLib::MidiToSysex::splitMultipleSysex(msgs, _sysex);
		return getSounds(_sounds, msgs, _first);
	}

	void PatchManager::mergeArrangements(pluginLib::patchDB::DataList& _results) const
	{
		// up to _count sounds from _first on, each with the dump that belongs to it. Returns the index after them
		auto collectSounds = [&](std::vector<Sound>& _sounds, size_t _first, const size_t _count)
		{
			for (; _first < _results.size() && isDump(_results[_first], DumpType::Single); ++_first)
			{
				if (isAttachedToSound(_results[_first]))
				{
					if (_sounds.empty() || !_sounds.back().attached.empty())
						break;
					_sounds.back().attached = _results[_first];
				}
				else
				{
					if (_sounds.size() == _count)
						break;
					_sounds.push_back({_results[_first], {}});
				}
			}
			return _first;
		};

		auto join = [](pluginLib::patchDB::Data _first, const std::vector<Sound>& _sounds)
		{
			for (const auto& sound : _sounds)
			{
				append(_first, sound.single);
				append(_first, sound.attached);
			}
			return _first;
		};

		pluginLib::patchDB::DataList merged;

		for (size_t i = 0; i < _results.size();)
		{
			std::vector<Sound> sounds;

			if (isDump(_results[i], DumpType::Multi))
			{
				const auto next = collectSounds(sounds, i + 1, m_controller.getPartCount());

				if (sounds.size() == m_controller.getPartCount())
				{
					merged.emplace_back(join(_results[i], sounds));
					i = next;
					continue;
				}
			}
			else if (isDump(_results[i], DumpType::Single) && !isAttachedToSound(_results[i]))
			{
				i = collectSounds(sounds, i, 1);
				merged.emplace_back(join({}, sounds));
				continue;
			}

			merged.emplace_back(std::move(_results[i]));
			++i;
		}

		_results = std::move(merged);
	}

	bool PatchManager::requestArrangement(pluginLib::patchDB::Data& _data) const
	{
		const auto& multiBuf = m_controller.getMultiEditBuffer().data;
		if (multiBuf.empty())
			return false;

		_data.assign(multiBuf.begin(), multiBuf.end());
		for (uint8_t i = 0; i < m_controller.getPartCount(); ++i)
			append(_data, createPartSound(i));
		return true;
	}

	pluginLib::patchDB::PatchPtr PatchManager::initializeMultiPatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName, const PatchType _type) const
	{
		auto patch = std::make_shared<pluginLib::patchDB::Patch>();
		patch->sysex = std::move(_sysex);

		patch->name = extractName(patch->sysex, m_multiNameOffset, g_multiNameLength);
		if (patch->name.empty())
			patch->name = _defaultPatchName.empty() ? "Multi" : _defaultPatchName;

		patch->tags.add(pluginLib::patchDB::TagType::CustomC, _type == PatchType::Multi ? "Multi" : "Arrangement");

		patch->setHashFromMessages(wLib::IdxLocation + 1, 2);
		return patch;
	}

	pluginLib::patchDB::Data PatchManager::applyMultiModifications(const pluginLib::patchDB::PatchPtr& _patch, const PatchType _type) const
	{
		if (_type == PatchType::Multi)
		{
			auto result = _patch->sysex;
			writeName(result, m_multiNameOffset, g_multiNameLength, _patch->getName());
			finishDump(result, DumpType::Multi);
			return result;
		}

		synthLib::SysexBufferList msgs;
		synthLib::MidiToSysex::splitMultipleSysex(msgs, _patch->sysex);

		std::vector<Sound> sounds;

		if (msgs.empty() || !getSounds(sounds, msgs, 1) || sounds.size() != m_controller.getPartCount())
			return _patch->sysex;

		writeName(msgs[0], m_multiNameOffset, g_multiNameLength, _patch->getName());
		finishDump(msgs[0], DumpType::Multi);

		pluginLib::patchDB::Data result = msgs[0];

		// the dump that belongs to a sound is kept as it is
		for (auto& sound : sounds)
		{
			finishDump(sound.single, DumpType::Single);
			append(result, sound.single);
			append(result, sound.attached);
		}
		return result;
	}

	bool PatchManager::activateMulti(const pluginLib::patchDB::Data& _multi)
	{
		// Ensure the device is in Multi mode so the Multi setup takes effect.
		m_controller.setBulkTransfer(true);
		m_controller.setPlayMode(true);
		m_controller.sendMulti(_multi);
		m_controller.setBulkTransfer(false);
		return true;
	}

	bool PatchManager::activateArrangement(const pluginLib::patchDB::Data& _arrangement)
	{
		synthLib::SysexBufferList msgs;
		synthLib::MidiToSysex::splitMultipleSysex(msgs, _arrangement);

		std::vector<Sound> sounds;

		if (msgs.empty()
			|| getDumpType(msgs.front()) != DumpType::Multi
			|| !getSounds(sounds, msgs, 1) || sounds.size() != m_controller.getPartCount())
			return false;

		// activateMulti() switches to Multi mode and applies the Multi. The mode
		// switch must happen before the sounds are sent: they only target the
		// addressed part while in Multi mode (otherwise every Single is sent to
		// the single edit buffer at location 0 and they overwrite each other).
		m_controller.setBulkTransfer(true);

		activateMulti(msgs.front());

		for (uint8_t i = 0; i < m_controller.getPartCount(); ++i)
			activateSound(sounds[i], i);

		m_controller.setBulkTransfer(false);

		return true;
	}

	std::string PatchManager::extractName(const pluginLib::patchDB::Data& _sysex, const size_t _offset, const size_t _length)
	{
		if (_sysex.size() < _offset + _length)
			return {};

		std::string name(reinterpret_cast<const char*>(_sysex.data()) + _offset, _length);

		while (!name.empty() && (name.back() == ' ' || name.back() == '\0'))
			name.pop_back();

		return name;
	}

	void PatchManager::writeName(pluginLib::patchDB::Data& _dump, const size_t _offset, const size_t _length, const std::string& _name)
	{
		if (_name.empty() || _dump.size() < _offset + _length)
			return;

		for (size_t i = 0; i < _length; ++i)
			_dump[_offset + i] = i < _name.size() ? static_cast<uint8_t>(_name[i]) : ' ';
	}

	bool PatchManager::isDump(const pluginLib::patchDB::Data& _dump, const DumpType _type) const
	{
		return _dump.size() >= 8 && getDumpType(_dump) == _type;
	}
}
