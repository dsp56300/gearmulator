#include <algorithm>
#include <cctype>
#include <chrono>
#include <random>

#include "fakeAudioDevice.h"
#include "pluginHost.h"
#include "logger.h"
#include "baseLib/binarystream.h"
#include "baseLib/commandline.h"
#include "baseLib/filesystem.h"
#include "baseLib/os.h"

#if defined(__APPLE__)
// CoreFoundation's header clashes with juce::Point, -messageloop needs this one function
extern "C"
{
	extern const void* const kCFRunLoopDefaultMode;
	int32_t CFRunLoopRunInMode(const void* _mode, double _seconds, unsigned char _returnAfterSourceHandled);
}
#endif

namespace
{
	// The host wraps the plugin state per format: VST2 keeps the processor state as it is, the VST3 host and the LV2
	// plugin store it as MemoryBlock::toBase64Encoding text ("<size>.<chars>") in XML or Turtle. Find it by the
	// length-prefixed string "DSP56300" that jucePluginLib::Processor writes first
	std::vector<uint8_t> findProcessorState(const MemoryBlock& _hostState)
	{
		static constexpr uint8_t magic[] = {8, 0, 0, 0, 'D', 'S', 'P', '5', '6', '3', '0', '0'};

		auto find = [](const void* _data, const size_t _size) -> std::vector<uint8_t>
		{
			const auto* begin = static_cast<const uint8_t*>(_data);
			const auto* end = begin + _size;
			const auto* it = std::search(begin, end, std::begin(magic), std::end(magic));
			return {it, end};
		};

		if (auto s = find(_hostState.getData(), _hostState.getSize()); !s.empty())
			return s;

		const auto* data = static_cast<const uint8_t*>(_hostState.getData());
		const auto size = _hostState.getSize();

		auto isBase64 = [](const uint8_t _c) { return std::isalnum(_c) || _c == '.' || _c == '+'; };

		for (size_t i = 0; i < size; ++i)
		{
			if (!std::isdigit(data[i]) || (i > 0 && isBase64(data[i - 1])))
				continue;

			auto end = i;
			while (end < size && isBase64(data[end]))
				++end;

			MemoryBlock decoded;
			if (decoded.fromBase64Encoding(String(reinterpret_cast<const char*>(data + i), end - i)))
			{
				if (auto s = find(decoded.getData(), decoded.getSize()); !s.empty())
					return s;
			}
			i = end;
		}
		return {};
	}

	// size of the device state in the MIDI chunk of a processor state, without the version and type byte that
	// synthLib::Plugin::getState puts in front. 0 if there is none, as with the DummyDevice of a plugin without ROM
	size_t getDeviceStateSize(const std::vector<uint8_t>& _processorState)
	{
		baseLib::BinaryStream s(_processorState);
		s.readString();			// magic
		s.read<uint32_t>();		// version

		std::vector<uint8_t> chunks;
		s.read(chunks);

		baseLib::BinaryStream cs(chunks);
		baseLib::ChunkReader cr(cs);

		size_t size = 0;
		cr.add("MIDI", 1, [&](baseLib::BinaryStream& _s, uint32_t)
		{
			std::vector<uint8_t> deviceState;
			_s.read(deviceState);
			size = deviceState.size() > 2 ? deviceState.size() - 2 : 0;
		});
		cr.read();
		return size;
	}
}

class JuceAppLifetimeObjects
{
public:
	JuceAppLifetimeObjects()
	{
		MessageManager::getInstance();
	}
	~JuceAppLifetimeObjects()
	{
        DeletedAtShutdown::deleteAll();
		MessageManager::deleteInstance();
	}
private:
	JUCE_DECLARE_NON_COPYABLE(JuceAppLifetimeObjects)
	JUCE_DECLARE_NON_MOVEABLE(JuceAppLifetimeObjects)
};

int main(const int _argc, char* _argv[])
{
	baseLib::disableErrorDialogs();

	baseLib::CommandLine cmdLine(_argc, _argv);

	StdoutLogger logger;

	auto error = [](const String& _msg) -> int
	{
		Logger::writeToLog("Error: " + _msg);
		Logger::writeToLog("Usage:\n"
			"pluginTester -plugin <pathToPlugin> [-seconds n -blocks n -blocksize n -samplerate x -forever -repeat n]\n"
			"             [-loadstate <file> -dumpstate <file> -editor -notes <seconds> -wav <file>]\n"
			"             [-listparams -paramtexts]\n"
			"             [-flood n -floodonly <texts> -floodskip <texts> -seed n]\n"
			"\n"
			"-flood      gives n automatable parameters, all for 0, a random value before every block, one after the\n"
			"            other, as a host that writes all automation at once does. -floodonly / -floodskip take / leave\n"
			"            out those whose name contains one of the texts, separated by |. -seed changes the values\n"
			"-listparams lists the parameters as a host sees them, the names -script takes\n"
			"-paramtexts parses the text of each parameter's minimum, middle and maximum back as a host does with a\n"
			"            typed value, lists those that do not come back the same\n"
			"-loadstate  loads a state written by -dumpstate before the blocks are processed\n"
			"-dumpstate  writes the plugin state after the blocks, the last repeat wins. Fails if it holds no device\n"
			"            state, which is the case without a ROM or before the firmware booted. The host wraps the\n"
			"            state per plugin format, compare dumps of one format only\n"
			"-editor     creates the editor before the blocks and deletes it after them in every repeat, without a\n"
			"            window\n"
			"-notes      plays middle C every <seconds>, released half way to the next one, at exact sample positions\n"
			"-wav        writes the first two outputs to a 32 bit float WAV file\n"
			"\n"
			"Before using -dumpstate to prove that a change keeps the state the same:\n"
			"- install the ROMs and use the same config for the plugin before and after (resampler, skin variables)\n"
			"- find a block count past the firmware boot of the product: a dump after n blocks must equal one after\n"
			"  2n blocks, and two runs must agree");
		return 1;
	};

	const auto repeatCount = cmdLine.getInt("repeat", 1);
	try
	{
	  for (int repeatIdx = 0; repeatIdx < repeatCount; ++repeatIdx)
	  {
		if (repeatCount > 1)
		{
			char msg[64];
			(void)snprintf(msg, sizeof(msg), "=== Repeat %d / %d ===", repeatIdx + 1, repeatCount);
			Logger::writeToLog(msg);
		}

	    ConsoleApplication app;

		std::string pluginPathName = cmdLine.get("plugin");

		if (pluginPathName.empty())
		{
			return error("No plugin specified");
		}

	    {
		    // juce wants the folder for a VST3/LV2 plugin instead of the actual file
		    const auto lowercase = baseLib::filesystem::lowercase(pluginPathName);

		    auto start = lowercase.find(".vst3");
		    if (start == std::string::npos)
				start = lowercase.find(".lv2");
		    if (start == std::string::npos)
			    start = lowercase.find(".component");
		    if (start == std::string::npos)
			    start = lowercase.find(".vst");

		    if (start != std::string::npos)
		    {
			    auto slash = pluginPathName.find_first_of("\\/", start);

			    if (slash != std::string::npos)
				    pluginPathName = pluginPathName.substr(0, slash);
		    }
	    }

	    JuceAppLifetimeObjects jalto;

	    CommandLinePluginHost pluginHost;

		const auto& formatManager = pluginHost.getFormatManager();

		PluginDescription desc;

		for (int i = 0; i < formatManager.getNumFormats(); ++i)
		{
			auto* format = formatManager.getFormat(i);

			if (!format)
				continue;

			Logger::writeToLog("Attempt to load plugin as type " + format->getName());

		    KnownPluginList plugins;

			OwnedArray<PluginDescription> typesFound;
			plugins.scanAndAddFile(pluginPathName, true,typesFound, *format);

			const auto types = plugins.getTypes();

			if (types.isEmpty())
				continue;

			desc = types.getFirst();
			break;
		}

		if (desc.fileOrIdentifier.isEmpty())
			return error("Failed to find plugin " + pluginPathName);

	    if (!pluginHost.loadPlugin(desc))
			return error("Failed to load plugin " + pluginPathName);

		FakeAudioIODevice audioDevice;

		const uint32_t numIns = pluginHost.getCurrentProcessor()->getTotalNumInputChannels();
		const uint32_t numOuts = pluginHost.getCurrentProcessor()->getTotalNumOutputChannels();

		const auto blocksize = cmdLine.getInt("blocksize", 512);
		const auto samplerate = cmdLine.getFloat("samplerate", 48000.0f);

		auto res = audioDevice.open(numIns, numOuts, samplerate, blocksize);

		if (res.isNotEmpty())
			return error("Failed to open audio device: " + res);

		audioDevice.start(&pluginHost);

		auto& processor = *pluginHost.getCurrentProcessor();

		if (const auto loadState = cmdLine.get("loadstate"); !loadState.empty())
		{
			std::vector<uint8_t> state;
			if (!baseLib::filesystem::readFile(state, loadState) || state.empty())
				return error("Failed to read state from " + loadState);
			processor.setStateInformation(state.data(), static_cast<int>(state.size()));
			Logger::writeToLog("Loaded state from " + loadState);
		}

		// -listparams: the parameters as a host sees them, the names -script takes
		if (cmdLine.contains("listparams"))
		{
			for (auto* p : processor.getParameters())
				Logger::writeToLog(String(p->getParameterIndex()) + ": " + p->getName(128));
		}

		// -paramtexts: the text of each parameter's minimum, middle and maximum, parsed back as a host does with a
		// value that the user types
		if (cmdLine.contains("paramtexts"))
		{
			int failed = 0;
			for (auto* p : processor.getParameters())
			{
				for (const float v : {0.0f, 0.5f, 1.0f})
				{
					const auto text = p->getText(v, 128);
					const auto back = p->getText(p->getValueForText(text), 128);
					if (back == text)
						continue;
					++failed;
					Logger::writeToLog(p->getName(128) + ": \"" + text + "\" parses back as \"" + back + "\"");
				}
			}
			const auto count = processor.getParameters().size() * 3;
			Logger::writeToLog("paramtexts: " + String(failed) + " of " + String(count) + " texts do not parse back");
		}

		// declared after the host, so it is deleted before the plugin: a processor must not be deleted while its editor exists
		std::unique_ptr<AudioProcessorEditor> editor;

		if (cmdLine.contains("editor"))
		{
			editor.reset(processor.createEditorIfNeeded());
			if (!editor)
				return error("The plugin did not create an editor");
			Logger::writeToLog("Created editor");
		}

		const auto forever = cmdLine.contains("forever");

		if (forever)
		{
			uint64_t blockCount = 0;
			uint64_t sr = static_cast<uint64_t>(samplerate);

			uint64_t lastMinutes = 0;

			using Clock = std::chrono::high_resolution_clock;

			const auto tBegin = Clock::now();

			while (true)
			{
				audioDevice.processAudio();
				++blockCount;

				auto formatDuration = [](const uint64_t _seconds) -> std::string
				{
					char temp[64];
					const auto minutes = _seconds / 60;
					const auto hours = minutes / 60;
					const auto s = _seconds - minutes * 60;
					const auto m = minutes - hours * 60;
					(void)snprintf(temp, sizeof(temp), "%02uh %02um %02us", static_cast<uint32_t>(hours), static_cast<uint32_t>(m), static_cast<uint32_t>(s));
					return temp;
				};

				const auto totalSeconds = blockCount * blocksize / sr;
				const auto minutes = totalSeconds / 60;

				if (minutes != lastMinutes)
				{
					const auto t2 = Clock::now();
					const auto duration = std::chrono::duration_cast<std::chrono::seconds>(t2 - tBegin).count();

					const auto speed = static_cast<double>(totalSeconds) * 100.0 / static_cast<double>(duration);

					char temp[64];
					(void)snprintf(temp, sizeof(temp), "Processed %s, elapsed %s, speed %2.2f%%", formatDuration(totalSeconds).c_str(), formatDuration(duration).c_str(), speed);
					Logger::writeToLog(temp);
					lastMinutes = minutes;
				}
			}
		}

		const auto seconds = cmdLine.getInt("seconds", 0);
		auto blocks = cmdLine.getInt("blocks", 0);

		if (blocks && seconds)
			return error("Cannot specify both blocks and seconds");

		if (seconds)
		{
			blocks = static_cast<int>(samplerate) / blocksize * seconds;
			if (blocks == 0)
				blocks = 1;
		}

		// -notes and -wav process the blocks here, not through the audio device: its player stamps MIDI by the wall
		// clock, a timing test needs it at exact sample positions
		const auto notePeriod = static_cast<int64_t>(cmdLine.getFloat("notes", 0.0f) * samplerate);
		const auto wavFile = cmdLine.get("wav");
		const auto direct = notePeriod > 0 || !wavFile.empty();

		AudioBuffer<float> buffer(static_cast<int>(std::max(numIns, numOuts)), blocksize);
		std::vector<MidiMessage> scriptMidi;	// -script noteon/noteoff/syx, sent at the start of the next block
		AudioBuffer<float> recording(2, wavFile.empty() ? 0 : blocks * blocksize);
		MidiBuffer midi;

		auto processBlock = [&](const int _block)
		{
			if (!direct)
			{
				audioDevice.processAudio();
				return;
			}

			buffer.clear();
			midi.clear();

			for (const auto& m : scriptMidi)
				midi.addEvent(m, 0);
			scriptMidi.clear();

			const auto blockStart = static_cast<int64_t>(_block) * blocksize;

			for (int i = 0; notePeriod > 0 && i < blocksize; ++i)
			{
				const auto pos = blockStart + i;
				if (pos > 0 && pos % notePeriod == 0)
					midi.addEvent(MidiMessage::noteOn(1, 60, static_cast<uint8>(100)), i);
				else if (pos > notePeriod && pos % notePeriod == notePeriod / 2)
					midi.addEvent(MidiMessage::noteOff(1, 60), i);
			}

			{
				const ScopedLock lock(processor.getCallbackLock());
				processor.processBlock(buffer, midi);
			}

			for (int c = 0; c < recording.getNumChannels() && recording.getNumSamples(); ++c)
				recording.copyFrom(c, static_cast<int>(blockStart), buffer, std::min(c, buffer.getNumChannels() - 1), 0, blocksize);
		};

		int lastPercent = -1;

		char temp[128];

		// Optional scripted parameter test:
		//   -script "<block>:<ParamName>=<value>;..."   set unnormalized parameter values at given blocks
		//                                               (pseudo-param "sine=<hz>,<amp>" feeds a sine input,
		//                                               "noteon=<key>" / "noteoff=<key>" play a note on channel 1
		//                                               and "syx=<file>" sends the SysEx in a file, all three
		//                                               with -wav or -notes only)
		//   -rmsevery <n>                               print output RMS every n blocks
		const auto script = cmdLine.get("script");
		const auto rmsEvery = cmdLine.getInt("rmsevery", 0);
		const auto messageLoopMs = cmdLine.getInt("messageloop", 0);

		struct ScriptEvent { int block; std::string name; std::string value; };
		std::vector<ScriptEvent> scriptEvents;
		{
			std::istringstream ss(script);
			std::string item;
			while (std::getline(ss, item, ';'))
			{
				const auto colon = item.find(':');
				const auto eq = item.find('=', colon == std::string::npos ? 0 : colon);
				if (colon == std::string::npos || eq == std::string::npos)
					continue;
				scriptEvents.push_back({std::atoi(item.substr(0, colon).c_str()),
					item.substr(colon + 1, eq - colon - 1), item.substr(eq + 1)});
			}
		}

		auto setParam = [&](const std::string& _name, const std::string& _value)
		{
			for (auto* p : pluginHost.getCurrentProcessor()->getParameters())
			{
				if (p->getName(128).toStdString() != _name)
					continue;
				auto* rp = dynamic_cast<RangedAudioParameter*>(p);
				const auto norm = rp ? rp->convertTo0to1(std::stof(_value)) : std::stof(_value);
				p->setValueNotifyingHost(norm);
				(void)snprintf(temp, sizeof(temp), "script: set '%s' = %s (norm %.4f)", _name.c_str(), _value.c_str(), norm);
				Logger::writeToLog(temp);
				return;
			}
			Logger::writeToLog("script: parameter not found: " + String(_name));
		};

		float sineHz = 0.f, sineAmp = 0.f;
		double sinePhase = 0;
		double rmsAcc = 0;
		long rmsCount = 0;

		// -flood, see the usage
		std::vector<AudioProcessorParameter*> floodParams;
		const auto floodCount = cmdLine.getInt("flood", 0);
		std::mt19937 floodRandom(static_cast<uint32_t>(cmdLine.getInt("seed", 1) + repeatIdx));
		size_t floodNext = 0;

		auto nameMatches = [](const String& _name, const std::string& _texts)
		{
			StringArray texts;
			texts.addTokens(String(_texts), "|", "");
			for (const auto& t : texts)
			{
				if (t.isNotEmpty() && _name.contains(t))
					return true;
			}
			return false;
		};

		if (cmdLine.contains("flood"))
		{
			const auto only = cmdLine.get("floodonly");
			const auto skip = cmdLine.get("floodskip");

			for (auto* p : processor.getParameters())
			{
				const auto name = p->getName(128);
				if (p->isAutomatable() && (only.empty() || nameMatches(name, only)) && !nameMatches(name, skip))
					floodParams.push_back(p);
			}
			Logger::writeToLog("flood: " + String(floodParams.size()) + " parameters");
		}

		const auto floodBlock = floodCount > 0 ? std::min(static_cast<size_t>(floodCount), floodParams.size())
			: floodParams.size();
		std::uniform_real_distribution<float> floodValue(0.0f, 1.0f);

		for (int i=0; i<blocks; ++i)
		{
			for (size_t f = 0; f < floodBlock; ++f)
				floodParams[floodNext++ % floodParams.size()]->setValue(floodValue(floodRandom));

			for (const auto& ev : scriptEvents)
			{
				if (ev.block != i)
					continue;
				if (ev.name == "sine")
					(void)sscanf(ev.value.c_str(), "%f,%f", &sineHz, &sineAmp);
				else if (ev.name == "noteon")
					scriptMidi.push_back(MidiMessage::noteOn(1, std::atoi(ev.value.c_str()), static_cast<uint8>(100)));
				else if (ev.name == "noteoff")
					scriptMidi.push_back(MidiMessage::noteOff(1, std::atoi(ev.value.c_str())));
				else if (ev.name == "syx")
				{
					std::vector<uint8_t> syx;
					if (!baseLib::filesystem::readFile(syx, ev.value))
						return error("Failed to read " + ev.value);
					for (size_t b = 0; b < syx.size(); ++b)
					{
						if (syx[b] != 0xf0)
							continue;
						const auto e = std::find(syx.begin() + static_cast<std::ptrdiff_t>(b), syx.end(), 0xf7);
						if (e == syx.end())
							break;
						const auto end = static_cast<size_t>(e - syx.begin());
						scriptMidi.push_back(MidiMessage::createSysExMessage(syx.data() + b + 1, static_cast<int>(end - b - 1)));
						b = end;
					}
				}
				else
					setParam(ev.name, ev.value);
			}

			// the sine input goes through the audio device; -notes and -wav process their own buffer
			if (!direct)
			{
				auto& deviceBuffer = audioDevice.getBuffer();
				if (sineAmp > 0.f)
				{
					for (int s = 0; s < deviceBuffer.getNumSamples(); ++s)
					{
						const auto v = static_cast<float>(sineAmp * std::sin(sinePhase));
						sinePhase += 2.0 * 3.14159265358979 * sineHz / samplerate;
						for (int c = 0; c < deviceBuffer.getNumChannels(); ++c)
							deviceBuffer.setSample(c, s, v);
					}
				}
				else if (!script.empty())
					deviceBuffer.clear();
			}

			processBlock(i);

			// -messageloop <ms>: lets the message thread run between blocks, timers and async callbacks included, as
			// it does in a host
			if (messageLoopMs > 0)
			{
#if defined(__APPLE__)
				CFRunLoopRunInMode(kCFRunLoopDefaultMode, messageLoopMs / 1000.0, false);
#elif JUCE_MODAL_LOOPS_PERMITTED
				MessageManager::getInstance()->runDispatchLoopUntil(messageLoopMs);
#endif
			}

			if (rmsEvery > 0)
			{
				const auto& out = direct ? buffer : audioDevice.getBuffer();
				for (int c = 0; c < out.getNumChannels(); ++c)
					for (int s = 0; s < out.getNumSamples(); ++s)
					{
						const auto v = out.getSample(c, s);
						rmsAcc += static_cast<double>(v) * v;
						++rmsCount;
					}
				if ((i + 1) % rmsEvery == 0)
				{
					(void)snprintf(temp, sizeof(temp), "block %4d rms %.6f", i + 1, std::sqrt(rmsAcc / static_cast<double>(rmsCount)));
					Logger::writeToLog(temp);
					rmsAcc = 0;
					rmsCount = 0;
				}
			}

			if (rmsEvery)
				continue;

			const auto percent = i * 100 / blocks;

			if (percent == lastPercent)
				continue;
			lastPercent = percent;

			(void)snprintf(temp, sizeof(temp), "Progress: %d%% (%d/%d blocks)", percent, i, blocks);
			Logger::writeToLog(temp);
		}

		(void)snprintf(temp, sizeof(temp), "Progress: %d%% (%d/%d blocks)", 100, blocks, blocks);
		Logger::writeToLog(temp);

		if (!wavFile.empty())
		{
			File file(wavFile);
			file.deleteFile();

			auto stream = std::make_unique<FileOutputStream>(file);
			WavAudioFormat wav;
			std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(stream.get(), samplerate, 2, 32, {}, 0));
			if (!writer)
				return error("Failed to create " + wavFile);
			stream.release();	// owned by the writer now

			if (!writer->writeFromAudioSampleBuffer(recording, 0, recording.getNumSamples()))
				return error("Failed to write " + wavFile);
			Logger::writeToLog("Wrote " + String(wavFile));
		}

		if (const auto dumpState = cmdLine.get("dumpstate"); !dumpState.empty())
		{
			MemoryBlock state;
			processor.getStateInformation(state);

			const auto processorState = findProcessorState(state);
			if (processorState.empty())
				return error("The plugin state holds no state of a gearmulator plugin");

			// without a device state, two dumps would compare equal for the wrong reason
			const auto deviceStateSize = getDeviceStateSize(processorState);
			if (!deviceStateSize)
				return error("The plugin state holds no device state: no ROM, or the firmware did not finish booting yet (process more blocks)");

			if (!baseLib::filesystem::writeFile(dumpState, static_cast<const uint8_t*>(state.getData()), state.getSize()))
				return error("Failed to write state to " + dumpState);

			Logger::writeToLog("Wrote state to " + String(dumpState) + ", " + String(state.getSize()) + " bytes, device state " + String(deviceStateSize) + " bytes");
		}

	  } // end repeat loop
	    return 0;
	}
	catch (const std::exception& e)
	{
		juce::Logger::writeToLog(e.what());
		return 1;
	}
}
