#include "novastate.h"

#include "novamiditypes.h"
#include "novaparam.h"
#include "novaparams.h"

#include "synthLib/midiToSysex.h"

namespace nova
{
	namespace
	{
		// Performance "arp" bundle message (emitted between 0x05 and 0x20); no SysexMessageType entry.
		constexpr uint8_t PerfArpType = 0x1b;

		// Performance per-part base fields that have an automatable parameter, mapped to their byte
		// (and bit-field) within a part block of the 0x05 dump. The absolute packed-NRPN selector value is stored (output
		// base 98, sustain base 77, velocity low nibble), except for narrow bit-fields, which cannot hold the
		// wire value and store the 0-based parameter value instead (applyNrpn, max > mask).
		// PartEffectsUsed is that second kind: parameter 0 = Part (selector 75) stores bit 6 = 0, parameter
		// 1 = Program (selector 76) stores 1 - the bit the firmware itself writes and acts on. It used to be
		// stored inverted, following the manual's NRPN table, which has 75 and 76 the wrong way round.
		// PartLevel (CC7) is handled separately (channel-volume overload). ProgramLevelInPerformanceMode
		// is the part program's own level and lives in the program dump (byte 236), not the perf dump.
		static constexpr DumpField g_partLayout[] =
		{
			{"PartMidiChannel",               DumpTarget::PerfMain,  2, 0xff, 0},	// per-part MIDI receive channel (17 = Global)
			{"PartOutputs",                   DumpTarget::PerfMain,  3, 0xff, 0},
			{"PartSustainRxOption84",         DumpTarget::PerfMain,  4, 0xff, 0},
			{"PartSemitoneDetune",            DumpTarget::PerfMain,  5, 0xff, 0},
			{"PartCentsDetune",               DumpTarget::PerfMain,  6, 0xff, 0},
			{"PartVelocityCurve",             DumpTarget::PerfMain,  7, 0x0f, 0},
			{"PartRangeLowestNote",           DumpTarget::PerfMain,  8, 0xff, 0},
			{"PartRangeHighestNote",          DumpTarget::PerfMain,  9, 0xff, 0},
			{"PartPolyphony",                 DumpTarget::PerfMain, 10, 0x03, 0},
			{"PartProgChangeFilter",          DumpTarget::PerfMain, 10, 0x01, 2},
			{"PartControllerFilter",          DumpTarget::PerfMain, 10, 0x01, 3},
			{"PartEffectsUsed",               DumpTarget::PerfMain, 10, 0x01, 6},
			{"ProgramLevelInPerformanceMode", DumpTarget::ProgMain, 236, 0xff, 0},
		};

		// In a performance the part overrides its program's Arp On/Off (manual p.143). The firmware keeps the part's
		// switch in poly_flags bit 4 and leaves program byte 250 as it is. Stored inverted:
		// the parameter's 0 is On.
		static constexpr DumpField g_partArpOn = {"ArpEnabled", DumpTarget::PerfMain, 10, 0x01, 4, true};

		// Global-page params -> global dump (main 0x0F / extended 0x15). They keep the cached
		// global dump coherent with NRPN/CC edits so getState saves edited global settings. Most are
		// global-class params; MasterVolumeLevel is an Amp/single param (CC97) that lives in the global
		// dump. mask 0xff: a full-byte field stores the absolute value (for packed params like MIDIClock
		// the apply rule keeps the absolute selector since max <= mask), matching the firmware encoding.
		static constexpr DumpField g_globalLayout[] =
		{
			{"GlobalMasterTune",            DumpTarget::GlobalMain, GlobalDumpOffset::MasterTune,            0xff, 0},
			{"BreathPedalCC02RemapOption",  DumpTarget::GlobalMain, GlobalDumpOffset::BreathPedalRemap,      0xff, 0},
			{"ArpRealtimeTransposeRefNote", DumpTarget::GlobalMain, GlobalDumpOffset::ArpTransposeRefNote,   0xff, 0},
			{"MIDIClock",                   DumpTarget::GlobalMain, GlobalDumpOffset::MidiClock,             0xff, 0},
			{"MasterVolumeLevel",           DumpTarget::GlobalMain, GlobalDumpOffset::MasterVolume,          0xff, 0},
			{"UserPatternNumberEditSelect", DumpTarget::GlobalMain, GlobalDumpOffset::UserPatternEditSelect, 0xff, 0},
			{"FavouritesMapEditLocation",   DumpTarget::GlobalMain, GlobalDumpOffset::FavouritesEditLoc,     0xff, 0},
			{"FavouritesMapProgramNumber",  DumpTarget::GlobalMain, GlobalDumpOffset::FavouritesProgramNum,  0xff, 0},
			{"BreathMode",                  DumpTarget::GlobalExt,  GlobalExtDumpOffset::BreathMode,          0x03, 4},
			{"PedalSw3",                    DumpTarget::GlobalExt,  GlobalExtDumpOffset::PedalSw3,            0xff, 0},
			{"KnobMode",                    DumpTarget::GlobalExt,  GlobalExtDumpOffset::KnobMode,            0x01, 4},
			{"GlobalVelocitySensing",       DumpTarget::GlobalExt,  GlobalExtDumpOffset::VelocitySensing,     0x01, 3, true},
			{"FinderDemos",                 DumpTarget::GlobalExt,  GlobalExtDumpOffset::TxFlags,             0x01, 0},
			{"GlobalProgramChangeTx",       DumpTarget::GlobalExt,  GlobalExtDumpOffset::TxFlags,             0x01, 1},
			{"GlobalControllersTx",         DumpTarget::GlobalExt,  GlobalExtDumpOffset::TxFlags,             0x01, 2},
			{"SysexTransmissionDelay",      DumpTarget::GlobalExt,  GlobalExtDumpOffset::SysexTxDelay,        0xff, 0},
			{"TemporaryDisplayDuration",    DumpTarget::GlobalExt,  GlobalExtDumpOffset::TempDisplayDuration, 0xff, 0},
		};

		bool isNovaSysexDump(const synthLib::SysexBuffer& _s)
		{
			return _s.size() >= Sysex::HeaderSize + 1 && _s.back() == 0xf7 &&
				Sysex::isNovationHeader(_s.data(), _s.size()) &&
				Sysex::isValidModel(_s[SysexIndex::Model]);
		}

		// Internal marker carrying the program/performance mode flag inside a serialized state.
		bool isModeMarker(const synthLib::SysexBuffer& _s)
		{
			return _s.size() == 5 && _s[0] == 0xf0 && _s[1] == Sysex::InternalManufacturerId &&
				_s[2] == Sysex::CmdModeState && _s[4] == 0xf7;
		}

		// Internal marker carrying the drum map program mode plays inside a serialized state.
		bool isDrumMapMarker(const synthLib::SysexBuffer& _s)
		{
			return _s.size() == 7 && _s[0] == 0xf0 && _s[1] == Sysex::InternalManufacturerId &&
				_s[2] == Sysex::CmdDrumMapState && _s[6] == 0xf7;
		}
	}

	bool State::receive(std::vector<synthLib::SMidiEvent>& _responses, const synthLib::SMidiEvent& _ev)
	{
		const Lock lock(m_mutex);

		const auto& s = _ev.sysex;

		if(isModeMarker(s))
		{
			m_performanceMode = s[3] != 0;
			return false;
		}

		if(!isNovaSysexDump(s))
			return false;

		// A request is just the bare header with no payload (F0 + 7 header bytes + F7 == 9 bytes).
		if(s.size() <= Sysex::HeaderSize + 1)
			return answerRequest(_responses, s[SysexIndex::MessageType]);

		cacheDump(_ev);
		return false;	// dump cached, but the caller still forwards it to the device
	}

	bool State::cacheDump(const synthLib::SMidiEvent& _ev)
	{
		const auto& s = _ev.sysex;
		const auto type = s[SysexIndex::MessageType];
		Buffer buf(s.begin(), s.end());

		switch(type)
		{
		case static_cast<uint8_t>(SysexMessageType::PerformanceDump):			m_perfMain   = std::move(buf); break;
		case PerfArpType:														m_perfArp    = std::move(buf); break;
		case static_cast<uint8_t>(SysexMessageType::PerformanceDumpExtended):	m_perfExt    = std::move(buf); break;
		case static_cast<uint8_t>(SysexMessageType::GlobalDump):				m_globalMain = std::move(buf); break;
		case static_cast<uint8_t>(SysexMessageType::GlobalDumpExtended):		m_globalExt  = std::move(buf); break;
		case static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer):
			{
				const auto b = s[SysexIndex::Buffer];
				if(b < m_progMain.size())	m_progMain[b] = std::move(buf);
				else if(b == 9)				m_prog9Main   = std::move(buf);
				else						return false;
				break;
			}
		case static_cast<uint8_t>(SysexMessageType::ProgramDumpExtended):
			{
				const auto b = s[SysexIndex::Buffer];
				if(b < m_progExt.size())	m_progExt[b] = std::move(buf);
				else if(b == 9)				m_prog9Ext   = std::move(buf);
				else						return false;
				break;
			}
		default:
			return false;
		}

		m_dirty = false;	// the cache now reflects a known device state
		return true;
	}

	void State::appendDump(std::vector<synthLib::SMidiEvent>& _out, const Buffer& _dump, const synthLib::MidiEventSource _source)
	{
		if(_dump.empty())
			return;
		synthLib::SMidiEvent e(_source);
		e.sysex.assign(_dump.begin(), _dump.end());
		_out.push_back(std::move(e));
	}

	bool State::usesPartFx(const uint8_t _part) const
	{
		const Lock lock(m_mutex);

		if(!m_performanceMode || _part >= Sysex::PerfPartCount || m_perfMain.empty())
			return false;
		const size_t idx = Sysex::PerfDataStart + Sysex::PerfHdrSize +
			static_cast<size_t>(_part) * Sysex::PerfPartSize + PerfPartOffset::PolyFlags;
		if(idx >= m_perfMain.size())
			return false;
		return ((m_perfMain[idx] >> 6) & 0x01) == 0;	// 0 = Part FX, 1 = Program FX
	}

	void State::resolveFxTarget(const uint8_t _part, DumpTarget& _target, uint16_t& _offset) const
	{
		if(!isFxField(_target, _offset) || !usesPartFx(_part))
			return;

		if(_target == DumpTarget::ProgMain)
		{
			_target = DumpTarget::PerfMain;
			_offset = static_cast<uint16_t>(PerfPartOffset::FxBlock + (_offset - ProgramFxBlock::MainFirst));
		}
		else
		{
			_target = DumpTarget::PerfExt;
			_offset = static_cast<uint16_t>(PerfPartExtOffset::FxBlock + (_offset - ProgramFxBlock::ExtFirst));
		}
	}

	bool State::hasAllPartPrograms() const
	{
		const Lock lock(m_mutex);

		for(uint8_t i = 0; i < m_progMain.size(); ++i)
			if(m_progMain[i].empty() || m_progExt[i].empty())
				return false;
		return true;
	}

	void State::invalidatePartPrograms()
	{
		const Lock lock(m_mutex);

		for (auto& p : m_progMain)
			p.clear();
		for (auto& p : m_progExt)
			p.clear();
	}

	State::Buffer State::getPartProgramMain(const uint8_t _part) const
	{
		const Lock lock(m_mutex);
		return _part < m_progMain.size() ? m_progMain[_part] : Buffer{};
	}

	State::Buffer State::getPartProgramExt(const uint8_t _part) const
	{
		const Lock lock(m_mutex);
		return _part < m_progExt.size() ? m_progExt[_part] : Buffer{};
	}

	const State::Buffer& State::activeProgramMain(const uint8_t _part) const
	{
		static const Buffer empty;
		if(!m_performanceMode)
			return m_prog9Main;
		return _part < m_progMain.size() ? m_progMain[_part] : empty;
	}

	const State::Buffer& State::activeProgramExt(const uint8_t _part) const
	{
		static const Buffer empty;
		if(!m_performanceMode)
			return m_prog9Ext;
		return _part < m_progExt.size() ? m_progExt[_part] : empty;
	}

	State::Buffer State::createProgramDump(const uint8_t _part) const
	{
		const Lock lock(m_mutex);

		const auto& main = activeProgramMain(_part);
		const auto& ext  = activeProgramExt(_part);

		if(main.empty())
			return {};

		Buffer out(main.begin(), main.end());
		if(!ext.empty())
			out.insert(out.end(), ext.begin(), ext.end());
		return out;
	}

	State::Buffer State::modifyAndGetDump(DumpTarget _target, const uint8_t _part, uint16_t _offset, const uint8_t _mask, const uint8_t _shift, const uint8_t _value)
	{
		const Lock lock(m_mutex);

		// Callers address an effects byte by its program offset, the one the layout tables use. Resolve it
		// to the copy the part really uses up front (writeField would do the same, but the switch below has
		// to return the dump the write went into, not the one the caller named).
		resolveFxTarget(_part, _target, _offset);

		if(!writeField(_part, {_target, _offset, _mask, _shift, false}, _value))
			return {};

		// Return the (now-modified) full dump message that writeField wrote into, using the same
		// mode-aware buffer selection. The caller resends it to the device.
		switch(_target)
		{
		case DumpTarget::PerfMain:		return m_perfMain;
		case DumpTarget::PerfExt:		return m_perfExt;
		case DumpTarget::ProgMain:		return m_performanceMode ? (_part < m_progMain.size() ? m_progMain[_part] : Buffer{}) : m_prog9Main;
		case DumpTarget::ProgExt:		return m_performanceMode ? (_part < m_progExt.size()  ? m_progExt[_part]  : Buffer{}) : m_prog9Ext;
		case DumpTarget::GlobalMain:	return m_globalMain;
		case DumpTarget::GlobalExt:		return m_globalExt;
		default:						return {};
		}
	}

	bool State::answerRequest(std::vector<synthLib::SMidiEvent>& _r, const uint8_t _type) const
	{
		// A parameter edit (NRPN/CC) since the last dump means the cache may be stale; let the H8
		// answer (its response repopulates the cache and clears the dirty flag).
		if(m_dirty)
			return false;

		const auto src = synthLib::MidiEventSource::Device;

		switch(_type)
		{
		case static_cast<uint8_t>(SysexMessageType::GlobalParametersRequest):
			if(!hasGlobal())
				return false;
			appendDump(_r, m_globalMain, src);
			appendDump(_r, m_globalExt, src);
			return true;

		case static_cast<uint8_t>(SysexMessageType::SingleProgramRequest):
			// Program mode: global ext + the current (buffer-9) program.
			if(m_globalExt.empty() || m_prog9Main.empty() || m_prog9Ext.empty())
				return false;
			appendDump(_r, m_globalExt, src);
			appendDump(_r, m_prog9Main, src);
			appendDump(_r, m_prog9Ext, src);
			return true;

		case static_cast<uint8_t>(SysexMessageType::SinglePerformanceRequest):
			// Performance mode: global ext + 8 part programs + performance bundle (main/arp/ext).
			if(!hasAllPartPrograms() || !hasPerformance() || m_globalExt.empty())
				return false;
			appendDump(_r, m_globalExt, src);
			for(uint8_t i = 0; i < m_progMain.size(); ++i)
			{
				appendDump(_r, m_progMain[i], src);
				appendDump(_r, m_progExt[i], src);
			}
			appendDump(_r, m_perfMain, src);
			appendDump(_r, m_perfArp, src);
			appendDump(_r, m_perfExt, src);
			return true;

		default:
			return false;
		}
	}

	bool State::getState(std::vector<uint8_t>& _state) const
	{
		const Lock lock(m_mutex);

		auto append = [&_state](const Buffer& _b)
		{
			_state.insert(_state.end(), _b.begin(), _b.end());
		};

		append(m_globalMain);
		append(m_globalExt);
		for(uint8_t i = 0; i < m_progMain.size(); ++i)
		{
			append(m_progMain[i]);
			append(m_progExt[i]);
		}
		append(m_prog9Main);
		append(m_prog9Ext);
		append(m_perfMain);
		append(m_perfArp);
		append(m_perfExt);

		// Mode flag as an internal marker sysex.
		const uint8_t mode[5] = {0xf0, Sysex::InternalManufacturerId, Sysex::CmdModeState,
			static_cast<uint8_t>(m_performanceMode ? 1 : 0), 0xf7};
		_state.insert(_state.end(), std::begin(mode), std::end(mode));

		if(m_drumMap)
		{
			const uint8_t drumMap[7] = {0xf0, Sysex::InternalManufacturerId, Sysex::CmdDrumMapState,
				m_drumMap->map, m_drumMap->slot, m_drumMap->channel, 0xf7};
			_state.insert(_state.end(), std::begin(drumMap), std::end(drumMap));
		}
		return true;
	}

	bool State::setState(std::vector<synthLib::SMidiEvent>& _eventsToDevice, const std::vector<uint8_t>& _state)
	{
		const Lock lock(m_mutex);

		buildApplyMaps();	// migrateZeroBasedSelectors() below reads the apply map

		synthLib::SysexBuffer buf(_state.begin(), _state.end());
		synthLib::SysexBufferList msgs;
		synthLib::MidiToSysex::splitMultipleSysex(msgs, buf);

		m_drumMap.reset();	// a state saved without one, older ones too, plays a program

		for(auto& m : msgs)
		{
			if(isModeMarker(m))
			{
				m_performanceMode = m[3] != 0;
				continue;
			}
			if(isDrumMapMarker(m))
			{
				m_drumMap = DrumMap{m[3], m[4], m[5]};
				continue;
			}
			if(!isNovaSysexDump(m) || m.size() <= Sysex::HeaderSize + 1)
				continue;

			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex = m;
			migrateZeroBasedSelectors(e.sysex);	// heal programs saved before the 0-based-selector fix
			cacheDump(e);
			_eventsToDevice.push_back(std::move(e));
		}
		return true;
	}

	void State::migrateZeroBasedSelectors(synthLib::SysexBuffer& _sysex) const
	{
		// Programs saved before the 0-based-selector fix stored the NRPN wire value (e.g. LFO1Sync
		// 40-74) in the program byte instead of the 0-based index (0-34). Rewrite any zeroBased
		// selector still holding a wire value back to its index. New saves and real device dumps
		// are already 0-based (below the selector's base), so this is a no-op for them.
		if(_sysex.size() <= Sysex::HeaderSize || _sysex[SysexIndex::MessageType] != static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer))
			return;
		for(const auto& entry : m_nrpnApply)
		{
			for(const auto& a : entry.second)
			{
				if(!a.zeroBased || a.target.target != DumpTarget::ProgMain)
					continue;
				const size_t idx = Sysex::ProgramDataStart + a.target.offset;
				if(idx < _sysex.size() && _sysex[idx] >= a.min && _sysex[idx] <= a.max)
					_sysex[idx] = static_cast<uint8_t>(_sysex[idx] - a.min);
			}
		}
	}

	// ===== Edit application =====

	void State::buildApplyMaps()
	{
		if(m_applyMapsBuilt)
			return;
		m_applyMapsBuilt = true;

		auto registerParam = [this](const Param& _p, const DumpField& _f, const bool _programModeOnly = false)
		{
			const ApplyTarget t{_f.target, _f.offset, _f.mask, _f.shift, _f.invert, _programModeOnly};
			if(_p.cc != MidiController::None)
				m_ccApply[static_cast<uint8_t>(_p.cc)].push_back(t);
			else if(_p.nrpn != NRPN::None)
			{
				const bool unison = _p.getName() == "UnisonVoices";
				// LFO1/2Sync keep the 0-based rate index (0-34) in the program byte while their NRPN
				// carries an offset menu value (40-74 / 80-114). Store the index so a project reload
				// does not feed the device an out-of-range (very fast) rate selector. (DelayRatio fits
				// the same 0-based-menu-with-offset shape and likely belongs here, but its firmware
				// encoding is unconfirmed - it also needs the perf FX dump - so it is left as wire.)
				const bool zeroBased = _p.getName() == "LFO1Sync" || _p.getName() == "LFO2Sync";
				const uint8_t dumpBias = bendRangeDumpBias(_p.getName());
				m_nrpnApply[static_cast<uint16_t>(_p.nrpn)].push_back({_p.minValue, _p.maxValue, _p.isPackedNRPN(), t, unison, zeroBased, dumpBias});
			}
		};

		// Program (single) params -> program dump, via the generated layout joined by parameter name.
		size_t progCount = 0;
		const auto* prog = getProgramLayout(progCount);
		std::unordered_map<std::string_view, std::vector<const DumpField*>> progByName;
		for(size_t i = 0; i < progCount; ++i)
			progByName[prog[i].name].push_back(&prog[i]);

		const auto cc7 = static_cast<uint8_t>(MidiController::PartProgramVolume);

		for(uint32_t i = 0; i < getSingleParamCount(); ++i)
		{
			const auto& p = getSingleParam(i);
			if(p.cc == MidiController::None && p.nrpn == NRPN::None)
				continue;
			// CC7 is overloaded (program byte 236 vs per-part level); applied explicitly below.
			if(p.cc != MidiController::None && static_cast<uint8_t>(p.cc) == cc7)
				continue;
			const auto it = progByName.find(p.getName());
			if(it == progByName.end())
				continue;
			// Polyphony shares PackedNRPN113 with the performance per-part PartPolyphony, and Arp On/Off belongs
			// to the part in a performance (g_partArpOn), so their program bytes must be applied in program mode
			// only (else editing the perf value clobbers the program).
			const bool partArpOn = p.getName() == g_partArpOn.name;
			const bool programModeOnly = p.getName() == "Polyphony" || partArpOn;
			// Effects-block fields are registered with their program target like everything else; writeField
			// redirects them to the part's own copy when its Part-FX flag says so (resolveFxTarget). The
			// block exists a second time in the performance dump, once per part, and a part uses exactly one
			// of the two - so writing both (which this used to do) leaves a stray value in the inactive copy.
			for(const auto* f : it->second)
				registerParam(p, *f, programModeOnly);
			if(partArpOn)
				registerParam(p, g_partArpOn);
		}

		// Performance (multi) per-part params -> performance dump (and the part program's own level).
		std::unordered_map<std::string_view, const DumpField*> partByName;
		for(const auto& f : g_partLayout)
			partByName.emplace(f.name, &f);

		for(uint32_t i = 0; i < getMultiParamCount(); ++i)
		{
			const auto& p = getMultiParam(i);
			if(p.cc != MidiController::None)	// the only CC-driven multi param (PartLevel) uses the CC7 path
				continue;
			if(p.nrpn == NRPN::None)
				continue;
			const auto it = partByName.find(p.getName());
			if(it == partByName.end())
				continue;
			registerParam(p, *it->second);
		}

		// Global-page params -> global dump (0x0F / 0x15). Match each layout field to its Param by name.
		// Most are global-class params; MasterVolumeLevel is a single/Amp param (CC97) that lives in the
		// global dump, so search both lists.
		auto findParamByName = [](const std::string_view _name) -> const Param*
		{
			for(uint32_t i = 0; i < getGlobalParamCount(); ++i)
				if(getGlobalParam(i).getName() == _name)
					return &getGlobalParam(i);
			for(uint32_t i = 0; i < getSingleParamCount(); ++i)
				if(getSingleParam(i).getName() == _name)
					return &getSingleParam(i);
			return nullptr;
		};
		for(const auto& f : g_globalLayout)
		{
			if(const auto* p = findParamByName(f.name))
				registerParam(*p, f);
		}
	}

	bool State::applyControlChange(const uint8_t _channel, const uint8_t _cc, const uint8_t _value)
	{
		const Lock lock(m_mutex);

		buildApplyMaps();

		// The MIDI channel maps directly to the part index: the device always runs its parts on consecutive
		// channels (the editor's per-part edits arrive on channel == part, and the MidiTranslator remaps
		// incoming play MIDI from the user's channels onto these consecutive channels - see nova::Device).
		const auto ch = static_cast<uint8_t>(_channel & 0x0f);

		// NRPN select: remember the parameter number; the Data Entry that follows carries the value.
		if(_cc == synthLib::MC_NRPNMSB) { m_nrpnSelect[ch].msb = _value; return true; }
		if(_cc == synthLib::MC_NRPNLSB) { m_nrpnSelect[ch].lsb = _value; return true; }
		if(_cc == synthLib::MC_DATAENTRYMSB)
		{
			const auto& ns = m_nrpnSelect[ch];
			if(ns.msb <= 0x7f && ns.lsb <= 0x7f)
				return applyNrpn(ch, static_cast<uint16_t>((static_cast<uint16_t>(ns.msb) << 8) | ns.lsb), _value);
			return false;
		}

		// CC7 (channel volume): performance per-part level in performance mode, else the current program's level
		// (program byte 236).
		if(_cc == static_cast<uint8_t>(MidiController::PartProgramVolume))
		{
			if(m_performanceMode)
				return writeField(ch, {DumpTarget::PerfMain, static_cast<uint16_t>(PerfPartOffset::Level), 0xff, 0}, _value);
			return writeField(ch, {DumpTarget::ProgMain, 236, 0xff, 0}, _value);
		}

		// CC100 carries the WHOLE of program byte 269 - Early Ref Level in bits 0-2, Reverb Type in bits 3-6 -
		// because those two parameters share one device controller. Write it as one byte: the per-field layout
		// entries describe the dump (and the read side), and applying either of them alone would mask out the
		// twin. writeField still routes it to the
		// part's own effects block when Part FX is on.
		if(_cc == static_cast<uint8_t>(MidiController::ReverbTypeEarlyRefLevel))
			return writeField(ch, {DumpTarget::ProgMain, 269, 0xff, 0}, _value);

		// CC65 is a switch: the firmware latches from 64 up and keeps Latch in the program as 0/1.
		if(_cc == static_cast<uint8_t>(MidiController::ArpLatch))
			return applyCc(ch, _cc, _value >= 64 ? 1 : 0);

		return applyCc(ch, _cc, _value);
	}

	bool State::applyNrpn(const uint8_t _part, const uint16_t _nrpn, const uint8_t _value)
	{
		// One FM button on or off, see fmButtonSelector
		if(_nrpn == static_cast<uint16_t>(NRPN::FMOnOffOptionsForEachButton))
		{
			if(_value >= 2 * FmButtonCount)
				return false;
			const auto button = static_cast<uint8_t>(_value % FmButtonCount);
			return writeField(_part, {DumpTarget::ProgExt, 3, 0x01, button}, _value < FmButtonCount ? 1 : 0);
		}

		const auto it = m_nrpnApply.find(_nrpn);
		if(it == m_nrpnApply.end())
			return false;

		bool applied = false;
		for(const auto& a : it->second)
		{
			// Packed NRPNs carry many settings on one number; the data value selects which one.
			if(a.packed && (_value < a.min || _value > a.max))
				continue;

			// Packed selectors store the 0-based parameter value in the dump. A narrow bit-field gets
			// that automatically (it cannot hold the wider wire value: max>mask). A few wide/full-byte
			// selectors ALSO use the 0-based index even though the field could hold the wire value
			// (zeroBased, e.g. LFO1Sync byte 0-34 vs NRPN 40-74) - store the index for those too,
			// otherwise a reload feeds the device an out-of-range selector.
			auto stored = _value;
			if(a.unison)
				stored = encodeUnisonField(_value);	// non-linear: see encodeUnisonField
			else if(a.dumpBias)
				stored = static_cast<uint8_t>(_value - a.min + a.dumpBias);	// bend: wire selector -> semitone+64 byte
			else if(a.zeroBased || (a.packed && a.max > a.target.mask))
				stored = static_cast<uint8_t>(_value - a.min);

			if(writeField(_part, a.target, stored))
				applied = true;
		}

		// A slope selection turns a special filter type (program byte 207) into a plain LPF, as the firmware does
		if(applied && _nrpn == static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN1) &&
			_value <= static_cast<uint8_t>(PackedNRPN1::Filter24dbSlope))
		{
			const ApplyTarget type{DumpTarget::ProgMain, 207, 0xff, 0};
			const auto& main = activeProgramMain(_part);
			const auto idx = Sysex::ProgramDataStart + type.offset;
			if(idx < main.size() && isSpecialFilterType(main[idx]))
				writeField(_part, type, static_cast<uint8_t>(PackedNRPN1::FilterLPFType));
		}

		// Ensemble and Rotary Speaker (ExtraChorusTypes) replace the chorus type, selecting one switches them off
		if(applied && _nrpn == static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN1) &&
			_value >= static_cast<uint8_t>(PackedNRPN1::ChorusTypeQuadChorus) &&
			_value <= static_cast<uint8_t>(PackedNRPN1::ChorusTypePhaser))
			writeField(_part, {DumpTarget::ProgExt, 57, 0xff, 0}, 0);
		return applied;
	}

	bool State::applyCc(const uint8_t _part, const uint8_t _cc, const uint8_t _value)
	{
		const auto it = m_ccApply.find(_cc);
		if(it == m_ccApply.end())
			return false;

		bool applied = false;
		for(const auto& t : it->second)
			if(writeField(_part, t, _value))
				applied = true;
		return applied;
	}

	const State::Buffer* State::selectDump(const uint8_t _part, const DumpTarget _target, size_t& _dataStart) const
	{
		switch(_target)
		{
		case DumpTarget::ProgMain:
			_dataStart = Sysex::ProgramDataStart;
			return &activeProgramMain(_part);
		case DumpTarget::ProgExt:
			_dataStart = Sysex::ProgramDataStart;
			return &activeProgramExt(_part);
		case DumpTarget::PerfMain:
			if(!m_performanceMode || _part >= Sysex::PerfPartCount)
				return nullptr;
			_dataStart = Sysex::PerfDataStart + Sysex::PerfHdrSize + static_cast<size_t>(_part) * Sysex::PerfPartSize;
			return &m_perfMain;
		case DumpTarget::PerfExt:
			// 8 x 40-byte per-part blocks straight from the data start - no performance header here.
			if(!m_performanceMode || _part >= Sysex::PerfPartCount)
				return nullptr;
			_dataStart = Sysex::PerfDataStart + static_cast<size_t>(_part) * PerfPartExtOffset::PartSize;
			return &m_perfExt;
		case DumpTarget::GlobalMain:
			// Global params are not per-part; _part is the edit channel and is ignored.
			_dataStart = Sysex::GlobalDataStart;
			return &m_globalMain;
		case DumpTarget::GlobalExt:
			_dataStart = Sysex::GlobalDataStart;
			return &m_globalExt;
		default:
			return nullptr;
		}
	}

	uint8_t State::readFxByte(const uint8_t _part, const uint16_t _progOffset) const
	{
		const Lock lock(m_mutex);

		auto target = DumpTarget::ProgMain;
		auto offset = _progOffset;
		resolveFxTarget(_part, target, offset);

		size_t dataStart = 0;
		const auto* buf = selectDump(_part, target, dataStart);
		const size_t idx = dataStart + offset;
		return (buf && idx < buf->size()) ? (*buf)[idx] : 0;
	}

	bool State::writeField(const uint8_t _part, const ApplyTarget& _t, const uint8_t _wire)
	{
		// A shared-NRPN program target (Polyphony) only applies in program mode; in performance mode the
		// perf-dump target carries the edit and the program byte must be left alone (see buildApplyMaps).
		if(_t.programModeOnly && m_performanceMode)
			return false;

		// An effects byte goes into the block the part actually uses - its own, or its program's. A no-op for
		// every other field, and idempotent: after a rebase the target is a Perf* dump, which isFxField()
		// does not match, so modifyAndGetDump() resolving first and landing here again changes nothing.
		auto target = _t.target;
		auto offset = _t.offset;
		resolveFxTarget(_part, target, offset);

		size_t dataStart = 0;
		// Same selection the readers use; const_cast is safe - selectDump only ever returns members of *this,
		// and this method is non-const.
		auto* buf = const_cast<Buffer*>(selectDump(_part, target, dataStart));

		if(!buf || buf->empty())
			return false;

		const size_t idx = dataStart + offset;
		if(idx + 1 >= buf->size())	// stay within the data region (the final byte is the F7 terminator)
			return false;

		const auto fieldBits = static_cast<uint8_t>(_t.mask << _t.shift);
		const auto value = _t.invert ? static_cast<uint8_t>(~_wire & _t.mask) : static_cast<uint8_t>(_wire & _t.mask);
		(*buf)[idx] = static_cast<uint8_t>(((*buf)[idx] & ~fieldBits) | (value << _t.shift));
		return true;
	}
}
