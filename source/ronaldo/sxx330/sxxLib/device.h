#pragma once

#include <array>
#include <deque>
#include <map>
#include <optional>
#include <memory>
#include <vector>

#include "rom.h"
#include "srv330miditypes.h"
#include "srv330patch.h"
#include "frontPanel.h"
#include "state.h"

#include "hardwareLib/hd44780.h"

#include "synthLib/delayLine.h"
#include "synthLib/device.h"
#include "synthLib/midiBufferParser.h"

// CSPDispatcher became a class template (variant tag selects the host
// wiring). The SXX-330 always uses the SDE/SRV variant — forward-declare
// both the variant tag and the template so device.h doesn't need to
// pull in csp.h (and asmjit) just for the unique_ptr fields below.
struct CSPVariantSDE;
template <class Variant> class CSPDispatcher;
namespace v55
{
	class Machine;
}

namespace sxxLib
{
	class Board;
}

namespace sxxLib
{
	class Device : public synthLib::Device
	{
	public:
		Device(const synthLib::DeviceCreateParams& _params);

		Device() = delete;
		Device(const Device&) = delete;
		Device& operator=(const Device&) = delete;
		Device(Device&&) = delete;
		Device& operator=(Device&&) = delete;

		~Device() override;

		float getSamplerate() const override;
		uint32_t getInternalLatencyInputToOutput() const override;
		bool isValid() const override;
		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType _type,
			const std::vector<synthLib::SMidiEvent>& _pendingMidi) override;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		uint32_t getChannelCountIn() override;
		uint32_t getChannelCountOut() override;
		bool setDspClockPercent(uint32_t _percent) override;
		uint32_t getDspClockPercent() const override;
		uint64_t getDspClockHz() const override;

		// The relay the BYPASS key and the BYPAS parameter switch
		bool isBypassed() const;

		bool canResetOnTransport() const override { return true; }

	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;
		void resetOnTransport() override;
		// a few seconds: TOTALLY OFF's feedback loop takes them to fall silent, the other programs one or two. The
		// firmware's reload of the program is done in a fraction of it
		uint32_t getResetOnTransportSettleMs() const override { return 4000; }

	private:
		// Intercept Roland RQ1 messages targeting kAddrActiveEditBuffer before they
		// reach the V55 firmware (which doesn't know that address), build a regular
		// program-block DT1 stream from the firmware's actual active edit buffer in
		// V55 RAM, and queue it in m_midiOut. Returns true if _ev was consumed.
		bool interceptActiveEditBufferRequest(const synthLib::SMidiEvent& _ev);

		// Intercept Roland DT1 messages targeting kAddrActiveEditBuffer (the write
		// counterpart of the request above) before they reach the V55 firmware.
		// Reassemble the program-block segments into m_editBufferWrite and, once the
		// final segment completes the block, load it into the live edit buffer via
		// loadEditBufferIntoScratchSlot. Returns true if _ev was consumed.
		bool interceptActiveEditBufferLoad(const synthLib::SMidiEvent& _ev);

		// Intercept a DT1 to kAddrActiveEditBufferName: write the name into the live edit
		// buffer and the scratch slot it was loaded from, which loads nothing again, so the
		// sound does not stop. Returns true if _ev was consumed.
		bool interceptActiveEditBufferName(const synthLib::SMidiEvent& _ev);

		// Stage a 425-byte raw program block in the editor's scratch user slot (User
		// Program 100) and Program-Change into it, so the firmware copies it into the
		// live edit buffer at 0x408 and reprograms the CSP. This is the only reliable
		// full-patch load (algorithm included): a DT1 write to a slot goes through the
		// firmware's nibble-decode and corrupts the slot, and a bare Program Change
		// can't reach programs past PC 127. Shared by setState (project restore) and
		// interceptActiveEditBufferLoad (patch-manager / algorithm-switch load).
		void loadEditBufferIntoScratchSlot(const uint8_t* _rawBlock);

		// V55 RAM address of User Program 1. The user programs follow each other at the patch length.
		std::size_t userSlot1() const;

		// Push front panel Param frames for the mixer parameters Balance, Volume and
		// InputGain into m_midiOut so the host's JUCE parameters can mirror the
		// device's current state. Called from the constructor and from setState.
		void emitPluginOnlyParameters();

		// Tells the editor what the firmware changes in the edit buffer on its own: the delay time a D-330 note sets,
		// the tempo of the MIDI clock, a program it loads, a value it took otherwise than it was sent, an edit a
		// program load overwrote. Looked at after every block.
		void watchEditBuffer(size_t _samples);
		void emitParameter(uint8_t _number, int16_t _value);
		void emitProgram(uint8_t _deviceId, const srv330::ProgramBlock& _block);

		// The state. The program in it is the one that plays once the firmware applied what it has been sent: the
		// edit buffer, or a program load the firmware has not copied in yet, with the parameter edits in the
		// firmware's queue and in _pendingMidi applied
		bool writeState(std::vector<uint8_t>& _state, const std::vector<synthLib::SMidiEvent>& _pendingMidi);

		using LiveOnlyEdits = std::map<uint8_t, int16_t>;	// parameter number -> value

		// A message on its way to the firmware applied to _program, _editBufferWrite and _liveOnly like the
		// firmware and the device will. True if it changed the program
		bool applyPending(const synthLib::SysexBuffer& _sysex, srv330::ProgramBlock& _program,
			std::array<uint8_t, srv330::kProgramBlockStride>& _editBufferWrite, LiveOnlyEdits& _liveOnly) const;

		// The firmware applies these parameters only from a live edit, its program load ignores them: the SDE-330's
		// Pre Delay of the Mono Non-linear algorithms (the controller sends it again after a reload, see
		// Controller::resendLiveOnlyEdits)
		bool isLiveOnlyParam(uint8_t _param) const;
		// A program load keeps the live-only edits the program has itself, with the same value: the controller's
		// reload of the program that is being edited
		void keepLiveOnlyEditsOf(const srv330::ProgramBlock& _program, LiveOnlyEdits& _liveOnly) const;

		// After a restore loaded the program: the live-only edits, then the BYPASS key
		void finishRestore();
		void restoreBypass(size_t _samples);

		std::vector<Rom> m_allRoms;
		Rom m_rom;

		std::unique_ptr<v55::Machine> emu;
		// The 330-series wiring around the bare CPU core: CSP windows, LCD,
		// meter latches and panel ports.
		std::unique_ptr<Board> board;
		std::unique_ptr<CSPDispatcher<CSPVariantSDE>> csp0;
		std::unique_ptr<CSPDispatcher<CSPVariantSDE>> csp1;

		bool pauseRecomp0 = false;
		bool pauseRecomp1 = false;

		uint16_t m_downButtons = 0;

		// Set whenever any MIDI reaches the device in sendMidi (external host/physical
		// input AND the editor's own traffic). readMidiOut emits one MidiActivity pulse
		// per block while set, which drives the editor's MIDI-activity LED.
		bool m_midiActivity = false;

		uint8_t prev_p4 = 0;
		uint16_t prev_galeds = 0;

		// Per-block peak amplitude per channel, held with a release decay so the
		// LED meter eases down instead of snapping off the moment audio quietens.
		// Each per-sample max grabs new peaks instantly (fast attack); each emit
		// scales the held value by kMeterDecayPerEmit (slow release).
		float m_meterPeakL = 0.0f;
		float m_meterPeakR = 0.0f;
		uint32_t m_meterSampleCounter = 0;
		// ~23 ms at 44.1 kHz — enough to keep the LED meter visually smooth without
		// spamming the host with 200+ messages/sec. We always send the worst-case
		// peak observed in the window rather than averaging it away.
		static constexpr uint32_t kMeterSamplesPerEmit = 1024;
		// Multiplicative release per emit window. 0.85 ≈ -7 dB per emit ≈ -300 dB/s
		// (no, but in practice ~-30 dB/s once the peak settles). Lower = faster
		// decay; raise to ~0.95 for a slower, more analogue VU feel. Setting to
		// 0.0f reverts to the original instant-reset behaviour.
		static constexpr float kMeterDecayPerEmit = 0.85f;

		void emitLcdText();
		hwLib::Hd44780 m_lcd;
		std::optional<std::array<uint8_t, srv330::kRomNameSize>> m_lcdNameBeforeRename;

		synthLib::FrontPanelTransport m_frontPanel;
		std::vector<synthLib::SMidiEvent> m_midiOut;

		// Assembles raw bytes coming out of the V55 firmware's UART into MIDI events that
		// the host can consume.
		synthLib::MidiBufferParser m_v55MidiOutParser{synthLib::MidiEventSource::Device};

		// Reassembly buffer for an incoming kAddrActiveEditBuffer write — the plugin-
		// internal "load this program block into the edit buffer" stream. DT1 segments
		// are copied in at their addressed offset as they arrive; once the block is
		// complete it is decoded and loaded. Sized to one full program block.
		std::array<uint8_t, srv330::kProgramBlockStride> m_editBufferWrite{};

		// Holds the dry signal back to the DSP path's latency, and the whole output back to
		// the extra latency the plugin reports to the host. See processAudio.
		synthLib::DelayLine<2> m_dryAlign;
		synthLib::DelayLine<2> m_outputDelay;

		// SysEx goes to the firmware one message at a time, see pumpSysex().
		void queueSysex(const synthLib::SMidiEvent& _ev);
		void pumpSysex();
		uint16_t readRam16(uint32_t _addr) const;

		enum class SysexGate : uint8_t
		{
			Idle,			// the next message may go out once the firmware is ready
			WaitHandoff,	// sent, waiting for the parser to take it over and mark itself busy
			WaitDone		// the firmware is applying it
		};
		void setSysexGate(SysexGate _gate);

		std::deque<synthLib::SMidiEvent> m_sysexQueue;
		uint32_t m_sysexReadyFlag = 0;		// linear RAM address of the firmware's "SysEx handler idle" word, 0 = not found
		SysexGate m_sysexGate = SysexGate::Idle;
		uint32_t m_sysexGateSamples = 0;

		// The V55 is clocked from a 12.5 MHz crystal; one state is one crystal period. See processAudio.
		static constexpr uint64_t kMcuStatesPerSecond = 12500000;
		static constexpr uint64_t kDeviceSamplerate = 44100;
		uint64_t m_mcuStateRemainder = 0;	// fraction of a state, in 1/44100
		int64_t m_mcuStateBalance = 0;		// states owed to the MCU, negative after an overshoot

		State state;

		// A program load the firmware has not copied into the edit buffer yet, see loadEditBufferIntoScratchSlot
		std::optional<std::vector<uint8_t>> m_pendingLoad;
		uint32_t m_pendingLoadSamples = 0;

		// see watchEditBuffer: the edit buffer as the editor knows it, and the parameters the editor sent while the
		// firmware applies them, which are not told back unless the firmware ends up with another value
		struct EditorEdit
		{
			int16_t value;
			uint64_t until;		// m_watchSamples
		};
		std::vector<uint8_t> m_editShadow;
		std::map<uint8_t, EditorEdit> m_editorEdits;
		uint64_t m_watchSamples = 0;
		// The message pumpSysex gave the firmware last, until the firmware applied it
		synthLib::SysexBuffer m_inFlight;
		uint32_t m_inFlightSamples = 0;

		LiveOnlyEdits m_liveOnly;

		// A restore waits for the firmware to load the program, then sends the live-only edits and sets BYPASS
		uint32_t m_restoreSamples = 0;
		std::optional<bool> m_restoreBypass;	// until the relay is that, or the key was tried often enough
		uint32_t m_restoreKeySamples = 0;
		uint32_t m_restoreKeyPresses = 0;
		bool m_restoreKeyDown = false;

		// Reset on play: resetOnTransport() has the firmware load the program again. NOT hardware: from the moment
		// its upload to a CSP starts until it ends, that CSP's working memory is zero and the CSP stands still, so
		// the old program writes nothing into it and the program starts as from power-on: its LFOs restart. Held
		// past the end of the upload, the CSP would miss what the firmware seeds after it. Armed for
		// kReloadArmSamples, so a reload that never comes cannot stop a CSP later on.
		void updateReloadHold(size_t _csp);
		static constexpr uint32_t kReloadArmSamples = 44100;	// one second
		uint32_t m_reloadArmed = 0;	// samples left, 0 = not armed
		std::array<bool, 2> m_cspLoadMode{};
		std::array<bool, 2> m_reloadHold{};
		std::array<bool, 2> m_reloadDone{};	// the CSP took its reload, a second upload is not ours
	};
}
