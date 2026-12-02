#include "CandyVerbProcessor.h"

#include <algorithm>

#include "CandyVerbController.h"
#include "CandyVerbEditor.h"
#include "skins.h"
#include "BinaryData.h"

#include "candyVerbLib/device.h"
#include "candyVerbLib/patch.h"
#include "baseLib/binarystream.h"
#include "synthLib/deviceException.h"
#include "jucePluginLib/processorPropertiesInit.h"
#include "jucePluginEditorLib/pluginEditorState.h"
#include "jucePluginEditorLib/pluginEntry.h"

namespace candyVerbJucePlugin
{
	namespace
	{
		juce::PropertiesFile::Options getConfigOptions()
		{
			juce::PropertiesFile::Options result;
			result.applicationName = "DSP56300Emulator_CandyVerb";
			result.filenameSuffix = ".settings";
			result.folderName = "DSP56300Emulator_CandyVerb";
			result.osxLibrarySubFolder = "Application Support/DSP56300Emulator_CandyVerb";
			return result;
		}

		constexpr const char* g_romMissing = "The DEP-5 firmware 1.6 (a 32 KiB image or the two 16 KiB EPROM dumps) was not found.";
	}

	CandyVerbProcessor::CandyVerbProcessor()
		: jucePluginEditorLib::Processor(
			BusesProperties()
				.withInput("Input", juce::AudioChannelSet::stereo(), true)
				.withOutput("Output", juce::AudioChannelSet::stereo(), true),
			::candyVerbJucePlugin::getConfigOptions(), pluginLib::initProcessorProperties())
	{
		m_rom = candyVerbLib::Rom::find();

		if (m_rom)
		{
			const auto word = [&](unsigned _address) { return m_rom->data[_address] | m_rom->data[_address + 1] << 8; };
			const auto add = [&](candyVerbLib::Param _param, const char* _name, unsigned _table, bool _rate = false)
			{
				std::vector<double> times(256);
				for (unsigned i = 0; i < times.size(); ++i)
					times[i] = _rate ? (m_rom->data[_table + i] ? 10000.0 / m_rom->data[_table + i] : INFINITY)
						: word(_table + 2 * i);
				m_tempoSync.add(uint8_t(_param), _name, std::move(times));
			};
			add(candyVerbLib::Param::DelayTime, "DelayTime", 0x3ce6);
			add(candyVerbLib::Param::PreDelay, "PreDelay", 0x34e6);
			add(candyVerbLib::Param::GateTime, "GateTime", 0x38e6);
			add(candyVerbLib::Param::ChorusRate, "ChorusRate", 0x30e6, true);
		}

		// An effect with a handful of knobs: no region locking, no MIDI devices of its own, no routing matrix, no MIDI
		// learn (the host automates the parameters), and no DSP bridge (no DSP56300 to run remotely). Before
		// getController(), which would create the MIDI learn translator.
		Features features;
		features.lockRegions = false;
		features.physicalMidiPorts = false;
		features.midiRoutingMatrix = false;
		features.midiLearn = false;
		features.dspBridge = false;
		setFeatures(features);

		setResamplerMode(synthLib::Resampler::Mode::MameHq);
	}

	jucePluginEditorLib::PluginEditorState* CandyVerbProcessor::createEditorState()
	{
		return new jucePluginEditorLib::PluginEditorStateT<CandyVerbEditor>(*this, g_includedSkins);
	}

	synthLib::Device* CandyVerbProcessor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		return new candyVerbLib::Device(_params);
	}

	void CandyVerbProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		pluginLib::Processor::getRemoteDeviceParams(_params);
		if (!m_rom)
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, g_romMissing);
		_params.romData = m_rom->data;
		_params.romName = m_rom->name;
	}

	std::vector<std::string> CandyVerbProcessor::findNewFirmwareImages()
	{
		if (!m_rom)
			m_rom = candyVerbLib::Rom::find();
		return {};
	}

	pluginLib::Controller* CandyVerbProcessor::createController()
	{
		// The firmware takes no clock; keep the host's out of its MIDI input.
		getPlugin().setMidiClockEnabled(false);

		auto* controller = new CandyVerbController(*this);
		for (const auto& control : m_tempoSync.controls())
		{
			auto* parameter = controller->getParameter(control->name, 0);
			control->enabled = [controller, id = candyVerbLib::Param(control->parameter)]
			{
				const int algorithm = controller->getParameter("Algorithm", 0)->getUnnormalizedValue();
				if (id == candyVerbLib::Param::ChorusRate)
					return algorithm != 1 && algorithm != 6;
				if (id == candyVerbLib::Param::DelayTime)
					return algorithm == 9;
				if (id == candyVerbLib::Param::GateTime)
					return (algorithm >= 6 && algorithm <= 8) || algorithm == 10;
				return algorithm != 0 && algorithm != 9;
			};
			control->apply = [parameter](int _value)
			{
				if (parameter && parameter->getUnnormalizedValue() != _value)
					parameter->setUnnormalizedValue(_value, pluginLib::Parameter::Origin::Unknown);
			};
		}
		return controller;
	}

	int CandyVerbProcessor::getNumPrograms()
	{
		return static_cast<int>(candyVerbLib::sysex::MemoryCount);
	}

	// The current program is not loaded again: hosts re-apply it after restoring a state (JUCE's VST3 wrapper has the
	// same rule), which would replace an edited patch with the factory memory.
	void CandyVerbProcessor::setCurrentProgram(const int _index)
	{
		if (_index < 0 || _index >= getNumPrograms() || _index == m_currentProgram || !m_rom)
			return;
		m_currentProgram = _index;
		if (const auto memory = candyVerbLib::Rom(m_rom->data).factoryMemory(static_cast<size_t>(_index)))
			static_cast<CandyVerbController&>(getController()).recallMemory(*memory);
	}

	const juce::String CandyVerbProcessor::getProgramName(const int _index)
	{
		const auto name = candyVerbLib::factoryMemoryName(static_cast<size_t>(std::max(_index, 0)));
		return juce::String(name.data(), name.size());
	}

	// The knobs rather than the device's patch: edits reach the device only while the host processes audio, and Logic
	// does not process an idle track, so a project saved before playback lost them.
	bool CandyVerbProcessor::getStateForSaving(std::vector<uint8_t>& _state)
	{
		const auto start = _state.size();
		if (!jucePluginEditorLib::Processor::getStateForSaving(_state))
			return false;
		if (!hasController())
			return true;
		_state.resize(start + 2); // the framework header
		const auto patch = candyVerbLib::remote::makePatch(static_cast<CandyVerbController&>(getController()).snapshot());
		_state.insert(_state.end(), patch.begin(), patch.end());
		return true;
	}

	void CandyVerbProcessor::getCurrentProgramStateInformation(juce::MemoryBlock& _data)
	{
		static_cast<juce::AudioProcessor&>(*this).getStateInformation(_data); // include tempo divisions in host preset files, too
	}

	void CandyVerbProcessor::saveChunkData(baseLib::BinaryStream& _s)
	{
		jucePluginEditorLib::Processor::saveChunkData(_s);
		m_tempoSync.save(_s);
		baseLib::ChunkWriter cw(_s, "CVPG", 1);
		_s.write(static_cast<uint8_t>(m_currentProgram));
	}

	void CandyVerbProcessor::loadChunkData(baseLib::ChunkReader& _cr)
	{
		jucePluginEditorLib::Processor::loadChunkData(_cr);
		m_tempoSync.load(_cr);
		_cr.add("CVPG", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			const auto program = _bs.read<uint8_t>();
			if (program < getNumPrograms())
				m_currentProgram = program; // the state carries the patch itself
		});
	}
}

TUS_PLUGIN_ENTRY(candyVerbJucePlugin::CandyVerbProcessor)
