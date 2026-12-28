#include "mqXphorm.h"

#include <algorithm>
#include <iterator>

#include "mqController.h"

#include "jucePluginLib/parameter.h"

#include "mqLib/mqmiditypes.h"
#include "mqLib/mqstate.h"

namespace mqJucePlugin
{
	namespace
	{
		// the sound parameters the Q blends
		constexpr uint16_t g_blendedParams[] =
		{
			1, 2, 3, 4, 5, 7, 9, 12, 13,				// Osc 1
			17, 18, 19, 20, 21, 23, 25, 28, 29,			// Osc 2
			33, 34, 35, 36, 37, 39, 41,					// Osc 3
			51, 57,										// Pitch Mod amount, Glide rate
			61, 62, 63, 64, 65, 66, 67, 68, 71, 72,		// Mixer
			78, 79, 80, 81, 86, 92, 93,					// Filter 1
			98, 99, 100, 101, 106, 112, 113,			// Filter 2
			117, 121,									// Filter routing, Amp volume
			161, 162, 173, 174, 185, 186,				// LFO speeds
			199, 200, 201, 202, 203, 204, 205,			// Filter envelope
			211, 212, 213, 214, 215, 216, 217,			// Amp envelope
			223, 224, 225, 226, 227, 228, 229,			// Envelope 3
			235, 236, 237, 238, 239, 240, 241,			// Envelope 4
		};

		constexpr uint32_t g_dumpSize = std::tuple_size_v<mqLib::State::SingleQ>;
		constexpr uint32_t g_noSlot = ~0u;

		uint32_t getSoundIndex(const pluginLib::Parameter& _param)
		{
			const auto& desc = _param.getDescription();
			return desc.page * 128u + desc.index;
		}

		uint8_t& sdat(synthLib::SysexBuffer& _dump, const uint32_t _index)
		{
			return _dump[mqLib::IdxSingleParamFirst + _index];
		}

		uint8_t sdat(const synthLib::SysexBuffer& _dump, const uint32_t _index)
		{
			return _dump[mqLib::IdxSingleParamFirst + _index];
		}
	}

	Xphorm::Xphorm(Controller& _controller) : m_controller(_controller)
	{
	}

	Xphorm::~Xphorm()
	{
		m_storeTimer.stopTimer();
	}

	bool Xphorm::isBlended(const pluginLib::Parameter& _param)
	{
		// the sound occupies pages 0 to 2, multi and pattern parameters start at 100
		if(_param.getDescription().page >= 100)
			return false;
		return std::binary_search(std::begin(g_blendedParams), std::end(g_blendedParams), getSoundIndex(_param));
	}

	int Xphorm::getValue(const uint8_t _part, const pluginLib::Parameter& _param)
	{
		const auto* target = getTarget(_part);

		if(!target || !isBlended(_param))
			return -1;

		const auto& range = _param.getDescription().range;
		return std::clamp(static_cast<int>(sdat(*target, getSoundIndex(_param))), range.getStart(), range.getEnd());
	}

	void Xphorm::setValue(const uint8_t _part, const pluginLib::Parameter& _param, const uint8_t _value)
	{
		if(!isBlended(_param))
			return;

		auto* target = getTarget(_part);

		if(!target)
			return;

		const auto index = getSoundIndex(_param);

		if(sdat(*target, index) == _value)
			return;

		// a program that the plugin does not own is left alone, the part continues with a copy of it
		if(getReferencedSlot(_part) != getOwnSlot(_part))
		{
			storeTarget(_part, *target);
			target = &m_programs[getOwnSlot(_part)];
		}

		sdat(*target, index) = _value;

		m_storePending[_part] = true;
		m_storeTimer.startTimer(300);

		onTargetChanged(_part);
	}

	void Xphorm::initTarget(const uint8_t _part)
	{
		auto dump = m_controller.createSingleDump(static_cast<mqLib::MidiBufferNum>(g_bank), static_cast<mqLib::MidiSoundLocation>(0), getNumber(_part), _part);

		if(dump.size() != g_dumpSize)
			return;

		storeTarget(_part, std::move(dump));
		onTargetChanged(_part);
	}

	void Xphorm::setTarget(const uint8_t _part, const synthLib::SysexBuffer& _sound)
	{
		if(mqLib::State::getCommand(_sound) != mqLib::SysexCommand::SingleDump)
			return;

		if(_sound.size() == g_dumpSize && _sound[wLib::IdxIdMachine] == mqLib::IdQ && sdat(_sound, 0) == mqLib::q::g_singleVersion)
		{
			storeTarget(_part, _sound, false);
			startBlending(_part);
			return;
		}

		// The Q converts it when it is stored, ask for the result. The part's sound follows once it is here: the Q loses
		// input while it sends a dump, the part went silent or had a damaged sound then
		m_controller.storeSingle(_sound, g_bank, getNumber(_part));
		m_storePending[_part] = false;
		m_conversionPending[_part] = true;
		m_programs[getOwnSlot(_part)].clear();
		m_controller.requestProgram(g_bank, getNumber(_part));
		onTargetChanged(_part);
	}

	void Xphorm::startBlending(const uint8_t _part)
	{
		useOwnTarget(_part);

		if(auto* mode = m_controller.getParameter("XphormMode", _part); mode && !mode->getUnnormalizedValue())
			mode->setUnnormalizedValueNotifyingHost(1, pluginLib::Parameter::Origin::Ui);

		onTargetChanged(_part);
	}

	std::string Xphorm::getTargetName(const uint8_t _part)
	{
		const auto* mode = m_controller.getParameter("XphormMode", _part);

		if(!mode || !mode->getUnnormalizedValue())
			return {};

		const auto* target = getTarget(_part);

		if(!target)
			return {};

		std::string name(reinterpret_cast<const char*>(target->data()) + mqLib::q::g_singleNameOffset, mqLib::q::g_singleNameLength);

		while(!name.empty() && (name.back() == ' ' || name.back() == 0))
			name.pop_back();
		return name;
	}

	bool Xphorm::hasOwnTarget(const uint8_t _part) const
	{
		return getReferencedSlot(_part) == getOwnSlot(_part) && m_programs.find(getOwnSlot(_part)) != m_programs.end();
	}

	synthLib::SysexBuffer Xphorm::getPresetTarget(const uint8_t _part)
	{
		const auto* mode = m_controller.getParameter("XphormMode", _part);

		if(!mode || !mode->getUnnormalizedValue())
			return {};

		const auto* target = getTarget(_part);

		if(!target)
			return {};

		auto dump = *target;
		dump[wLib::IdxBuffer] = g_bank;
		dump[wLib::IdxLocation] = g_presetTargetLocation;
		mqLib::State::updateChecksum(dump);
		return dump;
	}

	void Xphorm::applyPresetTarget(const uint8_t _part, synthLib::SysexBuffer& _single, const synthLib::SysexBuffer& _target)
	{
		if(_single.size() != g_dumpSize || _target.size() != g_dumpSize)
			return;

		// stored ahead of the sound, which then loads it
		storeTarget(_part, _target, false);

		sdat(_single, mqLib::q::g_xphormBank) = g_bank;
		sdat(_single, mqLib::q::g_xphormNumber) = getNumber(_part);

		onTargetChanged(_part);
	}

	bool Xphorm::receive(const synthLib::SysexBuffer& _dump)
	{
		if(_dump.size() != g_dumpSize)
			return false;

		const auto bank = _dump[wLib::IdxBuffer];
		const auto number = _dump[wLib::IdxLocation];

		if(bank > 2 || number > 99)
			return false;

		const auto slot = getSlot(bank, number);
		const auto it = m_programs.find(slot);

		// not requested by us
		if(it == m_programs.end())
			return false;

		// our edits have not been stored yet, the copy we have is newer
		for(uint8_t part = 0; part < m_storePending.size(); ++part)
		{
			if(m_storePending[part] && getOwnSlot(part) == slot)
				return true;
		}

		it->second = _dump;

		for(uint8_t part = 0; part < m_conversionPending.size(); ++part)
		{
			if(!m_conversionPending[part] || getOwnSlot(part) != slot)
				continue;
			m_conversionPending[part] = false;
			startBlending(part);
			return true;
		}

		for(uint8_t part = 0; part < m_storePending.size(); ++part)
		{
			if(getReferencedSlot(part) == slot)
				onTargetChanged(part);
		}
		return true;
	}

	void Xphorm::onModeChanged(const uint8_t _part, const uint8_t _mode)
	{
		if(!_mode)
			return;

		// A sound that was not blending gets a copy of itself as its target, the Mod Wheel then changes nothing until
		// the target is edited. A target of the part's own that is known, or on its way, is kept and blended toward
		// at once, whatever the position of the Mod Wheel.
		if(!hasOwnTarget(_part))
			initTarget(_part);
		else
			sendSound(_part);
	}

	void Xphorm::onSoundReceived(const uint8_t _part)
	{
		const auto* mode = m_controller.getParameter("XphormMode", _part);

		if(mode && mode->getUnnormalizedValue())
			getTarget(_part);

		onTargetChanged(_part);
	}

	void Xphorm::onStateLoaded()
	{
		// the device's program memory may have changed, ask again
		m_storeTimer.stopTimer();
		m_storePending = {};
		m_conversionPending = {};
		m_programs.clear();
	}

	uint32_t Xphorm::getReferencedSlot(const uint8_t _part) const
	{
		const auto* bank = m_controller.getParameter("XphormBank", _part);
		const auto* number = m_controller.getParameter("XphormNumber", _part);

		if(!bank || !number || bank->getUnnormalizedValue() > 2 || number->getUnnormalizedValue() > 99)
			return g_noSlot;

		return getSlot(static_cast<uint8_t>(bank->getUnnormalizedValue()), static_cast<uint8_t>(number->getUnnormalizedValue()));
	}

	synthLib::SysexBuffer* Xphorm::getTarget(const uint8_t _part)
	{
		const auto slot = getReferencedSlot(_part);

		if(slot == g_noSlot)
			return nullptr;

		const auto it = m_programs.find(slot);

		if(it == m_programs.end())
		{
			m_programs.insert({slot, {}});
			m_controller.requestProgram(static_cast<uint8_t>(slot / 100), static_cast<uint8_t>(slot % 100));
			return nullptr;
		}

		return it->second.empty() ? nullptr : &it->second;
	}

	void Xphorm::storeTarget(const uint8_t _part, synthLib::SysexBuffer _target, const bool _sendSound)
	{
		const auto number = getNumber(_part);

		// the target itself does not blend
		sdat(_target, mqLib::q::g_xphormMode) = 0;
		_target[wLib::IdxBuffer] = g_bank;
		_target[wLib::IdxLocation] = number;

		m_controller.storeSingle(_target, g_bank, number);

		m_programs[getOwnSlot(_part)] = std::move(_target);

		m_storePending[_part] = false;
		m_conversionPending[_part] = false;

		if(_sendSound)
			useOwnTarget(_part);
	}

	void Xphorm::useOwnTarget(const uint8_t _part)
	{
		const auto number = getNumber(_part);

		auto* bank = m_controller.getParameter("XphormBank", _part);
		auto* num = m_controller.getParameter("XphormNumber", _part);

		if(!bank || !num)
			return;

		if(bank->getUnnormalizedValue() != g_bank || num->getUnnormalizedValue() != number)
		{
			bank->setUnnormalizedValue(g_bank, pluginLib::Parameter::Origin::Ui);
			num->setUnnormalizedValue(number, pluginLib::Parameter::Origin::Ui);
		}

		sendSound(_part);
	}

	void Xphorm::sendSound(const uint8_t _part) const
	{
		const auto sound = m_controller.createSingleDump(mqLib::MidiBufferNum::SingleEditBufferSingleMode, mqLib::MidiSoundLocation::EditBufferCurrentSingle, 0, _part);

		if(!sound.empty())
			m_controller.sendSingle(sound, _part);
	}

	void Xphorm::storePending()
	{
		for(uint8_t part = 0; part < m_storePending.size(); ++part)
		{
			if(!m_storePending[part])
				continue;

			const auto it = m_programs.find(getOwnSlot(part));

			if(it == m_programs.end() || it->second.empty())
				m_storePending[part] = false;
			else
				storeTarget(part, it->second);
		}
	}
}
