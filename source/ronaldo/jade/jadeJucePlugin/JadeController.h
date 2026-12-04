#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "baseLib/event.h"

#include "jadeLib/firmwareHacks.h"
#include "jadeLib/state.h"
#include "jadeLib/sysexRemoteControl.h"

#include "jucePluginLib/controller.h"

namespace jadeJucePlugin
{
	class AudioPluginAudioProcessor;

	// What the wave parameters' formatter reads: the processor holds the wave
	// names, each tone's WaveSource parameter picks the set.
	struct WaveTextState
	{
		explicit WaveTextState(const AudioPluginAudioProcessor& _processor) : processor(_processor) {}

		const AudioPluginAudioProcessor& processor;
		std::array<std::atomic<const pluginLib::Parameter*>, 4> sources{};
	};

	class Controller : public pluginLib::Controller
	{
	public:
		explicit Controller(AudioPluginAudioProcessor& _processor);
		~Controller() override;

		// pluginLib::Controller
		void sendParameterChange(const pluginLib::Parameter& _parameter, pluginLib::ParamValue _value, pluginLib::Parameter::Origin _origin) override;
		bool parseSysexMessage(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source) override;
		void onStateLoaded() override;

		// Every message that changes the patch is followed by a StateMark frame;
		// see m_sentStateMark.
		using pluginLib::Controller::sendMidiEvent;
		void sendMidiEvent(const synthLib::SMidiEvent& _ev) const override;

		uint8_t getPartCount() const override { return 1; }	// the editor edits the temp patch only

		// SysEx address a parameter writes to, derived from its page (area) and
		// description index (byte offset). False for an unmapped page.
		bool getParameterAddress(const pluginLib::Parameter& _parameter, uint32_t& _address) const;

		// A few Jade parameters are stored as an MSB/LSB pair at consecutive
		// addresses (tone wave number, the three delay taps of the patch and the
		// performance). They are exposed as ONE parameter holding MSB<<7|LSB, so
		// both the read and the write path have to treat them as two bytes.
		static bool is14Bit(uint8_t _page, uint32_t _index);

		// Which parameter a device address addresses. False if the address is
		// outside anything we expose.
		static bool addressToParam(uint32_t _address, uint8_t& _page, uint32_t& _index, uint8_t& _part);

		// Push a received DT1 into the parameters so the plugin reflects what
		// the device actually holds (boot state, patch loads, front-panel edits).
		void applyDumpToParameters(const pluginLib::SysEx& _msg, pluginLib::Parameter::Origin _origin = pluginLib::Parameter::Origin::PresetChange);

		// Absorb a DT1 we just sent: the device never echoes writes, so the
		// local mirror AND the parameters have to be updated by hand. Anything
		// that writes to the device must go through here, otherwise the UI and
		// the DAW keep showing the previous values.
		bool mirrorDump(const synthLib::SysexBuffer& _dt1, pluginLib::Parameter::Origin _origin = pluginLib::Parameter::Origin::PresetChange);

		jadeLib::SysexRemoteControl& getSysexRemote() { return m_sysexRemote; }

		// Front-panel input (UI → device).
		// Forward a front-panel button to the board — except the three mode
		// keys, which route through setPlayMode(): a mode change is a warm
		// reboot, and a raw tap would switch the firmware behind the device's
		// pinned mode.
		void sendButton(uint32_t _button, bool _pressed);

		// Firmware-UI augmentation (fw::UiDriver on the device): click a
		// character cell of the LCD, jump to a firmware screen, or apply an
		// encoder drag whose detents are gated on a pending click-focus.
		void sendUiClick(uint8_t _cellY, uint8_t _cellX) const;
		void sendUiDoubleClick(uint8_t _cellY, uint8_t _cellX) const;
		void sendUiHover(uint8_t _cellY, uint8_t _cellX) const;
		void sendUiDrag(int _detents) const;
		void sendUiDragFixed(bool _start, int _pixels) const;
		void sendUiDragAt(int _detents, uint8_t _cellY, uint8_t _cellX) const;
		void sendUiDragFixedAt(bool _start, int _pixels, uint8_t _cellY, uint8_t _cellX) const;

		// Send a patch/performance dump (one or more concatenated DT1 messages) to
		// the device. Split into individual messages so the board's MIDI-in path
		// sees whole sysex frames. The dump is also absorbed into the local state
		// mirror (the device doesn't echo it back), so anything derived from it -
		// patch name, DAW save state - stays current.
		void sendPatch(const pluginLib::SysEx& _dump);

		// All Notes Off (CC 123) on every channel - sent before switching patches
		// so held voices don't hang across the change.
		void sendAllNotesOff() const;

		// Ask the device to (re-)emit its complete LCD + LED state and dump the
		// System/temp areas (RQ1), to refill the local state mirror after a
		// restore. The firmware answers the RQ1s itself and reads no MIDI while
		// it does, ~1.2 s for the pair: notes played meanwhile wait.
		void requestState() const;

		// Ask the device to (re-)emit its LCD + LED state. The board answers,
		// the firmware never sees it.
		void requestPanelState() const;

		// Bring an editor that connects up to date without holding up the MIDI
		// a playing track sends: panel state and the live temp record from the
		// board, the System area through the firmware only if the mirror has
		// never had it.
		void syncEditor();

		// ===== Play mode =====
		// Which of the three modes the unit is in. Driven by the SetPlayMode
		// frames we send (setPlayMode below); the board's LED/status bitmap
		// (bits 25-26) keeps it in sync passively, e.g. after a project restore
		// that carried the mode inside the device state blob.
		using PlayMode = jadeLib::fw::PlayMode;
		PlayMode getPlayMode() const { return m_playMode; }
		baseLib::Event<PlayMode> evPlayModeChanged;

		// Put the unit into _mode: one SetPlayMode frame, which the board
		// consumes in queue order and answers with a warm reboot into the mode
		// (Jade::bootIntoMode); the device replays the state mirror behind it.
		// Synchronous from the caller's view — anything sent after this call is
		// queued after the frame and therefore lands post-reboot. _onDone is
		// retained for call-site symmetry and runs immediately.
		void setPlayMode(PlayMode _mode, const std::function<void()>& _onDone = {});

		// The live rhythm setup (public 6524 bytes) out of the state mirror.
		// False when the mirror never received one.
		bool getTempRhythm(std::vector<uint8_t>& _out) const;

		// True when the mirror holds the mode's live record. This is exactly
		// the device's own replay condition, so it also answers "will a switch
		// to this mode put the session's record back, or leave the firmware's
		// own freshly loaded one?".
		bool hasLiveRecordFor(PlayMode _mode) const;

		// Seed the display from the Internal record that the firmware loads on mode change, before the board publishes it.
		void seedTempRecordFromRom(PlayMode _mode);

		// ===== Mirrored device state (filled by the RQ1 round-trip and by any
		// dump passing through, e.g. a patch load) =====

		// Fires whenever a state dump was absorbed into the mirror. Always on the
		// message thread: a change absorbed elsewhere (host automation) is
		// announced from there, once per burst.
		baseLib::Event<> evStateUpdated;

		// A card was fitted or taken out: the mirror is unchanged, but the names
		// of the CARD / EXP waves it refers to are not. Fires evStateUpdated.
		void notifyCardsChanged() { notifyStateUpdated(); }

		// Name of the live sound - the temporary patch, or the temporary rhythm
		// setup while the unit is in rhythm mode (see tempNameAddress).
		std::string getPatchName() const;

		// Rename the live sound (on the synth too, via DT1). Truncated/padded to
		// the hardware's fixed 16-character name field.
		static constexpr uint32_t PatchNameLength = 16;
		void setPatchName(const std::string& _name);

		// The 16-character name starts at offset zero in each mode's temporary area.
		uint32_t tempNameAddress() const;

		// Master tune from the System area (offset 0x01): raw 0..100, 50 = 440.0
		// Hz, spanning the manual's 427.4..452.6 Hz range (0.252 Hz per step).
		int  getMasterTune() const;
		void setMasterTune(int _steps);
		static float masterTuneToHz(const int _steps) { return 427.4f + 0.252f * static_cast<float>(_steps); }

		// Init the whole temporary patch from the bundled init dump
		// (jade_init_patch.syx, full 486-byte patch).
		void initTempPatch();

		// Init one tone from the init dump's tone-1 block.
		void initTone(uint32_t _tone);

		// Ask the device to republish its live temp patch into the mirror. This
		// forces an exact snapshot even though panel edits are normally mirrored
		// live. Asynchronous: the dumps land through the normal receive path, so
		// give the reply a moment before reading it with getTempPatchDumps().
		void requestTempPatch();

		// The current temp patch from the mirror as hardware-shaped DT1s
		// (chunked 0x76/0x100/0x70 like the real device dumps itself).
		bool getTempPatchDumps(std::vector<synthLib::SysexBuffer>& _out) const;

		// Tone-block clipboard (0x5C bytes of one temp-patch tone).
		bool copyTone(uint32_t _tone);
		bool pasteTone(uint32_t _tone);
		bool hasToneClipboard() const { return !m_toneClipboard.empty(); }

		// Raw tone-block access on the mirror / device.
		bool getToneBytes(uint32_t _tone, std::vector<uint8_t>& _out) const;
		void sendToneBytes(uint32_t _tone, const std::vector<uint8_t>& _data);

		// One tone as shareable JSON text: { plugin, pluginVersion, dataVersion,
		// sysex } - sysex is the tone's DT1, encoded with the SOURCE tone's address;
		// toneFromJson ignores that address and re-targets the given tone.
		std::string toneToJson(uint32_t _tone) const;
		bool        toneFromJson(uint32_t _tone, const std::string& _json);
		bool        isToneJson(const std::string& _json) const;   // clipboard holds a jade tone?

		// Wave assignment of one temp-patch tone, from the mirror. wave is the
		// 0-based wave number (nibble pair in the tone block); source 0=INT,
		// 1=CARD, 2=EXP.
		struct ToneInfo { uint8_t source = 0; uint16_t wave = 0; bool valid = false; };
		ToneInfo getToneInfo(uint32_t _tone) const;

		// Wave _wave of source _source as shown: its number, then its name from
		// the wave ROM / fitted card when known.
		static std::string getWaveText(const AudioPluginAudioProcessor& _processor, uint8_t _source, int _wave);
		std::string getWaveText(const uint8_t _source, const int _wave) const { return getWaveText(m_jadeProcessor, _source, _wave); }

		// The wave names of a source, see AudioPluginAudioProcessor::getWaveNames.
		using WaveNames = std::shared_ptr<const std::vector<std::string>>;
		WaveNames getWaveNames(uint8_t _source) const;

		// System byte order is Group A, Reverb, Chorus, Delay. The panel uses a different order.
		static constexpr uint32_t EffectSwitchCount = 4;
		static const char* getEffectSwitchName(uint32_t _idx);
		bool getEffectSwitch(uint32_t _idx) const;
		void setEffectSwitch(uint32_t _idx, bool _on);

	private:
		Controller(AudioPluginAudioProcessor& _processor, std::shared_ptr<WaveTextState> _waveText);

		uint8_t getSystemByte(uint32_t _offset, uint8_t _default) const;
		void    setSystemByte(uint32_t _offset, uint8_t _value);

		// Validate a tone-JSON string and extract its 0x5C tone-block bytes.
		bool parseToneJson(const std::string& _json, std::vector<uint8_t>& _out) const;

		// Drive m_playMode from the board's status bitmap.
		void onLedsChanged(uint32_t _bitmap);
		bool consumePanelLiveRecordChunk(const pluginLib::SysEx& _msg);

		// evStateUpdated, right away on the message thread, queued to it from
		// anywhere else.
		void notifyStateUpdated();

		jadeLib::SysexRemoteControl m_sysexRemote;

		// sendParameterChange writes the mirror on whatever thread the host
		// automates from, everything else reads it on the message thread.
		mutable std::mutex m_stateMutex;
		jadeLib::State m_state;
		std::atomic<bool> m_stateUpdateQueued{false};
		AudioPluginAudioProcessor& m_jadeProcessor;
		std::shared_ptr<WaveTextState> m_waveText;
		std::vector<uint8_t> m_toneClipboard;

		PlayMode m_playMode = PlayMode::Patch;

		baseLib::EventListener<uint32_t> m_ledsListener;
		baseLib::EventListener<uint8_t> m_inputGainListener;
		baseLib::EventListener<uint8_t> m_liveRecordListener;
		baseLib::EventListener<uint32_t> m_liveRecordMarkListener;
		uint8_t  m_liveRecordArea = 0xff;
		uint32_t m_liveRecordOffset = 0;
		uint32_t m_liveRecordRemaining = 0;

		// A front-panel publication can be read from the firmware before a change
		// the controller already applied to its mirror reaches it, and would write
		// the older value back. The controller numbers its patch-changing messages
		// (a StateMark frame after each, sent with it under the mutex so the frames
		// stay in order across threads); the board stamps a publication with the
		// last number it received, and one stamped below m_sentStateMark is stale.
		void sendStateMark() const;
		mutable std::recursive_mutex m_stateMarkMutex;	// sendMidiEvent holds it around sendStateMark
		mutable std::atomic<uint32_t> m_sentStateMark{0};
		bool m_liveRecordHasMark = false;
		uint32_t m_liveRecordMark = 0;
		bool m_liveRecordStale = false;
	};
}
