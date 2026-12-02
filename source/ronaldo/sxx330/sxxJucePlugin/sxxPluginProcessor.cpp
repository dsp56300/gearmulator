#include "sxxPluginProcessor.h"

#include "sxxController.h"
#include "sxxPatchManager.h"

#include "sxxLib/device.h"
#include "sxxLib/romloader.h"
#include "sxxLib/srv330patch.h"

#include "synthLib/deviceException.h"

#include "baseLib/binarystream.h"

namespace sxxJucePlugin
{
	namespace
	{
		// A parameter that can follow the host's tempo: its values are times of step ms, or, for a rate, cycles of
		// step Hz, one per division. unitNote: see Processor::unitNoteFor
		struct TempoControl
		{
			const char* name;
			uint8_t parameter;
			int min;
			int max;
			double step;
			bool rate;
			int unitNote;
		};

		// The delay and pre delay times and the modulation rates, from the parameter descriptions. Not the envelope,
		// gate and reverb times, which shape a sound rather than repeat in time
		const std::vector<TempoControl>& tempoControls(const sxxLib::DeviceType _model)
		{
			static const std::vector<TempoControl> srv{
				{"PrDly", 5, 0, 800, 1, false, -1},
				{"PrDyA", 21, 0, 800, 1, false, -1},
				{"PrDyB", 34, 0, 800, 1, false, -1},
				{"DyTmA", 51, 0, 370, 1, false, -1},
				{"DyTmB", 54, 0, 370, 1, false, -1},
				{"ChoRt", 58, 1, 1000, 0.01, true, -1},
			};
			// The taps with a note of the unit's own (Delay, Dly-1..8) follow its Tempo Source. FbDly has one in all
			// but one family, Dly-L and Dly-R in all but the Precision Delay, which counts them in 0.01 ms
			static const std::vector<TempoControl> sde{
				{"PrDly", 130, 0, 800, 1, false, -1},
				{"PrD-L", 128, 0, 200, 1, false, -1},
				{"PrD-R", 129, 0, 200, 1, false, -1},
				{"FbD-L", 66, 0, 12000, 0.1, false, -1},
				{"FbD-R", 67, 0, 12000, 0.1, false, -1},
				{"FbDly", 69, 7, 29000, 0.1, false, 101},
				{"Dly-L", 25, 7, 30000, 0.01, false, 102},
				{"Dly-R", 26, 7, 30000, 0.01, false, 103},
				{"Rate", 131, 1, 1000, 0.01, true, -1},
				{"RateL", 132, 1, 1000, 0.01, true, -1},
				{"RateR", 133, 1, 1000, 0.01, true, -1},
			};
			static const std::vector<TempoControl> sdx{
				{"Rate", 0, 1, 4000, 0.01, true, -1},
				{"Lo-Rt", 2, 1, 4000, 0.01, true, -1},
				{"LM-Rt", 3, 1, 4000, 0.01, true, -1},
				{"Md-Rt", 4, 1, 4000, 0.01, true, -1},
				{"HM-Rt", 5, 1, 4000, 0.01, true, -1},
				{"Hi-Rt", 6, 1, 4000, 0.01, true, -1},
				{"PrDly", 22, 0, 2000, 0.1, false, -1},
				{"Lo-PD", 23, 0, 2000, 0.1, false, -1},
				{"LM-PD", 24, 0, 2000, 0.1, false, -1},
				{"Md-PD", 25, 0, 2000, 0.1, false, -1},
				{"HM-PD", 26, 0, 2000, 0.1, false, -1},
				{"Hi-PD", 27, 0, 2000, 0.1, false, -1},
				{"PD-1", 28, 0, 600, 0.1, false, -1},
				{"PD-2", 29, 0, 600, 0.1, false, -1},
				{"PD-3", 30, 0, 600, 0.1, false, -1},
				{"PD-4", 31, 0, 600, 0.1, false, -1},
				{"PD-5", 32, 0, 600, 0.1, false, -1},
				{"PD-6", 33, 0, 600, 0.1, false, -1},
				{"PD-7", 34, 0, 600, 0.1, false, -1},
				{"PD-8", 35, 0, 600, 0.1, false, -1},
			};
			static const std::vector<TempoControl> none;

			switch (_model)
			{
			case sxxLib::DeviceType::Srv: return srv;
			case sxxLib::DeviceType::Sde: return sde;
			case sxxLib::DeviceType::Sdx: return sdx;
			default:                      return none;
			}
		}
	}

	Processor::Processor(const BusesProperties& _busesProperties,
	                     const juce::PropertiesFile::Options& _configOptions,
	                     const pluginLib::Processor::Properties& _properties,
	                     const sxxLib::DeviceType _model)
		: jucePluginEditorLib::Processor(_busesProperties, _configOptions, _properties)
		, m_model(_model)
	{
		// Discover ROMs first so getRemoteDeviceParams() (called transitively via
		// getController() → newDevice()) can hand the right ROM to the device.
		findRoms();

		// Before any state is loaded, which picks among them. A table indexed by the parameter's value, as TempoSync
		// wants it: values below the minimum are none
		for (const auto& c : tempoControls(m_model))
		{
			std::vector<double> ms(static_cast<size_t>(c.max) + 1, -1.0);
			for (int v = c.min; v <= c.max; ++v)
				ms[static_cast<size_t>(v)] = c.rate ? 1000.0 / (v * c.step) : v * c.step;
			m_tempoSync.add(c.parameter, c.name, std::move(ms));
		}

		setPatchManager(new PatchManager(*this));
	}

	int Processor::unitNoteFor(const sxxLib::DeviceType _model, const uint8_t _parameter)
	{
		for (const auto& c : tempoControls(_model))
		{
			if (c.parameter == _parameter)
				return c.unitNote;
		}
		return -1;
	}

	void Processor::findRoms()
	{
		auto allRoms = sxxLib::RomLoader::findROMs();
		for (auto& rom : allRoms)
		{
			if (!rom.isValid() || rom.getDeviceType() != m_model)
				continue;

			for (const auto& p : rom.getFactoryPatches())
				m_patches.push_back(p);

			m_roms.push_back(std::move(rom));
		}

		// Map each algorithm to the first factory preset that uses it, so the algorithm
		// dropdown can switch by loading a real, valid program (see Controller::switchAlgorithm).
		// The algorithm is a single byte in the patch, so one entry per possible value
		// covers every device without needing its algorithm count here.
		m_algorithmToProgram.assign(256, -1);
		for (size_t i = 0; i < m_patches.size(); ++i)
		{
			const auto block = sxxLib::srv330::decodeRomPatch(m_patches[i].m_rawData.data(), m_patches[i].m_rawData.size());
			if (!block)
				continue;
			const auto a = static_cast<size_t>(block->algorithm);
			if (a < m_algorithmToProgram.size() && m_algorithmToProgram[a] < 0)
				m_algorithmToProgram[a] = static_cast<int>(i);
		}
	}

	std::vector<std::string> Processor::findNewFirmwareImages()
	{
		if (!m_roms.empty())
			return {};

		findRoms();

		if (m_roms.empty())
			return {};

		// the host's programs are the factory presets. The patch manager and the editor follow evFirmwareChanged, which
		// the reboot after this invokes
		updateHostDisplay(ChangeDetails().withProgramChanged(true));
		return {};
	}

	uint32_t Processor::getDefaultLatencyBlocks()
	{
		// No extra block by default: the device runs on the audio thread, so there is no DSP
		// thread for a block of latency to buffer - it would only delay the output.
		return 0;
	}

	synthLib::Device* Processor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		return new sxxLib::Device(_params);
	}

	void Processor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		pluginLib::Processor::getRemoteDeviceParams(_params);

		if (m_roms.empty())
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "A firmware rom (.bin) is required, but was not found.");

		const auto& rom = m_roms.front();
		_params.romData = rom.getData();
		_params.romName = rom.getName();
	}

	pluginLib::Controller* Processor::createController()
	{
		// Only the SDE-330 listens to MIDI clock: with TpSrc set to MIDI its delay taps follow
		// the tempo as note values. The SRV-330 and SDX-330 ignore clock.
		getPlugin().setMidiClockEnabled(m_model == sxxLib::DeviceType::Sde);

		auto* controller = new Controller(*this, m_model);

		// A control follows the tempo only while the program has its parameter, and on the D-330 only while the
		// unit's own note for it is not there. Until the program is known, a fresh instance that never loaded one,
		// anything goes but such a D-330 time. Both called on the audio thread
		for (const auto& control : m_tempoSync.controls())
		{
			auto* parameter = controller->getParameter(control->name, 0);
			const auto number = control->parameter;
			const auto unitNote = unitNoteFor(m_model, number);
			control->enabled = [controller, number, unitNote]
			{
				if (!controller->isProgramKnown())
					return unitNote < 0;
				return controller->isInProgram(number) && (unitNote < 0 || !controller->isInProgram(static_cast<uint8_t>(unitNote)));
			};
			control->apply = [parameter](const int _value)
			{
				if (parameter && parameter->getUnnormalizedValue() != _value)
					parameter->setUnnormalizedValue(_value, pluginLib::Parameter::Origin::Unknown);
			};
		}

		return controller;
	}

	int Processor::getNumPrograms()
	{
		return static_cast<int>(m_patches.size());
	}

	int Processor::getCurrentProgram()
	{
		return std::max(0, m_currentProgram.load());
	}

	void Processor::setCurrentProgram(int _index)
	{
		// A host may set the program it reads back, right after it restored a project too. That must not load the
		// preset again over the restored edits. A custom patch reports 0 but is no preset, picking 0 loads it then
		if (_index == m_currentProgram.load())
			return;

		loadFactoryProgram(_index);
	}

	void Processor::loadFactoryProgram(const int _index)
	{
		if (_index < 0 || _index >= static_cast<int>(m_patches.size()))
			return;

		m_currentProgram = _index;
		m_programModified = false;
		m_programChangeNotifier.triggerAsyncUpdate();

		// a preset has times of its own
		m_tempoSync.clear();

		const auto& p = m_patches[_index];

		// Load the program by its actual patch DATA through the controller's edit-
		// buffer load (a reliable scratch-slot stage + Program Change inside the
		// device), NOT a bare 7-bit Program Change of the program number. The SRV-330
		// addresses its 300 programs through a Program Change Map, so a raw PC reaches
		// only the first 128 — programs >= 128 truncated to the wrong slot (or none),
		// which is why some factory presets loaded and others silently didn't. The
		// data-load path switches algorithm and works for every program; it applies the
		// loaded block to the JUCE parameters directly (no edit-buffer readback - a
		// poll landing before the firmware finishes would return the previous patch).
		if (auto* ctrl = dynamic_cast<Controller*>(&getController()))
		{
			ctrl->forgetLiveOnlyEdits();
			ctrl->loadUserPatch(p.m_rawData);
		}
	}

	int Processor::findFirstProgramByAlgorithm(uint8_t _algorithm) const
	{
		return _algorithm < m_algorithmToProgram.size() ? m_algorithmToProgram[_algorithm] : -1;
	}

	const juce::String Processor::getProgramName(int _index)
	{
		if (_index < 0 || _index >= static_cast<int>(m_patches.size()))
			return {};

		return m_patches[_index].m_name;
	}

	void Processor::loadCustomPatch(const std::vector<uint8_t>& _romPatch)
	{
		setCustomProgram();
		setProgramModified(false);
		m_tempoSync.clear();

		if (auto* ctrl = dynamic_cast<Controller*>(&getController()))
		{
			ctrl->forgetLiveOnlyEdits();
			ctrl->loadUserPatch(_romPatch);
		}
	}

	void Processor::setCustomProgram()
	{
		if (m_currentProgram.exchange(-1) != -1)
			m_programChangeNotifier.triggerAsyncUpdate();
	}

	void Processor::setProgramModified(const bool _modified)
	{
		if (m_programModified.exchange(_modified) != _modified)
			m_programChangeNotifier.triggerAsyncUpdate();
	}

	int Processor::getDisplayProgramNumber() const
	{
		const auto index = m_currentProgram.load();
		if (index < 0 || index >= static_cast<int>(m_patches.size()))
			return -1;

		// The factory presets counted from 1. The unit's own numbers start where its bank does (101 on the R-330, 201
		// on the D-330 and X-330), which reads as if the presets before it were missing
		return index + 1;
	}

	void Processor::saveChunkData(baseLib::BinaryStream& _s)
	{
		jucePluginEditorLib::Processor::saveChunkData(_s);

		m_tempoSync.save(_s);

		if (m_programModified)
		{
			baseLib::ChunkWriter cw(_s, "SXMD", 1);
			_s.write(static_cast<uint8_t>(1));
		}

		const auto program = m_currentProgram.load();
		if (program < 0)
			return;

		baseLib::ChunkWriter cw(_s, "SXPG", 1);
		_s.write(static_cast<int32_t>(program));
	}

	void Processor::loadChunkData(baseLib::ChunkReader& _cr)
	{
		jucePluginEditorLib::Processor::loadChunkData(_cr);

		m_tempoSync.load(_cr);

		// the chunk is only written for a factory preset, a state without it holds another patch
		setCustomProgram();
		setProgramModified(false);

		// a chunk of its own, so a build that does not know it still reads the program
		_cr.add("SXMD", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			setProgramModified(_bs.read<uint8_t>() != 0);
		});

		_cr.add("SXPG", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			const auto program = _bs.read<int32_t>();
			if (program < 0 || program >= static_cast<int32_t>(m_patches.size()))
				return;

			// not setCurrentProgram: the device state that came with it holds the patch, edits included
			m_currentProgram = program;
			m_programChangeNotifier.triggerAsyncUpdate();
		});
	}

	double Processor::getTailLengthSeconds() const
	{
		return INFINITY;
	}
}
