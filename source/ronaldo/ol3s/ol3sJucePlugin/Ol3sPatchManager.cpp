#include "Ol3sPatchManager.h"

#include "Ol3sController.h"
#include "Ol3sProcessor.h"

#include "ol3sLib/ol3ssysex.h"

#include "juce_cryptography/juce_cryptography.h"

#include <algorithm>
#include <cstring>

namespace ol3sJucePlugin
{
	namespace
	{
		constexpr uint8_t g_deviceId = 0;

		pluginLib::patchDB::Data makeTemporaryDataSet(const uint8_t* _data, const size_t _size)
		{
			const auto message = boss::ol3s::buildDataSet(g_deviceId, boss::ol3s::kAddrTemporaryBuffer,
				_data, _size);
			return {message.begin(), message.end()};
		}

		std::optional<boss::ol3s::ParsedMessage> parseTemporaryDataSet(const pluginLib::patchDB::Data& _data)
		{
			const auto message = boss::ol3s::parse(_data.data(), _data.size());
			if (!message || message->kind != boss::ol3s::ParsedMessage::Kind::DataSet1 ||
				message->address != boss::ol3s::kAddrTemporaryBuffer ||
				message->dataSize < 1 + boss::ol3s::kPatchNameMaxChars ||
				message->data[0] >= boss::ol3s::kAlgorithmCount)
				return std::nullopt;
			return message;
		}
	}

	Ol3sPatchManager::Ol3sPatchManager(Ol3sProcessor& _processor)
		// Drop the "MIDI Banks" group from the default set: the factory presets
		// are ROM data sources with a MIDI bank number, so that group would list
		// them a second time alongside "Factory". The rest is the default order
		// minus MidiBanks.
		: jucePluginEditorLib::patchManager::PatchManager(_processor,
			{
				jucePluginEditorLib::patchManager::GroupType::Favourites,
				jucePluginEditorLib::patchManager::GroupType::LocalStorage,
				jucePluginEditorLib::patchManager::GroupType::Factory,
				jucePluginEditorLib::patchManager::GroupType::DataSources,
			})
		, m_controller(static_cast<Ol3sController&>(_processor.getController()))
	{
		setTagTypeName(pluginLib::patchDB::TagType::CustomA, "Algorithm");
		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomA);

		startLoaderThread();

		addFactoryBanks();
		m_onFirmwareChanged.set(_processor.evFirmwareChanged, [this](uint32_t) { addFactoryBanks(); });
	}

	void Ol3sPatchManager::addFactoryBanks()
	{
		if (!m_controller.hasFactoryPresets())
			return;

		pluginLib::patchDB::DataSource standard;
		standard.type = pluginLib::patchDB::SourceType::Rom;
		standard.bank = static_cast<uint32_t>(boss::ol3s::FactoryBank::Standard);
		standard.name = "Standard Factory Presets";
		standard.midiBankNumber = 0;
		addDataSource(standard);

		pluginLib::patchDB::DataSource guitar;
		guitar.type = pluginLib::patchDB::SourceType::Rom;
		guitar.bank = static_cast<uint32_t>(boss::ol3s::FactoryBank::Guitar);
		guitar.name = "Guitar Factory Presets";
		guitar.midiBankNumber = 1;
		addDataSource(guitar);

		pluginLib::patchDB::DataSource fixed;
		fixed.type = pluginLib::patchDB::SourceType::Rom;
		fixed.bank = static_cast<uint32_t>(boss::ol3s::FactoryBank::Fixed);
		fixed.name = "Fixed Algorithm Presets";
		fixed.midiBankNumber = 2;
		addDataSource(fixed);
	}

	bool Ol3sPatchManager::requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t /*_part*/,
		uint64_t /*_userData*/)
	{
		std::vector<uint8_t> temporaryData;
		if (!m_controller.getCurrentTemporaryData(temporaryData))
			return false;
		_data = makeTemporaryDataSet(temporaryData.data(), temporaryData.size());
		return true;
	}

	bool Ol3sPatchManager::loadRomData(pluginLib::patchDB::DataList& _results, const uint32_t _bank,
		uint32_t /*_program*/)
	{
		if (_bank > static_cast<uint32_t>(boss::ol3s::FactoryBank::Fixed))
			return false;

		const auto bank = static_cast<boss::ol3s::FactoryBank>(_bank);
		const auto* presets = m_controller.getFactoryBank(bank);
		if (!presets)
			return false;

		_results.reserve(presets->size());
		for (const auto& preset : *presets)
			_results.push_back(makeTemporaryDataSet(preset.data.data(), preset.data.size()));
		return true;
	}

	pluginLib::patchDB::PatchPtr Ol3sPatchManager::initializePatch(pluginLib::patchDB::Data&& _sysex,
		const std::string& _defaultPatchName)
	{
		const auto message = parseTemporaryDataSet(_sysex);
		if (!message)
			return {};

		const auto nameOffset = message->dataSize - boss::ol3s::kPatchNameMaxChars;
		auto name = boss::ol3s::unpackPatchName(message->data + nameOffset);
		if (name.empty())
			name = _defaultPatchName.empty() ? "Untitled" : _defaultPatchName;

		auto patch = std::make_shared<pluginLib::patchDB::Patch>();
		patch->name = std::move(name);
		patch->tags.add(pluginLib::patchDB::TagType::CustomA,
			std::string(boss::ol3s::algorithmName(static_cast<boss::ol3s::Algorithm>(message->data[0]))));
		std::memcpy(patch->hash.data(),
			juce::MD5(message->data, static_cast<int>(message->dataSize)).getChecksumDataArray(),
			sizeof(patch->hash));
		patch->sysex = std::move(_sysex);
		return patch;
	}

	pluginLib::patchDB::Data Ol3sPatchManager::applyModifications(const pluginLib::patchDB::PatchPtr& _patch,
		const pluginLib::FileType& /*_fileType*/, pluginLib::ExportType /*_exportType*/) const
	{
		if (!_patch)
			return {};

		const auto message = parseTemporaryDataSet(_patch->sysex);
		if (!message)
			return _patch->sysex;

		std::vector<uint8_t> data(message->data, message->data + message->dataSize);
		boss::ol3s::packPatchName(_patch->getName(), data.data() + data.size() - boss::ol3s::kPatchNameMaxChars);
		const auto result = boss::ol3s::buildDataSet(message->deviceId, message->address, data.data(), data.size());
		return {result.begin(), result.end()};
	}

	bool Ol3sPatchManager::activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t /*_part*/)
	{
		if (!_patch)
			return false;

		const auto source = _patch->source.lock();
		if (source && source->type == pluginLib::patchDB::SourceType::Rom &&
			source->bank <= static_cast<uint32_t>(boss::ol3s::FactoryBank::Guitar) &&
			_patch->program != pluginLib::patchDB::g_invalidProgram &&
			_patch->program < boss::ol3s::FactoryPresets::PresetCount)
		{
			m_controller.loadFactoryPreset(static_cast<boss::ol3s::FactoryBank>(source->bank),
				static_cast<uint8_t>(_patch->program));
			return true;
		}

		const auto message = parseTemporaryDataSet(_patch->sysex);
		if (!message)
			return false;
		return m_controller.loadTemporaryPatch(
			std::vector<uint8_t>(message->data, message->data + message->dataSize));
	}
}
