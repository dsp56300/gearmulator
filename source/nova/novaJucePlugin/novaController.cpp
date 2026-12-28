#include "novaController.h"

#include "juce_events/juce_events.h"

#include "synthLib/frontPanelSysex.h"
#include "synthLib/midiToSysex.h"
#include "synthLib/midiTranslator.h"

#include "novaLib/novafrontpanel.h"

#include "novaLib/novadumplayout.h"
#include "novaLib/novaparams.h"

#include "novaPluginProcessor.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <string>

namespace novaJucePlugin
{
	namespace
	{
		constexpr size_t g_nameLength = 16;	// of a program or performance

		// The controllers alive, for what is still scheduled when one goes. Message thread only but for the plugin's own
		// construction and destruction, which a host may do elsewhere
		std::recursive_mutex& getInstancesMutex()
		{
			static std::recursive_mutex m;
			return m;
		}
		std::map<Controller*, uint64_t>& getInstances()
		{
			static std::map<Controller*, uint64_t> instances;
			return instances;
		}
	}

	Controller::Controller(NovaAudioProcessor& _p) : pluginLib::Controller(_p, "parameterDescriptions_nova.json")
	{
		{
			static uint64_t nextId = 0;
			const std::lock_guard lock(getInstancesMutex());
			getInstances()[this] = ++nextId;
		}

		buildMidiMap();

	    registerParams(_p, [](const uint8_t _part, const bool _isNonPartExclusive)
	    {
			if(_isNonPartExclusive)
				return juce::String();
			char temp[2] = {static_cast<char>('A' + _part),0};
		    return juce::String(temp);
	    });

		// Keep the "Drum Mode" overlay in sync with the selected part: in performance mode a Drum Map lives on
		// one part, so the overlay must follow the part the panel is showing.
		m_currentPartListener.set(onCurrentPartChanged, [this](const uint8_t&) { refreshDrumMode(); });

		// The device's front panel frames, decoded by the base controller on the message thread
		m_onLcdText.set(getFrontPanel().evLcdText, [this](uint32_t, uint32_t, const std::vector<uint8_t>& _cells)
		{
			if(_cells.size() != nova::Sysex::LcdCharCount)
				return;
			std::array<char, nova::Sysex::LcdCharCount> lcd;
			std::copy(_cells.begin(), _cells.end(), lcd.begin());
			onLcdChanged(lcd);
		});

		// All LEDs under the rack's key codes, kept as groups of eight like the panel scans them
		m_onLedMask.set(getFrontPanel().evLedMask, [this](const std::vector<bool>& _leds)
		{
			for(uint8_t group = 0; group < m_panelLeds.size(); ++group)
			{
				uint8_t bits = 0;
				for(uint8_t i = 0; i < 8; ++i)
				{
					const size_t led = group * 8u + i;
					if(led < _leds.size() && _leds[led])
						bits |= static_cast<uint8_t>(1 << i);
				}
				if(bits == m_panelLeds[group])
					continue;
				m_panelLeds[group] = bits;
				evPanelLedsChanged.retain(group);
			}
			onModeLeds();
		});
	}

	Controller::~Controller()
	{
		const std::lock_guard lock(getInstancesMutex());
		getInstances().erase(this);
	}

	bool Controller::isDerivedParameter(pluginLib::Parameter& _derived, pluginLib::Parameter& _base) const
	{
		// See the header for the rationale: the program parameter list folds onto page 2 and
		// collides there with the per-part parameters, so the default (return true) would link
		// unrelated parameters and corrupt volumes. Only genuinely-identical parameters (same
		// name) are derived; this device intentionally duplicates none, so nothing links.
		return _derived.getDescription().name == _base.getDescription().name;
	}

	void Controller::buildMidiMap()
	{
		auto addParam = [&](const uint32_t _descIndex, const nova::Param& _param)
		{
			if(_param.cc != nova::MidiController::None)
				m_ccToParams[static_cast<uint8_t>(_param.cc)].push_back(_descIndex);

			if(_param.nrpn != nova::NRPN::None)
			{
				ParamMapping mapping;
				mapping.descIndex = _descIndex;
				mapping.absMin = _param.minValue;
				mapping.absMax = _param.maxValue;
				mapping.packed = _param.isPackedNRPN();

				m_nrpnToParams[static_cast<uint16_t>(_param.nrpn)].push_back(mapping);
			}
		};

		// Index 0 is Version, single params start at 1
		const uint32_t singleBase = 1;
		for(uint32_t i = 0; i < nova::getSingleParamCount(); ++i)
			addParam(singleBase + i, nova::getSingleParam(i));

		const uint32_t multiBase = singleBase + nova::getSingleParamCount();
		for(uint32_t i = 0; i < nova::getMultiParamCount(); ++i)
			addParam(multiBase + i, nova::getMultiParam(i));

		const uint32_t globalBase = multiBase + nova::getMultiParamCount();
		for(uint32_t i = 0; i < nova::getGlobalParamCount(); ++i)
			addParam(globalBase + i, nova::getGlobalParam(i));
	}

	// ===== Sysex request helpers =====

	void Controller::sendSysexRequest(nova::SysexMessageType _type)
	{
		const auto data = nova::Sysex::buildRequest(_type);
		synthLib::SMidiEvent ev;
		ev.source = synthLib::MidiEventSource::Editor;
		ev.sysex.assign(data.begin(), data.end());
		sendMidiEvent(ev);
	}

	void Controller::onStateLoaded()
	{
		requestGlobalDump();
	}

	void Controller::sendProgramToDevice(const pluginLib::SysEx& _sysex, const uint8_t _part)
	{
		if(_sysex.size() < nova::Sysex::ProgramDataStart)
			return;

		// The sysex data may contain two concatenated dumps (main + extended).
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, _sysex);

		// In performance mode address the target part explicitly (PerfPart1-8 == part 0-7); program mode has
		// a single active program, addressed by AutoDetect (which loads into the device's own focused part).
		const bool toPart = m_isPerformanceMode && _part < nova::Sysex::PerfPartCount;

		for(auto& msg : messages)
		{
			if(msg.size() >= nova::Sysex::ProgramDataStart)
			{
				// A part program is a two-packet transfer: the 0x00 main AND the 0x1E extended dump, both
				// addressed to the part buffer (this is exactly how the device dumps a part on a performance
				// request). Sending the main alone makes the device wait for - and report - the missing ext
				// packet, so BOTH messages keep the part buffer here.
				msg[nova::SysexIndex::Channel] = 0x00;  // global MIDI channel
				msg[nova::SysexIndex::Buffer] = toPart
					? _part
					: static_cast<uint8_t>(nova::SysexBuffer::AutoDetect);
			}

			synthLib::SMidiEvent ev;
			ev.source = synthLib::MidiEventSource::Editor;
			ev.sysex = std::move(msg);
			// Mirror what we send, exactly as the device caches it on its own side (Device::sendMidi ->
			// State::receive). Buffer is either the part (performance mode) or AutoDetect == buffer 9, both
			// of which State caches. Without this the mirror keeps the program the part had BEFORE the load.
			m_state.receive(ev);
			sendMidiEvent(ev);
		}
	}

	void Controller::sendDrumMapSelect(const uint8_t _channel, const uint8_t _mapIndex, const uint8_t _program) const
	{
		// A drum map is selected, not dumped: the Bank Select LSB (CC32) picks the map and the Program Change
		// that must follow immediately picks the slot; the device then plays all 50 sounds mapped across
		// C1-B4 on _channel. Both go out untranslated (manual p.166); MSB/CC0 is unused.
		const auto lsb = static_cast<uint8_t>(static_cast<uint8_t>(nova::BankSelectLsb::DrumMapA) + _mapIndex);
		sendCC(_channel, synthLib::MC_BANKSELECTLSB, lsb);
		sendSkipTranslation(static_cast<uint8_t>(synthLib::M_PROGRAMCHANGE | _channel), _program, 0);
	}

	void Controller::selectDrumMap(const uint8_t _mapIndex, const uint8_t _program)
	{
		// Program mode: the whole device enters the drum map, selected on the global channel.
		sendDrumMapSelect(getGlobalMidiChannel(), _mapIndex, _program);
		setDrumMode(true);   // optimistic; the LCD "Drum" line confirms/corrects it
	}

	void Controller::selectDrumMapForPart(const uint8_t _mapIndex, const uint8_t _program, const uint8_t _part)
	{
		// Performance mode: the performance names the map for this part. A bank select + program change cannot do it
		// for every part: part 1 runs on channel 1, the global channel, where a program change selects a performance.
		setPartProgram(_part, static_cast<uint8_t>(static_cast<uint8_t>(nova::BankSelectLsb::DrumMapA) + _mapIndex), _program);
	}

	void Controller::setPartProgram(const uint8_t _part, const uint8_t _bank, const uint8_t _program)
	{
		// The performance names what each part plays by bank and number: program banks A-H as 5-12, drum maps a-h as
		// 18-25. Sent with a new name for one part, the firmware loads that part and leaves the others as they are,
		// programs loaded into them and edits included. A part that gets a drum map keeps the program in its buffer,
		// which is why the patch manager sends the drum sound first: that is the sound the panel shows for the map.
		if(!m_state.hasPerformance())
			return;
		m_state.modifyAndGetDump(nova::DumpTarget::PerfMain, _part, nova::PerfPartOffset::ProgramBank, 0xff, 0, _bank);
		m_state.modifyAndGetDump(nova::DumpTarget::PerfMain, _part, nova::PerfPartOffset::ProgramNumber, 0xff, 0, _program);
		sendPerformance(getPerformanceEditBuffer());
	}

	bool Controller::isPartDrumMap(const uint8_t _part) const
	{
		const auto& perf = m_state.getPerfMain();
		const size_t idx = nova::Sysex::PerfDataStart + nova::Sysex::PerfHdrSize +
			static_cast<size_t>(_part) * nova::Sysex::PerfPartSize + nova::PerfPartOffset::ProgramBank;
		const auto drumMapA = static_cast<uint8_t>(nova::BankSelectLsb::DrumMapA);
		return idx < perf.size() && perf[idx] >= drumMapA && perf[idx] < drumMapA + 8;
	}

	void Controller::exitDrumMode(const uint8_t _part)
	{
		// Performance mode: a program sent to a part that plays a drum map changes the name the panel shows, but the
		// part goes on playing the map. Name a program for the part in the performance first, program bank A slot 0
		// like below; the firmware loads it, and the caller's program replaces it.
		if(m_isPerformanceMode)
		{
			if(isPartDrumMap(_part))
				setPartProgram(_part, static_cast<uint8_t>(nova::BankSelectLsb::ProgBankA), 0);
			return;
		}

		if(!m_isDrumMode)
			return;

		setDrumMode(false);

		// Select normal Program bank A on the device (same untranslated global-channel Bank Select LSB +
		// Program Change path selectDrumMap uses) to leave the drum bank. The program this loads is
		// immediately overwritten by the dump the caller sends next; the point is only to switch the device
		// out of drum mode so that program is heard.
		const auto channel = getGlobalMidiChannel();
		sendCC(channel, synthLib::MC_BANKSELECTLSB, static_cast<uint8_t>(nova::BankSelectLsb::ProgBankA));
		sendSkipTranslation(static_cast<uint8_t>(synthLib::M_PROGRAMCHANGE | channel), 0, 0);
	}

	bool Controller::isDrumMode() const
	{
		// Performance mode: the overlay follows the currently selected part (each part can be a normal program
		// or its own drum map). Program mode: the whole device is either a drum map or not.
		if(m_isPerformanceMode)
			return isPartDrumMap(getCurrentPart());
		return m_isDrumMode;
	}

	void Controller::refreshDrumMode()
	{
		const bool visible = isDrumMode();
		if(visible == m_drumModeVisible)
			return;
		m_drumModeVisible = visible;
		evDrumModeChanged(visible);
	}

	void Controller::setDrumMode(const bool _drum)
	{
		if(m_isDrumMode == _drum)
			return;
		m_isDrumMode = _drum;
		refreshDrumMode();
	}

	pluginLib::SysEx Controller::createProgramDump(const uint8_t _part) const
	{
		// nova::State uses a plain std::vector; SysEx is a pmr vector, so copy across allocators.
		const auto buf = m_state.createProgramDump(_part);
		return pluginLib::SysEx(buf.begin(), buf.end());
	}

	pluginLib::SysEx Controller::getPerformanceEditBuffer() const
	{
		const auto buf = m_state.createPerformanceDump();
		return pluginLib::SysEx(buf.begin(), buf.end());
	}

	std::string Controller::getProgramName(const uint8_t _part) const
	{
		// The program's name lives in the 0x00 main dump (the first sysex of createProgramDump) at its data
		// start. In program mode this resolves to the single current program (buffer 9), in performance mode
		// to the part's own program - matching what gets renamed.
		const auto dump = createProgramDump(_part);
		return nova::readName(dump.data(), dump.size(), nova::Sysex::ProgramDataStart);
	}

	std::string Controller::getPerformanceName() const
	{
		const auto& perf = m_state.getPerfMain();
		return nova::readName(perf.data(), perf.size(), nova::Sysex::PerfDataStart);
	}

	bool Controller::setProgramName(const uint8_t _part, const std::string& _name)
	{
		// Rename the live program: write the name into the part's program dump and resend it. The device
		// stores it; requestCurrentProgramDump re-fetches it, which re-parses the dump and fires
		// onProgramNameChanged so the UI reflects the new name. Persisted only when saved to a bank.
		auto dump = createProgramDump(_part);
		if(dump.size() < nova::Sysex::ProgramDataStart + g_nameLength)
			return false;
		nova::writeName(dump.data(), dump.size(), nova::Sysex::ProgramDataStart, _name);
		sendProgramToDevice(dump, _part);
		requestCurrentProgramDump();
		return true;
	}

	bool Controller::setPerformanceName(const std::string& _name)
	{
		// Rename the live performance: write the name into the 0x05 main of the performance bundle and resend
		// it. The device updates its LCD (the new name flows back via evLcdChanged); persisted on save.
		auto perf = getPerformanceEditBuffer();
		if(perf.size() < nova::Sysex::PerfDataStart + g_nameLength)
			return false;
		nova::writeName(perf.data(), perf.size(), nova::Sysex::PerfDataStart, _name);
		sendPerformance(perf);
		requestCurrentProgramDump();
		return true;
	}

	void Controller::sendPerformance(const pluginLib::SysEx& _sysex)
	{
		// A performance replaces the program of every part, so let the device's parts back into the editor: without
		// this, parseProgramDump keeps whatever program was loaded into a part and the panel would go on
		// showing the previous performance's parts.
		m_receivedEditBuffer.fill(false);

		// A performance is up to three concatenated dumps (main 0x05, arp 0x1B, extended 0x20). Forward each
		// as-is: the device loads the 0x05 main via writePerformanceToHardware and caches the rest.
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, _sysex);

		for(auto& msg : messages)
		{
			synthLib::SMidiEvent ev;
			ev.source = synthLib::MidiEventSource::Editor;
			ev.sysex = std::move(msg);
			// Mirror what we send, exactly as the device caches it on its own side (Device::sendMidi ->
			// State::receive). Without this the mirror still holds the PREVIOUS performance: its per-part
			// Part-FX flags would decide where FX edits are written, and anything rebuilt from it - a
			// patch-manager save, a dump-based edit - would push that stale performance back to the device.
			m_state.receive(ev);
			sendMidiEvent(ev);
		}

		// The performance names the drum maps its parts play
		refreshDrumMode();
	}

	void Controller::callAfterDelay(const int _milliseconds, std::function<void(Controller&)> _func)
	{
		// The address of a deleted controller may be used again, the number tells them apart
		uint64_t id;
		{
			const std::lock_guard lock(getInstancesMutex());
			id = getInstances()[this];
		}

		auto func = [this, id, call = std::move(_func)]
		{
			// Held during the call, so that the controller cannot be deleted on another thread meanwhile
			const std::lock_guard lock(getInstancesMutex());
			const auto it = getInstances().find(this);
			if(it != getInstances().end() && it->second == id)
				call(*this);
		};

		// pluginLib::Controller inherits privately from juce::Timer, which hides the static function here
		::juce::Timer::callAfterDelay(_milliseconds, std::move(func));
	}

	void Controller::setPlayMode(const bool _performance)
	{
		if(m_isPerformanceMode == _performance)
			return;

		// Optimistically reflect the new mode so part-addressed sends (sendProgramToDevice) route to parts
		// right away, and fire evModeChanged now so the Prog/Perf LEDs update: the mode detection (onModeLeds) only
		// fires it on a change, and since we set the flag here it would otherwise see no change and leave the
		// LEDs stale after a performance load. The device holds the key until its LEDs show the mode (BUG-10496).
		//
		// m_state must be updated in lockstep: it selects the dump an edit is written into (the part's program
		// vs buffer 9, the performance, and which effects block feeds a part). Setting m_isPerformanceMode here
		// makes the detection's "mode changed" guard false, so it would never forward the mode - leaving
		// m_state stuck in program mode for the whole session after a Patch Manager performance load.
		m_isPerformanceMode = _performance;
		m_state.setPerformanceMode(_performance);
		evModeChanged.retain(m_isPerformanceMode);
		refreshDrumMode();   // overlay source flips: whole device (program) vs current part (performance)

		pressFrontPanelButton(static_cast<uint8_t>(_performance ? nova::KeyCode::KeyPerformance : nova::KeyCode::KeyProgram));
	}

	void Controller::pressFrontPanelButton(const uint8_t _keyCode)
	{
		sendFrontPanelButton(_keyCode, true);
		// Hold the press ~120ms (mirrors the editor) so the firmware's slow front-panel scan registers it.
		callAfterDelay(120, [_keyCode](Controller& _c) { _c.sendFrontPanelButton(_keyCode, false); });
	}

	bool Controller::isPanelLedOn(const uint8_t _led) const
	{
		const auto group = static_cast<size_t>(_led >> 3);
		return group < m_panelLeds.size() && (m_panelLeds[group] & (1 << (_led & 7)));
	}

	void Controller::toggleOscSolo(const uint8_t _sourceKey)
	{
		const auto solo = static_cast<uint8_t>(nova::KeyCode::KeySolo);
		const bool soloOn = isPanelLedOn(solo);

		// That source is the soloed one: end the solo
		if(soloOn && isPanelLedOn(_sourceKey))
		{
			pressFrontPanelButton(solo);
			return;
		}

		// Select the source - a running solo follows the selection - and start the solo if it is off, once the
		// firmware has seen the first key
		pressFrontPanelButton(_sourceKey);
		if(!soloOn)
			callAfterDelay(300, [solo](Controller& _c) { _c.pressFrontPanelButton(solo); });
	}

	void Controller::requestGlobalDump()
	{
		sendSysexRequest(nova::SysexMessageType::GlobalParametersRequest);
	}

	void Controller::requestCurrentProgramDump()
	{
		sendSysexRequest(m_isPerformanceMode
			? nova::SysexMessageType::SinglePerformanceRequest
			: nova::SysexMessageType::SingleProgramRequest);
	}

	void Controller::sendFrontPanelButton(const uint8_t _keyCode, const bool _pressed)
	{
		std::vector<synthLib::SMidiEvent> frames;
		synthLib::fp::sendButton(frames, _keyCode, _pressed);
		sendFrontPanel(std::move(frames));
	}

	// ===== Sysex parsing =====

	bool Controller::isNovaSysex(const pluginLib::SysEx& _msg, size_t _minSize) const
	{
		if(_msg.size() < _minSize)
			return false;
		return nova::Sysex::isNovationHeader(_msg.data(), _msg.size()) &&
			nova::Sysex::isValidModel(_msg[nova::SysexIndex::Model]);
	}

	bool Controller::parseSysexMessage(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source)
	{
		// Mirror received dumps into the controller-side State (the same class the device uses as a
		// cache). Harmless for non-dump sysex - State ignores anything that isn't a Nova dump.
		{
			synthLib::SMidiEvent e(_source);
			e.sysex.assign(_msg.begin(), _msg.end());
			m_state.receive(e);
		}

		if(!parseGlobalDump(_msg, _source) && !parseProgramDump(_msg, _source) &&
			!parsePerformanceDump(_msg, _source) && !parsePerformanceExtDump(_msg, _source))
			return false;

		// the values of a dump reach the host with this only (BUG-10663)
		onPresetParametersChanged();
		return true;
	}

	void Controller::onLcdChanged(const std::array<char, 44>& _lcd)
	{
		evLcdChanged.retain(_lcd);

		// LCD line 2 (chars 22-43) of the main screen: "Perf", "Prog" or "Drum", bank and number
		const std::string line2(_lcd.data() + 22, 22);

		// What the main screen names, for Prev / Next to start from when the patch manager has nothing selected
		char bank;
		int number;
		if(nova::findDisplayedPatch(line2, "Prog ", bank, number))
			m_displayedPatch = DisplayedPatch{nova::Rom::PresetBankType::Program, bank, static_cast<uint8_t>(number)};
		else if(nova::findDisplayedPatch(line2, "Perf ", bank, number))
			m_displayedPatch = DisplayedPatch{nova::Rom::PresetBankType::Performance, bank, static_cast<uint8_t>(number)};
		else if(nova::findDisplayedPatch(line2, "Drum ", bank, number) && bank >= 'a' && bank <= 'h')
			m_displayedPatch = DisplayedPatch{nova::Rom::PresetBankType::DrumMap, static_cast<char>(bank - 'a' + 'A'), static_cast<uint8_t>(number)};
		const bool perfMode = line2.find("Perf") != std::string::npos;
		const bool progMode = line2.find("Prog") != std::string::npos;
		const bool drumMode = line2.find("Drum") != std::string::npos;
		// Only trust these indicators when the LCD actually shows a mode line, not a transient status
		// message (e.g. "System exclusive transmitting." during a dump) - otherwise m_isDrumMode and the
		// drum-mode overlay would flicker off while a dump is being transmitted.
		if(drumMode || perfMode || progMode)
			setDrumMode(drumMode);
	}

	void Controller::onModeLeds()
	{
		// The mode comes from the LEDs, not from the LCD: where its main screen shows "Prog A000" or "Perf A000", it
		// names a drum map instead ("Drum a034") in program mode, and in a performance whose current part plays one.
		// A program-mode drum map left the editor in performance mode after Prog: it sent every program to part 1,
		// unheard, and showed Perf (BUG-10579). One of the two is lit, both are dark or lit while it changes.
		const bool perfMode = isPanelLedOn(static_cast<uint8_t>(nova::KeyCode::KeyPerformance));
		if(perfMode == isPanelLedOn(static_cast<uint8_t>(nova::KeyCode::KeyProgram)))
			return;

		// Only a change of the LEDs counts: setPlayMode() sets the mode it switches to ahead of them
		const int8_t ledMode = perfMode ? 1 : 0;
		if(ledMode == m_ledMode)
			return;
		m_ledMode = ledMode;

		if(m_isPerformanceMode == perfMode)
			return;

		m_isPerformanceMode = perfMode;
		m_state.setPerformanceMode(perfMode);
		evModeChanged.retain(m_isPerformanceMode);
		refreshDrumMode();   // whole-device (program) vs current-part (performance) overlay source

		// The device changed mode (detected here from the LEDs). Now that m_isPerformanceMode
		// is correct, re-fetch the dumps for the new mode: requestGlobalDump() -> parseGlobalDump()
		// requests the Single Program (Program mode) or Single Performance (Performance mode).
		// This is the ONLY place a mode change triggers a re-fetch. The Prog/Perf UI button no
		// longer requests anything: its old fixed-delay request raced this detection
		// (the cached global request is answered synchronously, so parseGlobalDump() could run
		// before the mode was known and fetch the wrong dump, leaving per-part data stale/zero).
		requestGlobalDump();
	}

	bool Controller::parseGlobalDump(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source)
	{
		if(!isNovaSysex(_msg, 10))
			return false;

		const auto msgType = _msg[nova::SysexIndex::MessageType];
		const bool isMain = msgType == static_cast<uint8_t>(nova::SysexMessageType::GlobalDump);
		const bool isExt  = msgType == static_cast<uint8_t>(nova::SysexMessageType::GlobalDumpExtended);
		if(!isMain && !isExt)
			return false;

		// Recall a global-page parameter from the dump byte at (GlobalDataStart + dataOffset). Decoding
		// mirrors the program/performance path: packed-NRPN globals (e.g. MIDIClock) store the absolute
		// packed value, so subtract the param's min; direct globals store the 0-127 value as-is.
		auto applyGlobal = [&](const char* _name, const size_t _dataOffset, const uint8_t _mask = 0xff, const uint8_t _shift = 0, const bool _invert = false)
		{
			const size_t idx = nova::Sysex::GlobalDataStart + _dataOffset;
			if(idx >= _msg.size())
				return;
			const auto descIndex = getParameterIndexByName(_name);
			auto* p = getParameter(descIndex, 0);
			if(!p)
				return;
			// Extract the field bits, then decode. Full-byte fields that store the absolute packed value
			// (e.g. MIDIClock, PedalSw3) need the param min subtracted; bit-fields already hold the 0-based
			// value (their extracted value is < min, so the subtraction is skipped). Inverted bit-fields
			// (GlobalVelocitySensing) store the complement. Pass the *sequential* description index to
			// findNovaParam — Description::index is the page-local index.
			int v = (_msg[idx] >> _shift) & _mask;
			if(_invert)
				v = ~v & _mask;
			const auto* novaParam = findNovaParam(descIndex);
			if(novaParam && novaParam->isPackedNRPN() && v >= novaParam->minValue)
				v -= novaParam->minValue;
			p->setValueFromSynth(v, pluginLib::Parameter::Origin::PresetChange);
		};

		if(isExt)
		{
			// Extended global dump (0x15).
			applyGlobal("BreathMode",               nova::GlobalExtDumpOffset::BreathMode, 0x03, 4); // ext[2] bits4-5
			applyGlobal("PedalSw3",                 nova::GlobalExtDumpOffset::PedalSw3);             // ext[12] absolute packed (base 12)
			applyGlobal("KnobMode",                 nova::GlobalExtDumpOffset::KnobMode, 0x01, 4);   // ext[14] bit4
			applyGlobal("GlobalVelocitySensing",    nova::GlobalExtDumpOffset::VelocitySensing, 0x01, 3, true); // ext[14] bit3 inverted
			applyGlobal("FinderDemos",              nova::GlobalExtDumpOffset::TxFlags, 0x01, 0);    // ext[16] bit0
			applyGlobal("GlobalProgramChangeTx",    nova::GlobalExtDumpOffset::TxFlags, 0x01, 1);    // ext[16] bit1
			applyGlobal("GlobalControllersTx",      nova::GlobalExtDumpOffset::TxFlags, 0x01, 2);    // ext[16] bit2
			applyGlobal("SysexTransmissionDelay",   nova::GlobalExtDumpOffset::SysexTxDelay);        // ext[19]
			applyGlobal("TemporaryDisplayDuration", nova::GlobalExtDumpOffset::TempDisplayDuration); // ext[20]
			return true;
		}

		// Main global dump (0x0F): recall every mapped global-page parameter. main[178..180] are
		// checksum / side-effect bytes (they change with many unrelated params) and are NOT mapped.
		applyGlobal("GlobalMasterTune",            nova::GlobalDumpOffset::MasterTune);            // 2
		applyGlobal("BreathPedalCC02RemapOption",  nova::GlobalDumpOffset::BreathPedalRemap);      // 3
		applyGlobal("ArpRealtimeTransposeRefNote", nova::GlobalDumpOffset::ArpTransposeRefNote);   // 5
		applyGlobal("MIDIClock",                   nova::GlobalDumpOffset::MidiClock);             // 6 (packed)
		applyGlobal("MasterVolumeLevel",           nova::GlobalDumpOffset::MasterVolume);          // 7
		applyGlobal("UserPatternNumberEditSelect", nova::GlobalDumpOffset::UserPatternEditSelect); // 8
		applyGlobal("FavouritesMapEditLocation",   nova::GlobalDumpOffset::FavouritesEditLoc);     // 9
		applyGlobal("FavouritesMapProgramNumber",  nova::GlobalDumpOffset::FavouritesProgramNum);  // 17

		// The firmware treats master volume (CC97) as a LIVE controller it does NOT apply from the stored
		// global at power-up, so the device boots MUTED until the knob is first touched. This main global dump
		// arrives right after boot (and after a Prog/Perf toggle); echo its stored master-volume value back as
		// CC97 once so the device's live output level matches the global (and the displayed Master knob) -
		// otherwise the device is silent until the user moves the Master knob.
		{
			const size_t masterVolIdx = nova::Sysex::GlobalDataStart + nova::GlobalDumpOffset::MasterVolume;
			if(masterVolIdx < _msg.size())
			{
				synthLib::SMidiEvent ev;
				ev.source = synthLib::MidiEventSource::Editor;
				ev.a = synthLib::M_CONTROLCHANGE;
				ev.b = static_cast<uint8_t>(nova::MidiController::MasterVolumeLevel);
				ev.c = _msg[masterVolIdx];
				sendMidiEvent(ev);
			}
		}

		// Reset edit buffer tracking so new dumps are accepted
		m_receivedEditBuffer.fill(false);

		// Request the current program (Program mode) or performance (Performance mode), based on
		// the mode detected from the LCD text. This path runs both on startup and after a
		// Prog/Perf toggle — the editor re-requests a global dump ~300ms after the mode key — so
		// the correct dump is fetched in both cases.
		sendSysexRequest(m_isPerformanceMode
			? nova::SysexMessageType::SinglePerformanceRequest
			: nova::SysexMessageType::SingleProgramRequest);

		return true;
	}

	bool Controller::parsePerformanceDump(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source)
	{
		if(!isNovaSysex(_msg, nova::Sysex::PerfDataStart + nova::Sysex::PerfHdrSize + nova::Sysex::PerfPartSize))
			return false;

		if(_msg[nova::SysexIndex::MessageType] != static_cast<uint8_t>(nova::SysexMessageType::PerformanceDump))
			return false;

		const auto origin = pluginLib::Parameter::Origin::PresetChange;

		auto setMulti = [&](const char* _name, uint8_t _part, uint8_t _value)
		{
			auto* p = getParameter(_name, _part);
			if(p)
				p->setValueFromSynth(static_cast<int>(_value), origin);
		};

		// Performance header part-mute bitmask (offset 19): bit N = part N muted. Recalled per part as
		// PartMute. (Editing uses the PackedNRPN113 part+state mute selector — a follow-up.)
		constexpr size_t partMutesOffset = nova::Sysex::PerfDataStart + 19;
		const uint8_t partMutes = partMutesOffset < _msg.size() ? _msg[partMutesOffset] : 0;

		for(uint8_t part = 0; part < nova::Sysex::PerfPartCount; ++part)
		{
			const auto partBase = nova::Sysex::PerfDataStart + nova::Sysex::PerfHdrSize + part * nova::Sysex::PerfPartSize;
			if(partBase + nova::PerfPartOffset::Level >= _msg.size())
				break;

			// Per-part base fields.
			setMulti("PartMidiChannel", part, _msg[partBase + nova::PerfPartOffset::Channel]);  // offset 2, direct byte (17 = Global)
			setMulti("PartSemitoneDetune", part, _msg[partBase + nova::PerfPartOffset::Transpose]);  // offset 5, direct byte
			setMulti("PartCentsDetune", part, _msg[partBase + nova::PerfPartOffset::Detune]);
			setMulti("PartRangeLowestNote", part, _msg[partBase + nova::PerfPartOffset::RangeLow]);
			setMulti("PartRangeHighestNote", part, _msg[partBase + nova::PerfPartOffset::RangeHigh]);

			// Velocity curve is packed into the low nibble of its byte.
			setMulti("PartVelocityCurve", part, _msg[partBase + nova::PerfPartOffset::VelocityCurve] & 0x0F);

			// Sustain Rx option stores the absolute packed-NRPN value (base 77 = "Enable",
			// cf. SysexNRPN::PartSustainRxOptionEnable); convert to the 0-based parameter value.
			constexpr int sustainBase = 77;
			const int sustain = static_cast<int>(_msg[partBase + nova::PerfPartOffset::SustainMode]) - sustainBase;
			if(sustain >= 0)
				setMulti("PartSustainRxOption84", part, static_cast<uint8_t>(sustain));

			// Part output assign (offset 3). Stored as the absolute packed-NRPN-1 value
			// (PartOutputs1And2 = 98 ... PartOutputs7And8 = 101, cf. PackedNRPN1), exactly like the
			// sustain field above. Convert to the 0-based parameter value.
			constexpr int outputBase = static_cast<int>(nova::PackedNRPN1::PartOutputs1And2);
			const int output = static_cast<int>(_msg[partBase + nova::PerfPartOffset::Output]) - outputBase;
			if(output >= 0 && output <= static_cast<int>(nova::PackedNRPN1::PartOutputs7And8) - outputBase)
				setMulti("PartOutputs", part, static_cast<uint8_t>(output));

			// Part level (offset 11): the part's mix level, a direct byte driven by CC7 (channel
			// volume) on the part's channel. Distinct from the program's own volume (program byte
			// 236 / ProgramLevelInPerformanceMode, NRPN 0x378).
			setMulti("PartLevel", part, _msg[partBase + nova::PerfPartOffset::Level]);

			// Per-part mute from the header bitmask (bit N = part N muted).
			setMulti("PartMute", part, (partMutes >> part) & 0x01);

			// ProgramNumber/ProgramBank/Channel (offsets 0-2) have no automatable parameter
			// (program assignment / MIDI routing) and are handled outside the parameter model.

			const auto polyFlags = _msg[partBase + nova::PerfPartOffset::PolyFlags];
			if(!m_receivedEditBuffer[part])
				setMulti("PartPolyphony", part, polyFlags & 0x03);
			setMulti("PartProgChangeFilter", part, (polyFlags >> 2) & 0x01);
			setMulti("PartControllerFilter", part, (polyFlags >> 3) & 0x01);

			// Effects routing: poly_flags bit 6 is 0 = Part FX, 1 = Program FX, and the PartEffectsUsed
			// parameter uses the same order.
			setMulti("PartEffectsUsed", part, (polyFlags >> 6) & 0x01);

			// Fill the panel from whichever effects block this part now uses - its own (offsets 12-43, the
			// same 32-byte layout as the program's bytes 254-285) or its program's. This has to run for
			// EVERY part, not just Part-FX ones: the device answers a performance request with the 8 part
			// programs BEFORE this dump, so applyProgramDump already ran against the PREVIOUS performance's
			// flags. A part that was Part FX and is now Program FX had its program's effects skipped there
			// and would otherwise be left showing the old performance's. m_state holds this dump already
			// (parseSysexMessage caches before parsing), so refreshPartFx reads the new flag.
			// The extended half arrives afterwards in the 0x20 dump (parsePerformanceExtDump).
			refreshPartFx(part);
			refreshVoiceMode(part);
			refreshArpEnabled(part);
		}

		// The performance names the drum maps its parts play: a restored one, or one loaded on the synth
		refreshDrumMode();

		// NOTE: the performance header carries the device's own "current part" (offset 18) but we do NOT
		// sync it to the editor. Part selection is UI-owned (the part-select buttons set it locally and
		// are intentionally not pushed to the device, see novaEditor). Overriding it from every parsed
		// perf dump clobbered the user's selection — e.g. the Write button refreshes the mirror via a
		// performance dump, which snapped the active part back to the device's value right before the
		// save menu read it, so only that one part could ever be saved.
		return true;
	}

	void Controller::applyPerformancePartFx(const uint8_t _part, const uint8_t* _fx)
	{
		// The 32-byte per-part effects block has the identical layout to the program effects
		// (program dump bytes 254-285, "singledump" packet). Mirror that mapping and route
		// through applyParsedParams so packed-value handling matches the program-dump path.
		struct FxByte { uint8_t offset; const char* name; uint8_t mask; uint8_t shift; };
		static constexpr FxByte fxBytes[] =
		{
			{ 0, "DistortionLevel",          0xff, 0},
			{ 1, "DistortionModWheelDepth",  0xff, 0},
			{ 2, "EQBass",                   0xff, 0},
			{ 3, "EQTreble",                 0xff, 0},
			{ 4, "CombFilterFrequency",      0xff, 0},
			{ 5, "CombFilterBoost",          0xff, 0},
			{ 6, "EffectsDryLevel",          0xff, 0},
			{ 7, "Pan",                      0xff, 0},
			{ 8, "PanningSpeed",             0xff, 0},
			{ 9, "PanningDepth",             0xff, 0},
			{10, "PanType",                  0xff, 0},
			{11, "ReverbSendLevel",          0xff, 0},
			{12, "ReverbModWheelDepth",      0xff, 0},
			{13, "ReverbDecay",              0xff, 0},
			{14, "ReverbHFDamp",             0xff, 0},
			{15, "ReverbEarlyRefLevel",      0x07, 0},   // byte bits 0-2
			{15, "ReverbType",               0x0f, 3},   // byte bits 3-6 (16 types)
			{16, "ChorusSendLevel",          0xff, 0},
			{17, "ChorusModWheelDepth",      0xff, 0},
			{18, "ChorusSpeed",              0xff, 0},
			{19, "ChorusModDepth",           0xff, 0},
			{20, "ChorusFeedback",           0xff, 0},
			{21, "ChorusType",               0x03, 0},
			{21, "PanEffects",               0x01, 4},
			{22, "DelaySendLevel",           0xff, 0},
			{23, "DelayModWheelDepth",       0xff, 0},
			{24, "DelayTime",                0xff, 0},
			{25, "DelayFeedback",            0xff, 0},
			{26, "DelayHFDamp",              0xff, 0},
			{27, "DelayRatio",               0xff, 0},
			{28, "DelayWidth",               0xff, 0},
			{29, "DelaySync",                0xff, 0},
			{30, "EffectsConfig",            0x1f, 0},
			{31, "EffectsConfigMorphAmount", 0xff, 0},
		};

		const auto& descs = getParameterDescriptions();
		pluginLib::MidiPacket::ParamValues values;

		for(const auto& fb : fxBytes)
		{
			uint32_t index;
			if(!descs.getIndexByName(index, fb.name))
				continue;
			const pluginLib::MidiPacket::ParamIndex key{pluginLib::MidiPacket::AnyPart, index};
			values[key] = static_cast<pluginLib::ParamValue>((_fx[fb.offset] >> fb.shift) & fb.mask);
		}

		applyParsedParams(_part, values);
	}

	void Controller::applyPerformancePartFxExtended(const uint8_t _part, const uint8_t* _fx)
	{
		// Extended per-part effects block (40 bytes) from the 0x20 dump — the "second release"
		// FX parameters. Same per-part value handling as the basic block via applyParsedParams.
		// Every byte here mirrors a program-extended FX byte (ProgramFxBlock::Ext*, offset k <-> program
		// 56+k), so each one must be mapped: writes to those program offsets are redirected here for a
		// Part-FX part (State::resolveFxTarget) and the program dump is no longer read back for them, so an
		// unmapped byte would leave its parameter with no read path at all.
		// Not mapped: offsets 16-39 (spare + per-part switch / arp-override settings — TODO).
		struct FxByte { uint8_t offset; const char* name; uint8_t mask; uint8_t shift; };
		static constexpr FxByte fxBytes[] =
		{
			{ 0, "EffectsBypass",              0x01, 0},
			{ 0, "ChorusWheelMode",            0x01, 1},
			{ 1, "ExtraChorusTypes",           0xff, 0},	// program ext 57; distinct from the basic block's ChorusType (byte 21)
			{ 2, "DistortionOutputLevel",      0xff, 0},
			{ 3, "DistortionGainCompensation", 0xff, 0},
			{ 4, "DistortionCurve",            0xff, 0},
			{ 5, "CombFilterBoostWh",          0xff, 0},
			{ 6, "CombFilterFrequencyWh",      0xff, 0},
			{ 7, "CombFilterSpread",           0xff, 0},
			{ 8, "CombFilterSpeed",            0xff, 0},
			{ 9, "CombFilterDepth",            0xff, 0},
			{10, "ChorusDelay",                0xff, 0},
			{11, "ChorusLFOWave",              0xff, 0},
			{12, "ChorusStereoWidth",          0xff, 0},
			{13, "ChorusSpeed2",               0xff, 0},
			{14, "ChorusInertia",              0xff, 0},
			{15, "FxDigitalRouting",           0xff, 0},
		};

		const auto& descs = getParameterDescriptions();
		pluginLib::MidiPacket::ParamValues values;

		for(const auto& fb : fxBytes)
		{
			uint32_t index;
			if(!descs.getIndexByName(index, fb.name))
				continue;
			const pluginLib::MidiPacket::ParamIndex key{pluginLib::MidiPacket::AnyPart, index};
			values[key] = static_cast<pluginLib::ParamValue>((_fx[fb.offset] >> fb.shift) & fb.mask);
		}

		applyParsedParams(_part, values);
	}

	int Controller::getPartPolyFlags(const uint8_t _part) const
	{
		const auto& perf = m_state.getPerfMain();
		const size_t idx = nova::Sysex::PerfDataStart + nova::Sysex::PerfHdrSize +
			static_cast<size_t>(_part) * nova::Sysex::PerfPartSize + nova::PerfPartOffset::PolyFlags;
		return idx < perf.size() ? perf[idx] : -1;
	}

	int Controller::getPartPolyphony(const uint8_t _part) const
	{
		const auto flags = getPartPolyFlags(_part);
		return flags < 0 ? -1 : flags & 0x03;
	}

	void Controller::refreshArpEnabled(const uint8_t _part)
	{
		if(!m_isPerformanceMode || _part >= nova::Sysex::PerfPartCount)
			return;

		const auto flags = getPartPolyFlags(_part);
		if(flags < 0)
			return;

		// poly_flags bit 4 is the part's Arp On; the parameter's 0 is On.
		if(auto* p = getParameter("ArpEnabled", _part))
			p->setValueFromSynth((flags & 0x10) ? 0 : 1, pluginLib::Parameter::Origin::PresetChange);
	}

	void Controller::refreshVoiceMode(const uint8_t _part)
	{
		if(!m_isPerformanceMode || _part >= nova::Sysex::PerfPartCount)
			return;

		const auto partPolyphony = getPartPolyphony(_part);
		if(partPolyphony < 0)
			return;

		auto polyphony = static_cast<uint8_t>(partPolyphony);

		if(polyphony == static_cast<uint8_t>(nova::PackedNRPN113::PartPolyphonyProg))
		{
			// Prog: the part mirrors its program's own Mono/Poly, program byte 238 bits 0-1.
			const auto& prog = m_state.getActiveProgramMain(_part);
			constexpr size_t voiceModeIdx = nova::Sysex::ProgramDataStart + 238;
			if(voiceModeIdx >= prog.size())
				return;
			polyphony = static_cast<uint8_t>(prog[voiceModeIdx] & 0x03);
		}

		if(auto* p = getParameter("Polyphony", _part))
			p->setValueFromSynth(polyphony, pluginLib::Parameter::Origin::PresetChange);
	}

	void Controller::refreshPartFx(const uint8_t _part)
	{
		if(!m_state.usesPartFx(_part))
		{
			// The part's program supplies the effects (and in program mode, the program always does). Apply
			// its effects block and nothing else: the rest of the dump is already on the panel, and some of
			// it is deliberately NOT mirrored in performance mode (byte 236 holds the program's volume while
			// CC7 edits the perf part level; byte 238's Polyphony is program-mode-only) - replaying those
			// would snap live knobs back to whatever the last dump said.
			const auto& main = m_state.getActiveProgramMain(_part);
			const auto& ext  = m_state.getActiveProgramExt(_part);
			if(main.empty())
				return;
			applyProgramDump(_part, pluginLib::SysEx(main.begin(), main.end()), pluginLib::SysEx(ext.begin(), ext.end()), FxFields::Only);
			return;
		}

		// Part FX: the part's own blocks in the cached performance take over.
		const auto& perfMain = m_state.getPerfMain();
		const auto partBase = nova::Sysex::PerfDataStart + nova::Sysex::PerfHdrSize +
			static_cast<size_t>(_part) * nova::Sysex::PerfPartSize;
		if(partBase + nova::Sysex::PerfPartSize <= perfMain.size())
			applyPerformancePartFx(_part, &perfMain[partBase + nova::PerfPartOffset::FxBlock]);

		const auto& perfExt = m_state.getPerfExt();
		const auto extBase = nova::Sysex::PerfDataStart + static_cast<size_t>(_part) * nova::PerfPartExtOffset::PartSize;
		if(extBase + nova::PerfPartExtOffset::PartSize <= perfExt.size())
			applyPerformancePartFxExtended(_part, &perfExt[extBase + nova::PerfPartExtOffset::FxBlock]);
	}

	void Controller::editFxViaDump(const uint8_t _part, const uint16_t _progOffset, const uint8_t _mask, const uint8_t _shift, const uint8_t _value)
	{
		if(!m_state.usesPartFx(_part))
		{
			// The part's program carries the byte - resend just that program dump, which touches only this part.
			editViaDump(nova::DumpTarget::ProgMain, _part, _progOffset, _mask, _shift, _value);
			return;
		}

		// The byte lives in the part's own effects block inside the performance, so the performance has to be
		// resent - and as the WHOLE bundle: a lone modified 0x05 stalls the H8's multi-packet receiver
		// ("Missing data packet" on every second edit). The device then reloads all 8 parts from the
		// performance's stored program assignments, which is why this is a last resort, used only for the few
		// FX values the H8 acts on via neither CC nor NRPN (the DelayRatio endpoints). Everything else edits
		// live and lands in the right block on its own. modifyAndGetDump does the program->part redirect.
		m_state.modifyAndGetDump(nova::DumpTarget::ProgMain, _part, _progOffset, _mask, _shift, _value);

		// Half-cached performance (the 0x05 arrived but not the 0x1B/0x20): nothing coherent to send, and
		// sending an incomplete bundle is exactly what stalls the receiver.
		const auto perf = getPerformanceEditBuffer();
		if(perf.empty())
			return;
		sendPerformance(perf);
	}

	bool Controller::parsePerformanceExtDump(const pluginLib::SysEx& _msg, synthLib::MidiEventSource /*_source*/)
	{
		// Performance extended dump (0x20, 464 data bytes from PerfDataStart):
		//   per-part extended FX   : 8 x 40 bytes, offsets 0-319
		//   external parts         : 8 x 16 bytes, offsets 320-447
		//   perf transpose globals : offsets 448-463 (TODO)
		constexpr size_t partExtSize = nova::PerfPartExtOffset::PartSize;
		constexpr size_t extPartBase = partExtSize * nova::Sysex::PerfPartCount;
		constexpr size_t extPartSize = 16;

		if(!isNovaSysex(_msg, 10))
			return false;
		if(_msg[nova::SysexIndex::MessageType] != static_cast<uint8_t>(nova::SysexMessageType::PerformanceDumpExtended))
			return false;

		// 1) Per-part extended effects — only for parts using Part FX (poly_flags bit 6 of the cached
		//    0x05 dump, which parseSysexMessage has already fed to m_state). Program-FX parts keep
		//    their program's effects.
		for(uint8_t part = 0; part < nova::Sysex::PerfPartCount; ++part)
		{
			if(!m_state.usesPartFx(part))
				continue;
			const auto base = nova::Sysex::PerfDataStart + part * partExtSize;
			if(base + partExtSize > _msg.size())
				break;
			applyPerformancePartFxExtended(part, &_msg[base]);
		}

		// 2) External parts -> ExternalPart<N><Field> global params, direct byte mapping. The
		//    Channel byte is kept raw (bit 6 = used, bits 0-3 = channel — the parameter itself
		//    encodes the "Off"/used state).
		const auto origin = pluginLib::Parameter::Origin::PresetChange;
		struct ExtField { uint8_t offset; const char* suffix; };
		static constexpr ExtField extFields[] =
		{
			{ 0, "Channel"},
			{ 1, "MIDITxOptions"},
			{ 2, "BankMSB"},
			{ 3, "BankLSB"},
			{ 4, "ProgramNumber"},
			{ 5, "RangeLowestNote"},
			{ 6, "RangeHighestNote"},
			{ 7, "VelocityLowestValue"},
			{ 8, "VelocityHighestValue"},
			{ 9, "Volume"},
			{10, "SemitoneTranspose"},
			{11, "WheelAssignment"},
		};
		for(uint8_t ext = 0; ext < 8; ++ext)
		{
			const auto base = nova::Sysex::PerfDataStart + extPartBase + ext * extPartSize;
			if(base + extPartSize > _msg.size())
				break;
			for(const auto& f : extFields)
			{
				const auto name = "ExternalPart" + std::to_string(ext + 1) + f.suffix;
				if(auto* p = getParameter(name, 0))
					p->setValueFromSynth(static_cast<int>(_msg[base + f.offset]), origin);
			}
		}

		return true;
	}

	bool Controller::parseProgramDump(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source)
	{
		if(!isNovaSysex(_msg, 10))
			return false;

		const auto msgType = _msg[nova::SysexIndex::MessageType];

		// Accept main dump (0x00) or any type if we have a pending main (for extended block)
		if(msgType != static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpToBuffer))
		{
			if(m_pendingDump.mainData.empty())
				return false;
		}

		const auto buffer = _msg.size() > 8 ? _msg[nova::SysexIndex::Buffer] : uint8_t(0);
		const uint8_t part = buffer <= 7 ? buffer : 0;

		// Skip performance part dumps if edit buffer already received for this part
		if(buffer <= 7 && m_receivedEditBuffer[part])
		{
			if(_msg.size() == nova::Sysex::ProgramMainSysexSize)
			{
				m_pendingDump.mainData.assign(_msg.begin(), _msg.end());
				m_pendingDump.part = part;
			}
			else if(_msg.size() == nova::Sysex::ProgramExtSysexSize && !m_pendingDump.mainData.empty())
			{
				m_pendingDump.mainData.clear();
				m_pendingDump.part = 0xff;
			}
			return true;
		}

		if(buffer >= 8)
			m_receivedEditBuffer[part] = true;

		if(_msg.size() == nova::Sysex::ProgramMainSysexSize)
		{
			m_pendingDump.mainData.assign(_msg.begin(), _msg.end());
			m_pendingDump.part = part;
			return true;
		}

		if(_msg.size() == nova::Sysex::ProgramExtSysexSize)
		{
			if(m_pendingDump.mainData.size() != nova::Sysex::ProgramMainSysexSize)
			{
				m_pendingDump.mainData.clear();
				m_pendingDump.part = 0xff;
				return false;
			}

			const auto dumpPart = m_pendingDump.part;
			const pluginLib::SysEx mainSysex(m_pendingDump.mainData.begin(), m_pendingDump.mainData.end());
			m_pendingDump.mainData.clear();
			m_pendingDump.part = 0xff;

			// A part set to Part FX ignores the effects stored in its program - that is the entire point of
			// the flag (manual p.122: its effects "will not change when a new Part Program is selected"), so
			// they must not reach the panel; the performance owns them. Program mode always uses the
			// program's block, and usesPartFx() is false there. When this dump is part of a performance
			// response the flag is still the previous performance's, but the 0x05 that follows refreshes
			// every part's effects (parsePerformanceDump), so the wrong choice here does not survive.
			applyProgramDump(dumpPart, mainSysex, _msg,
				m_state.usesPartFx(dumpPart) ? FxFields::Exclude : FxFields::Include);

			// That put the program's own voice mode on the Mono control and its Arp On/Off on the Arp button; in
			// performance mode the part's own settings decide what they show.
			refreshVoiceMode(dumpPart);
			refreshArpEnabled(dumpPart);

			// The part's program (and its name) just changed - let name displays refresh.
			onProgramNameChanged(dumpPart);
			return true;
		}

		return false;
	}

	// ===== Program dump application =====

	void Controller::applyParsedParams(const uint8_t _part, const pluginLib::MidiPacket::ParamValues& _values)
	{
		const auto origin = pluginLib::Parameter::Origin::PresetChange;

		for(const auto& [paramIndex, value] : _values)
		{
			const auto part = paramIndex.first == pluginLib::MidiPacket::AnyPart ? _part : paramIndex.first;
			auto* p = getParameter(paramIndex.second, part);
			if(!p)
				continue;

			auto v = static_cast<int>(value);

			// Packed NRPNs store raw enum values in the dump (e.g. 30-34 for octave)
			// but the param system uses zero-based indices (0-4). Subtract the base.
			// NB: pass the *sequential* description index (paramIndex.second, the index getParameter
			// resolves), NOT Description::index. The JSON loader folds indices >= 128 into the page
			// (parameterdescriptions.cpp: while(index>=128){index-=128;++page;}), so Description::index
			// is only the page-local 0-127 part; findNovaParam keys on the sequential single/multi/global
			// layout. Using the page-local value returned the wrong param for folded (page 1/2) params,
			// silently skipping the min-subtraction for packed params like ArpOctaveRange / PanType.
			const auto* novaParam = findNovaParam(paramIndex.second);
			if(novaParam)
			{
				// Bend range is stored as a biased semitone (byte = paramValue + 52), not the packed
				// selector base - remove the fixed bias instead of minValue. See bendRangeDumpBias.
				if(const auto bias = nova::bendRangeDumpBias(novaParam->getName()); bias && v >= bias)
					v -= bias;
				else if(novaParam->isPackedNRPN() && v >= novaParam->minValue)
					v -= novaParam->minValue;
				// The firmware keeps Latch as 0/1; the parameter holds the CC 65 value that switches it (on = 127).
				else if(novaParam->cc == nova::MidiController::ArpLatch && v)
					v = 127;
			}

			p->setValueFromSynth(v, origin);
		}
	}

	void Controller::applyProgramDump(const uint8_t _part, const pluginLib::SysEx& _mainSysex, const pluginLib::SysEx& _extSysex, const FxFields _fxFields)
	{
		const auto& descs = getParameterDescriptions();

		// Parse the program dumps using novaLib's authoritative dump-layout table
		// (nova::getProgramLayout) — the same table the device uses to keep its cached dumps coherent
		// with edits. This makes source/nova/novaLib/novadumplayout.cpp the single source of truth for
		// the program layout instead of duplicating it in the JSON singledump/singleextdump packets.
		size_t layoutCount = 0;
		const auto* layout = nova::getProgramLayout(layoutCount);

		auto wanted = [_fxFields](const nova::DumpField& _f)
		{
			if(_fxFields == FxFields::Include)
				return true;
			return nova::isFxField(_f.target, _f.offset) == (_fxFields == FxFields::Only);
		};

		auto parseDump = [&](const nova::DumpTarget _target, const pluginLib::SysEx& _sysex)
		{
			pluginLib::MidiPacket::ParamValues values;

			for(size_t i = 0; i < layoutCount; ++i)
			{
				const auto& f = layout[i];
				if(f.target != _target)
					continue;
				if(!wanted(f))
					continue;
				const size_t idx = nova::Sysex::ProgramDataStart + f.offset;
				if(idx >= _sysex.size())
					continue;
				uint32_t index;
				if(!descs.getIndexByName(index, std::string(f.name)))
					continue;
				const pluginLib::MidiPacket::ParamIndex key{pluginLib::MidiPacket::AnyPart, index};
				values[key] = static_cast<pluginLib::ParamValue>((_sysex[idx] >> f.shift) & f.mask);
			}

			// The generic layout parse above leaves the raw field in `values`, decode the ones that are not the UI value
			const auto decode = [&](const char* _name, uint8_t (*_func)(uint8_t))
			{
				uint32_t index = 0;
				if(!descs.getIndexByName(index, _name))
					return;
				const auto it = values.find({pluginLib::MidiPacket::AnyPart, index});
				if(it != values.end())
					it->second = static_cast<pluginLib::ParamValue>(_func(static_cast<uint8_t>(it->second)));
			};

			// byte 238 bits 2-6 use a non-linear firmware encoding
			decode("UnisonVoices", nova::decodeUnisonVoices);
			decode("ArpGateTime", [](const uint8_t _value) { return _value ? _value : nova::ArpGateTimeDefault; });

			applyParsedParams(_part, values);
		};

		parseDump(nova::DumpTarget::ProgMain, _mainSysex);
		parseDump(nova::DumpTarget::ProgExt, _extSysex);

		// prog_level (program data byte 236) is the program's volume AND the part's level in
		// Performance mode - one device value exposed as two params. The singledump packet maps it to
		// PartProgramVolume (Program page); also populate the per-part Performance-page level knob
		// ProgramLevelInPerformanceMode so it recalls too. Not an effects byte, so an FX-only refresh
		// leaves it alone - in performance mode the cached 236 is stale by design (CC7 is routed to the
		// perf part level instead), and re-applying it would snap the volume knob back.
		constexpr size_t progLevelOffset = nova::Sysex::ProgramDataStart + 236;
		if(_fxFields != FxFields::Only && _mainSysex.size() > progLevelOffset)
		{
			if(auto* p = getParameter("ProgramLevelInPerformanceMode", _part))
				p->setValueFromSynth(static_cast<int>(_mainSysex[progLevelOffset]), pluginLib::Parameter::Origin::PresetChange);
		}
	}

	// ===== NRPN/CC message handling =====

	bool Controller::parseControllerMessage(const synthLib::SMidiEvent& _e)
	{
		const auto status = _e.a & 0xf0;

		// Per-part MIDI activity: any incoming channel-voice message (0x80-0xEF: note/CC/PC/bend/aftertouch)
		// lights the activity LED of every part listening on its channel. Resolved here on the controller so it
		// behaves identically whether the DSP runs locally or on the remote bridge - the controller sees the
		// host/physical MIDI either way. Fired on the message thread; the LED driver (novaParts) is DOM-safe.
		if(status >= 0x80 && status < 0xf0)
		{
			for(const auto part : getPartsForMidiChannel(static_cast<uint8_t>(_e.a & 0x0f)))
				onPartMidiActivity(part);
		}

		if(status != synthLib::M_CONTROLCHANGE)
			return false;

		const auto channel = static_cast<uint8_t>(_e.a & 0x0f);
		const auto cc = _e.b;
		const auto value = _e.c;

		// Keep the controller's dump mirror coherent with edits that did NOT originate in the editor (DAW
		// automation, the physical front panel, MIDI in). The device applies the same edit to its own cache
		// in Device::sendMidi; the controller only ever applied its own sends, so an external edit left this
		// mirror stale - and it is what the patch manager serializes on save, and what stores the Part-FX
		// flag that decides which effects block an FX edit is written into. Re-applying an edit the editor
		// already mirrored is harmless: writeField just rewrites the same value.
		m_state.applyControlChange(channel, cc, value);

		if(cc == synthLib::MC_NRPNMSB)
		{
			m_nrpnState[channel].msb = value;
			return true;
		}
		if(cc == synthLib::MC_NRPNLSB)
		{
			m_nrpnState[channel].lsb = value;
			return true;
		}
		if(cc == synthLib::MC_DATAENTRYMSB)
		{
			auto& ns = m_nrpnState[channel];
			if(ns.msb <= 0x7f && ns.lsb <= 0x7f)
			{
				const uint16_t nrpnRaw = (static_cast<uint16_t>(ns.msb) << 8) | ns.lsb;
				const auto handled = applyNrpnValue(channel, nrpnRaw, value, _e.source);

				// A Part-FX flag change from outside the editor swaps which effects block feeds the part, and
				// nothing else tells the panel. m_state has just recorded the new flag (above), so re-read the
				// newly selected block - the same thing the editor's own toggle does in sendParameterChange.
				if(nrpnRaw == static_cast<uint16_t>(nova::NRPN::MultiPurposePackedNRPN84) &&
				   (value == static_cast<uint8_t>(nova::PackedNRPN84::PartEffectsUsedProgram) ||
				    value == static_cast<uint8_t>(nova::PackedNRPN84::PartEffectsUsedPart)))
				{
					refreshPartFx(channel);
					onPresetParametersChanged();
				}

				return handled;
			}
			return false;
		}

		return applyCCValue(channel, cc, value, _e.source);
	}

	bool Controller::applyNrpnValue(const uint8_t _part, const uint16_t _nrpnRaw, const uint8_t _value, const synthLib::MidiEventSource _source)
	{
		const auto it = m_nrpnToParams.find(_nrpnRaw);
		if(it == m_nrpnToParams.end())
			return false;

		const auto origin = midiEventSourceToParameterOrigin(_source);

		for(const auto& mapping : it->second)
		{
			if(mapping.packed)
			{
				if(_value < mapping.absMin || _value > mapping.absMax)
					continue;

				auto* param = getParameter(mapping.descIndex, _part);
				if(param)
				{
					param->setValueFromSynth(static_cast<int>(_value) - mapping.absMin, origin);
					if(param->getDescription().name == "FilterSlope")
						followFilterSlope(_part);
					else if(param->getDescription().name == "ChorusType")
						followChorusType(_part);
				}
				return true;
			}

			auto* param = getParameter(mapping.descIndex, _part);
			if(param)
				param->setValueFromSynth(static_cast<int>(_value), origin);
		}

		return true;
	}

	bool Controller::applyCCValue(const uint8_t _part, const uint8_t _cc, const uint8_t _value, const synthLib::MidiEventSource _source)
	{
		const auto it = m_ccToParams.find(_cc);
		if(it == m_ccToParams.end())
			return false;

		const auto origin = midiEventSourceToParameterOrigin(_source);

		for(const auto descIndex : it->second)
		{
			auto* param = getParameter(descIndex, _part);
			if(param)
				param->setValueFromSynth(static_cast<int>(_value), origin);
		}

		return true;
	}

	// ===== Outgoing parameter changes =====

	void Controller::sendParameterChange(const pluginLib::Parameter& _parameter, const pluginLib::ParamValue _value, const pluginLib::Parameter::Origin _origin)
	{
		const auto part = _parameter.getPart();
		const auto& desc = _parameter.getDescription();

		// The per-part MIDI receive channel (performance per-part offset 2) has no NRPN at all, so resend
		// the whole performance dump with that one part's channel byte changed.
		if(desc.name == "PartMidiChannel")
		{
			editViaDump(nova::DumpTarget::PerfMain, part, nova::PerfPartOffset::Channel, 0xff, 0, static_cast<uint8_t>(_value));
			return;
		}

		// PartPolyphony (performance per-part poly mode, PolyFlags bits 0-1) shares the packed NRPN 113 with
		// the program's own Polyphony. Sent as a live NRPN it updates the byte but does NOT make the firmware
		// re-activate the part's voice allocation, so a part switched from Off stays silent until a full
		// performance reload (reselecting the MIDI channel was the known workaround). Update the cached perf
		// byte, then resend the WHOLE performance (all three packets) so the part re-activates reliably: a lone
		// modified 0x05 packet (editViaDump) stalls the H8 receiver on alternate edits ("every second click").
		// In performance mode the Voice section's Mono control is that same part polyphony: the hardware has a single
		// Polyphony control, and in a performance it addresses the part (manual p.139). Its live NRPN already reaches
		// the part - the device routes packed NRPN 113 by mode - and unlike a performance resend it leaves a program
		// just loaded into the part in place. Only a part that is Off needs the resend below to come back to life.
		const bool voiceModeOfPart = desc.name == "Polyphony" && m_isPerformanceMode;
		const auto afterPartPolyphonyEdit = [&]
		{
			// Each control follows an edit made on the other. An edit in the Voice section is left as it is: this runs
			// inside that parameter's own send, and writing it a different value from here (Prog resolved to the
			// program's Mono or Poly) would be sent to the device afterwards and replace the part's Prog.
			if(!voiceModeOfPart)
				refreshVoiceMode(part);
			else if(auto* p = getParameter("PartPolyphony", part))
				p->setValueFromSynth(static_cast<int>(_value), pluginLib::Parameter::Origin::PresetChange);
		};
		const bool revivesPart = voiceModeOfPart &&
			getPartPolyphony(part) == static_cast<int>(nova::PackedNRPN113::PartPolyphonyOff);

		if(desc.name == "PartPolyphony" || revivesPart)
		{
			m_state.modifyAndGetDump(nova::DumpTarget::PerfMain, part, nova::PerfPartOffset::PolyFlags, 0x03, 0, static_cast<uint8_t>(_value));
			sendPerformance(getPerformanceEditBuffer());
			afterPartPolyphonyEdit();
			return;
		}

		// Reverb Type (byte 269 bits 3-6) and Early Ref Level (bits 0-2) are two fields packed into one program
		// byte, and the device has a single controller for the whole byte (CC100). Compose it from the twin's
		// current value and send it live - the H8 acts on it (a raw CC100 moves
		// byte 269), and it reaches whichever effects block the part uses, exactly like any other FX CC.
		// Editing via a dump instead would have to resend the WHOLE performance for a Part-FX part - a lone
		// 0x05 packet stalls the H8's receiver - which makes the device reload all 8 parts from the
		// performance's stored program numbers, for one effects byte.
		if(desc.name == "ReverbType" || desc.name == "ReverbEarlyRefLevel")
		{
			const bool isType = desc.name == "ReverbType";
			const uint8_t mask = isType ? 0x0f : 0x07;
			const uint8_t shift = isType ? 3 : 0;
			const auto fieldBits = static_cast<uint8_t>(mask << shift);
			const auto twin = m_state.readFxByte(part, 269);
			const auto byte = static_cast<uint8_t>((twin & ~fieldBits) | ((static_cast<uint8_t>(_value) & mask) << shift));
			const auto cc = static_cast<uint8_t>(nova::MidiController::ReverbTypeEarlyRefLevel);
			sendCC(part, cc, byte);
			m_state.applyControlChange(part, cc, byte);
			return;
		}

		// FM 1*3 / 2*3 / Noise are three on/off params on one device NRPN, whose value selects the button and on or
		// off (nova::fmButtonSelector) - what the firmware's own FM keys send. The firmware applies it live, from the
		// next note on, so a running arpeggio keeps playing: the whole program resent for it before restarted it
		// and dropped the held notes (BUG-10331).
		if(desc.name == "FM1x3" || desc.name == "FM2x3" || desc.name == "FMNoise")
		{
			const uint8_t button = desc.name == "FM1x3" ? 0 : desc.name == "FM2x3" ? 1 : 2;
			editViaNRPN(part, nova::NRPN::FMOnOffOptionsForEachButton, nova::fmButtonSelector(button, _value != 0));
			return;
		}

		uint32_t descIndex = 0;
		if(!getParameterDescriptions().getIndexByName(descIndex, desc.name))
			return;

		const auto* novaParam = findNovaParam(descIndex);
		if(!novaParam || !novaParam->isValid())
			return;

		// Each editor edit addresses its part directly: the device runs its parts on consecutive MIDI channels
		// (part N on channel N), so we always send on channel == part. sendNRPN/sendCC wrap the message so it
		// bypasses the device's MidiTranslator (which only remaps incoming PLAY MIDI from the user's channel
		// layout onto these consecutive channels). See nova::Device for the consecutive-channel setup.
		const auto channel = part;

		// DelayRatio is one 13-value control. The 11 "both taps on" ratios (values 0-10) are NRPN #109
		// selectors 96-106 and the H8 applies them live, so they take the generic packed path below and store
		// dump byte 281 = 96-106 (recall is a plain byte-96 subtract). The two "one tap off" endpoints
		// (1:Off=11, Off:1=12) store dump byte 281 = 107/108, but the H8 does NOT act on any live NRPN for
		// them (NRPN #100 selectors 110/111 leave byte 281 untouched). The only way to set
		// them - and keep the cached dump coherent so they recall - is to write byte 281 directly and resend
		// the program dump (same mechanism PartMidiChannel uses).
		if(desc.name == "DelayRatio" && _value >= 11)
		{
			const uint8_t dumpByte = (static_cast<int>(_value) == 11) ? 107 : 108;	// 1:Off / Off:1
			editFxViaDump(part, 281, 0xff, 0, dumpByte);
			return;
		}

		if(novaParam->cc != nova::MidiController::None)
		{
			const auto cc = static_cast<uint8_t>(novaParam->cc);
			const auto value = static_cast<uint8_t>(_value);
			sendCC(channel, cc, value);
			// Mirror the edit into the controller's cached dump (the device does the same on its side). This
			// keeps the cache coherent so a later full-dump edit (Polyphony / PartMidiChannel) resends current
			// values instead of a stale snapshot that would revert intervening NRPN/CC edits.
			m_state.applyControlChange(channel, cc, value);
		}
		else if(novaParam->nrpn != nova::NRPN::None)
		{
			auto absValue = static_cast<uint8_t>(_value);
			if(novaParam->isPackedNRPN())
				absValue = novaParam->minValue + static_cast<uint8_t>(_value);
			else if(novaParam->nrpn == nova::NRPN::ArpGateTime)
				absValue = std::max<uint8_t>(absValue, 1);	// the synth ignores 0, see nova::ArpGateTimeDefault

			editViaNRPN(channel, novaParam->nrpn, absValue);
		}

		// Flipping a part between its own effects and its program's swaps which block feeds it, and the
		// device recalls the newly selected one (the part's copy persists in the performance - that is what
		// the flag is for). Nothing arrives to tell us, so re-read the block into the panel ourselves. The
		// NRPN above has already flipped the cached poly_flags, so this resolves to the new block.
		if(desc.name == "PartEffectsUsed")
		{
			refreshPartFx(part);
			onPresetParametersChanged();
		}

		if(voiceModeOfPart)
			afterPartPolyphonyEdit();

		if(desc.name == "FilterSlope")
			followFilterSlope(part);
		else if(desc.name == "ChorusType")
			followChorusType(part);
	}

	void Controller::followChorusType(const uint8_t _part)
	{
		if(auto* p = getParameter("ExtraChorusTypes", _part))
			p->setValueFromSynth(0, pluginLib::Parameter::Origin::Derived);
	}

	void Controller::followFilterSlope(const uint8_t _part)
	{
		// A slope selection has turned a special filter type into a plain LPF on the device (see
		// nova::isSpecialFilterType) and in the dump mirror; show it on the panel too
		auto* type = getParameter("FilterType", _part);
		if(!type)
			return;
		const auto packed = type->getUnnormalizedValue() + static_cast<int>(nova::PackedNRPN1::FilterLPFType);
		if(nova::isSpecialFilterType(static_cast<uint8_t>(packed)))
			type->setValueFromSynth(0, pluginLib::Parameter::Origin::Derived);
	}

	void Controller::sendSkipTranslation(const uint8_t _status, const uint8_t _b, const uint8_t _c) const
	{
		// Editor edits address the device's parts directly on their consecutive channels and must NOT pass
		// through the MidiTranslator (which remaps incoming PLAY MIDI from the user's channel layout). Wrap
		// the channel message in a SkipTranslation packet so the device unwraps it past the translator.
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.a = _status;
		e.b = _b;
		e.c = _c;
		synthLib::MidiTranslator::createPacketSkipTranslation(e);
		sendMidiEvent(e);
	}

	void Controller::sendNRPN(const uint8_t _channel, const uint8_t _nrpnMsb, const uint8_t _nrpnLsb, const uint8_t _value) const
	{
		const uint8_t status = synthLib::M_CONTROLCHANGE | (_channel & 0x0f);
		sendSkipTranslation(status, synthLib::MC_NRPNMSB, _nrpnMsb);
		sendSkipTranslation(status, synthLib::MC_NRPNLSB, _nrpnLsb);
		sendSkipTranslation(status, synthLib::MC_DATAENTRYMSB, _value);
	}

	void Controller::editViaNRPN(const uint8_t _channel, const nova::NRPN _nrpn, const uint8_t _value)
	{
		const auto raw = static_cast<uint16_t>(_nrpn);
		const uint8_t msb = (raw >> 8) & 0x7f;
		const uint8_t lsb = raw & 0x7f;

		sendNRPN(_channel, msb, lsb, _value);
		// Keep the cached dump coherent (see the CC path in sendParameterChange) by applying the same NRPN sequence.
		m_state.applyControlChange(_channel, synthLib::MC_NRPNMSB, msb);
		m_state.applyControlChange(_channel, synthLib::MC_NRPNLSB, lsb);
		m_state.applyControlChange(_channel, synthLib::MC_DATAENTRYMSB, _value);
	}

	void Controller::sendCC(const uint8_t _channel, const uint8_t _cc, const uint8_t _value) const
	{
		const uint8_t status = synthLib::M_CONTROLCHANGE | (_channel & 0x0f);
		sendSkipTranslation(status, _cc, _value);
	}

	uint8_t Controller::getGlobalMidiChannel() const
	{
		if(const auto* g = getParameter("GlobalMidiChannel", 0))
			return static_cast<uint8_t>(g->getUnnormalizedValue()) & 0x0f;
		return 0;
	}

	std::vector<uint8_t> Controller::getPartsForMidiChannel(const uint8_t _channel)
	{
		// Program mode plays a single program; all incoming MIDI addresses part 0.
		if(!m_isPerformanceMode)
			return {0};

		const auto global = getGlobalMidiChannel();

		std::vector<uint8_t> parts;
		for(uint8_t p = 0; p < getPartCount(); ++p)
		{
			const auto* param = getParameter("PartMidiChannel", p);
			if(!param)
				continue;
			const auto v = static_cast<uint8_t>(param->getUnnormalizedValue());
			const bool match =
				v == 16 ||								// Omni: every channel
				(v == 17 && _channel == global) ||		// Global: follows the global channel
				(v < 16 && v == _channel);				// explicit channel 1-16
			if(match)
				parts.push_back(p);
		}
		return parts;
	}

	void Controller::editViaDump(const nova::DumpTarget _target, const uint8_t _part, const uint16_t _offset, const uint8_t _mask, const uint8_t _shift, const uint8_t _value)
	{
		// Modify the cached dump (keeps the controller's mirror coherent) and resend the whole, modified
		// message; the device caches it and the H8 loads it, so only the intended byte changes.
		const auto dump = m_state.modifyAndGetDump(_target, _part, _offset, _mask, _shift, _value);
		if(dump.empty())
			return;

		// Resend the whole performance dump. The device caches it (user channels, for display/persistence),
		// rebuilds the MidiTranslator from the per-part channels, and forwards a consecutive-channel copy to
		// the H8 (disabling memory protect as needed) — see nova::Device. So changing a part's MIDI channel
		// reconfigures play-routing without disturbing the editor's 1:1 per-part addressing.
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.sysex.assign(dump.begin(), dump.end());
		sendMidiEvent(e);
	}

	const nova::Param* Controller::findNovaParam(const uint32_t _descIndex) const
	{
		const uint32_t singleBase = 1;
		const uint32_t multiBase = singleBase + nova::getSingleParamCount();
		const uint32_t globalBase = multiBase + nova::getMultiParamCount();
		const uint32_t globalEnd = globalBase + nova::getGlobalParamCount();

		if(_descIndex >= singleBase && _descIndex < multiBase)
			return &nova::getSingleParam(_descIndex - singleBase);
		if(_descIndex >= multiBase && _descIndex < globalBase)
			return &nova::getMultiParam(_descIndex - multiBase);
		if(_descIndex >= globalBase && _descIndex < globalEnd)
			return &nova::getGlobalParam(_descIndex - globalBase);

		return nullptr;
	}
}
