#include "wController.h"

#include <cassert>
#include <cstdio>
#include <iterator>

#include "dsp56kBase/logging.h"

namespace wJucePlugin
{
	Controller::Controller(pluginLib::Processor& _processor, const std::string& _parameterDescJsonFilename, const uint8_t _deviceId)
		: pluginLib::Controller(_processor, _parameterDescJsonFilename)
		, m_deviceId(_deviceId)
	{
	}

	void Controller::setBulkTransfer(const bool _bulk)
	{
		if(_bulk)
		{
			++m_bulkTransferCount;
			return;
		}

		if(!m_bulkTransferCount || --m_bulkTransferCount)
			return;

		requestAllPatches();
	}

	std::vector<uint8_t> Controller::getPartsForMidiChannel(const uint8_t _channel)
	{
		if (!isMultiMode())
			return {0};

		std::vector<uint8_t> parts;

		for (uint8_t p=0; p<getPartCount(); ++p)
		{
			char paramName[16];
			(void)snprintf(paramName, std::size(paramName), "MI%dMidiChannel", static_cast<int>(p));
			auto* param = getParameter(paramName, 0);
			assert(param && "parameter not found");
			const auto v = param->getUnnormalizedValue();
			if (v < 2 || v - 2 == _channel)	// omni, global, 0, 1, ....
				parts.push_back(p);
		}
		return parts;
	}

	void Controller::applySingleParameterChange(pluginLib::MidiPacket::Data& _data, const synthLib::MidiEventSource _source)
	{
		const auto page = _data[pluginLib::MidiDataType::Page];
		const auto index = _data[pluginLib::MidiDataType::ParameterIndex];
		const auto part = _data[pluginLib::MidiDataType::Part];
		const auto value = _data[pluginLib::MidiDataType::ParameterValue];

		auto& params = findSynthParam(part, page, index);

		for (auto& param : params)
			param->setValueFromSynth(value, midiEventSourceToParameterOrigin(_source));

		LOG("Single parameter " << static_cast<int>(index) << ", page " << static_cast<int>(page) << " for part " << static_cast<int>(part) << " changed to value " << static_cast<int>(value));
	}
}
