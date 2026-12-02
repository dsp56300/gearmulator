#pragma once

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

#include "baseLib/event.h"

#include "jucePluginLib/controller.h"
#include "jucePluginLib/parameterlistener.h"

#include "sxxLib/srv330miditypes.h"
#include "sxxLib/srv330patch.h"
#include "sxxLib/types.h"

#include "juce_events/juce_events.h"

namespace sxxLib { namespace srv330 { struct ProgramBlock; } }

namespace sxxJucePlugin
{
	class Processor;

	// What value texts depend on besides the value: the algorithm, which sets the unit of the SDE-330's delay times
	struct TextState
	{
		std::atomic<uint8_t> algorithm{0};
	};

	class Controller : public pluginLib::Controller
	{
	public:
		Controller(Processor& _processor, sxxLib::DeviceType _model);
		~Controller() override;

		sxxLib::DeviceType getModel() const { return m_model; }

		void onStateLoaded() override;

		uint8_t getPartCount() const override
		{
			return 1;
		}

		// Attach (or detach with nullptr) the LCD widget owned by the editor. When the
		// editor opens after the firmware has already drawn the panel — common when the
		// user closes the editor and reopens it, or just opens it later in the session —
		// we replay the last-known LcdCgRam / LcdDdRam / Leds sysex bytes through the
		// widget so it repaints once instead of showing a blank panel until the firmware
		// next writes to its LCD.
		void sendButton(sxxLib::ButtonType _button, bool _pressed) const;

		// Snapshot the current edit-buffer state as a 425-byte ROM-format patch. Builds
		// from the last-loaded program block (algorithm + slot list) overlaid with the
		// live JUCE parameter values, so the dump captures any user edits since load.
		// Returns false if no patch has been loaded yet.
		bool buildCurrentPatchSysex(std::vector<uint8_t>& _out) const;

		// A program was loaded: the edits the firmware takes only live (see m_liveOnlyEdits) belong to the one before
		void forgetLiveOnlyEdits();

		// The name of the program in the edit buffer, empty until one is loaded
		std::string getPatchName() const;

		// Renames the program in the edit buffer. Nothing is loaded again, so the sound goes on
		void setPatchName(const std::string& _name);

		// Load a patch (ROM-format bytes) into the firmware's live edit buffer by
		// streaming it to the plugin-internal Active Edit Buffer address; the device
		// wrapper stages it in a scratch user slot and Program-Changes into it (the
		// reliable raw-RAM load that project restore uses). Switches algorithm and
		// works for any patch regardless of program number. The resulting edit buffer
		// is read back to mirror the new state in the JUCE parameters. Used by
		// Processor::loadFactoryProgram and Processor::loadCustomPatch, which keep the program number, and to load the
		// edit buffer again after a [PRM] change, which changes no program.
		void loadUserPatch(const std::vector<uint8_t>& _romPatch);

		// Switch the firmware to _algorithm (0..57). The firmware only changes
		// algorithm when it loads a program, so we take the current edit buffer,
		// stamp in the requested algorithm and load it through the Active Edit Buffer
		// write (the same reliable path loadUserPatch uses). Reaches ALL 58 algorithms.
		// Message thread only.
		void switchAlgorithm(uint8_t _algorithm);

		// Schedule an edit-buffer refresh _delayMs in the future. The SRV-330 firmware does
		// not transmit on front-panel edits, so the editor calls this after every panel
		// button press to pull the firmware's resulting state back. Repeated calls within
		// the delay window coalesce — only the most recent schedule actually fires. The
		// poll bypasses the V55 firmware (the device wrapper serves it from RAM), so it's
		// cheap and the delay can be short.
		void requestEditBufferDelayed(int _delayMs = 500);

		// whether the program in the edit buffer has this parameter, for one that follows the host's tempo. Any thread
		bool isInProgram(const uint8_t _parameter) const { return m_inProgram[_parameter].load(std::memory_order_relaxed); }
		// false until a program was loaded, or the unit told one
		bool isProgramKnown() const { return m_programKnown.load(std::memory_order_relaxed); }

		void sendParameterChange(const pluginLib::Parameter& _parameter, pluginLib::ParamValue _value, pluginLib::Parameter::Origin _origin) override;
		bool parseSysexMessage(const pluginLib::SysEx&, synthLib::MidiEventSource) override;

		using pluginLib::Controller::sendSysEx;

		// Fired from the MeterGain frame handler with the device-side per-block
		// peak amplitudes for L and R. The MeterLeds class listens to drive the
		// VU LED visibility off the gain values.
		baseLib::Event<float, float> onMeterGainChanged;

		// Fired when MIDI reaches the device (external input or the editor's own
		// traffic). The MidiLed editor class lights the MIDI LED for 100ms on each.
		baseLib::Event<> onMidiActivity;

	private:
		Controller(Processor& _processor, sxxLib::DeviceType _model, std::shared_ptr<TextState> _text);

		// Ask the firmware to send back the program currently loaded in the edit buffer
		// (= user slot 0). The response arrives as a stream of DT1 segments which
		// parseSysexMessage assembles and decodes back into JUCE parameters.
		void requestEditBuffer();

		// Apply a fully-received program block (decoded by parseSysexMessage from the
		// firmware's RQ1 reply) to the JUCE parameters. Origin=PresetChange so the
		// values do not get re-sent to the synth.
		void applyProgramBlock(const sxxLib::srv330::ProgramBlock& _block);

		// AlgorithmNumber reaches sendParameterChange on the audio thread when the host automates
		// it. The switch loads a whole patch and rewrites every parameter, which is message thread
		// work, so it is posted there; a burst of automation collapses into one switch to the
		// latest value.
		void postAlgorithmSwitch(uint8_t _algorithm);

		// Loads the edit buffer as it is, on the message thread: a burst of changes loads once
		void postPatchReload();

		// The same, once the edits pause: a drag of the envelope graph makes one every few milliseconds
		void postPatchReloadDebounced();
		static void waitPatchReload(Controller* _controller);

		// Look up a device parameter by its wire number (0..254). The description
		// loader splits an index >= 128 into (page + 1, index - 128), so a plain
		// findSynthParam(part, 0, number) silently misses everything past 127 - which
		// is 42 of the SDE-330's parameters and 60 of the SDX-330's.
		const pluginLib::Controller::ParameterList& findDeviceParam(uint8_t _paramNumber) const;

		// Fires the pending edit-buffer refresh; restarting startTimer before it
		// elapses naturally debounces a burst of front-panel button presses into a
		// single refresh, and the timer auto-stops when the Controller is destroyed.
		class RefreshTimer : public juce::Timer
		{
		public:
			explicit RefreshTimer(Controller& _owner) : m_owner(_owner) {}
			void timerCallback() override;
		private:
			Controller& m_owner;
		};

		// see isInProgram
		void setProgramParameters(const sxxLib::srv330::ProgramBlock& _block);
		std::array<std::atomic<bool>, 256> m_inProgram{};
		std::atomic<bool> m_programKnown{false};

		const sxxLib::DeviceType m_model;

		std::shared_ptr<TextState> m_text;
		pluginLib::ParameterListener m_algorithmListener;

		// Accumulator for program-block DT1 segments coming back from the firmware.
		// Initialised to 0xFF so that bytes we haven't received yet read as
		// EndOfParameterList — partial decodes terminate cleanly at the boundary.
		std::array<uint8_t, sxxLib::srv330::kProgramBlockStride> m_pendingProgram{};
		uint32_t m_pendingProgramBaseAddress = 0;
		bool     m_pendingProgramActive      = false;

		// Last patch loaded into the edit buffer (ROM, factory preset, or user patch).
		// buildCurrentPatchSysex layers live JUCE values on top of this so saving the
		// current state captures the algorithm + the parameter slots that belong to it,
		// without dragging in stale slots from a previous algorithm.
		std::optional<sxxLib::srv330::ProgramBlock> m_lastLoadedBlock;
		mutable std::mutex m_lastLoadedBlockMutex;

		// See postAlgorithmSwitch
		std::atomic<uint8_t> m_pendingAlgorithm{0};
		std::atomic<bool> m_algorithmSwitchPosted{false};
		std::atomic<bool> m_patchReloadPosted{false};	// see postPatchReload
		std::atomic<bool> m_patchReloadWaiting{false};	// see postPatchReloadDebounced
		std::atomic<double> m_patchReloadDue{0.0};		// ms, juce::Time::getMillisecondCounterHiRes

		// Parameters the firmware applies from a live edit but not from a patch load: the D-330 Mono Non-linear
		// Pre Delay (its load routine never calls the handler). A patch reload of ours would drop such an edit, so it
		// is sent again after one. Wire number -> value, until a program is loaded
		void resendLiveOnlyEdits();
		std::mutex m_liveOnlyMutex;
		std::map<uint8_t, int16_t> m_liveOnlyEdits;

		RefreshTimer m_refreshTimer{*this};

		// The plugin-only parameters the device reports, see Device::emitPluginOnlyParameters, then its meter gain
		// and MIDI activity
		baseLib::EventListener<uint8_t, uint8_t, int32_t> m_paramChangedListener;
		baseLib::EventListener<uint8_t, synthLib::SysexBuffer> m_productListener;
	};
}
