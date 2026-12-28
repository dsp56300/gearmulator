// The patch managers of Vavra, Goldfinger (mqPatchManagerTest) and Xenia (xtPatchManagerTest) without an editor, built by
// their processors: a Multi and an Arrangement (a Multi followed by the sound of every part) read from a file, saved
// back, loaded into the device and saved from what the device reports. An Arrangement is a format users keep in their
// libraries.
//
// It prints a digest of everything the patch managers produced and sent. Compare it before and after a change that
// must not alter what they do

#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "jucePluginEditorLib/pluginEntry.h"
#include "jucePluginEditorLib/patchmanager/patchmanager.h"

#include "jucePluginLib/filetype.h"

#ifdef PATCHMANAGERTEST_MQ
#include "mqJucePlugin/PluginProcessor.h"
#include "mqJucePlugin/mqController.h"
#include "mqJucePlugin/mqPatchManager.h"
#include "mqJucePlugin/mqXphorm.h"
#include "mqLib/mqmiditypes.h"
#include "mqLib/mqstate.h"

#include "mqPatchManagerTestData.h"
#endif

#ifdef PATCHMANAGERTEST_XT
#include "xtJucePlugin/PluginProcessor.h"
#include "xtJucePlugin/xtPatchManager.h"
#include "xtLib/xtMidiTypes.h"
#include "xtLib/xtState.h"
#endif

#include "baseLib/os.h"

#define TEST_ASSERT(_condition)																		\
	do {																							\
		if (!(_condition)) {																		\
			std::ostringstream oss;																	\
			oss << "Test assertion failed: " << #_condition << " at " << __FILE__ << ":" << __LINE__;	\
			throw std::runtime_error(oss.str());													\
		}																							\
	} while (0)

namespace
{
	using Data = pluginLib::patchDB::Data;
	using DataList = pluginLib::patchDB::DataList;
	using pluginLib::patchDB::TagType;

	constexpr size_t g_nameLength = 16;
	constexpr uint8_t g_multiEditBuffer = 0x20;				// the same on the microQ, the Q and the XT
	constexpr uint8_t g_singleEditBufferMultiMode = 0x30;

	void append(Data& _dst, const Data& _src)
	{
		_dst.insert(_dst.end(), _src.begin(), _src.end());
	}

	void setName(Data& _dump, const size_t _offset, const std::string& _name)
	{
		for (size_t i = 0; i < g_nameLength; ++i)
			_dump[_offset + i] = i < _name.size() ? static_cast<uint8_t>(_name[i]) : ' ';
	}

	// FNV-1a over everything a product produced
	class Digest
	{
	public:
		void add(const Data& _data)
		{
			add(static_cast<uint8_t>(_data.size() >> 8));
			add(static_cast<uint8_t>(_data.size()));
			for (const auto b : _data)
				add(b);
			m_size += _data.size();
		}

		void add(const std::vector<synthLib::SMidiEvent>& _events)
		{
			for (const auto& e : _events)
				add(e.sysex.empty() ? Data{e.a, e.b, e.c} : e.sysex);
		}

		std::string toString() const
		{
			std::stringstream ss;
			ss << m_size << " bytes, fnv " << std::hex << std::setw(16) << std::setfill('0') << m_hash;
			return ss.str();
		}

	private:
		void add(const uint8_t _byte)
		{
			m_hash ^= _byte;
			m_hash *= 0x100000001b3ull;
		}

		uint64_t m_hash = 0xcbf29ce484222325ull;
		size_t m_size = 0;
	};

	// A product: how its dumps look and which of its sounds an Arrangement holds
	struct Product
	{
		std::string name;
		uint64_t userDataArrangement;
		size_t multiNameOffset;
		std::function<void(Data&)> updateChecksum;

		// what the controller makes of a Multi before it sends it to the edit buffer, if it changes it. The checksum follows
		std::function<void(Data&)> toEditBuffer;

		Data multi;
		std::vector<Data> sounds;	// per part: its single and the dump that belongs to it, if any

		Data arrangement() const
		{
			auto data = multi;
			for (const auto& s : sounds)
				append(data, s);
			return data;
		}

		// the dump as the device reports it from one of its edit buffers
		Data answer(const Data& _dump, const uint8_t _buffer, const uint8_t _location) const
		{
			auto d = _dump;
			d[wLib::IdxBuffer] = _buffer;
			d[wLib::IdxLocation] = _location;
			updateChecksum(d);
			return d;
		}
	};

	// header, deterministic 7 bit data, name, checksum
	Data createDump(const Product& _p, const size_t _size, const uint8_t _machineId, const uint8_t _command, const uint8_t _buffer, const uint8_t _location,
		const uint32_t _seed, const size_t _nameOffset, const std::string& _name)
	{
		Data d(_size);
		d[0] = 0xf0;
		d[wLib::IdxIdWaldorf] = wLib::IdWaldorf;
		d[wLib::IdxIdMachine] = _machineId;
		d[wLib::IdxDeviceId] = 0;
		d[wLib::IdxCommand] = _command;
		d[wLib::IdxBuffer] = _buffer;
		d[wLib::IdxLocation] = _location;
		for (size_t i = wLib::IdxLocation + 1; i < _size - 2; ++i)
			d[i] = static_cast<uint8_t>((i * 7 + _seed * 13) & 0x7f);
		setName(d, _nameOffset, _name);
		d.back() = 0xf7;
		_p.updateChecksum(d);
		return d;
	}

	std::string partName(const uint32_t _part)
	{
		return "Part " + std::to_string(_part + 1);
	}


	// the index of the first event at or after _first that is a dump with this command and buffer, and with _location
	// unless it is negative
	size_t findDump(const std::vector<synthLib::SMidiEvent>& _events, const size_t _first, const uint8_t _command, const uint8_t _buffer, const int _location)
	{
		for (size_t i = _first; i < _events.size(); ++i)
		{
			const auto& s = _events[i].sysex;

			if (s.size() > wLib::IdxLocation && s[wLib::IdxCommand] == _command && s[wLib::IdxBuffer] == _buffer && (_location < 0 || s[wLib::IdxLocation] == _location))
				return i;
		}
		return _events.size();
	}

	// Loading a Multi sends it to the multi edit buffer, an Arrangement then sends every part its single
	void checkActivation(const std::vector<synthLib::SMidiEvent>& _sent, const Product& _p, const bool _arrangement)
	{
		const auto multi = findDump(_sent, 0, 0x11, g_multiEditBuffer, -1);
		TEST_ASSERT(multi < _sent.size());

		auto expected = _p.multi;
		if (_p.toEditBuffer)
			_p.toEditBuffer(expected);
		expected[wLib::IdxDeviceId] = _sent[multi].sysex[wLib::IdxDeviceId];
		expected[wLib::IdxBuffer] = g_multiEditBuffer;
		_p.updateChecksum(expected);
		TEST_ASSERT(_sent[multi].sysex == expected);

		if (!_arrangement)
			return;

		auto pos = multi;

		for (uint8_t part = 0; part < _p.sounds.size(); ++part)
		{
			pos = findDump(_sent, pos, 0x10, g_singleEditBufferMultiMode, part);
			TEST_ASSERT(pos < _sent.size());
		}
	}

	template<typename TPatchManager, typename TProcessor> void testProduct(TProcessor& _processor, const Product& _p)
	{
		using PatchType = typename TPatchManager::PatchType;

		auto& controller = _processor.getController();
		auto& pm = dynamic_cast<TPatchManager&>(*_processor.getPatchManager());

		TEST_ASSERT(_p.sounds.size() == controller.getPartCount());

		const auto arrangement = _p.arrangement();
		const auto multiName = partName(99);

		Digest digest;

		// a file with a sound before and after an Arrangement: the Arrangement becomes one patch
		{
			Data file = _p.sounds[1];
			append(file, arrangement);
			append(file, _p.sounds[2]);

			DataList results;
			TEST_ASSERT(pm.parseFileData(results, file, "test.syx"));
			TEST_ASSERT(results.size() == 3);
			TEST_ASSERT(results[0] == _p.sounds[1]);
			TEST_ASSERT(results[1] == arrangement);
			TEST_ASSERT(results[2] == _p.sounds[2]);
		}

		// one part short is a Multi and loose sounds
		{
			auto partial = _p.multi;
			for (size_t i = 0; i + 1 < _p.sounds.size(); ++i)
				append(partial, _p.sounds[i]);

			DataList results;
			TEST_ASSERT(pm.parseFileData(results, partial, "partial.syx"));
			TEST_ASSERT(results.size() == _p.sounds.size());
			TEST_ASSERT(results[0] == _p.multi);
			TEST_ASSERT(pm.detectPatchType(partial) == PatchType::Invalid);

			auto tooMany = arrangement;
			append(tooMany, _p.sounds[0]);
			TEST_ASSERT(pm.detectPatchType(tooMany) == PatchType::Invalid);
		}

		// an Arrangement, read and saved back
		auto patch = pm.initializePatch(Data(arrangement), "Default");
		TEST_ASSERT(patch);
		TEST_ASSERT(patch->getName() == multiName);
		TEST_ASSERT(patch->getTags(TagType::CustomC).containsAdded("Arrangement"));
		TEST_ASSERT(pm.detectPatchType(patch->sysex) == PatchType::Arrangement);
		TEST_ASSERT(pm.applyModifications(patch, pluginLib::FileType::Syx, pluginLib::ExportType::File) == arrangement);
		TEST_ASSERT(pm.applyModifications(patch, pluginLib::FileType::Mid, pluginLib::ExportType::EmuHardware) == arrangement);
		TEST_ASSERT(pm.verifyDropOntoPart(patch, 0).find("contains an Arrangement") != std::string::npos);
		digest.add(Data(patch->hash.begin(), patch->hash.end()));

		// renamed, the Multi carries the new name
		{
			patch->name = "Renamed";

			auto expected = arrangement;
			setName(expected, _p.multiNameOffset, "Renamed");
			Data multi(expected.begin(), expected.begin() + static_cast<ptrdiff_t>(_p.multi.size()));
			_p.updateChecksum(multi);
			std::copy(multi.begin(), multi.end(), expected.begin());

			TEST_ASSERT(pm.applyModifications(patch, pluginLib::FileType::Syx, pluginLib::ExportType::File) == expected);
			patch->name = multiName;
		}

		// loading it switches to Multi mode, sends the Multi, then the sound of every part
		_processor.sent.clear();
		TEST_ASSERT(pm.activatePatch(patch, 0));
		checkActivation(_processor.sent, _p, true);
		digest.add(_processor.sent);

		// saving the device's Multi with the sounds of all parts gives an Arrangement of what the device reported
		{
			auto& c = static_cast<pluginLib::Controller&>(controller);
			c.parseSysexMessage(_p.answer(_p.multi, g_multiEditBuffer, 0), synthLib::MidiEventSource::Device);
			for (uint8_t part = 0; part < _p.sounds.size(); ++part)
				c.parseSysexMessage(_p.answer(_p.sounds[part], g_singleEditBufferMultiMode, part), synthLib::MidiEventSource::Device);

			Data saved;
			TEST_ASSERT(pm.requestPatchForPart(saved, 0, _p.userDataArrangement));
			TEST_ASSERT(pm.detectPatchType(saved) == PatchType::Arrangement);
			const auto deviceMulti = _p.answer(_p.multi, g_multiEditBuffer, 0);
			TEST_ASSERT(Data(saved.begin(), saved.begin() + static_cast<ptrdiff_t>(deviceMulti.size())) == deviceMulti);
			digest.add(saved);
		}

		// a Multi on its own
		{
			DataList results;
			TEST_ASSERT(pm.parseFileData(results, _p.multi, "multi.syx"));
			TEST_ASSERT(results.size() == 1 && results[0] == _p.multi);

			auto multi = pm.initializePatch(Data(_p.multi), "Default");
			TEST_ASSERT(multi);
			TEST_ASSERT(multi->getName() == multiName);
			TEST_ASSERT(multi->getTags(TagType::CustomC).containsAdded("Multi"));
			TEST_ASSERT(pm.detectPatchType(multi->sysex) == PatchType::Multi);
			TEST_ASSERT(pm.applyModifications(multi, pluginLib::FileType::Syx, pluginLib::ExportType::File) == _p.multi);
			TEST_ASSERT(pm.verifyDropOntoPart(multi, 0).find("contains a Multi") != std::string::npos);

			_processor.sent.clear();
			TEST_ASSERT(pm.activatePatch(multi, 0));
			checkActivation(_processor.sent, _p, false);
			digest.add(_processor.sent);
		}

		std::cout << _p.name << ": " << digest.toString() << std::endl;
	}

#ifdef PATCHMANAGERTEST_MQ
	// The controller sends to the device with addMidiEvent. There is no device here, what it sends is kept instead
	template<mqLib::DeviceModel Model> class MqProcessor : public mqJucePlugin::AudioPluginAudioProcessor
	{
	public:
		MqProcessor() : AudioPluginAudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true), {},
			Properties{Model == mqLib::DeviceModel::Q ? "Goldfinger" : "Vavra", "The Usual Suspects", true, true, true, false, "Ttst", {},
				{mqPatchManagerTestData::namedResourceListSize, mqPatchManagerTestData::originalFilenames, mqPatchManagerTestData::namedResourceList, mqPatchManagerTestData::getNamedResource}},
			Model)
		{
		}

		jucePluginEditorLib::PluginEditorState* createEditorState() override { return nullptr; }

		void addMidiEvent(const synthLib::SMidiEvent& _ev) override { sent.push_back(_ev); }

		std::vector<synthLib::SMidiEvent> sent;
	};

	// The microQ and the Q differ in the size of a single, where its name is and which model id it carries. A Q sound can
	// carry its Xphorm target as a second dump
	Product createMqProduct(const mqLib::DeviceModel _model)
	{
		const auto isQ = _model == mqLib::DeviceModel::Q;

		Product p;
		p.name = isQ ? "Goldfinger" : "Vavra";
		p.userDataArrangement = mqJucePlugin::PatchManager::g_userDataArrangement;
		p.multiNameOffset = mqLib::IdxMultiParamFirst + static_cast<size_t>(mqLib::MultiParameter::Name00);
		p.updateChecksum = [](Data& _d) { mqLib::State::updateChecksum(_d); };

		const auto machineId = isQ ? mqLib::IdQ : mqLib::IdMicroQ;
		const auto singleSize = isQ ? std::tuple_size_v<mqLib::State::SingleQ> : std::tuple_size_v<mqLib::State::Single>;
		const auto singleNameOffset = isQ ? mqLib::q::g_singleNameOffset : mqLib::mq::g_singleNameOffset;

		p.multi = createDump(p, std::tuple_size_v<mqLib::State::Multi>, machineId, 0x11, static_cast<uint8_t>(mqLib::MidiBufferNum::MultiBankInternal), 3, 1000,
			p.multiNameOffset, partName(99));

		// a Q multi is as long as a Q single. Saving fixes the sound format version of a Q single (BUG-10340), not the Multi
		if (isQ)
		{
			p.multi[mqLib::IdxSingleParamFirst] = 1;
			p.updateChecksum(p.multi);
		}

		for (uint8_t part = 0; part < 16; ++part)
		{
			auto single = createDump(p, singleSize, machineId, 0x10, static_cast<uint8_t>(mqLib::MidiBufferNum::SingleBankA), part, part,
				singleNameOffset, partName(part));

			if (isQ)
			{
				single[mqLib::IdxSingleParamFirst] = mqLib::q::g_singleVersion;
				p.updateChecksum(single);

				// some sounds blend toward a target, which follows them
				if (part % 5 == 0)
					append(single, createDump(p, singleSize, machineId, 0x10, 2, 0x7f, 100 + part, singleNameOffset, "Target " + partName(part)));
			}

			p.sounds.push_back(std::move(single));
		}
		return p;
	}

	// A Q Arrangement saved with a single in the old sound format version gets the current one, like a Q single does
	void testQSingleVersion(MqProcessor<mqLib::DeviceModel::Q>& _processor, const Product& _p)
	{
		auto& pm = dynamic_cast<mqJucePlugin::PatchManager&>(*_processor.getPatchManager());

		auto arrangement = _p.arrangement();
		const auto versionPos = _p.multi.size() + mqLib::IdxSingleParamFirst;
		const auto checksumPos = _p.multi.size() + std::tuple_size_v<mqLib::State::SingleQ> - 2;

		const auto expected = arrangement;

		arrangement[versionPos] = 1;
		Data single(arrangement.begin() + static_cast<ptrdiff_t>(_p.multi.size()), arrangement.begin() + static_cast<ptrdiff_t>(checksumPos + 2));
		_p.updateChecksum(single);
		arrangement[checksumPos] = single[single.size() - 2];

		const auto patch = pm.initializePatch(Data(arrangement), "Default");
		TEST_ASSERT(patch);
		TEST_ASSERT(pm.applyModifications(patch, pluginLib::FileType::Syx, pluginLib::ExportType::File) == expected);
	}

	// Another sound chosen as the Xphorm target of a part is stored into the part's own program, and the part's sound sent
	// after it points there with Xphorm on. A microQ sound is stored as it is, the Q converts it and is asked for the result
	void testQXphormTarget(MqProcessor<mqLib::DeviceModel::Q>& _processor, const Product& _p)
	{
		auto& controller = static_cast<mqJucePlugin::Controller&>(_processor.getController());
		auto* xphorm = controller.getXphorm();
		TEST_ASSERT(xphorm);

		constexpr uint8_t part = 3;
		constexpr uint8_t number = 96;	// C097
		constexpr auto modePos = mqLib::IdxSingleParamFirst + mqLib::q::g_xphormMode;

		// the part's sound, which does not blend yet
		auto sound = _p.answer(_p.sounds[part], g_singleEditBufferMultiMode, part);
		sound[modePos] = 0;
		_p.updateChecksum(sound);
		static_cast<pluginLib::Controller&>(controller).parseSysexMessage(sound, synthLib::MidiEventSource::Device);
		TEST_ASSERT(xphorm->getTargetName(part).empty());

		auto checkSound = [&](const size_t _stored)
		{
			const auto sent = findDump(_processor.sent, _stored, 0x10, g_singleEditBufferMultiMode, part);
			TEST_ASSERT(sent < _processor.sent.size());
			TEST_ASSERT(_processor.sent[sent].sysex[modePos + 1] == mqJucePlugin::Xphorm::g_bank);
			TEST_ASSERT(_processor.sent[sent].sysex[modePos + 2] == number);
			TEST_ASSERT(controller.getParameter("XphormMode", part)->getUnnormalizedValue() == 1);
		};

		auto target = _p.sounds[4];
		_processor.sent.clear();
		xphorm->setTarget(part, target);

		auto stored = findDump(_processor.sent, 0, 0x10, mqJucePlugin::Xphorm::g_bank, number);
		TEST_ASSERT(stored < _processor.sent.size());
		target[modePos] = 0;
		target = _p.answer(target, mqJucePlugin::Xphorm::g_bank, number);
		target[wLib::IdxDeviceId] = _processor.sent[stored].sysex[wLib::IdxDeviceId];
		_p.updateChecksum(target);
		TEST_ASSERT(_processor.sent[stored].sysex == target);
		TEST_ASSERT(xphorm->getTargetName(part) == partName(4));
		checkSound(stored);

		auto microQ = createMqProduct(mqLib::DeviceModel::mQ).sounds[5];
		_processor.sent.clear();
		xphorm->setTarget(part, microQ);

		stored = findDump(_processor.sent, 0, 0x10, mqJucePlugin::Xphorm::g_bank, number);
		TEST_ASSERT(stored < _processor.sent.size());
		TEST_ASSERT(_processor.sent[stored].sysex.size() == microQ.size());
		TEST_ASSERT(findDump(_processor.sent, stored, 0x00, mqJucePlugin::Xphorm::g_bank, number) < _processor.sent.size());
		TEST_ASSERT(xphorm->getTargetName(part).empty());

		// the Q loses input while it answers, the sound has to wait for what the Q made of it
		TEST_ASSERT(findDump(_processor.sent, stored, 0x10, g_singleEditBufferMultiMode, part) == _processor.sent.size());
		static_cast<pluginLib::Controller&>(controller).parseSysexMessage(_p.answer(_p.sounds[6], mqJucePlugin::Xphorm::g_bank, number), synthLib::MidiEventSource::Device);
		TEST_ASSERT(xphorm->getTargetName(part) == partName(6));
		checkSound(stored);
	}

	void runTests(const juce::File&)
	{
		{
			jucePluginEditorLib::FinalProcessor<MqProcessor<mqLib::DeviceModel::mQ>> vavra;
			testProduct<mqJucePlugin::PatchManager>(vavra, createMqProduct(mqLib::DeviceModel::mQ));
		}
		{
			jucePluginEditorLib::FinalProcessor<MqProcessor<mqLib::DeviceModel::Q>> goldfinger;
			const auto product = createMqProduct(mqLib::DeviceModel::Q);
			testProduct<mqJucePlugin::PatchManager>(goldfinger, product);
			testQSingleVersion(goldfinger, product);
			testQXphormTarget(goldfinger, product);
		}
	}
#endif

#ifdef PATCHMANAGERTEST_XT
	class XtProcessor : public xtJucePlugin::AudioPluginAudioProcessor
	{
	public:
		void addMidiEvent(const synthLib::SMidiEvent& _ev) override { sent.push_back(_ev); }

		std::vector<synthLib::SMidiEvent> sent;
	};

	Product createXtProduct()
	{
		Product p;
		p.name = "Xenia";
		p.userDataArrangement = xtJucePlugin::PatchManager::g_userDataArrangement;
		p.multiNameOffset = xt::SysexIndex::IdxMultiParamFirst + static_cast<size_t>(xt::MultiParameter::Name00);
		p.updateChecksum = [](Data& _d) { xt::State::updateChecksum(_d, xt::SysexIndex::IdxSingleChecksumStart); };

		// The firmware loads a Multi into the edit buffer only from location 0. A Multi of an older OS has the new format
		// flag cleared and a part that is on can have a status of 2 or 3, the controller converts it as the firmware does
		p.toEditBuffer = [](Data& _d)
		{
			_d[wLib::IdxLocation] = 0;

			auto* multi = &_d[xt::SysexIndex::IdxMultiParamFirst];
			auto& newFormat = multi[static_cast<uint32_t>(xt::MultiParameter::NewFormat)];

			if (newFormat)
				return;

			newFormat = 1;

			constexpr auto instSize = static_cast<uint32_t>(xt::MultiParameter::Inst1First) - static_cast<uint32_t>(xt::MultiParameter::Inst0First);

			for (uint32_t i = 0; i < 8; ++i)
			{
				auto& status = multi[static_cast<uint32_t>(xt::MultiParameter::Inst0Status) + i * instSize];
				if (status)
					status = 1;
			}
		};

		p.multi = createDump(p, std::tuple_size_v<xt::State::Multi>, xt::IdMw2, 0x11, static_cast<uint8_t>(xt::LocationH::MultiBankA), 3, 1000,
			p.multiNameOffset, partName(99));

		for (uint8_t part = 0; part < 8; ++part)
		{
			p.sounds.push_back(createDump(p, std::tuple_size_v<xt::State::Single>, xt::IdMw2, 0x10, static_cast<uint8_t>(xt::LocationH::SingleBankA), part, part,
				xt::mw2::g_singleNamePosition, partName(part)));
		}
		return p;
	}

	void runTests(const juce::File& _dataFolder)
	{
		// The Xenia processor moves the settings file of an old version into the data folder, and its patch manager takes
		// over the patch database of an old version unless the data folder has one
		if (jucePluginEditorLib::Processor::legacyConfigOptions("DSP56300EmulatorXenia").getDefaultFile().existsAsFile())
		{
			std::cout << "Xenia skipped, it would move the settings file of an old version" << std::endl;
			return;
		}

		const auto db = _dataFolder.getChildFile("The Usual Suspects").getChildFile("Xenia").getChildFile("patchmanager");
		TEST_ASSERT(db.createDirectory());
		TEST_ASSERT(db.getChildFile("patchmanagerdb.json").replaceWithText("{}"));

		jucePluginEditorLib::FinalProcessor<XtProcessor> xenia;
		testProduct<xtJucePlugin::PatchManager>(xenia, createXtProduct());
	}
#endif

	void setDataFolder(const juce::File& _folder)
	{
		const auto path = _folder.getFullPathName().toStdString();
#ifdef _WIN32
		_putenv_s("TUS_DATA_FOLDER", path.c_str());
#else
		setenv("TUS_DATA_FOLDER", path.c_str(), 1);
#endif
	}
}

int main()
{
	baseLib::disableErrorDialogs();

	const juce::ScopedJuceInitialiser_GUI juce;

	// the processors keep their config and their patch database in a data folder of their own
	const auto dataFolder = juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("wPatchManagerTest", {}, false);
	setDataFolder(dataFolder);

	int result = 0;

	try
	{
		runTests(dataFolder);
		std::cout << "All tests passed successfully!" << std::endl;
	}
	catch (const std::exception& e)
	{
		std::cerr << "Test failed with exception: " << e.what() << std::endl;
		result = 1;
	}

	dataFolder.deleteRecursively();
	return result;
}

