#include "Ol3sController.h"

#include "Ol3sProcessor.h"
#include "Ol3sStages.h"

#include "ol3sLib/frontPanel.h"
#include "ol3sLib/ol3ssysex.h"
#include "ol3sLib/ol3sliveedit.h"
#include "synthLib/plugin.h"
#include "synthLib/midiToSysex.h"

#include "jucePluginLib/parameter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace ol3sJucePlugin
{
	namespace
	{
		constexpr uint8_t g_deviceId = 0;
		constexpr uint8_t g_commonPage = 0;
		constexpr uint8_t g_pluginOnlyPage = boss::frontPanel::ParamPage;	// no firmware counterpart, front panel frames
		constexpr uint8_t g_pluginOnlyInputVolume = boss::frontPanel::ParamInputVolume;
		constexpr uint8_t g_commonAlgorithm = 1;
		constexpr uint8_t g_commonMasterLevel = 2;
		constexpr uint8_t g_commonOnOffLo = 3;
		constexpr uint8_t g_commonOnOffHi = 4;
		constexpr uint8_t g_commonNameFirst = 5;
		constexpr uint8_t g_commonAssignFirst = 17;

		// The samplers have no effect on/off field. The other algorithms have one,
		// plus a second when their stages reach into it: most multis, but not
		// Guitar Multi 3 or Vocal Multi, whose next byte is a parameter.
		size_t individualOnOffFieldCount(const boss::ol3s::Algorithm _algorithm)
		{
			const auto& stages = getAlgorithmStages(_algorithm);
			if (stages.empty())
				return 0;
			return std::any_of(stages.begin(), stages.end(), [](const Ol3sStage& _s) { return _s.field == 1; }) ? 2 : 1;
		}

		pluginLib::SysEx toSysEx(const boss::ol3s::Buffer& _source)
		{
			pluginLib::SysEx result;
			result.assign(_source.begin(), _source.end());
			return result;
		}

		uint16_t encodeValue(const int _value, const pluginLib::Description& _description,
			const boss::ol3s::ParameterEncoding _encoding)
		{
			int value = _value;
			if (_description.range.getStart() < 0)
				value -= _description.range.getStart();

			const int maximum = _encoding == boss::ol3s::ParameterEncoding::Byte ? 0x7F :
				_encoding == boss::ol3s::ParameterEncoding::ByteAsWord14 ? 0xFF : 0x3FFF;
			return static_cast<uint16_t>(std::clamp(value, 0, maximum));
		}

		int decodeValue(const uint16_t _value, const pluginLib::Description& _description)
		{
			return _description.range.getStart() < 0 ?
				static_cast<int>(_value) + _description.range.getStart() : static_cast<int>(_value);
		}

		// An algorithm change posted to the message thread can outlive the controller - closing the project
		// while automation plays does exactly that. The callback checks that the controller is still alive.
		std::mutex& getInstancesMutex()
		{
			static std::mutex m;
			return m;
		}

		std::set<Ol3sController*>& getInstances()
		{
			static std::set<Ol3sController*> instances;
			return instances;
		}
	}

	Ol3sController::Ol3sController(Ol3sProcessor& _processor)
		: pluginLib::Controller(_processor, "parameterDescriptions_ol3s.json")
	{
		{
			std::lock_guard lock(getInstancesMutex());
			getInstances().insert(this);
		}

		registerParams(_processor);

		readRom(_processor.getSelectedRom());

		// Internal ones too: the editor-only Assign Min/Max sliders write the
		// patch exactly like the exposed parameters do.
		for (const auto* parameters : {&getExposedParameters(), &getInternalParameters()})
		{
			for (const auto& entry : *parameters)
			{
				for (auto* parameter : entry.second)
				{
					const auto& d = parameter->getDescription();
					// Absolute edits coalesce in the device; delaying them here
					// would lose the last knob value in an immediate DAW save.
					const bool queued = (d.page >= 1 && d.page <= boss::ol3s::kAlgorithmCount)
						|| (d.page == g_commonPage && (d.index == g_commonMasterLevel || d.index >= g_commonAssignFirst))
						|| d.page == g_pluginOnlyPage;
					parameter->setRateLimitMilliseconds(queued ? 0 : 40);
				}
			}
		}

		// Mirror the INPUT volume the device reports (RequestState reply or
		// after a DAW state restore) into the plugin-only parameter — device
		// state is the source of truth, the parameter follows it.
		m_onParamChanged.set(getFrontPanel().evParam, [this](const uint8_t& _page, const uint8_t& _index, const int32_t& _value)
		{
			if (_page != g_pluginOnlyPage || _index != g_pluginOnlyInputVolume)
				return;
			setParameterFromSynth(g_pluginOnlyPage, g_pluginOnlyInputVolume,
				static_cast<int>(std::lround(boss::frontPanel::decodeInputVolume(_value) * 100.0f)));
		});
	}

	Ol3sController::~Ol3sController()
	{
		std::lock_guard lock(getInstancesMutex());
		getInstances().erase(this);
	}

	boss::ol3s::Algorithm Ol3sController::getCurrentAlgorithm() const
	{
		if (const auto* parameter = getParameter("Algorithm", 0))
		{
			const auto value = std::clamp(parameter->getUnnormalizedValue(), 0,
				static_cast<int>(boss::ol3s::kAlgorithmCount - 1));
			return static_cast<boss::ol3s::Algorithm>(value);
		}
		return m_loadedAlgorithm;
	}

	Ol3sController::ParameterFields Ol3sController::getAlgorithmParameterFields(
		const boss::ol3s::Algorithm _algorithm) const
	{
		ParameterFields result;
		if (!m_factoryPresets)
			return result;

		const auto page = static_cast<uint8_t>(static_cast<uint8_t>(_algorithm) + 1);
		size_t parameterCount = 0;
		for (const auto& description : getParameterDescriptions().getDescriptions())
		{
			if (description.page == page)
				++parameterCount;
		}

		const auto& layout = m_factoryPresets->getParameterLayout(_algorithm);
		auto firstAssign = std::find_if(layout.begin(), layout.end(), [](const auto& field)
		{
			return field.recordOffset >= 0x68;
		});
		const auto fieldsBeforeAssign = static_cast<size_t>(std::distance(layout.begin(), firstAssign));
		const auto headerCount = 2 + individualOnOffFieldCount(_algorithm);
		if (fieldsBeforeAssign < headerCount || parameterCount != fieldsBeforeAssign - headerCount)
			return result;

		result.reserve(parameterCount);
		for (auto it = layout.begin() + static_cast<std::ptrdiff_t>(headerCount); it != firstAssign; ++it)
			result.push_back(&*it);
		return result;
	}

	const Ol3sController::ParameterField* Ol3sController::findField(const boss::ol3s::Algorithm _algorithm,
		const uint8_t _recordOffset) const
	{
		if (!m_factoryPresets)
			return nullptr;
		const auto& layout = m_factoryPresets->getParameterLayout(_algorithm);
		const auto it = std::find_if(layout.begin(), layout.end(), [_recordOffset](const auto& field)
		{
			return field.recordOffset == _recordOffset;
		});
		return it == layout.end() ? nullptr : &*it;
	}

	void Ol3sController::sendOrderedSysEx(const pluginLib::SysEx& _message)
	{
		std::lock_guard lock(m_editSendMutex);
		const auto next = (m_editSequence.load() + 1) & 0x0fffffff;
		m_editSequence = next ? next : 1;
		sendSysEx(toSysEx(boss::ol3s::editEnvelope(11, m_editSequence.load(),
			_message.data() + 1, _message.size() - 2)));
	}

	void Ol3sController::applyTemporaryEdit()
	{
		// The firmware keeps the MIDI temp buffer as a *stored* record and only
		// copies it to the live patch (and the CSP) when a SOUND CHANGE REQUEST
		// byte arrives; a bare DT1 write just updates the stored record. The
		// SCR's value byte is ignored — the apply always uses the stored
		// record's algorithm — so a no-op SCR at the current algorithm's own
		// SCR offset makes the preceding edit audible.
		if (!m_factoryPresets)
			return;
		const auto algorithm = m_loadedAlgorithm.load();
		sendOrderedSysEx(toSysEx(boss::ol3s::setTemporarySoundChangeRequest(g_deviceId,
			m_factoryPresets->getSoundChangeRequestOffset(algorithm), algorithm)));
	}

	void Ol3sController::sendTemporaryField(const ParameterField& _field, const int _value,
		const pluginLib::Description& _description)
	{
		const auto value = encodeValue(_value, _description, _field.encoding);
		// Include the algorithm ID so a delayed edit cannot target a different patch.
		const boss::ol3s::LiveEdit edit{m_loadedAlgorithm.load(), _field.recordOffset, value};
		sendOrderedSysEx(toSysEx(edit.message()));
		if (_field.encoding == boss::ol3s::ParameterEncoding::Byte)
		{
			const auto byte = static_cast<uint8_t>(value);
			updateTemporaryCache(_field.address, &byte, 1);
		}
		else
		{
			uint8_t bytes[2];
			boss::ol3s::packTwoByte(value, bytes);
			updateTemporaryCache(_field.address, bytes, std::size(bytes));
		}
	}

	void Ol3sController::sendParameterChange(const pluginLib::Parameter& _parameter,
		const pluginLib::ParamValue _value, pluginLib::Parameter::Origin /*_origin*/)
	{
		const auto& description = _parameter.getDescription();
		if (description.name == "Bypass")
			return;

		// plugin-only parameters are front panel frames instead of Roland
		// DT1; the device applies them outside the firmware
		if (description.page == g_pluginOnlyPage)
		{
			if (description.index == g_pluginOnlyInputVolume)
			{
				std::vector<synthLib::SMidiEvent> midi;
				boss::frontPanel::sendInputVolume(midi, static_cast<float>(_value) * 0.01f);
				sendFrontPanel(std::move(midi));
			}
			return;
		}

		if (description.page >= 1 && description.page <= boss::ol3s::kAlgorithmCount)
		{
			const auto algorithm = static_cast<boss::ol3s::Algorithm>(description.page - 1);
			if (algorithm != getCurrentAlgorithm())
				return;
			const auto fields = getAlgorithmParameterFields(algorithm);
			if (description.index < fields.size())
				sendTemporaryField(*fields[description.index], _value, description);
			return;
		}

		if (description.page != g_commonPage || !m_factoryPresets)
			return;

		if (description.index == g_commonAlgorithm)
		{
			// SCR reapplies the stored record. To switch algorithms, load the Fixed preset payload before sending SCR.
			const auto algorithm = static_cast<uint8_t>(std::clamp<int>(_value, 0,
				boss::ol3s::kAlgorithmCount - 1));
			if (static_cast<boss::ol3s::Algorithm>(algorithm) == m_loadedAlgorithm)
				return;
			if (juce::MessageManager::existsAndIsCurrentThread())
				loadFactoryPreset(boss::ol3s::FactoryBank::Fixed, algorithm);
			else
				postAlgorithmChange(algorithm);
			return;
		}

		const auto algorithm = getCurrentAlgorithm();
		if (description.index == g_commonMasterLevel)
		{
			if (const auto* field = findField(algorithm, 1))
				sendTemporaryField(*field, _value, description);
			return;
		}

		if (description.index == g_commonOnOffLo || description.index == g_commonOnOffHi)
		{
			const auto fields = getAlgorithmParameterFields(algorithm);
			const auto& layout = m_factoryPresets->getParameterLayout(algorithm);
			if (fields.empty())
				return;
			const auto firstEffect = std::find_if(layout.begin(), layout.end(), [first = fields.front()](const auto& f)
			{
				return &f == first;
			});
			const size_t onOffIndex = description.index == g_commonOnOffLo ? 0 : 1;
			if (static_cast<size_t>(std::distance(layout.begin(), firstEffect)) > 2 + onOffIndex)
				sendTemporaryField(layout[2 + onOffIndex], _value, description);
			return;
		}

		if (description.index >= g_commonNameFirst &&
			description.index < g_commonNameFirst + boss::ol3s::kPatchNameMaxChars)
		{
			const auto character = static_cast<uint8_t>(description.index - g_commonNameFirst);
			if (const auto* field = findField(algorithm, static_cast<uint8_t>(0x82 + character)))
				sendTemporaryField(*field, _value, description);
			return;
		}

		if (description.index >= g_commonAssignFirst && description.index < g_commonAssignFirst + 20)
		{
			const auto relative = static_cast<uint8_t>(description.index - g_commonAssignFirst);
			const auto assign = static_cast<uint8_t>(relative / 5);
			const auto item = static_cast<uint8_t>(relative % 5);
			uint8_t recordOffset = 0;
			switch (item)
			{
			case 0: recordOffset = static_cast<uint8_t>(0x68 + assign); break;
			case 1: recordOffset = static_cast<uint8_t>(0x6C + assign); break;
			case 2: recordOffset = static_cast<uint8_t>(0x78 + assign * 2); break;
			case 3: recordOffset = static_cast<uint8_t>(0x70 + assign * 2); break;
			case 4:
				{
					const auto pair = static_cast<uint8_t>(assign & ~1u);
					const auto pairedAssign = static_cast<uint8_t>(assign ^ 1u);
					const auto pairedIndex = static_cast<uint8_t>(g_commonAssignFirst + pairedAssign * 5 + 4);
					int pairedValue = 0;
					const auto& parameters = findSynthParam(0, g_commonPage, pairedIndex);
					if (!parameters.empty())
						pairedValue = parameters.front()->getUnnormalizedValue();
					// Assign 1 / 3 are the high nibble, 2 / 4 the low one
					const auto first = assign == pair ? _value : pairedValue;
					const auto second = assign == pair ? pairedValue : _value;
					const uint8_t packed = static_cast<uint8_t>(((first & 0x0F) << 4) | (second & 0x0F));
					recordOffset = static_cast<uint8_t>(0x80 + assign / 2);
					if (const auto* field = findField(algorithm, recordOffset))
					{
						sendOrderedSysEx(toSysEx(boss::ol3s::setTemporaryByte(g_deviceId, field->address, packed)));
						updateTemporaryCache(field->address, &packed, 1);
						applyTemporaryEdit();
					}
					return;
				}
			default: return;
			}

			if (const auto* field = findField(algorithm, recordOffset))
			{
				if (item == 2 || item == 3)
				{
					const auto value = static_cast<uint16_t>(_value) & 0x3FFF;
					sendOrderedSysEx(toSysEx(boss::ol3s::setTemporaryTwoByte(g_deviceId, field->address, value)));
					uint8_t bytes[2];
					boss::ol3s::packTwoByte(value, bytes);
					updateTemporaryCache(field->address, bytes, std::size(bytes));
					applyTemporaryEdit();
				}
				else
				{
					sendTemporaryField(*field, _value, description);
				}
			}
		}
	}

	void Ol3sController::postAlgorithmChange(const uint8_t _algorithm)
	{
		m_pendingAlgorithm = _algorithm;

		if (m_algorithmChangePosted.exchange(true))
			return;

		auto* self = this;

		juce::MessageManager::callAsync([self]
		{
			std::lock_guard lock(getInstancesMutex());

			if (getInstances().find(self) == getInstances().end())
				return;

			// cleared first, a value arriving while this one loads posts again
			self->m_algorithmChangePosted = false;

			const auto algorithm = self->m_pendingAlgorithm.load();
			if (static_cast<boss::ol3s::Algorithm>(algorithm) != self->m_loadedAlgorithm)
				self->loadFactoryPreset(boss::ol3s::FactoryBank::Fixed, algorithm);
		});
	}

	void Ol3sController::setParameterFromSynth(const uint8_t _page, const uint8_t _index, const int _value)
	{
		const auto& parameters = findSynthParam(0, _page, _index);
		for (auto* parameter : parameters)
			parameter->setValueFromSynth(_value, pluginLib::Parameter::Origin::PresetChange);
	}

	void Ol3sController::applyTemporaryData(const uint32_t _offset, const uint8_t* _data, const size_t _size)
	{
		if (!_data || _size == 0 || !m_factoryPresets)
			return;

		auto algorithm = m_loadedAlgorithm.load();
		if (_offset == 0 && _data[0] < boss::ol3s::kAlgorithmCount)
			algorithm = static_cast<boss::ol3s::Algorithm>(_data[0]);
		{
			// the algorithm and the cache it describes change together
			std::lock_guard lock(m_temporaryDataMutex);
			m_loadedAlgorithm = algorithm;
			updateTemporaryCacheLocked(_offset, _data, _size);
		}

		const auto& layout = m_factoryPresets->getParameterLayout(algorithm);
		auto readField = [_offset, _data, _size](const ParameterField& field, uint16_t& value)
		{
			if (field.address < _offset || field.address + field.wireSize() > _offset + _size)
				return false;
			const auto pos = static_cast<size_t>(field.address - _offset);
			value = field.wireSize() == 1 ? _data[pos] : boss::ol3s::unpackTwoByte(_data + pos);
			return true;
		};

		uint16_t value = 0;
		if (const auto* field = findField(algorithm, 0); field && readField(*field, value))
			setParameterFromSynth(g_commonPage, g_commonAlgorithm, value);
		if (const auto* field = findField(algorithm, 1); field && readField(*field, value))
			setParameterFromSynth(g_commonPage, g_commonMasterLevel, value);

		const auto effectFields = getAlgorithmParameterFields(algorithm);
		if (!effectFields.empty())
		{
			const auto firstEffect = std::find_if(layout.begin(), layout.end(), [first = effectFields.front()](const auto& f)
			{
				return &f == first;
			});
			for (size_t i = 2; i < static_cast<size_t>(std::distance(layout.begin(), firstEffect)) && i < 4; ++i)
			{
				if (readField(layout[i], value))
					setParameterFromSynth(g_commonPage, static_cast<uint8_t>(g_commonOnOffLo + i - 2), value);
			}

			const auto page = static_cast<uint8_t>(static_cast<uint8_t>(algorithm) + 1);
			for (size_t i = 0; i < effectFields.size(); ++i)
			{
				if (!readField(*effectFields[i], value))
					continue;
				const auto& parameters = findSynthParam(0, page, static_cast<uint8_t>(i));
				if (parameters.empty())
					continue;
				setParameterFromSynth(page, static_cast<uint8_t>(i), decodeValue(value, parameters.front()->getDescription()));
			}
		}

		for (uint8_t i = 0; i < boss::ol3s::kPatchNameMaxChars; ++i)
		{
			if (const auto* field = findField(algorithm, static_cast<uint8_t>(0x82 + i)); field && readField(*field, value))
				setParameterFromSynth(g_commonPage, static_cast<uint8_t>(g_commonNameFirst + i), value);
		}

		for (uint8_t assign = 0; assign < 4; ++assign)
		{
			const auto base = static_cast<uint8_t>(g_commonAssignFirst + assign * 5);
			if (const auto* field = findField(algorithm, static_cast<uint8_t>(0x68 + assign)); field && readField(*field, value))
				setParameterFromSynth(g_commonPage, base, value);
			if (const auto* field = findField(algorithm, static_cast<uint8_t>(0x6C + assign)); field && readField(*field, value))
				setParameterFromSynth(g_commonPage, static_cast<uint8_t>(base + 1), value);
			if (const auto* field = findField(algorithm, static_cast<uint8_t>(0x78 + assign * 2));
				field && readField(*field, value))
				setParameterFromSynth(g_commonPage, static_cast<uint8_t>(base + 2), value & 0x2000 ? value - 0x4000 : value);
			if (const auto* field = findField(algorithm, static_cast<uint8_t>(0x70 + assign * 2));
				field && readField(*field, value))
				setParameterFromSynth(g_commonPage, static_cast<uint8_t>(base + 3), value & 0x2000 ? value - 0x4000 : value);
			if (const auto* field = findField(algorithm, static_cast<uint8_t>(0x80 + assign / 2));
				field && readField(*field, value))
				setParameterFromSynth(g_commonPage, static_cast<uint8_t>(base + 4), (value >> ((assign & 1u) ? 0 : 4)) & 0x0F);
		}
	}

	bool Ol3sController::parseSysexMessage(const pluginLib::SysEx& _sysex,
		synthLib::MidiEventSource /*_source*/)
	{
		uint32_t sequence;
		if (boss::ol3s::readEditEnvelope(_sysex, 10, sequence))
		{
			if (sequence == m_editSequence.load() && m_factoryPresets && _sysex[7] < boss::ol3s::kAlgorithmCount
				&& _sysex.size() - 8 == m_factoryPresets->getSoundChangeRequestOffset(boss::ol3s::Algorithm(_sysex[7])))
				applyTemporaryData(0, _sysex.data() + 7, _sysex.size() - 8);
			return true;
		}
		const auto message = boss::ol3s::parse(_sysex.data(), _sysex.size());
		if (!message || message->kind != boss::ol3s::ParsedMessage::Kind::DataSet1)
			return false;

		if (message->address >= boss::ol3s::kAddrTemporaryBuffer &&
			message->address < boss::ol3s::kAddrTemporaryBuffer + boss::ol3s::kPatchStride)
		{
			// Once ordered editing starts, accept only sequence-tagged snapshots.
			if (!m_editSequence.load())
				applyTemporaryData(message->address - boss::ol3s::kAddrTemporaryBuffer,
					message->data, message->dataSize);
			return true;
		}
		return false;
	}

	void Ol3sController::requestEditBuffer()
	{
		sendOrderedSysEx(toSysEx(boss::ol3s::requestTemporaryBuffer(g_deviceId)));
	}

	const boss::ol3s::FactoryPresets::Bank* Ol3sController::getFactoryBank(
		const boss::ol3s::FactoryBank _bank) const
	{
		return m_factoryPresets ? &m_factoryPresets->getBank(_bank) : nullptr;
	}

	void Ol3sController::readRom(const boss::Rom& _rom)
	{
		if (!_rom.isValid())
			return;
		m_factoryPresets = boss::ol3s::FactoryPresets::extract(_rom);
		m_assignTargets = boss::ol3s::AssignTargets::extract(_rom);
	}

	void Ol3sController::loadFactoryPreset(const boss::ol3s::FactoryBank _bank, const uint8_t _index)
	{
		if (!m_factoryPresets || _index >= boss::ol3s::FactoryPresets::PresetCount)
			return;
		const auto& preset = m_factoryPresets->getPreset(_bank, _index);
		loadTemporaryPatch(preset.data);
	}

	const std::vector<boss::ol3s::AssignTarget>& Ol3sController::getAssignTargets(
		const boss::ol3s::Algorithm _algorithm) const
	{
		static const std::vector<boss::ol3s::AssignTarget> g_empty;
		return m_assignTargets ? m_assignTargets->getTargets(_algorithm) : g_empty;
	}

	bool Ol3sController::getCurrentTemporaryData(std::vector<uint8_t>& _data) const
	{
		// Use the same pending-aware snapshot as DAW save, including dependent
		// values already changed by firmware but not yet delivered to the UI.
		std::vector<uint8_t> state;
		if (!getProcessor().getPlugin().getState(state, synthLib::StateTypeCurrentProgram) || state.size() < 2)
			return false;
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, synthLib::SysexBuffer(state.begin() + 2, state.end()));
		for (const auto& message : messages)
		{
			const auto parsed = boss::ol3s::parse(message.data(), message.size());
			if (parsed && parsed->kind == boss::ol3s::ParsedMessage::Kind::DataSet1
				&& parsed->address == boss::ol3s::kAddrTemporaryBuffer)
			{
				_data.assign(parsed->data, parsed->data + parsed->dataSize);
				return true;
			}
		}
		return false;
	}

	bool Ol3sController::loadTemporaryPatch(const std::vector<uint8_t>& _data)
	{
		if (!m_factoryPresets || _data.empty() || _data[0] >= boss::ol3s::kAlgorithmCount)
			return false;

		const auto algorithm = static_cast<boss::ol3s::Algorithm>(_data[0]);
		if (_data.size() != m_factoryPresets->getSoundChangeRequestOffset(algorithm))
			return false;

		// A DT1 only fills the firmware's *stored* record; the SCR afterwards is
		// what copies it to the live patch (CSP upload + LCD repaint). The SCR's
		// offset must be the SCR slot of the record's (new) algorithm, and its
		// value byte is ignored by the firmware.
		sendOrderedSysEx(toSysEx(boss::ol3s::buildDataSet(g_deviceId, boss::ol3s::kAddrTemporaryBuffer,
			_data.data(), _data.size())));
		sendOrderedSysEx(toSysEx(boss::ol3s::setTemporarySoundChangeRequest(g_deviceId,
			m_factoryPresets->getSoundChangeRequestOffset(algorithm), algorithm)));
		applyTemporaryData(0, _data.data(), _data.size());
		return true;
	}

	std::string Ol3sController::getPatchName() const
	{
		uint8_t packed[boss::ol3s::kPatchNameMaxChars];
		std::memset(packed, 0x20, std::size(packed));

		for (uint8_t i = 0; i < boss::ol3s::kPatchNameMaxChars; ++i)
		{
			const auto& parameters = findSynthParam(0, g_commonPage,
				static_cast<uint8_t>(g_commonNameFirst + i));
			if (!parameters.empty())
				packed[i] = static_cast<uint8_t>(parameters.front()->getUnnormalizedValue());
		}

		return boss::ol3s::unpackPatchName(packed);
	}

	bool Ol3sController::setPatchName(const std::string& _name)
	{
		if (!m_factoryPresets)
			return false;

		// The 12 name characters are the last descriptors before the SCR slot, so
		// they are contiguous on the wire and one DT1 carries the whole name —
		// far cheaper than 12 single-byte writes, each of which would drag its own
		// SCR (and with it a full patch apply / CSP upload) behind it.
		const auto* field = findField(getCurrentAlgorithm(), 0x82);
		if (!field)
			return false;

		uint8_t packed[boss::ol3s::kPatchNameMaxChars];
		boss::ol3s::packPatchName(_name, packed);

		sendOrderedSysEx(toSysEx(boss::ol3s::setTemporaryName(g_deviceId, field->address, _name)));
		updateTemporaryCache(field->address, packed, std::size(packed));
		applyTemporaryEdit();

		// Mirror into the parameters as if the synth had reported them, so they do
		// not echo back out as another round of DT1s.
		for (uint8_t i = 0; i < boss::ol3s::kPatchNameMaxChars; ++i)
			setParameterFromSynth(g_commonPage, static_cast<uint8_t>(g_commonNameFirst + i), packed[i]);

		return true;
	}

	void Ol3sController::updateTemporaryCache(const uint32_t _offset, const uint8_t* _data, const size_t _size)
	{
		std::lock_guard lock(m_temporaryDataMutex);
		updateTemporaryCacheLocked(_offset, _data, _size);
	}

	void Ol3sController::updateTemporaryCacheLocked(const uint32_t _offset, const uint8_t* _data, const size_t _size)
	{
		if (!m_factoryPresets || !_data || _size == 0)
			return;

		const auto loadedAlgorithm = m_loadedAlgorithm.load();
		const auto expectedSize = m_factoryPresets->getSoundChangeRequestOffset(loadedAlgorithm);

		if (_offset == 0 && _size >= expectedSize)
		{
			m_currentTemporaryData.assign(_data, _data + expectedSize);
			return;
		}

		if (m_currentTemporaryData.size() != expectedSize || m_currentTemporaryData.empty() ||
			m_currentTemporaryData[0] != static_cast<uint8_t>(loadedAlgorithm) || _offset >= expectedSize)
		{
			m_currentTemporaryData.clear();
			return;
		}

		const auto bytesToCopy = std::min(_size, expectedSize - static_cast<size_t>(_offset));
		std::copy_n(_data, bytesToCopy, m_currentTemporaryData.begin() + static_cast<std::ptrdiff_t>(_offset));
	}

	void Ol3sController::onStateLoaded()
	{
		requestEditBuffer();
	}
}
