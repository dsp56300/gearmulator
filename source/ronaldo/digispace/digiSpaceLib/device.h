#pragma once

#include <array>
#include <memory>
#include <mutex>
#include <vector>

#include "patch.h"

#include "synthLib/delayLine.h"
#include "synthLib/device.h"

namespace digiSpaceLib
{
	class Board;
	class Firmware;
	class Rom;

	// The RE-3 as a plugin device. The firmware has no SysEx, so the editor's virtual patch (patch.h) is turned
	// into the inputs it does read: a program change recalls the mode (through the factory program map), and
	// each knob is set by moving its pot and pre-arming the firmware's pickup so the next ADC scan takes the
	// exact value. No button is pressed and nothing from the host reaches the firmware. A state is the patch alone:
	// the path to it (recalls, knob order, the mode before) leaves no DSP word of its own.
	class Device final : public synthLib::Device
	{
	public:
		explicit Device(const synthLib::DeviceCreateParams& _params);
		~Device() override;

		// The host's rate: the direct signal is never resampled (Board::processHostFrame).
		float getSamplerate() const override { return m_samplerate; }
		bool followsHostSamplerate() const override { return true; }
		bool setSamplerate(float _samplerate) override;
		bool isValid() const override { return m_board != nullptr; }
		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		uint32_t getChannelCountIn() override { return 2; }
		uint32_t getChannelCountOut() override { return 2; }
		bool setDspClockPercent(uint32_t _percent) override { return _percent == 100; }
		uint32_t getDspClockPercent() const override { return 100; }
		uint64_t getDspClockHz() const override { return 12000000; }
		uint32_t getInternalLatencyInputToOutput() const override;
		bool canResetOnTransport() const override { return true; }

		// Tests and consoles only; the plugin talks MIDI.
		Board& board() { return *m_board; }

	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs,
						  size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;
		void resetOnTransport() override;
		// the reverb and the output stage, which drains the cut tail through its coupling capacitors
		uint32_t getResetOnTransportSettleMs() const override { return 2000; }

	private:
		void receive(const synthLib::SysexBuffer& _sysex); // under m_mutex
		void emit(const remote::Bytes& _sysex); // under m_mutex
		void applyAnalog();
		void update(uint32_t _frames);
		void updateMeter(uint32_t _frames);
		uint32_t elapsedFrames();
		bool recallMode(unsigned _mode);
		void clearMidiRing();
		void positionKnob(size_t _knob, uint16_t _adc);
		void setKnob(size_t _knob, uint16_t _adc);

		std::unique_ptr<Rom> m_rom;
		std::unique_ptr<Board> m_board;
		std::unique_ptr<Firmware> m_firmware; // what is read from and written into the firmware's state
		float m_samplerate = 0;
		uint64_t m_boardFrames = 0; // Board::audioFrames at the last elapsedFrames

		std::mutex m_mutex;
		Patch m_patch;
		bool m_analogDirty = true;
		std::vector<synthLib::SMidiEvent> m_midiOut;

		// What the firmware has been given.
		unsigned m_mode = 0;
		std::array<int, KnobCount> m_knobs{}; // ADC readings, -1 = unknown
		std::array<uint32_t, KnobCount> m_knobFrames{}; // since the knob was last armed
		size_t m_nextKnob = 0; // the knobs take turns
		size_t m_armedKnob = KnobCount; // armed and not yet handled to the end; KnobCount = none
		bool m_knobTaken = false; // the scan took the armed knob
		uint32_t m_takenFrames = 0;
		bool m_modeRecalled = false; // the boot's panel settings are not a recall
		bool m_secho3Prepared = false; // SECHO-1 recalled on the way to SECHO-3
		bool m_recalling = false;
		uint32_t m_recallFrames = 0, m_recallSettleFrames = 0; // since the program change, since it landed
		bool m_midiRingDirty = false; // a program change is still in the firmware's MIDI ring

		// Input level LEDs, sent to the editor when they change.
		uint32_t m_meterFrames = 0;
		uint8_t m_meterLeds = 0xff;

		// Holds the output back by the extra latency the plugin reports to the host. See processAudio.
		synthLib::DelayLine<2> m_outputDelay;
	};
} // namespace digiSpaceLib
