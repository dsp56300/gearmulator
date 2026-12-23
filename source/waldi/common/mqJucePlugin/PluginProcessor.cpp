#include "PluginProcessor.h"

#include "mqController.h"
#include "mqPatchManager.h"

#include "baseLib/binarystream.h"
#include "baseLib/filesystem.h"

#include "mqLib/device.h"
#include "mqLib/romloader.h"

#include "synthLib/midiTypes.h"

namespace mqJucePlugin
{
	class Controller;

	AudioPluginAudioProcessor::AudioPluginAudioProcessor(const BusesProperties& _busesProperties, const juce::PropertiesFile::Options& _configOptions, const pluginLib::Processor::Properties& _properties, const mqLib::DeviceModel _baseModel) :
	    Processor(_busesProperties, _configOptions, _properties)
		, m_baseModel(_baseModel)
	{
		setPatchManager(new PatchManager(*this));
	}

	synthLib::Device* AudioPluginAudioProcessor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		auto* device = new mqLib::Device(_params);
		device->setSeqTransportSync(m_seqTransportSync);
		return device;
	}

	void AudioPluginAudioProcessor::setSeqTransportSync(const bool _enabled)
	{
		m_seqTransportSync = _enabled;
		applySeqTransportSyncToDevice();
	}

	void AudioPluginAudioProcessor::applySeqTransportSyncToDevice()
	{
		if (auto* device = dynamic_cast<mqLib::Device*>(getPlugin().getDevice()))
			device->setSeqTransportSync(m_seqTransportSync);
	}

	bool AudioPluginAudioProcessor::isSeqRunning()
	{
		if (const auto* device = dynamic_cast<const mqLib::Device*>(getPlugin().getDevice()))
			return device->isSeqRunning();
		return false;
	}

	void AudioPluginAudioProcessor::startNoteLearn(const std::string& _paramName)
	{
		const std::lock_guard lock(m_noteLearnMutex);
		m_noteLearnParam = _paramName;
	}

	void AudioPluginAudioProcessor::cancelNoteLearn()
	{
		const std::lock_guard lock(m_noteLearnMutex);
		m_noteLearnParam.clear();
	}

	bool AudioPluginAudioProcessor::consumeLearnedNote(std::string& _paramName, uint8_t& _note)
	{
		const std::lock_guard lock(m_noteLearnMutex);

		if (m_noteLearnResult.empty())
			return false;

		_paramName = m_noteLearnResult;
		_note = m_noteLearnNote;
		m_noteLearnResult.clear();
		return true;
	}

	void AudioPluginAudioProcessor::addMidiEvent(const synthLib::SMidiEvent& _ev)
	{
		// note learn: the first note played while armed defines the step's note. Note-offs are sent as
		// note-on with velocity zero by many keyboards, ignore those. Events echoed by the device itself
		// must not arm anything, the running sequencer would otherwise fill in its own notes.
		if ((_ev.a & 0xf0) == synthLib::M_NOTEON && _ev.c > 0 && _ev.source != synthLib::MidiEventSource::Device)
		{
			const std::lock_guard lock(m_noteLearnMutex);

			if (!m_noteLearnParam.empty())
			{
				m_noteLearnResult = m_noteLearnParam;
				m_noteLearnNote = _ev.b;
				m_noteLearnParam.clear();
			}
		}

		Processor::addMidiEvent(_ev);
	}

	mqLib::DeviceModel AudioPluginAudioProcessor::getModel() const
	{
		// the Q is fixed; the microQ upgrades to the voice-expanded model while its toggle is on
		if (m_baseModel == mqLib::DeviceModel::Q)
			return mqLib::DeviceModel::Q;

		return isVoiceExpansionEnabled() ? mqLib::DeviceModel::mQVE : mqLib::DeviceModel::mQ;
	}

	void AudioPluginAudioProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		Processor::getRemoteDeviceParams(_params);

		if (getModel() == mqLib::DeviceModel::Q)
		{
			_params.customData |= 2;

			// the ROM travels with the parameters, a DSP bridge server has no ROM files of its own. The name
			// only has to be a valid file name without our local path, the server names its ROM cache after it
			const auto rom = mqLib::RomLoader::findQROM();

			if(rom.isValid())
			{
				_params.romData = rom.getData();
				_params.romName = baseLib::filesystem::getFilenameWithoutPath(rom.getFilename());
			}

			return;
		}

		const auto rom = mqLib::RomLoader::findROM();

		if(rom.isValid())
		{
			_params.romData = rom.getData();
			_params.romName = rom.getFilename();
		}
	}

	pluginLib::Controller* AudioPluginAudioProcessor::createController()
	{
		return new Controller(*this);
	}

	void AudioPluginAudioProcessor::saveChunkData(baseLib::BinaryStream& s)
	{
		if (m_seqTransportSync)
		{
			baseLib::ChunkWriter cw(s, "QTSY", 1);
			s.write<uint8_t>(m_seqTransportSync ? 1 : 0);
		}
		Processor::saveChunkData(s);
	}

	void AudioPluginAudioProcessor::loadChunkData(baseLib::ChunkReader& _cr)
	{
		_cr.add("QTSY", 1, [this](baseLib::BinaryStream& _binaryStream, uint32_t)
		{
			m_seqTransportSync = _binaryStream.read<uint8_t>() != 0;
			applySeqTransportSyncToDevice();
		});

		Processor::loadChunkData(_cr);
	}
}
