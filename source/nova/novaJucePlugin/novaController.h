#pragma once

#include <array>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

#include "baseLib/event.h"

#include "jucePluginLib/controller.h"
#include "jucePluginLib/controllermap.h"
#include "jucePluginLib/midipacket.h"

#include "novaLib/novamiditypes.h"
#include "novaLib/novaparam.h"
#include "novaLib/novaparams.h"
#include "novaLib/novarom.h"
#include "novaLib/novastate.h"

namespace novaJucePlugin
{
	class NovaAudioProcessor;

	class Controller : public pluginLib::Controller
	{
	public:
		Controller(NovaAudioProcessor&);
		~Controller() override;

		// Calls _func on the message thread after a delay, unless the controller is gone by then. An editor uses it too, it
		// may be closed meanwhile: _func must not capture the editor
		void callAfterDelay(int _milliseconds, std::function<void(Controller&)> _func);

		void onStateLoaded() override;

		uint8_t getPartCount() const override { return 8; }
		// program mode has a single program, on part 0, only performance mode has independent parts
		bool isPartEnabled(const uint8_t _part) const override { return _part == 0 || (isPerformanceMode() && _part < getPartCount()); }

		// Which performance parts listen on a given incoming MIDI channel (used for MIDI Learn / routing).
		// Program mode has a single active program (part 0); performance mode resolves each part's receive
		// channel (perf offset 2: 0-15 = channels 1-16, 16 = Omni, 17 = Global -> follows the global channel).
		std::vector<uint8_t> getPartsForMidiChannel(uint8_t _channel) override;

		bool parseSysexMessage(const pluginLib::SysEx&, synthLib::MidiEventSource) override;
		bool parseControllerMessage(const synthLib::SMidiEvent&) override;

		void sendParameterChange(const pluginLib::Parameter& _parameter, pluginLib::ParamValue _value, pluginLib::Parameter::Origin _origin) override;

		// Two distinct parameters must never be auto-linked as "derived" just because their
		// (page, index) keys happen to collide. In this device the program parameter list folds
		// onto page 2 (parameterdescriptions.cpp: while(index>=128){index-=128;++page;}) where it
		// collides with the explicit page-2 per-part parameters; the default isDerivedParameter()
		// (return true) then cross-linked unrelated params (e.g. PartEffectsUsed -> PartProgramVolume,
		// PartOutputs -> MasterVolumeLevel, a chorus FX byte -> PartLevel) and corrupted their values
		// on every dump parse. Only treat parameters as derived when they are genuinely the same
		// parameter (same name); this device has no intentionally duplicated parameters, so none link.
		bool isDerivedParameter(pluginLib::Parameter& _derived, pluginLib::Parameter& _base) const override;

		void sendProgramToDevice(const pluginLib::SysEx& _sysex, uint8_t _part);

		// Send a performance (the 0x05 main / 0x1B arp / 0x20 extended dumps, concatenated) to the device.
		void sendPerformance(const pluginLib::SysEx& _sysex);

		// Select a factory drum map (a-h => _mapIndex 0-7) so the whole 50-key map plays. Sends Bank Select
		// LSB (CC32) + the required Program Change on the global channel (the device already holds the maps in
		// flash), rather than loading a single drum sound as a program into the edit buffer.
		void selectDrumMap(uint8_t _mapIndex, uint8_t _program);

		// Assign a drum map to a single performance part: the performance names it for that part (see
		// setPartProgram), so only that part plays drums and the device stays in performance mode (manual p.26:
		// a Drum Map on one Part of a Performance).
		void selectDrumMapForPart(uint8_t _mapIndex, uint8_t _program, uint8_t _part);

		// Leave an active drum map so a normal single program can play - in program mode the device's, in
		// performance mode the one of part _part. A drum map is a program-bank variant, so setPlayMode(false) is a no-op here;
		// this selects a normal Program bank instead (whatever it loads is overwritten by the caller's program
		// dump). No-op if not in a drum map.
		void exitDrumMode(uint8_t _part);

		// True while the program shown on the panel is a drum map - the whole device in program mode, or the
		// currently selected part in performance mode (a Drum Map can sit on a single part). The editor uses it
		// to cover the program page with a "Drum Mode" overlay (a drum map's sound params can't be edited per
		// drum: the firmware recalls each slot on switch and a drum is a note, not an automatable MIDI channel).
		bool isDrumMode() const;

		// What the display's main screen names - "Prog A000", "Perf A000" or "Drum d023" - as the ROM bank it comes from
		// (the bank letter upper case) and the number. Empty until the main screen was shown.
		struct DisplayedPatch
		{
			nova::Rom::PresetBankType type;
			char bank;
			uint8_t number;
		};
		const std::optional<DisplayedPatch>& getDisplayedPatch() const { return m_displayedPatch; }

		// Current program of a part (main + extended dump) as a standalone patch, read from the
		// controller-side state mirror. Empty if not cached yet. Used by the patch manager Write/save.
		pluginLib::SysEx createProgramDump(uint8_t _part) const;

		// The cached performance (main + arp + extended dumps) as a standalone patch. Empty unless a full
		// performance has been received. Used by the patch manager to save a performance / arrangement.
		pluginLib::SysEx getPerformanceEditBuffer() const;

		// Switch the device between performance and program mode (presses the Perf/Prog front-panel button,
		// held briefly so the firmware's slow panel scan registers it). Updates the cached mode immediately
		// so part-addressed sends route correctly without waiting for the LCD mode detection to catch up.
		void setPlayMode(bool _performance);

		void sendFrontPanelButton(uint8_t _keyCode, bool _pressed);

		// Tap a front-panel button: press it and release it again after a short hold, long enough for the
		// firmware's slow panel scan to see it.
		void pressFrontPanelButton(uint8_t _keyCode);

		// The front panel LEDs as the firmware drives them, numbered like the keys (nova::KeyCode)
		bool isPanelLedOn(uint8_t _led) const;

		// The oscillator section's Solo, as on the hardware: only the selected sound source plays. Soloes the source
		// whose select key is given (KeySourceOsc1 .. KeySourceNoise), or ends the solo if that source is the one soloed.
		void toggleOscSolo(uint8_t _sourceKey);
		void requestGlobalDump();

		// Ask the device for a fresh dump of the current edit buffer(s) for the active mode (the single
		// program, or the full performance). The device answers from its coherent cache, refreshing the
		// controller-side state mirror so a subsequent createProgramDump() / patch manager Write captures
		// parameter edits made since the last dump was received.
		void requestCurrentProgramDump();
		bool isPerformanceMode() const { return m_isPerformanceMode; }

		// Program / performance NAME = the 16-char name at the start of the dump data. The getters read the
		// controller-side state mirror; the setters write the name into the dump and resend it, renaming the
		// LIVE program / performance on the device (persisted only when the user saves it to a bank), mirroring
		// the je8086 changePatchName flow. Used by the LCD double-click rename and the per-part name fields.
		std::string getProgramName(uint8_t _part) const;
		std::string getPerformanceName() const;
		bool setProgramName(uint8_t _part, const std::string& _name);
		bool setPerformanceName(const std::string& _name);

		baseLib::Event<std::array<char, 44>> evLcdChanged;
		baseLib::Event<bool> evModeChanged;  // true = performance mode
		baseLib::Event<bool> evDrumModeChanged;   // the current program became / stopped being a drum map
		baseLib::Event<uint8_t> evPanelLedsChanged;   // a group of front panel LEDs changed (the group index)
		baseLib::Event<uint8_t> onProgramNameChanged;  // a part's program name changed (dump received or renamed)

		// Incoming MIDI arrived on a part's receive channel (resolved via getPartsForMidiChannel). Fires once per
		// matching part, on the message thread. Drives the per-part MIDI-activity LEDs (see novaParts).
		baseLib::Event<uint8_t> onPartMidiActivity;

	private:
		// Sysex parsing
		bool parseProgramDump(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source);
		bool parsePerformanceDump(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source);
		bool parsePerformanceExtDump(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source);
		bool parseGlobalDump(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source);
		// Which of the program dump's effects-block fields to apply. A part set to Part FX takes its effects
		// from the performance instead, so its program's must not reach the panel (Exclude); refreshPartFx
		// wants the opposite - the effects and nothing else, since the rest of the dump is already shown and
		// some of it (the CC7 volume, Polyphony) is deliberately not mirrored in performance mode (Only).
		enum class FxFields { Include, Exclude, Only };
		void applyProgramDump(uint8_t _part, const pluginLib::SysEx& _mainSysex, const pluginLib::SysEx& _extSysex, FxFields _fxFields);
		void applyParsedParams(uint8_t _part, const pluginLib::MidiPacket::ParamValues& _values);
		void applyPerformancePartFx(uint8_t _part, const uint8_t* _fx);
		void applyPerformancePartFxExtended(uint8_t _part, const uint8_t* _fx);

		// Re-read a part's effects from whichever block currently feeds it - its own (performance) or its
		// program's - into the FX parameters, so the panel always shows the effects that are being heard.
		// Both blocks are cached in m_state, so this is a mirror refresh with no device round-trip. Called
		// when the Part-FX flag flips, which is the one moment the active block changes without a dump.
		void refreshPartFx(uint8_t _part);

		// After a filter slope change: a special filter type becomes a plain LPF on the device, so on the panel too
		void followFilterSlope(uint8_t _part);

		// After a chorus type change: the device switches Ensemble and Rotary Speaker off, which replace the type
		void followChorusType(uint8_t _part);

		// In performance mode the Voice section's Mono control is the part's polyphony, as on the hardware (manual
		// p.139): Off, Mono and Poly override the program, Prog mirrors the program's own setting. Show that
		// effective value, so the control reads what the part plays rather than the program byte it may override.
		void refreshVoiceMode(uint8_t _part);
		// A part in a performance overrides its program's Arp On/Off (manual p.143), so the Arp button shows the
		// part's switch there, the one that decides whether its arpeggiator runs.
		void refreshArpEnabled(uint8_t _part);
		// The part's poly_flags byte from the cached performance, -1 if not cached.
		int getPartPolyFlags(uint8_t _part) const;
		// The part's own polyphony from the cached performance (Off/Mono/Poly/Prog = 0-3), -1 if not cached.
		int getPartPolyphony(uint8_t _part) const;

		// One FX byte written straight into the cached dump and resent, for the few values the H8 acts on via
		// neither CC nor NRPN (the DelayRatio endpoints). Addressed by PROGRAM offset; State redirects it to
		// the part's own block when Part FX is on, and this resends whichever dump it landed in. Expensive
		// for a Part-FX part (the whole performance, so the device reloads every part) - prefer a live
		// controller wherever the H8 honours one.
		void editFxViaDump(uint8_t _part, uint16_t _progOffset, uint8_t _mask, uint8_t _shift, uint8_t _value);
		bool isNovaSysex(const pluginLib::SysEx& _msg, size_t _minSize) const;

		// MIDI map and requests
		void buildMidiMap();
		void sendSysexRequest(nova::SysexMessageType _type);
		bool applyNrpnValue(uint8_t _part, uint16_t _nrpnRaw, uint8_t _value, synthLib::MidiEventSource _source);
		bool applyCCValue(uint8_t _part, uint8_t _cc, uint8_t _value, synthLib::MidiEventSource _source);
		void sendNRPN(uint8_t _channel, uint8_t _nrpnMsb, uint8_t _nrpnLsb, uint8_t _value) const;
		// Sends an NRPN edit to the part on _channel and applies it to the controller's dump mirror too
		void editViaNRPN(uint8_t _channel, nova::NRPN _nrpn, uint8_t _value);
		void sendCC(uint8_t _channel, uint8_t _cc, uint8_t _value) const;

		// Send an editor channel message (status/b/c) wrapped so the device's MidiTranslator skips it. Editor
		// edits address parts directly on their consecutive channels; only incoming PLAY MIDI is translated.
		void sendSkipTranslation(uint8_t _status, uint8_t _b, uint8_t _c) const;

		// The global MIDI receive channel (program mode, and the channel that Global parts follow).
		uint8_t getGlobalMidiChannel() const;

		// Program mode drum-map selection: Bank Select LSB (CC32 = 18 + map) then the required Program Change, both
		// untranslated on _channel, the global one.
		void sendDrumMapSelect(uint8_t _channel, uint8_t _mapIndex, uint8_t _program) const;

		// Performance mode: name what part _part plays - bank 5-12 a program, 18-25 a drum map - in the performance
		// and send it. Nothing happens while no performance has been received.
		void setPartProgram(uint8_t _part, uint8_t _bank, uint8_t _program);

		// True if the performance names a drum map for the part
		bool isPartDrumMap(uint8_t _part) const;

		// Set the program-mode whole-device drum flag (m_isDrumMode). Called optimistically by
		// selectDrumMap/exitDrumMode and authoritatively from the LCD "Drum" line. Refreshes the overlay.
		void setDrumMode(bool _drum);
		// the text of the device's LCD changed: drum mode and the patch its main screen names
		void onLcdChanged(const std::array<char, 44>& _lcd);
		// the device's LEDs changed: the mode its Prog and Perf LEDs show
		void onModeLeds();

		// Recompute isDrumMode() (whole device, or the current part in performance mode) and fire
		// evDrumModeChanged only when the visible state actually changes. Called whenever a drum map is
		// loaded/cleared, a performance is sent or received, the selected part changes, or the play mode changes.
		void refreshDrumMode();

		// Resend the whole program/performance dump with a single field changed, for params that have no
		// usable per-target NRPN (the program's Polyphony, the per-part MIDI channel) so that only the
		// intended target byte is modified and not its program/performance twin sharing the NRPN.
		void editViaDump(nova::DumpTarget _target, uint8_t _part, uint16_t _offset, uint8_t _mask, uint8_t _shift, uint8_t _value);
		const nova::Param* findNovaParam(uint32_t _descIndex) const;

		struct NrpnState
		{
			uint8_t msb = 0x7f;
			uint8_t lsb = 0x7f;
		};

		struct ParamMapping
		{
			uint32_t descIndex;
			uint8_t absMin;		// for packed NRPNs, the absolute min value
			uint8_t absMax;		// for packed NRPNs, the absolute max value
			bool packed;
		};

		struct PendingDump
		{
			std::vector<uint8_t> mainData;
			uint8_t part = 0xff;
		};

		std::array<NrpnState, 16> m_nrpnState;
		std::array<bool, 8> m_receivedEditBuffer = {};

		bool m_isPerformanceMode = false;
		// A drum map is a program-bank variant, so it does not flip m_isPerformanceMode. Track it separately
		// (set optimistically by selectDrumMap, corrected from the LCD "Drum" line) so loading a normal
		// program knows it must first leave the drum bank - see exitDrumMode(). Program mode only.
		bool m_isDrumMode = false;
		std::array<uint8_t, 16> m_panelLeds = {};
		int8_t m_ledMode = -1;   // the mode the Prog/Perf LEDs showed last: 0 program, 1 performance, -1 none yet
		// the device's front panel: what the LCD shows and the LEDs
		baseLib::EventListener<uint32_t, uint32_t, std::vector<uint8_t>> m_onLcdText;
		baseLib::EventListener<std::vector<bool>> m_onLedMask;
		std::optional<DisplayedPatch> m_displayedPatch;
		bool m_drumModeVisible = false;   // last isDrumMode() value pushed via evDrumModeChanged (de-dupes fires)
		baseLib::EventListener<uint8_t> m_currentPartListener;   // refreshes the overlay when the selected part changes

		// Controller-side mirror of the device's dumpable state (same class the device uses as a
		// cache). Kept in sync from received dumps; shares parsing/serialization with the device side.
		nova::State m_state;

		// Lookup maps: NRPN raw value (MSB<<8|LSB) -> list of mapped params
		std::unordered_map<uint16_t, std::vector<ParamMapping>> m_nrpnToParams;

		// CC number -> list of mapped param desc indices
		std::unordered_map<uint8_t, std::vector<uint32_t>> m_ccToParams;

		PendingDump m_pendingDump;
	};
}
