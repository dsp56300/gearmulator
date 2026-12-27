#include "n2xPatchManager.h"

#include <cassert>

#include "n2xController.h"
#include "n2xEditor.h"
#include "n2xFileType.h"

#include "jucePluginEditorLib/pluginProcessor.h"

#include "juce_cryptography/hashing/juce_MD5.h"

#include "n2xLib/n2xdevice.h"
#include "n2xLib/n2xmiditypes.h"
#include "n2xLib/n2xstate.h"

namespace n2xJucePlugin
{
	constexpr char g_performancePrefixes[] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'J', 'L' };

	PatchManager::PatchManager(jucePluginEditorLib::Processor& _processor)
	: jucePluginEditorLib::patchManager::PatchManager(_processor)
	, m_controller(static_cast<Controller&>(_processor.getController()))
	, m_device(static_cast<n2x::Device*>(_processor.getPlugin().getDevice()))
	{
		setTagTypeName(pluginLib::patchDB::TagType::CustomA, "Patch Type");
		startLoaderThread();
		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomA);
		addRomBanks();
	}

	void PatchManager::addRomBanks()
	{
		if (m_device->isValid())
		{
			for (unsigned bank = n2x::g_factoryPerformanceBankOffset; bank < n2x::g_multiBankCount + 1; ++bank)
				addRomBank("Performance", n2x::g_performanceBankSysexOffset, bank);
			for (unsigned bank = n2x::g_factoryProgramBankOffset; bank < n2x::g_singleBankCount; ++bank)
				addRomBank("Program", n2x::g_programBankSysexOffset, bank);
		}
	}

	void PatchManager::addRomBank(const std::string& _namePrefix, int _offset, int _bank)
	{
		char name[20];
		snprintf(name, sizeof(name), "%s bank %d", _namePrefix.c_str(), _bank);
		pluginLib::patchDB::DataSource ds;
		ds.type = pluginLib::patchDB::SourceType::Rom;
		ds.bank = _offset + _bank;
		ds.name = name;
		addDataSource(ds);
	}

	bool PatchManager::requestPatchForPart(pluginLib::patchDB::Data& _data, const uint32_t _part, const uint64_t _userData)
	{
		if(_userData)
			_data = m_controller.createMultiDump(n2x::SysexByte::MultiDumpBankA, 0);
		else
			_data = m_controller.createSingleDump(n2x::SysexByte::SingleDumpBankA, 0, static_cast<uint8_t>(_part));
		return !_data.empty();
	}

	template<size_t SysexSize, typename GetPreset> static bool loadRomBank(pluginLib::patchDB::DataList& _results, uint32_t _size, uint32_t _bank, uint32_t _index, GetPreset&& _getPreset)
	{
		uint32_t start, end;
		if (_index == pluginLib::patchDB::g_invalidProgram)
		{
			start = 0;
			end = _size;
		}
		else if (_index < _size)
		{
			start = _index;
			end = _index + 1;
		}
		else return false;
		_results.reserve(end - start);
		for (_index = start; _index < end; ++_index)
		{
			std::array<uint8_t, SysexSize> sysex;
			n2x::State::createHeader(sysex, _bank, _index);
			uint32_t n = n2x::IdxMsgSpec + 1;
			for (const auto b : _getPreset(_index))
			{
				sysex[n++] = b & 0xf;
				sysex[n++] = b >> 4 & 0xf;
			}
			sysex[n++] = 0xf7;
			assert(n == SysexSize);
			_results.emplace_back(sysex.begin(), sysex.end());
		}
		return true;
	}

	bool PatchManager::loadRomData(pluginLib::patchDB::DataList& _results, const uint32_t _bank, uint32_t _program)
	{
		auto& rom = m_device->getRom();
		auto performanceBankIndex = _bank - n2x::g_performanceBankSysexOffset;
		auto programBankIndex = _bank - n2x::g_programBankSysexOffset;
		if (performanceBankIndex >= n2x::g_factoryPerformanceBankOffset && performanceBankIndex < n2x::g_multiBankCount)
		{
			return loadRomBank<n2x::g_multiDumpSize>(_results, n2x::g_performancesPerBank, _bank, _program, [&](uint32_t n)
			{
				return rom.getPerformance((performanceBankIndex - n2x::g_factoryPerformanceBankOffset)*n2x::g_performancesPerBank + n);
			});
		}
		else if (programBankIndex >= n2x::g_factoryProgramBankOffset && programBankIndex < n2x::g_singleBankCount)
		{
			return loadRomBank<n2x::g_singleDumpSize>(_results, n2x::g_programsPerBank, _bank, _program, [&](uint32_t n)
			{
				return rom.getProgram((programBankIndex - n2x::g_factoryProgramBankOffset)*n2x::g_programsPerBank + n);
			});
		}
		else return false;
	}

	pluginLib::patchDB::PatchPtr PatchManager::initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName)
	{
		if(!isValidPatchDump(_sysex))
			return {};

		const auto bank = _sysex[n2x::SysexIndex::IdxMsgType];
		const auto program = _sysex[n2x::SysexIndex::IdxMsgSpec];
		const auto isSingle = n2x::State::isSingleDump(_sysex);

		auto p = std::make_shared<pluginLib::patchDB::Patch>();

		p->tags.add(pluginLib::patchDB::TagType::CustomA, isSingle ? "Program" : "Performance");

		if(isSingle)
		{
			const auto distRmSync = n2x::State::getSingleParam(_sysex, n2x::SingleParam::Distortion, 0);
			if(distRmSync & 1)
				p->tags.add(pluginLib::patchDB::TagType::Tag, "Sync");
			if(distRmSync & 2)
				p->tags.add(pluginLib::patchDB::TagType::Tag, "RingMod");
			if(distRmSync & (1<<4))
				p->tags.add(pluginLib::patchDB::TagType::Tag, "Distortion");

			if(n2x::State::getSingleParam(_sysex, n2x::SingleParam::Unison, 0))
				p->tags.add(pluginLib::patchDB::TagType::Tag, "Unison");

			const auto voiceMode = n2x::State::getSingleParam(_sysex, n2x::SingleParam::VoiceMode, 0);
			if(voiceMode == 2)
				p->tags.add(pluginLib::patchDB::TagType::Tag, "Poly");
			else if(voiceMode == 1)
				p->tags.add(pluginLib::patchDB::TagType::Tag, "Legato");
			else
				p->tags.add(pluginLib::patchDB::TagType::Tag, "Mono");
		}

		p->name = getPatchName(_sysex, _defaultPatchName);
		p->sysex = std::move(_sysex);
		p->program = program;
		p->bank = bank;

		const juce::MD5 md5(p->sysex.data() + n2x::g_sysexHeaderSize, p->sysex.size() - n2x::g_sysexContainerSize);
		static_assert(sizeof(juce::MD5) >= sizeof(pluginLib::patchDB::PatchHash));
		memcpy(p->hash.data(), md5.getChecksumDataArray(), std::size(p->hash));

		return p;
	}

	pluginLib::patchDB::Data PatchManager::applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const
	{
		auto d = n2x::State::stripPatchName(_patch->sysex);

		d[n2x::SysexIndex::IdxMsgType] = static_cast<uint8_t>(_patch->bank);
		d[n2x::SysexIndex::IdxMsgSpec] = static_cast<uint8_t>(_patch->program);

		if (_fileType == fileType::g_nl2 || _exportType != pluginLib::ExportType::File)
		{
			auto name = _patch->getName();

			if(name.size() > n2x::g_nameLength)
				name = name.substr(0, n2x::g_nameLength);
			while(name.size() < n2x::g_nameLength)
				name.push_back(' ');

			d.pop_back();
			d.insert(d.end(), name.begin(), name.end());
			d.push_back(0xf7);
		}

		return d;
	}

	bool PatchManager::activatePatch(const pluginLib::patchDB::PatchPtr& _patch, const uint32_t _part)
	{
		if(!m_controller.activatePatch(_patch->sysex, _part))
			return false;

		onPatchActivated(_patch, _part);
		return true;
	}

	void PatchManager::onPatchActivated(const pluginLib::patchDB::PatchPtr& _patch, const uint32_t _part) const
	{
		// what the editor shows for the patch, and what it does in its program mode
		if(auto* editor = dynamic_cast<Editor*>(getEditor()))
			editor->onPatchActivated(_patch, _part);
	}

	pluginLib::patchDB::Data PatchManager::prepareProgramChangeData(const pluginLib::patchDB::PatchPtr& _patch) const
	{
		// activatePatch() sends a patch as it is
		return _patch->sysex;
	}

	bool PatchManager::createProgramChangeEvents(std::vector<synthLib::SMidiEvent>& _events, const pluginLib::patchDB::PatchPtr&, const pluginLib::patchDB::Data& _data, const uint32_t _part) const
	{
		// a performance loads on the message thread
		if(_part >= m_controller.getPartCount())
			return false;

		synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor);

		if(!Controller::createSingleEditBufferDump(ev.sysex, _data, static_cast<uint8_t>(_part)))
			return false;

		_events.push_back(std::move(ev));
		return true;
	}

	void PatchManager::onProgramChangeLoaded(const pluginLib::patchDB::PatchPtr& _patch, const uint32_t _part)
	{
		m_controller.onSingleSent(static_cast<uint8_t>(_part));
		onPatchActivated(_patch, _part);
	}

	bool PatchManager::parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data, const std::string& _filename)
	{
		return jucePluginEditorLib::patchManager::PatchManager::parseFileData(_results, _data, _filename);
	}

	std::string PatchManager::getPatchName(const pluginLib::patchDB::Data& _sysex, const std::string& _defaultPatchName/* = {}*/)
	{
		if(!isValidPatchDump(_sysex))
			return _defaultPatchName;

		{
			const auto nameFromDump = n2x::State::extractPatchName(_sysex);
			if(!nameFromDump.empty())
				return nameFromDump;
		}

		if (!_defaultPatchName.empty())
			return _defaultPatchName;

		const auto isSingle = n2x::State::isSingleDump(_sysex);

		const auto bank = _sysex[n2x::SysexIndex::IdxMsgType];
		const auto program = _sysex[n2x::SysexIndex::IdxMsgSpec];

		char name[128]{0};

		auto getBankChar = [&]() -> char
		{
			if(isSingle)
			{
				if(bank == n2x::SingleDumpBankEditBuffer)
					return 'e';
				return static_cast<char>('0' + bank - n2x::SysexByte::SingleDumpBankA);
			}
			if(bank == n2x::MultiDumpBankEditBuffer)
				return 'e';

			return static_cast<char>('0' + bank - n2x::SysexByte::MultiDumpBankA);
		};

		if(isSingle)
		{
			(void)snprintf(name, sizeof(name), "%c.%02d", getBankChar(), program);
		}
		else
		{
			(void)snprintf(name, sizeof(name), "%c.%c%01d", getBankChar(), g_performancePrefixes[(program/10)%std::size(g_performancePrefixes)], program % 10);
		}

		return name;
	}

	bool PatchManager::isValidPatchDump(const pluginLib::patchDB::Data& _sysex)
	{
		const auto isSingle = n2x::State::isSingleDump(_sysex);
		const auto isMulti = n2x::State::isMultiDump(_sysex);

		if(!isSingle && !isMulti)
			return false;

		const auto deviceId = _sysex[n2x::SysexIndex::IdxDevice];
		const auto bank = _sysex[n2x::SysexIndex::IdxMsgType];
		const auto program = _sysex[n2x::SysexIndex::IdxMsgSpec];

		if(deviceId > 15)
			return false;

		if(program > n2x::g_programsPerBank)
			return false;

		if(isSingle && (bank < n2x::SysexByte::SingleDumpBankEditBuffer || bank > (n2x::SysexByte::SingleDumpBankEditBuffer + n2x::g_singleBankCount)))
			return false;

		if(isMulti && (bank < n2x::SysexByte::MultiDumpBankEditBuffer || bank > (n2x::SysexByte::MultiDumpBankEditBuffer + n2x::g_multiBankCount)))
			return false;

		return true;
	}
}
