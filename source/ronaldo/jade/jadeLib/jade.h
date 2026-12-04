#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "custom_chips/csp/csp.h"
#include "analog_path.h"
#include "custom_chips/ep/ep_emulator.h"
#include "firmwareHacks.h"
#include "isp_device.h"
#include "jadetypes.h"
#include "rom.h"
#include "sysexRemoteControl.h"
#include "custom_chips/tvf/tvf_emulator.h"

#include "cpu/h8500/machine.hpp"
#include "hardwareLib/sed1335.h"

#include "baseLib/event.h"

#include "synthLib/midiBufferParser.h"
#include "synthLib/midiControllerThinner.h"
#include "synthLib/midiRateLimiter.h"
#include "synthLib/midiTypes.h"

namespace jadeLib
{
	// The EP and TVF gate arrays live in custom_chips under their own
	// namespaces; the rest of this header refers to them unqualified.
	using epLib::EPEmulator;
	using tvfLib::TVFEmulator;

	namespace fw
	{
		enum class PlayMode : uint8_t;
		class UiDriver;
	}

	// The ROMs of a board: the firmware and the PCM the EP addresses. Nothing
	// writes to them, so the units of a stack share one set.
	struct BoardRoms
	{
		// _firmware = 512 KiB H8/570 program ROM; _waveRom = de-scrambled 6 MiB
		// internal PCM (EP banks 0-5). _expansions = optional removable wave
		// expansions (PCM card -> bank 6, exp board -> bank 8); when present the
		// board reports them on the firmware's presence port.
		BoardRoms(const std::vector<uint8_t>& _firmware, const std::vector<uint8_t>& _waveRom,
		          const std::vector<ExpansionRom>& _expansions = {});

		static constexpr uint32_t FirmwareSize = 0x80000;	// 512 KiB

		std::vector<uint8_t> firmware;	// CPU byte order, padded to FirmwareSize
		std::vector<uint8_t> pcm;		// internal banks 0-5 + any expansion at its bank, a power-of-two span

		// A valid removable wave expansion is fitted (drives the firmware presence
		// ports P9/P11).
		bool pcmCardPresent = false;
		bool srJvPresent    = false;

		// Both the firmware and the internal wave ROM are there
		bool valid = false;
	};

	// The place of a board in a stack: several units that get the same
	// input and whose outputs are summed, for more voices. The firmware's
	// Stack setting (fw::StackAddr) makes every unit play its share of the
	// notes; the board holds it at its place for as long as it runs,
	// whatever the System Setup page is told, and its firmware does not send
	// what it receives on to MIDI out (fw::StackThruBranchAddr). A single
	// unit keeps the setting the firmware has, with all it does.
	//
	// The first unit is the one the editor talks to. Every further one is a
	// follower: it takes the same MIDI and panel input, since the panel
	// plays notes and changes memory as well (Preview, ROM Play, a patch
	// selected with the dial), but only its audio is used. It sends
	// nothing: no LCD and LED frames, no live records, no MIDI out. It leaves
	// out Preview, the one thing on the panel that plays on every unit in
	// full: the demo songs of ROM Play share their notes like MIDI does.
	struct BoardConfig
	{
		uint32_t stackUnits  = 1;	// 1..g_stackMaxUnits
		uint32_t stackNumber = 1;	// 1..stackUnits

		bool isFollower() const { return stackNumber > 1; }
	};

	// =====================================================================
	// Jade — the JD-990 board
	// =====================================================================
	//
	// H8/570 control CPU with its ISP co-processor, the EP tone generator,
	// the TVF filter chip, two CSP effect DSPs and a SED1335 graphic LCD. One
	// object owns the whole machine; the host drives it with renderSample(),
	// one call per audio frame.
	//
	// The CPU is the cached threaded-code core in cpu/h8500 (an
	// h8500::Machine: bus, CPU, scheduler and the H8/570's on-chip
	// peripherals). The board hangs its own devices off that bus and every
	// timed service (the ISP, the peripherals) runs on the machine's
	// scheduler, so the CPU executes in slices instead of one instruction at
	// a time. Memory map (20-bit physical):
	//
	//   page 0   0000-7FFF  firmware ROM (low 32 KiB)
	//            8000-F67F  battery SRAM (the same 64 KiB as page 8)
	//            F680-FE7F  on-chip RAM, FE80-FF7F register field (ISP DR file at FEC0)
	//            FF80-FFFF  battery SRAM
	//   page 1-7            firmware ROM
	//   page 8              battery SRAM
	//   page E              EP register file (< 0080), TVF (4000-407F), SRAM (>= 8000)
	//   page F              CSP1 (< 4000), CSP2 (< 8000), LCD data A000 / command A002
	class Jade
	{
	public:
		using SampleFrame = std::pair<int32_t, int32_t>; // left, right
		using State = h8500::Cpu::Regs;	// r[8], pc, sr, cp, dp, ep, tp, br

		using Config = BoardConfig;

		explicit Jade(std::shared_ptr<const BoardRoms> _roms, const Config& _config = {});

		// A single unit with ROMs of its own, see BoardRoms
		Jade(const std::vector<uint8_t>& _firmware, const std::vector<uint8_t>& _waveRom,
		      const std::vector<ExpansionRom>& _expansions = {});
		~Jade();

		Jade(const Jade&) = delete;
		Jade& operator=(const Jade&) = delete;

		void addMidiEvent(const synthLib::SMidiEvent& _event);

		void readMidiOut(std::vector<synthLib::SMidiEvent>& _events);

		// Advance the emulator (H8 + ISP) by exactly one audio sample and return
		// the stereo frame -- the whole chain runs in lockstep with the CPU, one
		// frame per call.
		SampleFrame renderSample();

		bool isValid() const { return m_valid; }

		// Audio input (the Jade FX plugin): the input frame plays through the
		// effects as two voices panned hard left / right, on SynthBus lanes
		// g_inputLaneL / g_inputLaneR. Their CSP1 mix coefficients are pinned
		// against every firmware write, but the lanes still belong to EP voices
		// 18/19, so nothing may play notes meanwhile (Device keeps MIDI away).
		void setAudioInputEnabled(bool _enabled);

		// The input for the next renderSample(), as 24-bit CSP SynthBus words
		// (BoardThread calls this before every sample).
		void setInput(const SampleFrame& _frame) { m_input = _frame; }

		// Post-DAC analog output path (see m_analogPath). Off by default; safe to
		// call from any thread while the board renders.
		void setAnalogEmulation(const bool _enabled) { m_analogEnabled.store(_enabled, std::memory_order_relaxed); }
		bool getAnalogEmulation() const { return m_analogEnabled.load(std::memory_order_relaxed); }

		// Reporting latency of the analog path when it is enabled: its HF stage is
		// a linear-phase FIR, so it delays the output by half its length.
		uint32_t analogLatencySamples() const
		{
			return getAnalogEmulation() ? static_cast<uint32_t>(m_analogPath[0].latencySamples()) : 0;
		}

		// The device's own sample clock, i.e. what paces the MIDI-in rate limiter
		// and the firmware UI driver. Note it is already non-zero
		// after construction — the ctor renders the boot sequence.
		uint64_t samplesRendered() const { return m_samplesRendered; }

		// Front-panel input. Button index = jadeLib::Button (SysexRemoteControl
		// transport); encoder = the alpha dial (one detent per call).
		void setButton(uint32_t _button, bool _pressed);
		void setEncoder(bool _clockwise);

		// Editor-origin button events (the SysexRemoteControl transport). Unlike
		// setButton this enforces a minimum EMULATED time between the edges of a
		// key: editor taps are timed in wall-clock (a ~30 ms juce::Timer
		// release), which host scheduling can shrink to almost nothing in
		// emulated samples — and the ISP swallows a scan edge while ISF3 is
		// still pending, so a press+release the firmware slept through never
		// happened at all (the flaky "button click does nothing"). Queued edges
		// are applied by processRemoteButtons() once the gap allows, so every
		// remote tap holds the contact at least as long as fw::UiDriver's own
		// proven taps. Presses and releases are only ever delayed, never
		// dropped, so held buttons (Inc/Dec repeat) still work.
		void remoteButton(uint32_t _button, bool _pressed);

		// Re-emit the complete LCD + LED state on the next readMidiOut, e.g. when
		// an editor (re)connects and needs to sync a blank display. Also invoked
		// by the RequestState remote command.
		void requestFullState() { m_emitFullState = true; }

		// Publish the temporary patch as Internal-source DT1s on the next readMidiOut. SRAM is read on the board
		// thread for both explicit requests and throttled front-panel updates.
		bool emitTempPatch(bool _panelOrigin);

		// Reproduce the firmware's Factory Preset init on a fresh (empty) battery
		// SRAM, headless, by sequencing the real F6/F5 key presses on a fixed
		// sample timeline (no firmware-internal SRAM state is polled — see the
		// definition). Runs the emu as fast as possible; leaves the board at the
		// normal play screen with a valid patch memory. Called once at
		// construction (we don't persist SRAM).
		void runFactoryReset();

		// Warm-boot the firmware into a play mode: seed saved_play_mode (SRAM
		// 0xCCD5) and pull a power-on reset with the battery SRAM intact. The
		// firmware restores its mode from that byte on its own, so no panel keys
		// are involved and a valid SRAM boots with no prompt to answer.
		// Headless and blind-timed like runFactoryReset().
		//
		// The caller replays the mirrored state afterwards (a Rhythm boot
		// rewrites the temp-patch window, so temp records must never be
		// trusted to survive a reboot) and must not have MIDI in flight.
		// Returns false if the firmware did not come up in the requested mode.
		bool bootIntoMode(fw::PlayMode _mode);

		hwLib::SED1335&       lcd()       { return m_lcd; }
		const hwLib::SED1335& lcd() const { return m_lcd; }

		// Lit state of a front-panel LED (firmware-written lamp bytes in SRAM).
		bool led(Led _led) const
		{
			const LedPos p = g_ledMatrix[static_cast<uint8_t>(_led)];
			return ((m_sram[g_ledSramBase + p.byte] >> p.bit) & 1) != 0;
		}

		// The 64 KiB battery SRAM (page 8).
		std::vector<uint8_t>&       sram()       { return m_sram; }
		const std::vector<uint8_t>& sram() const { return m_sram; }

		ISPDevice& isp() { return m_isp; }

		// The firmware puts an edit into the sound only from a task that runs every
		// 80 ms, at a lower priority than the work every edit causes: ~25 ms of rebuild
		// for a DT1, one parameter as much as a whole patch, ~14 ms for a turn of the
		// VALUE encoder. Edits coming faster than that work takes keep the CPU busy for
		// good, that task never runs, and the sound stops following while the display
		// does. So the next parameter DT1 or encoder step waits until the firmware
		// digested the last input: it went to sleep with nothing left in its RX ring and
		// the encoder step taken. Encoder steps add up meanwhile and go in one step.
		void beginFirmwareDigest();
		bool firmwareDigested() const;

		// The two CSP effect DSPs: 0 = CSP1 (SynthBus voice mix), 1 = CSP2 (ERAM).
		CSPDispatcher<CSPVariantJade>& csp(const int _chip) { return m_csp[_chip]; }

		// The EP tone generator. Public for the ISP: its bus-master bursts go
		// through the shared host port and must put the CPU's selector /
		// byte-staging back afterwards (EPEmulator::saveHostPort).
		EPEmulator& ep() { return m_ep; }

		// UI augmentation (screen jumps, click-to-focus, drag edits) — see
		// firmwareHacksUi.h.
		fw::UiDriver& ui() { return *m_ui; }

		// The H8/570 machine: bus, CPU, scheduler and on-chip peripherals.
		h8500::Machine&       machine()       { return m_machine; }
		const h8500::Machine& machine() const { return m_machine; }

		// CPU registers, valid between renderSample() calls (and at every
		// instruction boundary while the UI driver single-steps).
		const State& state() const { return m_machine.cpu().regs(); }
		// Elapsed phi states.
		uint64_t cycles() const { return m_machine.now(); }

		// Run a firmware near-subroutine synchronously in a hijacked context:
		// registers snapshotted, private red-zone stack below the live SP,
		// maskable interrupts held off, a sentinel return address pushed, then
		// the core stepped until the callee RTSes onto it. Memory side effects
		// (SRAM, the LCD shadow) are the point; register state is fully
		// restored. If the callee raises a TRAPA (kernel call — unsafe in a
		// hijacked context: the RTOS could context-switch and save the
		// synthetic frame into a task TCB), the call aborts and rolls back.
		bool hostCall(uint8_t _cp, uint16_t _pc, uint16_t _r0, uint8_t _dp, uint8_t _ep);

		// The board's bus, as the CPU sees it (the ISP bus-master path and the
		// firmware introspection helpers use these).
		uint8_t  read8(uint32_t _addr) { return m_machine.bus().read8(_addr); }
		void     write8(uint32_t _addr, uint8_t _val) { m_machine.bus().write8(_addr, _val); }
		uint16_t read16(uint32_t _addr) { return m_machine.bus().read16(_addr); }
		void     write16(uint32_t _addr, uint16_t _val) { m_machine.bus().write16(_addr, _val); }

		// Push one MIDI byte into the SCI receiver (the wire).
		void sciReceive(uint8_t _byte) { m_machine.sci(0).receive_byte(_byte); }

	private:
		static constexpr uint32_t RomSize  = BoardRoms::FirmwareSize;
		static constexpr uint32_t SramSize = 0x10000;		// 64 KiB battery SRAM

		// The battery SRAM as a bus device (page 8, mirrored into page 0 and
		// page E), page E (EP / TVF) and page F (CSPs / LCD).  The SRAM stays a
		// plain vector so the firmware introspection helpers can read it.
		struct SramDevice final : emu::Device
		{
			explicit SramDevice(std::vector<uint8_t>& _m) : mem(_m) {}
			uint8_t read8(uint32_t _a) override { return mem[_a & 0xffff]; }
			void write8(uint32_t _a, uint8_t _v) override { mem[_a & 0xffff] = _v; }
			uint16_t read16(uint32_t _a) override
			{
				const uint32_t o = _a & 0xffff;
				return static_cast<uint16_t>((mem[o] << 8) | mem[(o + 1) & 0xffff]);
			}
			void write16(uint32_t _a, uint16_t _v) override
			{
				const uint32_t o = _a & 0xffff;
				mem[o] = static_cast<uint8_t>(_v >> 8);
				mem[(o + 1) & 0xffff] = static_cast<uint8_t>(_v);
			}
			std::vector<uint8_t>& mem;
		};
		struct PageE final : emu::Device
		{
			explicit PageE(Jade& _b) : board(_b) {}
			uint8_t read8(uint32_t _a) override { return board.pageERead(static_cast<uint16_t>(_a)); }
			void write8(uint32_t _a, uint8_t _v) override { board.pageEWrite(static_cast<uint16_t>(_a), _v); }
			Jade& board;
		};
		struct PageF final : emu::Device
		{
			explicit PageF(Jade& _b) : board(_b) {}
			uint8_t read8(uint32_t _a) override { return board.pageFRead(static_cast<uint16_t>(_a)); }
			void write8(uint32_t _a, uint8_t _v) override { board.pageFWrite(static_cast<uint16_t>(_a), _v); }
			Jade& board;
		};
		// The v1.05 DT1 router can write its receive status over the task-5 reload byte. Redirect only that write to page-8 SRAM.
		struct RamHook final : emu::Device
		{
			explicit RamHook(Jade& _b) : board(_b) {}
			uint8_t read8(uint32_t _a) override { return mem[_a & 0x7f]; }
			void write8(uint32_t _a, uint8_t _v) override;
			Jade& board;
			uint8_t mem[0x80] = {};
		};

		uint8_t pageERead(uint16_t _off);
		void    pageEWrite(uint16_t _off, uint8_t _val);
		uint8_t pageFRead(uint16_t _off);
		void    pageFWrite(uint16_t _off, uint8_t _val);

		// Power-on reset of the whole board (the battery SRAM is kept).
		void powerOn();

		h8500::Machine m_machine;
		std::vector<uint8_t> m_sram;
		const std::shared_ptr<const BoardRoms> m_roms;

		// See Config. A follower sends nothing, and a unit of a stack keeps
		// the firmware's Stack setting at m_stackValue.
		const bool m_follower;
		const bool m_stacked;
		const uint8_t m_stackValue;

		// SED1335 graphical LCD (320x80, 8 KiB VRAM). Driven by the firmware /
		// ISP through the page-F LCD ports.
		hwLib::SED1335 m_lcd{320, 80, 0x2000};

		// Editor <-> board front-panel transport. The board consumes UI-sent
		// Button/Rotary/RequestState frames (routed here via addMidiEvent, so they
		// run on this worker thread) and emits LcdVram/Leds frames back through
		// readMidiOut. See sysexRemoteControl.h.
		SysexRemoteControl m_remote;
		std::vector<synthLib::SMidiEvent> m_pendingRemoteOut;

		// Push the current LCD framebuffer / LED bitmap into m_pendingRemoteOut
		// when they change (LCD additionally rate-limited); _force bypasses the
		// change gate for a full re-sync. computeLedBitmap packs the 18 lamp bits.
		uint32_t computeLedBitmap() const;
		void     emitLcd(bool _force);
		void     emitLeds(bool _force);

		// Slow live-record republish (rhythm kits, and after a mode-change state
		// replay); patch/performance panel edits use the throttled path below.
		void     armTempPatchRefresh();
		// Front-panel input: patch/performance changes are published at a bounded
		// rate while the gesture is active and once more after it finishes;
		// rhythm keeps the slower debounce because its live record is 6.5 KiB.
		void     armPanelRefresh();
		void     processLiveRecordRefresh();
		// The rhythm counterpart of emitTempPatch (the panel edits one or the other).
		bool     emitTempRhythm(bool _panelOrigin);
		// Whichever of the two the current mode is editing. Only real panel
		// gestures carry the LiveRecordBegin marker: an explicit snapshot request
		// must apply editor-side as a preset change, not as per-parameter gestures.
		bool     emitLiveRecord(bool _panelOrigin);
		uint32_t m_tempPatchRefresh = 0;	// slow/rhythm samples until republish, 0 = due/idle
		uint32_t m_liveRecordMaxWait = 0;	// rhythm-only cap on the trailing debounce, 0 = none
		bool m_liveRecordPanelOrigin = false;	// pending record was changed from the panel
		uint32_t m_stateMark = 0;				// last SysexRemoteControl StateMark from the editor
		bool m_panelPublishedSinceMark = false;	// a panel record went out under m_stateMark

		// Patch/performance live publication: the interval is a throttle, not a
		// debounce (new input never pushes it out, so a continuous drag stays
		// visible to host parameters); the trailing deadline is restarted by input
		// and produces the final snapshot once every queued encoder chunk and
		// deferred button edge has completed. A torn SRAM record retries on
		// LiveRecordRetrySamples, not per sample.
		static constexpr uint32_t LivePatchRefreshSamples = static_cast<uint32_t>(g_sampleRate) / 30;
		static constexpr uint32_t LivePatchFinalSamples = static_cast<uint32_t>(g_sampleRate) / 10;
		static constexpr uint32_t LiveRecordRetrySamples = static_cast<uint32_t>(g_sampleRate) / 1000;
		uint32_t m_livePatchRefresh = 0;
		uint32_t m_livePatchFinal = 0;
		// Last mode processLiveRecordRefresh observed: a change wipes the temp
		// window, so pending gesture state from the old mode is dropped.
		fw::PlayMode m_liveRecordMode = fw::PlayMode::Patch;
		std::vector<uint8_t> m_liveRecordScratch;	// reused: no allocation on the audio thread
		// One-shot (bootIntoMode): publish once the MIDI wire has been quiet for
		// the refresh debounce, so it lands AFTER the state replay that follows
		// a mode change (2+ s of wire time for a rhythm kit), never mid-stream.
		bool m_publishLiveRecordAfterWireIdle = false;

		bool     m_emitFullState = false;		// pending RequestState / connect re-sync
		bool     m_lcdDirty      = false;		// SED1335 changed since last emit
		uint32_t m_lcdThrottle   = 0;			// samples until the next LCD emit is allowed
		uint32_t m_lastLedBitmap = 0xffffffff;	// last emitted LED bitmap (sentinel forces first)
		std::vector<uint8_t> m_lcdMono;			// scratch for renderMono()
		std::vector<uint8_t> m_lcdSentMono;		// the last frame emitted, see emitLcd

		// The ISP co-processor (reaches SRAM/LCD/regs through this board's bus).
		// Constructed with *this (it only binds the reference); reset in powerOn.
		ISPDevice m_isp{*this};
		SramDevice m_sramDevice{m_sram};
		PageE m_pageE{*this};
		PageF m_pageF{*this};
		RamHook m_ramHook{*this};
		EPEmulator::HostPortState m_epSavedPort{};

		// ===== remoteButton() min-hold scheduler =====
		// 68 ms = fw::UiDriver's kKeyHoldMs, the contact time validated by the
		// factory reset and every UiDriver tap ("closed contact long enough for
		// a panel scan").
		static constexpr uint32_t MinButtonEdgeGapSamples = static_cast<uint32_t>(g_sampleRate) * 68 / 1000;

		struct RemoteButtonState
		{
			uint64_t lastEdge = 0;			// m_samplesRendered at the last applied edge
			uint8_t  pendingToggles = 0;	// queued state flips not yet applied
			bool     applied = false;		// state currently latched into the ISP
		};
		std::array<RemoteButtonState, static_cast<size_t>(Button::Count)> m_remoteButtons{};
		uint32_t m_remoteButtonsPending = 0;	// total queued toggles (0 = skip the scan)
		// Apply queued edges whose min gap has elapsed: on every remoteButton()
		// (immediate when the gap already allows) and once per renderSample.
		void processRemoteButtons();

		// Audio chain: 24-voice EP tone generator → TVF filter ASIC → two CSP
		// effect DSPs (CSP1 = TVF 24-lane SynthBus, no DRAM; CSP2 = 256Kx18
		// external DRAM) → DAC. The CSPs run via the JIT/static dispatcher;
		// renderAudioFrame() runs the chain one frame per sample.
		EPEmulator  m_ep;
		TVFEmulator m_tvf;
		CSPDispatcher<CSPVariantJade> m_csp[2];
		// Per-CSP run gate: set when the firmware strobes run mode (0x02) with a
		// decodable program, cleared on load mode (0x03).
		bool m_cspReady[2] = {false, false};

		// Optional post-DAC shelf and reconstruction response, with unity midband gain.
		AnalogPath m_analogPath[2] = {AnalogPath(g_sampleRate), AnalogPath(g_sampleRate)};
		std::atomic<bool> m_analogEnabled{false};	// written by the host/UI thread
		bool m_analogActive = false;	// audio-thread shadow: flushes the filters on the transition

		// Last mode byte (base+0x805) written to each CSP: 0x03 load, 0x02 run;
		// the run-mode readiness gate (base+0x807) consults it.
		uint8_t m_cspMode[2] = {0, 0};
		// Firmware-aware re-JIT (auto re-JIT is off): a CSP write that changes
		// the compiled program sets dirty and a LIVE chip recompiles the same
		// sample (bit-exact with the interpreter); a whole-program upload runs
		// muted in load mode, so its recompile defers to the end strobe.
		// memOffs/delay-tap edits never set dirty — array mode reads them live.
		bool m_cspDirty[2] = {false, false};
		uint64_t m_cspLastStructural[2] = {0, 0};
		// memOffs codegen, sniffed from the play-mode SRAM byte: only Patch has
		// static delay taps (bake, fast); Performance/Rhythm/demo rewrite them
		// live (array path, no recompile). Starts true, the dispatcher default.
		bool m_cspBakeMemOffs = true;

		// Audio input, see setAudioInputEnabled. A pin is one CSP1 CRAM slot held
		// at a fixed coefficient: per input lane its L, R and third mix
		// multiplies (CSP1 runs three per voice lane, the first two are the pan
		// pair). Found by scanning CSP1's program, again after every upload.
		struct CspPin
		{
			uint16_t slot;
			int16_t  coef;
		};
		bool m_audioInput = false;
		SampleFrame m_input{0, 0};
		std::vector<CspPin> m_cspPins;
		void applyInputLanePins();
		void writeCspPin(const CspPin& _pin);

		// True while the board is being driven headlessly (the factory reset,
		// bootIntoMode): no panel mirroring, no audio render — nobody is
		// listening. Page-F CSP access is deliberately NOT gated: a patch's
		// effect program must still reach the CSP.
		bool m_headless = false;
		// Epilogue of every headless run: panel frames queued during it describe
		// screens that no longer exist, so drop them and force a full re-sync.
		void resyncPanelAfterHeadless();

		// Page-F CSP register access (CRAM/PRAM + the 0x805/0x807 mode strobes
		// and the 0x2800 host-readback sync point). chip 0 = CSP1, 1 = CSP2.
		void    cspWrite(int _chip, uint16_t _off, uint8_t _val);
		uint8_t cspRead (int _chip, uint16_t _off);
		void    setCspReady(int _chip, bool _ready);

		void renderAudioFrame(int32_t _out[2]);

		// Running H8 state target, advanced by exactly kH8ClockHz states per
		// second of audio via an integer Bresenham accumulator (m_h8CycleFrac is
		// the remainder in units of the sample rate — no float drift).
		uint64_t m_h8CycleTarget = 0;
		uint32_t m_h8CycleFrac   = 0;

		bool m_valid = false;

		synthLib::MidiBufferParser m_midiOutParser{synthLib::MidiEventSource::Device};
		std::vector<synthLib::SMidiEvent> m_midiOutEvents;

		// MIDI-in wire-rate limiter: drip-feeds incoming bytes into the SCI at
		// 31.25 kbaud (one byte per ~14 samples) so a large single-block sysex
		// can't overrun the firmware's parser — it drains as fast as it fills.
		// Configured in the ctor; fed in addMidiEvent; clocked once per
		// renderSample. MIDI that changes the patch still on the wire postpones
		// a live-record publication (see processLiveRecordRefresh).
		synthLib::MidiRateLimiter m_midiInRateLimiter{[this](const uint8_t _b)
		{
			sciReceive(_b);
			if (_b == 0xf7)
				beginFirmwareDigest();
		}};

		bool isSysexReady(const synthLib::SMidiEvent& _event) const;

		// See firmwareDigested. Set when input reaches the firmware, cleared once it
		// sleeps with all of it taken.
		bool m_firmwareDigesting = false;
		uint64_t m_digestSince = 0;


		// A continuous controller reaches the wire at most this often per channel and
		// controller: 250 times a second, what a hardware controller sends. A host sends
		// them as densely as it likes, and the limiter above loses nothing, so a dense
		// stream simply queues - at 31.25 kbaud a CC costs ~1 ms, and a stream beyond the
		// wire rate delays every note played meanwhile without bound (BUG-10307).
		static constexpr uint32_t ControllerIntervalSamples = static_cast<uint32_t>(g_sampleRate) / 250;

		// Thins dense controller streams before they reach the rate limiter. Fed in
		// addMidiEvent, flushed once per renderSample. Notes and everything else pass
		// untouched, and a held value goes out before the next message on its channel.
		synthLib::MidiControllerThinner m_controllerThinner{ControllerIntervalSamples,
			[this](const synthLib::SMidiEvent& _ev)
		{
			m_midiInRateLimiter.write(synthLib::SMidiEvent(_ev));
		}};

		uint64_t m_samplesRendered = 0;

		std::unique_ptr<fw::UiDriver> m_ui;

		// hostCall state (see the TRAPA hook in the ctor).
		bool m_inHostCall = false;
		bool m_hostCallTrapa = false;
	};
}
