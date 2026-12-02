#include "DigiSpaceProcessor.h"

#include "DigiSpaceController.h"
#include "DigiSpaceEditor.h"
#include "skins.h"
#include "BinaryData.h"
#include "baseLib/binarystream.h"

#include "digiSpaceLib/device.h"
#include "digiSpaceLib/patch.h"
#include "synthLib/deviceException.h"
#include "jucePluginLib/processorPropertiesInit.h"
#include "jucePluginEditorLib/pluginEditorState.h"
#include "jucePluginEditorLib/pluginEntry.h"

namespace digiSpaceJucePlugin
{
	namespace
	{
		juce::PropertiesFile::Options getConfigOptions()
		{
			juce::PropertiesFile::Options result;
			result.applicationName = "DSP56300Emulator_DigiSpace";
			result.filenameSuffix = ".settings";
			result.folderName = "DSP56300Emulator_DigiSpace";
			result.osxLibrarySubFolder = "Application Support/DSP56300Emulator_DigiSpace";
			return result;
		}

		constexpr const char* g_romMissing = "The RE-3 firmware 1.0.0 (a 32 KiB image or the A/B lane pair) was not found.";
	}

	DigiSpaceProcessor::DigiSpaceProcessor()
		: jucePluginEditorLib::Processor(
			BusesProperties()
				.withInput("Input", juce::AudioChannelSet::stereo(), true)
				.withOutput("Output", juce::AudioChannelSet::stereo(), true),
			::digiSpaceJucePlugin::getConfigOptions(), pluginLib::initProcessorProperties())
	{
		m_rom = digiSpaceLib::Rom::find();

		std::vector<double> times(digiSpaceLib::KnobMax + 1);
		for (unsigned i = 0; i < times.size(); ++i)
			times[i] = digiSpaceLib::repeatDelaySamples(i) / 32.0;
		m_tempoSync.add(uint8_t(digiSpaceLib::Param::RepeatRate), "RepeatRate", std::move(times));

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

	jucePluginEditorLib::PluginEditorState* DigiSpaceProcessor::createEditorState()
	{
		return new jucePluginEditorLib::PluginEditorStateT<DigiSpaceEditor>(*this, g_includedSkins);
	}

	synthLib::Device* DigiSpaceProcessor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		return new digiSpaceLib::Device(_params);
	}

	void DigiSpaceProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		pluginLib::Processor::getRemoteDeviceParams(_params);
		if (!m_rom)
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, g_romMissing);
		_params.romData = m_rom->data;
		_params.romName = m_rom->name;
	}

	std::vector<std::string> DigiSpaceProcessor::findNewFirmwareImages()
	{
		if (!m_rom)
			m_rom = digiSpaceLib::Rom::find();
		return {};
	}

	pluginLib::Controller* DigiSpaceProcessor::createController()
	{
		// The firmware takes no clock; keep the host's out of its MIDI input.
		getPlugin().setMidiClockEnabled(false);

		auto* controller = new DigiSpaceController(*this);
		for (const auto& control : m_tempoSync.controls())
		{
			auto* parameter = controller->getParameter(control->name, 0);
			control->apply = [parameter](int _value)
			{
				if (parameter && parameter->getUnnormalizedValue() != _value)
					parameter->setUnnormalizedValue(_value, pluginLib::Parameter::Origin::Unknown);
			};
			control->enabled = [controller] { return controller->getParameter("Mode", 0)->getUnnormalizedValue() < 3; };
		}
		return controller;
	}

	void DigiSpaceProcessor::setCurrentProgram(const int _index)
	{
		if (_index < 0 || _index >= getNumPrograms() || _index == m_currentProgram || !m_rom)
			return;
		if (const auto memory = digiSpaceLib::Rom(m_rom->data).factoryMemory(size_t(_index)))
		{
			m_currentProgram = _index;
			static_cast<DigiSpaceController&>(getController()).recallMemory(*memory);
		}
	}

	const juce::String DigiSpaceProcessor::getProgramName(const int _index)
	{
		if (_index < 0 || _index >= getNumPrograms())
			return {};
		constexpr const char* names[] = {"SECHO-1", "SECHO-2", "SECHO-3", "RECHO-1", "RECHO-2"};
		return juce::String(names[_index / 5]) + " / " + juce::String(_index % 5 + 1);
	}

	void DigiSpaceProcessor::saveChunkData(baseLib::BinaryStream& _s)
	{
		jucePluginEditorLib::Processor::saveChunkData(_s);
		m_tempoSync.save(_s);
		baseLib::ChunkWriter cw(_s, "DSPG", 1);
		_s.write(static_cast<uint8_t>(m_currentProgram));
	}

	void DigiSpaceProcessor::loadChunkData(baseLib::ChunkReader& _cr)
	{
		jucePluginEditorLib::Processor::loadChunkData(_cr);
		m_tempoSync.load(_cr);
		_cr.add("DSPG", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			const auto program = _bs.read<uint8_t>();
			if (program < getNumPrograms())
				m_currentProgram = program;
		});
	}

	// The knobs rather than the device's patch: edits reach the device only while the host processes audio, and Logic
	// does not process an idle track, so a project saved before playback lost them.
	bool DigiSpaceProcessor::getStateForSaving(std::vector<uint8_t>& _state)
	{
		const auto start = _state.size();
		if (!jucePluginEditorLib::Processor::getStateForSaving(_state))
			return false;
		if (!hasController())
			return true;
		_state.resize(start + 2); // the framework header
		const auto patch = digiSpaceLib::remote::makePatch(static_cast<DigiSpaceController&>(getController()).snapshot());
		_state.insert(_state.end(), patch.begin(), patch.end());
		return true;
	}

	void DigiSpaceProcessor::getCurrentProgramStateInformation(juce::MemoryBlock& _data)
	{
		static_cast<juce::AudioProcessor&>(*this).getStateInformation(_data); // include tempo divisions in host preset files, too
	}
}

TUS_PLUGIN_ENTRY(digiSpaceJucePlugin::DigiSpaceProcessor)
