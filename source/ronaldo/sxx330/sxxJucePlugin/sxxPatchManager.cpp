#include "sxxPatchManager.h"

#include <cstring>
#include <optional>

#include "sxxController.h"
#include "sxxPluginProcessor.h"
#include "jucePluginLib/parameter.h"
#include "jucePluginLib/patchmanager/uiInterface.h"

#include "sxxLib/srv330patch.h"
#include "sxxLib/srv330sysex.h"

#include "synthLib/midiToSysex.h"

#include "juce_cryptography/juce_cryptography.h"

namespace sxxJucePlugin
{
	namespace
	{
		// MIDI channel 1 uses device ID zero.
		constexpr uint8_t g_deviceId = 0;

		// Store each patch as a stream of DT1 segments addressed to User Program 1.
		pluginLib::patchDB::Data blockToDump(const sxxLib::srv330::ProgramBlock& _block)
		{
			pluginLib::patchDB::Data out;
			for (const auto& seg : sxxLib::srv330::buildProgramWrite(g_deviceId, 0, _block))
				out.insert(out.end(), seg.begin(), seg.end());
			return out;
		}

		// Concatenated DT1 program-dump sysex -> ProgramBlock. Walks each F0..F7
		// message, reassembles the program image at its addressed offset, then
		// decodes. Returns nullopt if no program-data segment was found.
		std::optional<sxxLib::srv330::ProgramBlock> dumpToBlock(const pluginLib::patchDB::Data& _stream,
		                                                        const sxxLib::DeviceType _model)
		{
			std::vector<uint8_t> prog(sxxLib::srv330::kProgramBlockStride, 0);
			bool any = false;

			// A dump captured from hardware carries the slot it was read from, which is any
			// of the device's user programs - only our own blockToDump always writes slot 0.
			// Accept the whole Individual-Programs region and rebase onto the slot the first
			// data segment names, so an imported .syx is not silently dropped. A bulk dump
			// covering several programs yields its first one; the rest is ignored.
			const uint32_t regionEnd = sxxLib::srv330::kAddrIndividualPrograms
			                         + sxxLib::srv330::kProgramBlockStride
			                         * static_cast<uint32_t>(sxxLib::srv330::userProgramCount(_model));
			uint32_t programBase = sxxLib::srv330::kAddrIndividualPrograms;

			std::size_t pos = 0;
			while (pos < _stream.size())
			{
				if (_stream[pos] != 0xf0)
				{
					++pos;
					continue;
				}
				std::size_t end = pos + 1;
				while (end < _stream.size() && _stream[end] != 0xf7)
					++end;
				if (end >= _stream.size())
					break;

				if (const auto pm = sxxLib::srv330::parse(_stream.data() + pos, end - pos + 1))
				{
					if (pm->kind == sxxLib::srv330::ParsedMessage::Kind::DataSet1 &&
					    pm->address >= sxxLib::srv330::kAddrIndividualPrograms &&
					    pm->address <  regionEnd)
					{
						const auto rel = pm->address - sxxLib::srv330::kAddrIndividualPrograms;

						if (!any)
							programBase = sxxLib::srv330::kAddrIndividualPrograms
							            + rel / sxxLib::srv330::kProgramBlockStride * sxxLib::srv330::kProgramBlockStride;

						if (pm->address >= programBase &&
						    pm->address < programBase + sxxLib::srv330::kProgramBlockStride)
						{
							const auto off = pm->address - programBase;
							const auto n = std::min<std::size_t>(pm->dataSize, prog.size() - off);
							std::memcpy(prog.data() + off, pm->data, n);
							any = true;
						}
					}
				}
				pos = end + 1;
			}

			if (!any)
				return std::nullopt;
			return sxxLib::srv330::decodeProgramBlock(prog.data(), prog.size());
		}

		// Normalise either a raw ROM block (from the factory bank / a captured edit
		// buffer) or an already-framed program dump (re-imported .syx) to a block.
		std::optional<sxxLib::srv330::ProgramBlock> toBlock(const pluginLib::patchDB::Data& _data,
		                                                    const sxxLib::DeviceType _model)
		{
			if (!_data.empty() && _data.front() == 0xf0)
				return dumpToBlock(_data, _model);
			return sxxLib::srv330::decodeRomPatch(_data.data(), _data.size());
		}
	}

	PatchManager::PatchManager(Processor& _processor)
	: jucePluginEditorLib::patchManager::PatchManager(_processor, DefaultGroupTypes)
	, m_processor(_processor)
	, m_controller(static_cast<Controller&>(_processor.getController()))
	{
		// Group ROM presets by their algorithm so the user can drill down
		// "Reverb 1 (Type A)" → all the Reverb-1A factory patches.
		setTagTypeName(pluginLib::patchDB::TagType::CustomA, "Algorithm");
		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomA);

		// Algorithm names are device specific - 58 reverb structures on the SRV-330, 19
		// delay algorithms on the SDE-330, its own set on the SDX-330 - and each device's
		// parameter description carries its own list. srv330::algorithmName() only ever
		// knew the SRV-330's table, so it labelled every SDE-330 and SDX-330 patch with a
		// reverb name. Copy this device's list up front; the loader thread only indexes it.
		if (const auto idx = m_controller.getParameterIndexByName("AlgorithmNumber");
			idx != pluginLib::Controller::InvalidParameterIndex)
		{
			if (const auto* p = m_controller.getParameter(idx, 0))
				m_algorithmNames = p->getDescription().valueList.texts;
		}

		startLoaderThread();

		addFactoryPresets();
		m_onFirmwareChanged.set(_processor.evFirmwareChanged, [this](uint32_t) { addFactoryPresets(); });
	}

	pluginLib::patchDB::DataSource PatchManager::factoryPresets()
	{
		// One ROM bank for the device's 300 factory presets (PC 100..399 per the OM).
		// We mirror the flat layout of Processor::m_patches so loadRomData can return
		// patches in the same order — patch->program then matches m_patches[program].
		pluginLib::patchDB::DataSource ds;
		ds.type = pluginLib::patchDB::SourceType::Rom;
		ds.bank = 0;
		ds.name = "Factory Presets";
		ds.midiBankNumber = 0;
		return ds;
	}

	void PatchManager::addFactoryPresets()
	{
		addDataSource(factoryPresets());
	}

	bool PatchManager::showFactoryPresets()
	{
		if (getState().isValid(0))
			return true;

		auto* ui = getUi();
		return ui && ui->getSearchHandle(factoryPresets(), true) != pluginLib::patchDB::g_invalidSearchHandle;
	}

	bool PatchManager::requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t /*_part*/, uint64_t /*_userData*/)
	{
		std::vector<uint8_t> bytes;
		if (!m_controller.buildCurrentPatchSysex(bytes))
			return false;
		_data.assign(bytes.begin(), bytes.end());
		return true;
	}

	bool PatchManager::loadRomData(pluginLib::patchDB::DataList& _results, const uint32_t _bank, uint32_t /*_program*/)
	{
		if (_bank != 0)
			return false;

		const auto& patches = m_processor.getPatches();
		if (patches.empty())
			return false;

		// Convert each raw factory block into the device's program-dump sysex. We
		// emit one entry per patch (an empty entry for any that fail to decode) so
		// the result index stays aligned with Processor::getPatches() — activatePatch
		// uses patch->program to index back into that vector for the ROM Program Change.
		_results.reserve(patches.size());
		for (const auto& p : patches)
		{
			if (const auto block = sxxLib::srv330::decodeRomPatch(p.m_rawData.data(), p.m_rawData.size()))
				_results.push_back(blockToDump(*block));
			else
				_results.emplace_back();
		}

		return true;
	}

	pluginLib::patchDB::PatchPtr PatchManager::initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName)
	{
		// _sysex may be a raw ROM block (from loadRomData / a captured edit buffer)
		// or an already-framed program dump (re-imported from an exported .syx).
		// Decode to a block, then store the canonical Roland program-dump sysex so
		// the patch DB's isValid() check (which requires F0..F7 framing) accepts it
		// and so the stored bytes are loadable on real hardware.
		const auto block = toBlock(_sysex, m_controller.getModel());
		if (!block)
			return {};

		auto p = std::make_shared<pluginLib::patchDB::Patch>();
		p->name = block->name.empty()
			? (_defaultPatchName.empty() ? std::string{"Untitled"} : _defaultPatchName)
			: block->name;

		// Tag with the algorithm name (Table-2.2.1) so the patch tree can group by
		// algorithm. CustomA was registered as "Algorithm" in the constructor.
		p->tags.add(pluginLib::patchDB::TagType::CustomA,
			algorithmName(static_cast<uint8_t>(block->algorithm)));

		auto dump = blockToDump(*block);

		// Hash the program-dump bytes for duplicate detection.
		memcpy(p->hash.data(),
			juce::MD5(dump.data(), static_cast<int>(dump.size())).getChecksumDataArray(),
			sizeof(p->hash));

		p->sysex = std::move(dump);
		return p;
	}

	bool PatchManager::parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data,
	                                 const std::string& _filename)
	{
		// The base implementation hands every F0..F7 message to initializePatch as a patch
		// of its own. A Roland program is not one message but a stream of DT1 segments, so
		// a dump - including the ones we write to a user bank - came back as one real patch
		// followed by a fragment per remaining segment, each decoding to a nameless block.
		// Stitch the segments of one program back together before they are handed on.
		pluginLib::patchDB::DataList messages;
		if (!synthLib::MidiToSysex::extractSysexFromData(messages, _data))
			return false;

		using namespace sxxLib::srv330;
		const auto regionEnd = kAddrIndividualPrograms + kProgramBlockStride * userProgramCount(m_controller.getModel());
		std::optional<uint32_t> currentProgram;
		bool haveStartSegment = false;

		for (auto& msg : messages)
		{
			const auto segment = parse(msg.data(), msg.size());
			if (!segment || segment->kind != ParsedMessage::Kind::DataSet1 ||
			    segment->address < kAddrIndividualPrograms || segment->address >= regionEnd)
			{
				_results.push_back(std::move(msg));
				currentProgram.reset();
				continue;
			}

			const auto relativeAddress = segment->address - kAddrIndividualPrograms;
			const auto program = relativeAddress / kProgramBlockStride;
			const bool isStart = relativeAddress % kProgramBlockStride == 0;

			// Triplex exports every patch to the same slot. A second start segment for
			// that slot begins the next patch, even when both patches are identical.
			if (currentProgram != program || (isStart && haveStartSegment))
			{
				_results.push_back(std::move(msg));
				currentProgram = program;
				haveStartSegment = isStart;
			}
			else
			{
				_results.back().insert(_results.back().end(), msg.begin(), msg.end());
				haveStartSegment = haveStartSegment || isStart;
			}
		}

		return !_results.empty();
	}

	pluginLib::patchDB::Data PatchManager::applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& /*_fileType*/, pluginLib::ExportType /*_exportType*/) const
	{
		if (!_patch || _patch->sysex.empty())
			return _patch ? _patch->sysex : pluginLib::patchDB::Data{};

		// Only the name is editable in the patch DB UI right now. Decode the stored
		// program dump, overwrite the name, and re-emit the dump so the exported
		// sysex stays a valid Roland program dump.
		const auto block = dumpToBlock(_patch->sysex, m_controller.getModel());
		if (!block)
			return _patch->sysex;

		auto edited = *block;
		edited.name = _patch->getName();
		return blockToDump(edited);
	}

	uint32_t PatchManager::getRomDataVersion() const
	{
		// The factory presets and their tags are cached on disk and are only rescanned
		// when this version changes. Bump it whenever the decoded data or the tags do -
		// version 1 re-tags the banks that a build before f6ab11d8c wrote, which labelled
		// every device's algorithms with the SRV-330's reverb names.
		return 1;
	}

	std::string PatchManager::algorithmName(const uint8_t _algorithm) const
	{
		if (_algorithm < m_algorithmNames.size() && !m_algorithmNames[_algorithm].empty())
			return m_algorithmNames[_algorithm];

		// A patch naming an algorithm the description does not list still needs a tag, or
		// it would drop out of the algorithm tree entirely.
		return "Algorithm " + std::to_string(_algorithm);
	}

	bool PatchManager::activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t /*_part*/)
	{
		if (!_patch || _patch->sysex.empty())
			return false;

		// For ROM presets, route through Processor::loadFactoryProgram so the
		// firmware also receives the matching Program Change (algorithm only
		// changes via PC per the OM). _patch->program is the index assigned by
		// the framework at load time, which matches m_patches order.
		const auto src = _patch->source.lock();
		if (src && src->type == pluginLib::patchDB::SourceType::Rom &&
		    _patch->program != pluginLib::patchDB::g_invalidProgram &&
		    _patch->program < static_cast<uint32_t>(m_processor.getPatches().size()))
		{
			m_processor.loadFactoryProgram(static_cast<int>(_patch->program));
			return true;
		}

		const auto block = dumpToBlock(_patch->sysex, m_controller.getModel());
		if (!block)
			return false;
		m_processor.loadCustomPatch(sxxLib::srv330::encodeRomPatch(*block));
		return true;
	}
}
