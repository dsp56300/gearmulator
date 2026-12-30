#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "novahardware.h"
#include "novamiditypes.h"
#include "novastate.h"
#include "baseLib/event.h"
#include "synthLib/device.h"
#include "synthLib/frontPanelSysex.h"
#include "synthLib/midiControllerThinner.h"

namespace nova
{
	class Device : public synthLib::Device
	{
	public:
		// bits of DeviceCreateParams::customData, bit 0 belongs to the framework
		static constexpr uint32_t CustomDataRunIdleVoiceDsps = 1 << 1;

		Device(const synthLib::DeviceCreateParams& _params);
		~Device() override;

		float getSamplerate() const override;

		// Fixed MIDI-to-output latency of the device itself, in device samples: the H8's note processing plus
		// the voice/FX/IO DSP pipeline. The Plugin layer adds it to the latency it reports to the host (and
		// converts it to the host rate), so the host's delay compensation lines our notes up with the grid.
		// Measured by exporting a 120 BPM test track and comparing note onsets against the grid: with the
		// value below the notes land centred on it, median deviation ~0. It is picked to sit in the middle of
		// the jitter window rather than at either edge, mirroring the fixed offset of the real hardware.
		// That export went through the Legacy resampler, whose 28 samples of delay the plugin did not report then and
		// reports on its own now (EMU-103), so they are taken off the 266 measured.
		uint32_t getInternalLatencyMidiToOutput() const override { return 266 - 28; }

		bool isValid() const override;
		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType _type, const std::vector<synthLib::SMidiEvent>& _pendingMidi) override;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		uint32_t getChannelCountIn() override;
		uint32_t getChannelCountOut() override;
		bool setDspClockPercent(uint32_t _percent) override;
		uint32_t getDspClockPercent() const override;
		uint64_t getDspClockHz() const override;

		// Any thread. A device starts with what customData says
		void setPauseIdleVoiceDsps(const bool _pause) { m_hardware.setPauseIdleVoiceDsps(_pause); }

		// Subdivides the block at incoming MIDI event offsets so events are injected at the exact sample
		// the host scheduled them at (sample-accurate timing independent of host block size), instead of
		// the base implementation which sends all events before processing the whole block.
		void process(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _size, const std::vector<synthLib::SMidiEvent>& _midiIn, std::vector<synthLib::SMidiEvent>& _midiOut) override;

	protected:
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;

	private:
		// a key of the front panel, pressed by the editor in the rack's key codes
		void pressKey(KeyCode _key, bool _pressed);
		// The editor pressed a mode key: the device holds it until the mode LEDs show the mode, see m_modeSwitchPending
		void switchMode(bool _performance);
		// Presses the key of the mode m_modeTargetPerf names, or none, and lets the other mode key go
		void setModeKey(bool _pressed);
		bool inTargetMode() const;

		// Without factory data: takes the mode from the display, see m_lcdMode. Returns true if it changed
		bool trackLcdMode(const std::string& _lcd);
		// Program mode: keeps the State's drum map in step with the LCD, whose main screen names what plays
		void trackDrumMap(const std::string& _lcd);
		// Selects a drum map the way the editor does: Bank Select LSB, then the Program Change for its slot
		void selectDrumMap(State::DrumMap _drumMap);

		// Hands the queued sysex to the cache or the H8, in order, until a request makes the H8 transmit an answer.
		void pumpSysex(std::vector<synthLib::SMidiEvent>& _response);
		// For a dump request, the type of the message that ends the H8's answer to it; 0 for anything else.
		static uint8_t answerFinalType(const synthLib::SysexBuffer& _sysex);

		// ===== Per-part channel decoupling (same pattern as the Nord n2x) =====
		// The H8 always runs its 8 parts on consecutive MIDI channels (part N on channel N) so the editor can
		// address each part independently — even when the user maps several parts to the same channel. The
		// base MidiTranslator remaps incoming PLAY MIDI from the user's channel layout onto these consecutive
		// channels (editor edits arrive pre-wrapped to skip translation). The user's channels are kept in the
		// cached/serialized performance dump (for display + persistence); only the copy sent to the H8 is
		// rewritten to consecutive channels.
		static bool isPerformanceMainDump(const synthLib::SysexBuffer& _sysex);
		// True if the dump already has the 1:1 mapping we load into the H8 (part i on channel i) — i.e. it is
		// the device echoing back what we sent, not a fresh performance whose user channels must be captured.
		static bool isPerformanceOneToOne(const synthLib::SysexBuffer& _perfDump);
		// True for the two packets the device emits right after a 0x05 performance main to complete a performance:
		// the 0x1B arp/continuation and the 0x20 extended dump. The firmware assembles a performance from this
		// three-packet sequence; re-injecting these after our remapped 0x05 lets its sysex state machine finish.
		static bool isPerformanceContinuationDump(const synthLib::SysexBuffer& _sysex);
		void rebuildChannelTranslator();
		// Capture the user channels from a performance dump, (re)build the translator, and return a
		// consecutive-channel copy WITHOUT sending it. writePerformanceToHardware = this + memprot-off + feed;
		// the deferred state restore uses this to stage the remapped dump and feed it later.
		synthLib::SMidiEvent prepareRemappedPerformance(const synthLib::SysexBuffer& _perfDump);
		// Capture the user channels from a performance dump, (re)build the translator, and send a
		// consecutive-channel copy of the dump to the H8 (memory protect disabled first).
		void writePerformanceToHardware(const synthLib::SysexBuffer& _perfDump);
		// Overwrite a performance dump's per-part channel bytes with the captured user channels (used on the
		// dump the H8 echoes back, which carries the consecutive channels we loaded).
		void restoreUserChannels(synthLib::SysexBuffer& _perfDump) const;
		void sendMemoryProtectOff();

		// for the controller thinner, which compares modulo 2^32
		uint32_t frameCount32() const { return static_cast<uint32_t>(m_hardware.getTotalFrameCount()); }

		// An image without factory data, an OS update for example, leaves the flash of the device empty: no global settings
		// and no sounds, it is silent. Such a device starts with default settings and the sounds the OS brings along.
		void loadInitialState();
		// Moves on from a step of the setup that has nothing left to send, see m_setup
		void processSetup(uint32_t _samples);

		// Hands a play event (note, controller, ...) to the H8, due at the frame it is sent on
		void writePlayMidi(const synthLib::SMidiEvent& _ev);

		nova::Hardware m_hardware;
		nova::State m_state;
		// The user's per-part receive channel (the "real" performance). Defaults to the 1:1 mapping so a
		// device that boots with an already-1:1 performance needs no rewrite.
		std::array<uint8_t, nova::Sysex::PerfPartCount> m_partUserChannel{};

		// The channel the last drum map was selected on. Program mode takes it on the global channel only, whose place
		// in the global dump is unknown, so this is where it is learned.
		uint8_t m_drumMapChannel = 0;

		// the front panel frames of the editor, and the LED frames of the device, whose mode LEDs tell its mode
		synthLib::FrontPanelTransport m_frontPanel;
		baseLib::EventListener<uint32_t, bool> m_onPanelButton;
		baseLib::EventListener<std::vector<bool>> m_onPanelLeds;

		// readMidiOut re-injects a remapped 0x05 performance main into the H8 (writePerformanceToHardware), which
		// leaves the firmware's single shared sysex receiver mid-transfer (it expects 0x1B then 0x20 to follow).
		// While this is set we forward the device's own 0x1B/0x20 back to the H8 to complete the transfer; cleared
		// once the 0x20 (final packet) has been forwarded. Without this the receiver stays stalled and a later
		// program-into-part load is rejected with "Missing data packet".
		bool m_perfReinjectPending = false;

		// Device-bound sysex (dumps and dump requests), handled strictly in order by pumpSysex. It stops while the H8
		// is transmitting its answer to a request: the firmware reads no input meanwhile, so anything sent then piles
		// up in its 2048-byte receive ring and overruns it.
		std::deque<synthLib::SMidiEvent> m_sysexQueue;
		uint8_t m_answerType = 0;			// message that ends the answer being awaited, 0 = none
		synthLib::MidiEventSource m_answerRequester = synthLib::MidiEventSource::Unknown;	// who asked for it
		uint32_t m_answerWaitSamples = 0;	// how long the firmware has been silent since it got the request

		// A state restore switches the device into the saved program/performance mode by "pressing" the mode key
		// on the front panel (the firmware polls the panel periodically, so the key is held across several
		// process() blocks, not pressed-and-released in one). But the restore also floods the H8 with sysex
		// dumps, and that flood starves the panel scan - so if the dumps are fed right away the key press never
		// registers, the device stays in the wrong mode, and it rejects the performance ("Data error" / "memory
		// protect on"). So setState holds the key and STAGES the dumps in m_restoreDumps; process() waits for
		// boot plus a short un-flooded window (m_restoreDelaySamples) so the mode actually switches, then feeds
		// the staged dumps in the correct mode and releases the key.
		std::vector<synthLib::SMidiEvent> m_restoreDumps;
		// Edits and program changes made meanwhile. The copy has them, but the H8 would overwrite them with the dumps that
		// are still to come, so it gets them when it has those
		std::vector<synthLib::SMidiEvent> m_restoreEdits;
		uint32_t m_restoreDelaySamples = 0;
		bool m_restorePending = false;
		bool m_modeTargetPerf = false;		// the mode a restore or the editor's mode key must reach
		// A device without factory data has no stored sound to recall when its mode changes, and leaves its LEDs as they are.
		// Its display has the mode, the LEDs of the mode keys are corrected with it. -1: not known, or not needed
		int m_lcdMode = -1;
		std::vector<bool> m_panelLeds;
		int m_panelMode = -1;				// device's actual mode from its mode LEDs: -1 unknown or changing, 0 program, 1 performance

		// The editor's mode keys are held the same way, by the device, until the mode LEDs show the mode. The editor holds a
		// key for a fixed time, and a press the firmware misses leaves the device in the mode it was in, with the dumps sent
		// behind the key landing in the wrong one (BUG-10496). Nothing queued behind it goes out before (pumpSysex).
		bool m_modeSwitchPending = false;
		uint32_t m_modeSwitchSamples = 0;

		// Closed-loop restore feed. The dumps are handed over one at a time: the next only goes out once ours
		// have drained AND the firmware has visibly reacted to the last one (its LCD narrates every dump it
		// processes), so the transfer can never outrun it. Feeding the lot at once overruns the firmware's
		// 2048-byte receive ring whenever it is busy - a packet is lost, the transfer is abandoned with
		// "Missing data packet", and the remaining parts silently keep their previous programs.
		size_t m_restoreFeedIndex = 0;		// how many of m_restoreDumps have been handed to the H8
		// The setup of a device without factory data. It starts in performance mode or with a drum map, both empty, and takes
		// the sounds of a mode in only while it is in that mode, or its arpeggiators do not run. The steps, each after the
		// display has shown that the one before is done:
		enum class Setup : uint8_t
		{
			Done,				// the saved mode, then the rest, the master volume: a change of the mode would reset it
			Globals,			// the global settings
			EnterPerformance,
			Performance,		// the performance and the programs of its parts
			SelectProgram,		// program mode, and a program instead of the drum map
			Program				// the program that program mode plays
		};
		Setup m_setup = Setup::Done;
		uint32_t m_setupTries = 0;
		size_t m_setupGlobalsBegin = 0;
		size_t m_setupGlobalsEnd = 0;		// where in m_restoreDumps the dumps of these steps end, 0 without a setup
		size_t m_setupPerformanceEnd = 0;
		size_t m_setupProgramEnd = 0;
		uint32_t m_setupSamples = 0;		// how long the current step has nothing left to send
		uint32_t m_setupLcdMark = 0;		// m_lcdChangeCount when the display changed last, and how long ago that is
		uint32_t m_setupLcdSamples = 0;
		uint32_t m_restoreFeedWaitSamples = 0;	// time since the last one went out (drives the timeout)
		uint32_t m_restoreFeedLcdMark = 0;	// m_lcdChangeCount when it went out, to spot the reaction
		uint32_t m_lcdChangeCount = 0;		// bumped whenever the device's LCD text actually changes
		std::string m_lcdLastText;

		// All play MIDI goes to the H8 through here, see sendMidi
		synthLib::MidiControllerThinner m_controllerThinner;
	};
}
