#include "device.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "board.h"
#include "firmware.h"
#include "rom.h"

#include "synthLib/deviceException.h"
#include "synthLib/midiToSysex.h"

namespace candyVerbLib
{
	namespace
	{
		// The firmware's DSP-update thread recomputes and uploads well within this after the last MIDI byte;
		// only then does the edit buffer show what it accepted.
		constexpr uint32_t SettleFrames = Board::SampleRate * 3 / 10;
		constexpr double StreamVolts = 0.35; // peak volts at the jacks for host full scale
	}

	Device::Device(const synthLib::DeviceCreateParams& _params) : synthLib::Device(_params)
	{
		try
		{
			m_rom = std::make_unique<Rom>(_params.romData);
		}
		catch (const std::exception& e)
		{
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, e.what());
		}
		m_board = std::make_unique<Board>(*m_rom);
		m_firmware = std::make_unique<Firmware>(*m_board);
		// The host stream as jack volts, the same reference in and out: a fully dry signal keeps its level at INPUT
		// 34%, and host full scale at INPUT's panel "0" lights all the meter LEDs, the converter clipping 4 dB above.
		// UNIGAIN stays at -20, the position matched to it (+4 only moves 24 dB from before the converter to after).
		AnalogIo::Calibration calibration;
		calibration.inputVoltsPerFullScale = calibration.outputVoltsPerFullScale = StreamVolts;
		// The converter offset trimmed out: in silence the ADC read 500 codes of DC, which the reverb holds in its
		// memory. Whenever that memory changes in a jump, at boot, when the transport clears it, on a change of
		// algorithm, or when the EQ swings its gain at DC, the DC comes out as a thump decaying through the reverb.
		// The converter is linear, so nothing else about the sound changes.
		calibration.comparatorOffsetVolts = 0;
		m_board->configureAnalog(calibration);
		setSamplerate(_params.hostSamplerate > 0 ? _params.hostSamplerate : float(Board::SampleRate));
		// Boot: the firmware initialises a blank battery RAM and uploads its first program.
		m_board->runStates(2 * Board::CpuStateRate);
		const auto edit = m_firmware->edit();
		m_patch.fromApr(edit);
		m_delivered = edit;
		applyAnalog();
	}

	Device::~Device() = default;

	bool Device::getState(std::vector<uint8_t>& _state, synthLib::StateType)
	{
		std::lock_guard lock(m_mutex);
		const auto patch = remote::makePatch(m_patch);
		_state.insert(_state.end(), patch.begin(), patch.end());
		return true;
	}

	bool Device::setState(const std::vector<uint8_t>& _state, synthLib::StateType)
	{
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, synthLib::SysexBuffer(_state.begin(), _state.end()));
		std::lock_guard lock(m_mutex);
		for (const auto& message : messages)
			receive(message);
		return !messages.empty();
	}

	void Device::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		std::lock_guard lock(m_mutex);
		_midiOut.insert(_midiOut.end(), m_midiOut.begin(), m_midiOut.end());
		m_midiOut.clear();
	}

	bool Device::setSamplerate(const float _samplerate)
	{
		if (!(_samplerate > 0))
			return false;
		m_samplerate = _samplerate;
		m_board->setHostRate(uint32_t(std::lround(_samplerate)));
		return true;
	}

	// The direct signal waits for the wet leg's converters; the host compensates it.
	uint32_t Device::getInternalLatencyInputToOutput() const { return HostLink::latency(); }

	// DSP frames run since the last call: the firmware's timing is board time, whatever the host rate.
	uint32_t Device::elapsedFrames()
	{
		const auto frames = m_board->audioFrames();
		const auto elapsed = frames >= m_boardFrames ? frames - m_boardFrames : frames;
		m_boardFrames = frames;
		return uint32_t(elapsed);
	}

	void Device::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs,
							  const size_t _samples)
	{
		{
			std::lock_guard lock(m_mutex);
			if (m_analogDirty)
				applyAnalog();
			deliver();
		}
		// The plugin reports getExtraLatencySamples() of latency to the host. The board runs on the audio thread
		// and has no buffer of its own to hold the output back, so without this the host would compensate for a
		// delay that is not there and the output would land early (EMU-105). Zero unless configured.
		m_outputDelay.setLength(getExtraLatencySamples());

		const auto& cal = m_board->analogIo().calibration();
		for (size_t i = 0; i < _samples; ++i)
		{
			const double left = _inputs[0] ? _inputs[0][i] : 0.0f;
			const double right = _inputs[1] ? _inputs[1][i] : left;
			const auto volts = m_board->processHostFrame(
				{left * cal.inputVoltsPerFullScale, right * cal.inputVoltsPerFullScale});
			decltype(m_outputDelay)::Frame out{float(volts[0] / cal.outputVoltsPerFullScale),
											   float(volts[1] / cal.outputVoltsPerFullScale)};
			m_outputDelay.process(out);
			_outputs[0][i] = out[0];
			_outputs[1][i] = out[1];
		}
		std::lock_guard lock(m_mutex);
		const auto frames = elapsedFrames();
		if (m_delivered && !m_board->pendingMidiBytes())
		{
			m_settleFrames += frames;
			checkSettled();
		}
		updateMeter(frames);
	}

	void Device::resetOnTransport()
	{
		// the reverb's DRAM and the chorus' delay memory, silent: no tail reaches into the next play. The firmware, the
		// patch and the analog path stay as they are
		m_board->clearDram();
	}

	bool Device::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>&)
	{
		if (_ev.sysex.empty())
			return true; // the patch is set by SysEx only: no program change, CC or note reaches the firmware
		std::lock_guard lock(m_mutex);
		receive(_ev.sysex);
		return true;
	}

	void Device::receive(const synthLib::SysexBuffer& _sysex)
	{
		if (const auto message = remote::parse(_sysex))
		{
			if (const auto* set = std::get_if<remote::SetParam>(&*message))
				setParam(set->param, set->value);
			else if (std::holds_alternative<remote::RequestPatch>(*message))
				emit(remote::makePatch(m_patch));
			else if (const auto* patch = std::get_if<Patch>(&*message))
			{
				for (size_t i = 0; i < ParamCount; ++i)
					setParam(Param(i), (*patch)[Param(i)]);
			}
			return;
		}
		// Native APR from the host: take its values and tell the editor.
		if (const auto native = sysex::parse(_sysex))
		{
			if (const auto* apr = std::get_if<sysex::Parameters>(&native->data))
			{
				for (const auto param : m_patch.fromApr(*apr))
					emit(remote::makeSetParam(param, m_patch[param]));
				m_aprDirty = true;
			}
		}
	}

	void Device::setParam(const Param _param, const int _value)
	{
		if (!m_patch.set(_param, _value))
			return;
		if (_param >= Param::InputLevel)
			m_analogDirty = true;
		else
			m_aprDirty = true;
	}

	void Device::emit(const sysex::Bytes& _sysex)
	{
		synthLib::SMidiEvent ev(synthLib::MidiEventSource::Internal);
		ev.sysex.assign(_sysex.begin(), _sysex.end());
		m_midiOut.push_back(std::move(ev));
	}

	void Device::applyAnalog()
	{
		const auto scale = [](const uint16_t _percent) { return uint16_t((_percent * 1023 + 50) / 100); };
		m_board->setInputAttenuator(scale(m_patch[Param::InputLevel]));
		m_board->setBalance(scale(m_patch[Param::Balance]));
		m_board->setLowLevel(true);
		m_analogDirty = false;
	}

	// One APR at a time, at 31.25 kbaud. Edits that arrive meanwhile only change m_patch, so the next APR
	// carries all of them: automating several knobs never builds a queue.
	void Device::deliver()
	{
		if (!m_aprDirty || m_board->pendingMidiBytes())
			return;
		m_aprDirty = false;
		const auto apr = m_patch.toApr();
		if (m_delivered && *m_delivered == apr)
			return;
		m_board->receiveMidi(sysex::makeApr(apr, m_firmware->channel()));
		m_delivered = apr;
		m_settleFrames = 0;
	}

	// The meter approximates the six input LED thresholds from the panel spacing, with the top LED 3 dB below ADC clipping.
	void Device::updateMeter(const uint32_t _frames)
	{
		m_meterFrames += _frames;
		if (m_meterFrames < Board::SampleRate / 30)
			return;
		m_meterFrames = 0;
		static constexpr double topLed = 6, topLedDbfs = -3;
		static constexpr std::array<double, 6> thresholdsDb{-20, -10, -6, 0, 3, 6};
		const auto peak = m_board->inputPeak();
		const double db = peak ? 20.0 * std::log10(peak / 32768.0) : -200.0;
		uint8_t leds = 0;
		while (leds < thresholdsDb.size() && db >= topLedDbfs + thresholdsDb[leds] - topLed)
			++leds;
		if (leds == m_meterLeds)
			return;
		m_meterLeds = leds;
		emit(remote::makeInputMeter(leds));
	}

	// The firmware clamps some values (reverb time per type, Q, level): once it has settled, take what it holds
	// into the patch so the editor shows what is playing.
	void Device::checkSettled()
	{
		if (m_aprDirty || m_settleFrames < SettleFrames)
			return;
		const auto edit = m_firmware->edit();
		if (edit != *m_delivered)
		{
			for (const auto param : m_patch.fromApr(edit))
				emit(remote::makeSetParam(param, m_patch[param]));
		}
		m_delivered.reset();
	}
} // namespace candyVerbLib
