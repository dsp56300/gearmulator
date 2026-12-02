#pragma once

// Boss SE-70 board — synthLib::Device wrapping the H8/510 MCU and the
// CSP DSP. Owns:
//
//   * the H8 MCU (`Ol3sMcu`)         — firmware ROM, SRAM, ports, SCI2
//   * the CSP dispatcher              — DSP program execution
//   * MIDI bridge state               — TX byte → SMidiEvent assembly,
//                                       host SMidiEvent → SCI2 RX bytes
//   * front-panel button / LED state  — settable from the host
//
// Public API is split into:
//
//   1. synthLib::Device overrides   — process(), getState(), etc.
//   2. SE-70 host helpers           — loadRomFromFile(), setButtons(),
//                                     leds(), encoderTrigger(), lcd()

#include "synthLib/hostRateBridge.h"
#include "ol3sanalogio.h"
#include "ol3sdistortion.h"
#include "pitch_comparator.h"
#include "frontPanel.h"
#include "ol3sfactorypresets.h"
#include "ol3sstate.h"
#include "ol3sliveedit.h"
#include <deque>

#include "synthLib/delayLine.h"
#include "synthLib/device.h"

#include "custom_chips/csp/csp.h"

#include "synthLib/midiBufferParser.h"

#include "hardwareLib/hd44780.h"

#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace boss
{
	class Ol3sMcu;

	class Ol3s : public synthLib::Device
	{
	public:
		Ol3s();
		Ol3s(const synthLib::DeviceCreateParams& _params);
		~Ol3s() override;

		Ol3s(const Ol3s&) = delete;
		Ol3s& operator=(const Ol3s&) = delete;
		Ol3s(Ol3s&&) = delete;
		Ol3s& operator=(Ol3s&&) = delete;

		// ---- synthLib::Device overrides ----
		float getSamplerate() const override { return m_hostRate > 0 ? m_hostRate : m_samplerate; }
		bool followsHostSamplerate() const override { return true; }
		bool canResetOnTransport() const override { return true; }
		bool setSamplerate(float _rate) override;
		uint32_t getInternalLatencyInputToOutput() const override
		{
			return m_hostRate > 0 ? m_host32.latencySamples() : 0;
		}
		void getDynamicSamplerates(std::vector<float>& _dst) const override
		{
			if (m_hostRate <= 0)
				_dst.insert(_dst.end(), {32000.0f, 48000.0f});
		}
		bool     isValid() const override;
		bool     getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool     setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType _type,
			const std::vector<synthLib::SMidiEvent>& _pendingMidi) override;
		uint32_t getChannelCountIn() override  { return 2; }
		uint32_t getChannelCountOut() override { return 2; }
		bool     setDspClockPercent(uint32_t _percent) override { (void)_percent; return false; }
		uint32_t getDspClockPercent() const override { return 100; }
		uint64_t getDspClockHz() const override { return 12'000'000; }	// H8/510 system clock

		// ---- SE-70 host helpers ----

		// Front-panel buttons. Active-high bitmap, low byte → port 5,
		// bit 8 → port 6 bit 0 (encoder push).
		void     setButtons(uint16_t _btns);
		uint16_t buttons() const { return m_buttons; }

		// LED bank (port 4 bits 0..2). Live-updated by the firmware; the
		// host samples it each frame.
		uint8_t  leds() const;

		// Pulse a CW (true) / CCW (false) encoder rotation on IRQ1 / IRQ2.
		// Auto-clears after ~3000 emulator cycles.
		void     encoderTrigger(bool _clockwise);

		// For recognized ROMs, write the signed encoder delta directly. The IRQ fallback accepts one step about every 28 ms.
		void     turnEncoder(bool _clockwise);

		// INPUT volume: the front-panel knob position [0, 1], turned into
		// IC19's gain through the pot's taper (ol3s::inputVolumeGain). Also
		// settable with a front panel Param frame (frontPanel::ParamInputVolume) and
		// persisted as part of the device state.
		void     setInputVolume(float _knob);

		// Replay the SE-70 factory-reset key sequence: hold VALUE through
		// power-on, tap PARAMETER◄, then tap WRITE, then power-cycle and
		// boot. Steps the emulator forward through each phase synchronously,
		// so on return the firmware has written the factory defaults to SRAM
		// and is on the play screen, and the session mirror is filled.
		// Blocks for ~15 s of emulated time.
		void     factoryReset(bool guitarMode = false);

		// Internal LCD model, the editor gets it as front panel frames
		hwLib::Hd44780&       lcd()       { return m_lcd; }
		const hwLib::Hd44780& lcd() const { return m_lcd; }

		// CSP accessor — used by the test console and tests.
		auto&       cspDispatcher()       { return *m_csp; }
		const auto& cspDispatcher() const { return *m_csp; }

		// MCU accessor (RAM peeks from tests).
		Ol3sMcu&       mcu()       { return *m_mcu; }
		const Ol3sMcu& mcu() const { return *m_mcu; }

	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;
		void resetOnTransport() override;
		// the firmware's reload of the patch (sysex, upload) takes up to a fifth of it, every factory preset is
		// silent after one more second
		uint32_t getResetOnTransportSettleMs() const override { return 2000; }
		void resetOnTransportSettled() override;

	private:
		void initializeWiring();
		bool sendMidiDirect(const synthLib::SMidiEvent& _event);
		void serviceEditQueue();
		void runMcu(uint64_t _target);
		void recoverLiveEdit();
		bool mirrorEvent(ol3s::State& _state, const synthLib::SMidiEvent& _event) const;
		bool writeState(std::vector<uint8_t>& _destination, const ol3s::State& _state, float _volume) const;
		std::unique_ptr<ol3s::LiveEditCall> m_liveEdit;
		struct QueuedEdit
		{
			synthLib::SMidiEvent event;
			uint64_t revision = 0;
			bool snapshot = false; // Overloaded consecutive live edits -> native DT1 + SCR.
		};
		static constexpr size_t kMaxLiveEdits = 64;
		std::deque<QueuedEdit> m_editQueue;
		std::array<uint64_t, ol3s::State::kTemporaryWindow> m_temporaryRevision{};
		uint64_t m_editRevision = 0, m_activeEditRevision = 0;
		size_t m_tailLiveEdits = 0;
		void queueEdit(const synthLib::SMidiEvent& _event, bool _live);
		void popEdit();
		bool collapseEditTail();
		uint64_t m_wireQuietAfter = 0;
		uint64_t m_editWaitStart = 0;
		uint64_t m_recoveryUntil = 0;
		uint32_t m_editSequence = 0;
		bool m_holdStateReplies = false;
		bool m_refreshAfterEdits = false;

		// One sample of the SE-70's CSP audio path: feeds the dry
		// input to the pitch comparator, drives the H8 forward by
		// one audio sample's worth of wall-clock cycles (count
		// derived from kH8ClockHz / sample rate), runs the CSP
		// program, and emits one stereo sample. `_inL` / `_inR` are
		// normalized [-1, 1]; outputs the same.
		void processSample(float _inL, float _inR, float& _outL, float& _outR);

		// Runs the power-on boot offline through the regular audio path. The
		// firmware shows its splash screens for 3.3 s before the play screen
		// is up and it has answered the board's own state requests.
		static constexpr float kBootSeconds = 5.0f;
		void bootOffline();

		std::unique_ptr<Ol3sMcu>                       m_mcu;
		std::unique_ptr<CSPDispatcher<CSPVariantOl3s>> m_csp;

		uint16_t m_buttons {0};
		float    m_inputVolume {ol3s::kInputVolumeUnity};
		float    m_inputGain {1.0f};	// from m_inputVolume

		// Off-chip analog distortion (input buffer -> VCA -> diode
		// clipper -> zener clipper, switched by DS GAIN / OD ON). The
		// CSP feeds it the pre-clipper sample + drive control via two
		// of its output slots; we run the SPICE-table circuit model and
		// route the result back into the CSP's right input. All filter
		// state lives inside ol3sdistortion; this class only handles the
		// CSP wiring and the volt <-> 24-bit domain conversion.
		ol3sdistortion m_dist;

		// Input pre-emphasis and the output stage (IC23 de-emphasis summer,
		// coupling network), see ol3sanalogio.h.
		ol3s::AnalogIo m_analogL, m_analogR;

		// Holds the output back by the extra latency the plugin reports to the
		// host. See processAudio.
		synthLib::DelayLine<2> m_outputDelay;

		// Distortion-return coupling: IC20 pin 7 -> C111 10u -> (100k to
		// ground) -> routing MOSFET -> 3.9k -> ADC input virtual ground
		// (2.7k feedback = the measured 0.670 gain). The cap against
		// 100k || 3.9k makes a ~4.2 Hz high-pass that blocks the clipper's
		// DC from reaching the CSP.
		double m_odRetHpState {0.0};

		double m_odRetHpB {0.0};

		// Pitch-detection front-end. Schmitt-triggered comparator on the
		// dry input; its output is wired to the H8's FTI1 pin so FRT1
		// input-capture sees one edge per audio period. The firmware
		// turns those captures into a frequency reading.
		PitchComparator m_pitchComparator;

		// Wall-clock H8 cycle target — accumulated each audio sample
		// from the system clock / sample rate. We step the H8 until
		// m_mcu->cycles() reaches this value, keeping on-chip timers
		// (FRT capture/compare, baud rates) calibrated to real time.
		double m_h8CyclesTarget {0.0};

		// Inbound MIDI assembly: SCI2 TX bytes from the firmware get
		// pushed into this parser, which surfaces complete MIDI events
		// in readMidiOut().
		synthLib::MidiBufferParser m_midiOutParser{synthLib::MidiEventSource::Device};

		// Internal LCD model. MCU writes are forwarded into this model.
		// Change callbacks fan out to
		// emit LCD-CG-RAM / LCD-DD-RAM SysEx onto m_pendingMidiOut.
		hwLib::Hd44780 m_lcd;

		// Buttons, encoder and INPUT knob from the editor
		synthLib::FrontPanelTransport m_frontPanel;

		// SysEx events queued by LCD change callbacks (or other internal
		// emitters). Drained into the host's MIDI-out vector each
		// readMidiOut() call.
		std::vector<synthLib::SMidiEvent> m_pendingMidiOut;

		// Front-panel LED state pushed to the editor: firmware LED bits 0..2
		// (see leds()), computed input-overload bits (b3 = L, b4 = R), and the
		// EFFECT-on state (b5, from P3DR — the encoder-push toggle). The overload
		// LEDs are not firmware-driven on the real SE-70 (the H8 ADC has no audio
		// channel) — the hardware lights them from a peak detector on IC16a,
		// which processSample() feeds with the modelled input stage. Emitted on
		// change; a freshly-opened editor re-syncs via emitFullState(). Hold
		// counters stand in for C130's decay.
		uint8_t m_lastLedState {0xff};	// sentinel → force first emit
		int     m_overloadHoldL {0};
		int     m_overloadHoldR {0};
		double  m_overloadPeakL {0.0};	// positive input peak this block, ADC full-scale units
		double  m_overloadPeakR {0.0};

		// Auto-EXIT: the firmware accepts temp-buffer DT1 writes only while the
		// panel shows the play screen (bit 0 of the firmware-specific RAM mode
		// flag). When a host DT1 arrives while an edit/menu page is
		// open, we hold it (and everything after it, to preserve ordering) and
		// press EXIT — like a user would — until the play screen is back, then
		// deliver. See updateAutoExit().
		static constexpr uint8_t  kSysexModePlayScreen  = 0x01;	// temp buffer writes accepted
		static constexpr uint8_t  kSysexModeBulkLoad    = 0x02;	// Bulk Load standby: patch memory / System writes accepted
		static constexpr uint16_t kAutoExitButtonMask   = 1u << 7;	// EXIT (Ol3sButtons layout)
		static constexpr int      kAutoExitPressSamples   = 640;	// 20 ms @ 32 kHz
		static constexpr int      kAutoExitReleaseSamples = 960;	// 30 ms @ 32 kHz
		static constexpr int      kAutoExitMaxAttempts    = 8;

		void updateAutoExit(size_t _samples);

		// The same mode flag drives a UI feature: the editor's inline patch
		// rename is only offered while the panel is on the play screen (the
		// firmware would drop the name DT1 anywhere else). Published to the
		// editor as a PanelMode message, emitted on change and on RequestState.
		uint8_t computePanelModeByte() const;
		void    updatePanelMode();
		uint8_t m_lastPanelMode {0xff};	// sentinel → force first emit

		std::vector<std::vector<uint8_t>> m_pendingHostSysex;
		int m_autoExitPhase {0};		// 0 = released, 1 = pressed
		int m_autoExitCountdown {0};	// samples until the next phase change
		int m_autoExitAttempts {0};

		// Session state, protocol-native — see ol3sstate.h. The firmware's
		// RAM is never persisted: a saved session is the temp record + the
		// System Function block as DT1s, plus the INPUT volume frame.
		std::optional<ol3s::FactoryPresets> m_factoryPresets;	// record sizing for the mirror
		ol3s::State m_state;

		void initState();

		// Deliver a host-originated sysex to the firmware, behind anything the
		// auto-EXIT logic is still holding back so ordering is preserved.
		void queueHostSysex(const uint8_t* _data, size_t _size);

		// Hand one complete message to the firmware's SCI2 RX. A DT1 into the
		// System area only lands while the firmware is in Bulk Load standby
		// (a utility menu page); since a plugin cannot navigate there for
		// every utility edit or session restore, the standby flag is raised
		// around the delivery and dropped again once the firmware had time
		// to consume it — the counterpart of the auto-EXIT above.
		void deliverToFirmware(const uint8_t* _data, size_t _size);
		void updateBulkLoadOverride(size_t _samples);

		static constexpr int kBulkLoadHoldSamples = 32000 * 250 / 1000;	// 250 ms
		bool m_bulkLoadOverride {false};	// we set the flag, so we clear it
		int  m_bulkLoadHold {0};

		// The mirror only sees sysex, but the panel edits the firmware's
		// record directly. Every patch apply / parameter edit writes the CSP
		// window, and every menu page returns to the play screen; both are
		// taken as "something may have changed" and, once the firmware has
		// settled, answered with an RQ1 for the temp record (and the System
		// block on a play-screen return, where the utility menus live). The
		// firmware's reply refreshes the mirror — and the editor.
		void updateStateRefresh(size_t _samples);

		static constexpr int kStateRefreshDelaySamples = 32000 * 150 / 1000;	// 150 ms of firmware silence
		bool m_cspWritten {false};

		// Host transport reset clears and holds CSP working memory during the patch upload to restart its LFOs.
		// Release the CSP on the first coefficient write after upload so firmware oscillator seeds take effect.
		// Later writes can still vary by a few samples. The arm timeout cancels a reset if the upload never starts.
		void updateReloadHold();
		void releaseReloadHold();
		static constexpr int kReloadArmSamples = 32000;	// one second
		static constexpr uint16_t kCspCoefficientsEnd = 0x800;	// CSP host offsets below are CRAM
		int  m_reloadArmed {0};	// samples left, 0 = not armed
		bool m_reloadHold {false};
		bool m_reloadUploaded {false};	// held, the upload is done: the firmware's first coefficient releases
		bool m_reloadRelease {false};	// with the next sample
		int64_t m_reloadRunSamples {-1};	// CSP samples since the release, < 0 = no reload this play
		bool m_cspLoadMode {false};
		bool m_lastPlayScreen {false};
		bool m_stateRefreshSystem {false};
		int  m_stateRefreshCountdown {-1};	// <0 = idle

		// Active CSP sample rate (32/48 kHz output slot pair), from the
		// firmware's clock select — see updateCspOutputRate().
		void updateCspOutputRate();
		void updateSampleRate(float _rate);
		void processConverterSample(double _preL, double _preR, double& _wetL, double& _wetR);
		void processHostAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples);
		synthLib::HostRateBridge<2> m_host32, m_host48;
		synthLib::DelayLine<2, double> m_hostDryDelay;
		float m_hostRate = 0;
		float m_samplerate {32000.0f};
		// Firmware bytes change only on load. Plugin::process queries this every host block.
		bool m_valid = false;
		uint8_t computeLedByte() const;
		void sendLeds(uint8_t _state);
		void sendLcdText();
		void sendLcdCursor();
		void    updateLedState(size_t _samples);
		void    emitFullState();	// re-emit LCD + LEDs on editor connect (RequestState)
	};
}
