#include "JadePatchManager.h"

#include "JadeController.h"
#include "JadeProcessor.h"

#include "jadeLib/jadeFactoryCategories.h"
#include "jadeLib/jadePresetDecoder.h"
#include "jadeLib/jadeSysex.h"
#include "jadeLib/jdImport.h"
#include "jadeLib/romloader.h"
#include "jadeLib/srjvCategories.h"

#include "jucePluginLib/filetype.h"

#include "juceUiLib/messageBox.h"

#include "juce_cryptography/juce_cryptography.h"

#include <cstring>
#include <shared_mutex>
#include <iterator>

namespace jadeJucePlugin
{
	namespace
	{
		// Factory ROM banks, in tree order. Decoded from the firmware ROM at
		// runtime (jadeLib::decodePreset*) — no embedded patch data.
		// One data source per memory group, matching the hardware: each
		// carries BOTH its patches and its performances. The "Type" tag group
		// (Patch / Performance) does the split — so there are no redundant
		// "... Performances" banks.
		struct FactoryBank { jadeLib::PresetBank bank; uint32_t patchCount; uint32_t perfCount; const char* name; };
		const FactoryBank g_factoryBanks[] =
		{
			{jadeLib::PresetBank::Internal, jadeLib::PresetPatchesPerBank, jadeLib::PresetPerfsPerBank, "Internal"},
			{jadeLib::PresetBank::PresetA,  jadeLib::PresetPatchesPerBank, jadeLib::PresetPerfsPerBank, "Preset A"},
			{jadeLib::PresetBank::PresetB,  jadeLib::PresetPatchesPerBank, jadeLib::PresetPerfsPerBank, "Preset B"},
			{jadeLib::PresetBank::Demo,     jadeLib::PresetPatchesPerBank, jadeLib::DemoPerfCount,      "Demo"},
		};
		constexpr uint32_t BankCount = static_cast<uint32_t>(std::size(g_factoryBanks));
		static_assert(std::size(jadeLib::FactoryPatchCategories) == static_cast<size_t>(jadeLib::PresetBank::Count));
		static_assert(std::size(jadeLib::FactoryPatchCategories[0]) == jadeLib::PresetPatchesPerBank);

		// SR-JV expansion boards are ROM data sources too, well above the
		// factory banks: bank = base + index into the processor's name-sorted
		// board list. They populate the "Expansion Cards" group. Dual-bank
		// boards (native JD-990 + a different JV-80 patch set, e.g. Vintage
		// Synth) get a SECOND data source for the JV-80 bank at its own base.
		constexpr uint32_t ExpansionBankBase = 0x100;
		constexpr uint32_t ExpansionJv80BankBase = 0x200;

		// PCM-slot data cards (SO-PCM1 / SO-JD80). They use the same card
		// format as an SR-JV board, so the ones carrying a JV-80 patch bank
		// decode with the same converter — they just fit the other slot.
		constexpr uint32_t PcmCardBankBase = 0x300;

		// The four factory rhythm setups (one per memory group, not 64) share a
		// single data source — there are too few to justify a bank each, and
		// they are told apart by name.
		constexpr uint32_t RhythmBank = 0x400;

		pluginLib::patchDB::PatchHash dataHash(const pluginLib::patchDB::Data& _data)
		{
			pluginLib::patchDB::PatchHash hash;
			std::memcpy(hash.data(), juce::MD5(_data.data(), static_cast<int>(_data.size())).getChecksumDataArray(),
				sizeof(hash));
			return hash;
		}

		// A card's list name (empty index-guarded), for embedding a reference.
		std::string cardName(const std::vector<jadeLib::ExpansionFile>& _cards, const uint32_t _index)
		{
			return _index < _cards.size() ? _cards[_index].name : std::string();
		}

		// Tag each just-decoded card patch with the card it needs — but only
		// when a tone actually uses that slot's waves, so an internal-only
		// patch on a card is not falsely bound to it. _kind is the slot this
		// bank fits (SR-JV or PCM); a patch's OTHER-slot usage cannot be named
		// from a single card image, so it is left for the live-save path. Strips
		// any existing reference first, so re-decoding never duplicates.
		void tagCardPatches(pluginLib::patchDB::DataList& _results, const uint8_t _kind, const std::string& _name)
		{
			if (_name.empty())
				return;
			const auto frame = jadeLib::sysex::buildCardRef(_kind, _name);
			for (auto& dump : _results)
			{
				const auto use = jadeLib::sysex::cardUsage(dump);
				const bool needs = _kind == jadeLib::sysex::CardKindSrJv ? use.usesExp : use.usesCard;
				if (!needs)
					continue;
				jadeLib::sysex::stripCardRefs(dump);
				dump.insert(dump.end(), frame.begin(), frame.end());
			}
		}

		// Data-source display name for a board: filename without extension.
		std::string cardDisplayName(const jadeLib::ExpansionFile& _file)
		{
			auto n = _file.name;
			const auto dot = n.find_last_of('.');
			if (dot != std::string::npos)
				n = n.substr(0, dot);
			return n;
		}
	}
}

namespace jadeJucePlugin
{
	PatchManager::PatchManager(AudioPluginAudioProcessor& _processor)
		: jucePluginEditorLib::patchManager::PatchManager(_processor,
			{
				jucePluginEditorLib::patchManager::GroupType::Favourites,
				jucePluginEditorLib::patchManager::GroupType::MidiBanks,
				jucePluginEditorLib::patchManager::GroupType::LocalStorage,
				jucePluginEditorLib::patchManager::GroupType::Factory,
				jucePluginEditorLib::patchManager::GroupType::FactoryExpansions,
				jucePluginEditorLib::patchManager::GroupType::DataSources,
			})
		, m_jadeProcessor(_processor)
		, m_controller(static_cast<Controller&>(_processor.getController()))
	{
		// A "Type" column/group distinguishing patches from performances.
		setTagTypeName(pluginLib::patchDB::TagType::CustomA, "Type");
		addGroupTreeItemForTag(pluginLib::patchDB::TagType::CustomA);

		// Registered before any editor's listener, so the browser selection
		// (and the mirror seeded from ROM) is updated before an editor
		// refreshes its top bar on the same event.
		m_playModeListener.set(m_controller.evPlayModeChanged, [this](const jadeLib::fw::PlayMode _mode)
		{
			onPlayModeChanged(_mode);
		});

		startLoaderThread();

		addRomBanks();

		// Once, for the ROM a reboot found: adding bank 0 again would move the selection to Internal 1 on every reboot
		m_romBanksLoaded = _processor.getSelectedRom().isValid();
		m_onFirmwareChanged.set(_processor.evFirmwareChanged, [this](uint32_t)
		{
			if (m_romBanksLoaded || !m_jadeProcessor.getSelectedRom().isValid())
				return;
			m_romBanksLoaded = true;
			addRomBanks();
		});
	}

	void PatchManager::addRomBanks()
	{
		// The factory banks (Internal / Preset A / Preset B / Demo, patches +
		// performances), decoded from the firmware ROM at runtime. Registered as
		// ROM data sources so they populate under "Factory".
		for (uint32_t bank = 0; bank < BankCount; ++bank)
		{
			pluginLib::patchDB::DataSource ds;
			ds.type = pluginLib::patchDB::SourceType::Rom;
			ds.bank = bank;
			ds.name = g_factoryBanks[bank].name;

			// Once the Internal bank is registered (loader thread -> UI
			// callback), pre-select its first patch so prev/next work right
			// away. No retries needed: the callback IS the ready signal.
			if (bank == 0)
				addRomDataSource(ds, [this] { selectFirstInternalPatch(); });
			else
				addRomDataSource(ds);
		}

		// The factory rhythm setups, decoded from the same ROM. They live in
		// their own data source rather than inside the four factory banks: a
		// rhythm setup is a different KIND of record (6.5 KiB, 61 keys), and
		// selecting one has to put the device into RHYTHM mode.
		{
			pluginLib::patchDB::DataSource ds;
			ds.type = pluginLib::patchDB::SourceType::Rom;
			ds.bank = RhythmBank;
			ds.name = "Rhythm Sets";
			addRomDataSource(ds);
		}

		// Each board supplies a browser source. Dual-bank boards expose their distinct JV-80 bank as a second source.
		const auto& cards = m_jadeProcessor.getSrjvCards();
		for (uint32_t i = 0; i < static_cast<uint32_t>(cards.size()); ++i)
		{
			pluginLib::patchDB::DataSource ds;
			ds.type = pluginLib::patchDB::SourceType::Rom;
			ds.bank = ExpansionBankBase + i;
			ds.name = cardDisplayName(cards[i]);
			addRomDataSource(ds);

			if (jadeLib::RomLoader::srjvHasDualBanks(cards[i]))
			{
				pluginLib::patchDB::DataSource jv;
				jv.type = pluginLib::patchDB::SourceType::Rom;
				jv.bank = ExpansionJv80BankBase + i;
				jv.name = cardDisplayName(cards[i]) + " (JV-80)";
				addRomDataSource(jv);
			}
		}

		// Only cards with a supported patch bank appear here. Wave-only and JD-800-format cards have no browser source.
		const auto& pcmCards = m_jadeProcessor.getPcmCards();
		for (uint32_t i = 0; i < static_cast<uint32_t>(pcmCards.size()); ++i)
		{
			if (!jadeLib::RomLoader::probeCardBanks(pcmCards[i]).decodablePatches())
				continue;

			pluginLib::patchDB::DataSource ds;
			ds.type = pluginLib::patchDB::SourceType::Rom;
			ds.bank = PcmCardBankBase + i;
			ds.name = cardDisplayName(pcmCards[i]);
			addRomDataSource(ds);
		}
	}

	void PatchManager::addRomDataSource(pluginLib::patchDB::DataSource _ds, std::function<void()> _onLoaded)
	{
		// An incoming Program Change is only picked up by the patch browser if
		// some data source claims that MIDI bank; ProgramChangeRouter passes the
		// event straight through to the device otherwise (programChangeRouter.cpp,
		// the hasBank check). Our data-source bank numbers are already unique
		// across the factory / expansion / card sources, so they double as the
		// MIDI bank.
		//
		// A source restored from the patch manager config keeps its stored
		// assignment: addDataSource reuses the existing node, and a pending
		// assignment read from the json is applied there, so a mapping the user
		// made is not overwritten.
		_ds.midiBankNumber = _ds.bank;

		if (!_onLoaded)
		{
			addDataSource(_ds);
			return;
		}

		addDataSource(_ds, [onLoaded = std::move(_onLoaded), alive = m_alive]
			(const bool _success, const pluginLib::patchDB::DataSourceNodePtr&)
		{
			if (_success && *alive)
				onLoaded();
		});
	}

	bool PatchManager::selectFirstInternalPatch()
	{
		// The firmware already has Internal patch 1 in its edit buffer after the
		// factory reset, so this only tells the browser where prev/next continue
		// from.
		pluginLib::patchDB::DataSource ds;
		ds.type = pluginLib::patchDB::SourceType::Rom;
		ds.bank = 0;
		ds.name = g_factoryBanks[0].name;
		return selectFirstPatchOf(ds);
	}

	void PatchManager::onPlayModeChanged(const jadeLib::fw::PlayMode _mode)
	{
		if (_mode == m_lastPlayMode)
			return;

		// The base class stores the new selection after this callback, so the current selection still belongs to the outgoing mode.
		m_selectionByMode[m_lastPlayMode] = getState().getPatch(getCurrentPart());
		m_lastPlayMode = _mode;
		++m_selectionEpoch;

		// Activating a record of the other kind switches the mode as a side
		// effect, and the browser is already selecting that record - it just
		// has not stored it yet. Re-pointing the selection here would fight the
		// click that caused the switch: it would highlight (and scroll to) the
		// PREVIOUS record of the incoming mode, and the pending async search
		// below would land on top of the user's choice a moment later.
		if (m_activating)
			return;

		// A mode change boots the Internal record. A saved record for that mode takes precedence when the device replays it.
		if (m_controller.hasLiveRecordFor(_mode))
		{
			// Replayed: the live sound is the session's record, which is the
			// one this mode had highlighted before we left it.
			const auto it = m_selectionByMode.find(_mode);
			if (it != m_selectionByMode.end() && it->second.isValid())
				setSelectedPatch(getCurrentPart(), it->second);
			return;
		}

		// Nothing replayed: the firmware's own Internal record is live. Mirror
		// it from ROM so the top bar is right now rather than in ~3.5 s, when
		// the board publishes the same bytes.
		m_controller.seedTempRecordFromRom(_mode);

		pluginLib::patchDB::DataSource ds;
		ds.type = pluginLib::patchDB::SourceType::Rom;
		if (_mode == jadeLib::fw::PlayMode::Rhythm)
		{
			ds.bank = RhythmBank;			// program 0 = RhythmBank::Internal
			ds.name = "Rhythm Sets";
		}
		else
		{
			ds.bank = 0;
			ds.name = g_factoryBanks[0].name;
		}
		selectFirstPatchOf(ds);
	}

	bool PatchManager::selectFirstPatchOf(const pluginLib::patchDB::DataSource& _ds)
	{
		// Selection CONTEXT only - nothing is sent to the device. Runs an async
		// search on the data source and, when the scan has produced it, selects
		// program 0 without activating it (the PatchPtr overload of
		// setSelectedPatch does not call activatePatch).
		const auto ds = _ds;

		const auto node = getDataSource(ds);
		if (!node)
			return false;

		pluginLib::patchDB::SearchRequest req;
		req.sourceNode = node;

		// The DB scan is asynchronous, so the user can select something (or
		// change mode again) before it lands. Stamp the request and drop a
		// result that is no longer what the browser should be showing -
		// otherwise this callback overwrites the user's own choice.
		const auto epoch = m_selectionEpoch;

		const auto handle = search(std::move(req), [this, epoch](const pluginLib::patchDB::Search& _search)
		{
			pluginLib::patchDB::PatchPtr patch;
			{
				std::shared_lock lockResults(_search.resultsMutex);
				for (const auto& candidate : _search.results)
				{
					if (candidate->program == 0)
					{
						patch = candidate;
						break;
					}
				}
			}
			if (!patch)
				return;	// scan not done yet; the search re-fires when results land

			const auto h = _search.handle;
			juce::MessageManager::callAsync([this, patch, h, epoch, alive = m_alive]
			{
				if (!*alive)
					return;
				// Drop a result the browser has already moved on from, so a
				// slow scan cannot overwrite the user's own selection.
				if (epoch == m_selectionEpoch)
					setSelectedPatch(0, patch);

				// Select before cancelling. setSelectedPatch needs the search handle and can re-enter tree selection without it.
				// Cancel afterwards to prevent later database updates from selecting patch 0 again.
				cancelSearch(h);
			});
		});

		return handle != pluginLib::patchDB::g_invalidSearchHandle;
	}

	PatchManager::~PatchManager()
	{
		*m_alive = false;
		stopLoaderThread();
	}

	void PatchManager::appendRequiredCardRefs(pluginLib::patchDB::Data& _data) const
	{
		// Record the fitted expansion(s) a patch depends on, so a saved user
		// patch stays self-describing (see jadeLib::sysex::buildCardRef). Only
		// the slots a tone actually uses are tagged — EXP waves need the SR-JV
		// board, CARD waves the PCM data card, a patch can need BOTH or neither
		// — and always with the CURRENTLY fitted card. Strip any inherited
		// reference first so this is a replace, never an accumulation.
		jadeLib::sysex::stripCardRefs(_data);

		const auto use = jadeLib::sysex::cardUsage(_data);
		auto& proc = m_jadeProcessor;

		const auto tag = [&_data](const uint8_t _kind, const std::string& _name)
		{
			if (_name.empty() || _name == "none")
				return;
			const auto frame = jadeLib::sysex::buildCardRef(_kind, _name);
			_data.insert(_data.end(), frame.begin(), frame.end());
		};
		if (use.usesExp)  tag(jadeLib::sysex::CardKindSrJv, proc.getSelectedSrjvCardName());
		if (use.usesCard) tag(jadeLib::sysex::CardKindPcm,  proc.getSelectedPcmCardName());
	}

	bool PatchManager::requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t /*_part*/, uint64_t /*_userData*/)
	{
		// Whichever record the unit is editing, from the controller's state
		// mirror. The board republishes the live one out of its own SRAM after
		// front-panel input (Jade::emitLiveRecord, live-throttled) and on the explicit
		// request the WRITE button fires, so panel edits are captured too.
		if (m_controller.getPlayMode() == Controller::PlayMode::Rhythm)
		{
			std::vector<uint8_t> rhythm;
			if (!m_controller.getTempRhythm(rhythm))
				return false;

			const auto base = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempRhythm, 0, 0, 0);
			for (uint32_t o = 0; o < jadeLib::sysex::RhythmSize; o += jadeLib::sysex::MaxDumpChunk)
			{
				const auto len = std::min(jadeLib::sysex::MaxDumpChunk, jadeLib::sysex::RhythmSize - o);
				const auto dt1 = jadeLib::sysex::buildDT1(base + o, rhythm.data() + o, len);
				_data.insert(_data.end(), dt1.begin(), dt1.end());
			}
			return true;
		}

		std::vector<synthLib::SysexBuffer> dumps;
		if (!m_controller.getTempPatchDumps(dumps))
			return false;

		for (const auto& d : dumps)
			_data.insert(_data.end(), d.begin(), d.end());

		// So the saved patch pulls its card back in when loaded elsewhere.
		appendRequiredCardRefs(_data);
		return true;
	}

	uint32_t PatchManager::getRomDataVersion() const
	{
		return jadeLib::RomDataVersion;
	}

	bool PatchManager::loadExpansionPatches(pluginLib::patchDB::DataList& _results, const uint32_t _index,
		const bool _jv80Bank)
	{
		auto& proc = m_jadeProcessor;
		std::vector<uint8_t> categories;
		if (!proc.loadSrjvCardPatches(_index, _jv80Bank, _results, &categories))
			return false;
		tagCardPatches(_results, jadeLib::sysex::CardKindSrJv, cardName(proc.getSrjvCards(), _index));
		std::lock_guard lock(m_romCategoriesMutex);
		for (size_t i = 0; i < _results.size(); ++i)
		{
			const auto [it, inserted] = m_romCategories.emplace(dataHash(_results[i]), categories[i]);
			if (!inserted && it->second != categories[i])
				it->second = 0;
		}
		return true;
	}

	bool PatchManager::loadRomData(pluginLib::patchDB::DataList& _results, uint32_t _bank, uint32_t /*_program*/)
	{
		// SR-JV expansion boards / PCM data cards: decode the whole card straight
		// from its image, pure C++. Each decoded patch is tagged with the card
		// it belongs to, so browsing works AND a copy into a user bank keeps the
		// association (see honorCardRefs / appendCardRef).
		auto& proc = m_jadeProcessor;

		if (_bank == RhythmBank)
		{
			const auto& romData = proc.getSelectedRom().getData();
			if (romData.empty())
				return false;
			for (uint32_t b = 0; b < static_cast<uint32_t>(jadeLib::RhythmBank::Count); ++b)
			{
				auto dump = jadeLib::decodePresetRhythm(romData, static_cast<jadeLib::RhythmBank>(b));
				if (dump.empty())
					return false;
				_results.emplace_back(std::move(dump));
			}
			return true;
		}

		if (_bank >= PcmCardBankBase)
		{
			const auto i = _bank - PcmCardBankBase;
			if (!proc.loadPcmCardPatches(i, _results))
				return false;
			tagCardPatches(_results, jadeLib::sysex::CardKindPcm, cardName(proc.getPcmCards(), i));
			return true;
		}
		if (_bank >= ExpansionJv80BankBase)
			return loadExpansionPatches(_results, _bank - ExpansionJv80BankBase, true);
		if (_bank >= ExpansionBankBase)
			return loadExpansionPatches(_results, _bank - ExpansionBankBase, false);

		if (_bank >= BankCount)
			return false;

		// Decode all records of the bank straight from the firmware ROM.
		const auto& rom = m_jadeProcessor.getSelectedRom();
		const auto& romData = rom.getData();
		if (romData.empty())
			return false;

		const auto& fb = g_factoryBanks[_bank];

		// Patches first, then the group's performances — both land in the same
		// data source and are told apart by the "Type" tag (see initializePatch).
		for (uint32_t i = 0; i < fb.patchCount; ++i)
		{
			auto dump = jadeLib::decodePresetPatch(romData, fb.bank, i);
			if (dump.empty())
				return false;
			{
				const auto category = jadeLib::FactoryPatchCategories[static_cast<size_t>(fb.bank)][i];
				std::lock_guard lock(m_romCategoriesMutex);
				const auto [it, inserted] = m_romCategories.emplace(dataHash(dump), category);
				if (!inserted && it->second != category)
					it->second = 0;
			}
			_results.emplace_back(std::move(dump));
		}
		// Performances are hidden for now - performance mode is not wired up
		// yet (re-enable together with the PERF button).
		constexpr bool kEnablePerformances = false;
		for (uint32_t i = 0; kEnablePerformances && i < fb.perfCount; ++i)
		{
			auto dump = jadeLib::decodePresetPerformance(romData, fb.bank, i);
			if (dump.empty())
				return false;
			_results.emplace_back(std::move(dump));
		}
		return true;
	}

	bool PatchManager::parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data, const std::string& /*_filename*/)
	{
		// Import from any supported format — JD-990 / JD-800 SysEx + Standard MIDI
		// File, JD-800 VST BIN, ZC1 SVZ, JD-08 SVD, Roland Cloud SDZ — converting
		// each source patch to a JD-990 patch / performance dump.
		auto records = jadeLib::jdImport::importPatches(_data);
		if (records.empty())
			return false;

		for (auto& r : records)
			_results.emplace_back(std::move(r));
		return true;
	}

	pluginLib::patchDB::PatchPtr PatchManager::initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName)
	{
		// _sysex is one grouped dump (the DT1 messages of a single record).
		auto name = jadeLib::sysex::patchName(_sysex);
		if (name.empty())
			name = _defaultPatchName.empty() ? "Untitled" : _defaultPatchName;

		const bool isPerformance = jadeLib::sysex::isPerformanceDump(_sysex);
		const bool isRhythm      = jadeLib::sysex::isRhythmDump(_sysex);

		// Performances are disabled for now (PATCH mode only) - drop them here
		// too so imports/rescans can't reintroduce them. NOTE: previously cached
		// patch DBs may still hold them until the cache is rebuilt.
		if (isPerformance)
			return {};

		auto patch = std::make_shared<pluginLib::patchDB::Patch>();
		patch->name = std::move(name);
		patch->tags.add(pluginLib::patchDB::TagType::CustomA,
			isRhythm ? "Rhythm" : (isPerformance ? "Performance" : "Patch"));
		if (!isRhythm)
		{
			std::lock_guard lock(m_romCategoriesMutex);
			const auto category = m_romCategories.find(dataHash(_sysex));
			if (category != m_romCategories.end() && category->second)
				patch->tags.add(pluginLib::patchDB::TagType::Category, jadeLib::srjv::categoryName(category->second));
		}

		// Hash the temp-canonical form so the same sound at different bank/program
		// addresses de-duplicates.
		const auto canonical = jadeLib::sysex::reAddressToTemp(_sysex);
		patch->hash = dataHash(canonical);

		patch->sysex = std::move(_sysex);
		return patch;
	}

	pluginLib::patchDB::Data PatchManager::applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& /*_fileType*/, pluginLib::ExportType /*_exportType*/) const
	{
		if (!_patch)
			return {};

		// The dump carries the name in-band, so a browser rename (which only
		// records a DB-side override) has to be written into the data or it is
		// lost the moment the patch leaves the DB - exported, dragged out, or
		// sent to the device.
		return jadeLib::sysex::withPatchName(_patch->sysex, _patch->getName());
	}

	bool PatchManager::renamePatch(const pluginLib::patchDB::PatchPtr& _patch, const std::string& _name)
	{
		if (!DB::renamePatch(_patch, _name))
			return false;

		// The rename above is a DB-side override; the live sound in the device
		// still carries the old name. If the renamed patch IS the loaded one,
		// push the name across so the top bar and the LCD follow the browser
		// (and a subsequent Write stores what the browser shows).
		if (_patch && getState().getPatch(getCurrentPart()) == pluginLib::patchDB::PatchKey(*_patch))
			m_controller.setPatchName(_name);

		return true;
	}

	uint32_t PatchManager::getCurrentPart() const
	{
		return m_controller.getCurrentPart();
	}

	void PatchManager::honorCardRefs(const pluginLib::patchDB::Data& _sysex) const
	{
		const auto refs = jadeLib::sysex::findCardRefs(_sysex);
		if (refs.empty())
			return;

		auto& proc = m_jadeProcessor;

		const auto known = [](const std::vector<jadeLib::ExpansionFile>& _cards, const std::string& _name)
		{
			for (const auto& c : _cards)
				if (c.name == _name)
					return true;
			return false;
		};

		std::vector<std::string> missing;
		for (const auto& r : refs)
		{
			const bool srjv = r.kind == jadeLib::sysex::CardKindSrJv;
			const auto& cards = srjv ? proc.getSrjvCards() : proc.getPcmCards();
			if (known(cards, r.name))
			{
				if (srjv) proc.selectSrjvCardByName(r.name);	// refit (reboots only if it changes)
				else      proc.selectPcmCardByName(r.name);
			}
			else
			{
				missing.push_back((srjv ? "Expansion Board: " : "Data Card: ") + r.name);
			}
		}

		if (!missing.empty())
		{
			std::string msg = "This patch was made with an expansion card that is not "
				"installed, so it will not sound as intended. Add the card's .bin to "
				"the ROM folder:\n";
			for (const auto& m : missing)
				msg += "\n    " + m;
			genericUI::MessageBox::showOk(genericUI::MessageBox::Icon::Warning, "Missing Expansion Card", msg);
		}
	}

	bool PatchManager::activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t /*_part*/)
	{
		if (!_patch || _patch->sysex.empty())
			return false;

		// A project restore owns the unit until its mode switch has settled.
		// Activations arriving inside that window are not the user browsing -
		// they are the host chasing/replaying MIDI program changes at load, and
		// obeying one yanks the unit straight back out of the restored mode
		// (and replaces the restored temp record with a stored preset).
		if (m_jadeProcessor.isRestoreSettling())
			return true;

		// What the device should play is the patch as the browser shows it, i.e.
		// with a rename applied - otherwise loading a renamed patch puts the old
		// name back in the top bar and on the LCD.
		const auto sysex = applyModifications(_patch, pluginLib::FileType::Syx, pluginLib::ExportType::EmuHardware);

		// Fit whatever card the patch says it needs, before it is sent. Every
		// patch that needs one carries its own reference: card banks are tagged
		// as they are decoded (tagCardPatches) and user patches as they are
		// saved (appendRequiredCardRefs), so this is the ONE refit path — the
		// patch's declared requirement, never the bank it happens to sit in.
		// That distinction matters: an internal-only patch stored on an SR-JV
		// board needs no board, is deliberately left untagged, and must not
		// trigger a refit (which reboots the device).
		//
		// A refit completes here, so the freshly booted board receives the
		// patch below. The ref's position in the dump is irrelevant —
		// findCardRefs scans the whole thing.
		honorCardRefs(sysex);

		// A rhythm setup is not a patch: it lives in the temp RHYTHM area and
		// only sounds in rhythm mode, so selecting one has to switch the unit
		// (and selecting a patch has to switch it back).
		const bool rhythm = jadeLib::sysex::isRhythmDump(sysex);
		const auto wantMode = rhythm ? Controller::PlayMode::Rhythm : Controller::PlayMode::Patch;

		auto sendRecord = [this, sysex, alive = m_alive]
		{
			if (!*alive)
				return;

			// Kill anything still sounding before the live sound is replaced.
			//
			// No Program Change with it. One used to be sent first so the
			// firmware ran its own patch-load housekeeping (a pure temp DT1
			// leaves releasing envelopes and effect tails ringing with the old
			// sound for a moment), but it also moved the firmware's program
			// cursor and wasted a full program load per browser click - and a
			// PC is exactly the kind of event DAWs record and chase back at
			// project load. Program changes are never sent to the device now;
			// the browser IS the program selection. The rhythm path always
			// worked this way.
			m_controller.sendAllNotesOff();

			// Re-address the dump to the matching temporary area and send it —
			// the firmware treats that area as the live sound.
			m_controller.sendPatch(jadeLib::sysex::reAddressToTemp(sysex));
		};

		// Queue the record after SetPlayMode so the board applies it after boot. The base class is still storing the selection,
		// so onPlayModeChanged must leave the browser where it is.
		++m_selectionEpoch;
		m_activating = true;
		if (m_controller.getPlayMode() != wantMode)
			m_controller.setPlayMode(wantMode, std::move(sendRecord));
		else
			sendRecord();
		m_activating = false;

		return true;
	}

	bool PatchManager::isExpansionDataSource(const pluginLib::patchDB::DataSource& _ds) const
	{
		// Card banks only. The rhythm bank sits above them numerically but comes
		// out of the firmware ROM, so it belongs under Factory - and it must not
		// reach the card-refit path in activatePatch either.
		return _ds.type == pluginLib::patchDB::SourceType::Rom &&
			_ds.bank >= ExpansionBankBase && _ds.bank < RhythmBank;
	}
}
