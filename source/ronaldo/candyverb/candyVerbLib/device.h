#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "patch.h"

#include "synthLib/delayLine.h"
#include "synthLib/device.h"

namespace candyVerbLib
{
	class Board;
	class Firmware;
	class Rom;

	// The DEP-5 as a plugin device. Nothing of the front panel is exposed: the editor edits a virtual patch
	// (patch.h) through emulator-only SysEx, and the device turns it into the firmware's own APR message, sent
	// over the emulated MIDI input at wire speed. The pots stay put and no button is ever pressed, so the
	// firmware takes every value from APR. Native APR from the host is accepted too; program changes, memory
	// recalls and bulk dumps are not, since they would replace the patch with the unit's own memories. The plugin
	// recalls the factory memories itself (Rom::factoryMemory, Patch::recall) and sends the patch.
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
		void setParam(Param _param, int _value); // under m_mutex
		void emit(const sysex::Bytes& _sysex); // under m_mutex
		void applyAnalog();
		void deliver();
		void checkSettled();
		void updateMeter(uint32_t _frames);
		uint32_t elapsedFrames();

		std::unique_ptr<Rom> m_rom;
		std::unique_ptr<Board> m_board;
		std::unique_ptr<Firmware> m_firmware; // what is read from the firmware's state
		float m_samplerate = 0;
		uint64_t m_boardFrames = 0; // Board::audioFrames at the last elapsedFrames

		std::mutex m_mutex;
		Patch m_patch;
		bool m_aprDirty = false, m_analogDirty = true;
		std::vector<synthLib::SMidiEvent> m_midiOut;

		// The APR the firmware was last sent, and how long it has been processing it.
		std::optional<sysex::Parameters> m_delivered;
		uint32_t m_settleFrames = 0;

		// Input level LEDs, sent to the editor when they change.
		uint32_t m_meterFrames = 0;
		uint8_t m_meterLeds = 0xff;

		// Holds the output back by the extra latency the plugin reports to the host. See processAudio.
		synthLib::DelayLine<2> m_outputDelay;
	};
} // namespace candyVerbLib
