#include "device.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "board.h"
#include "firmware.h"
#include "rom.h"

#include "synthLib/deviceException.h"
#include "synthLib/midiToSysex.h"

namespace digiSpaceLib
{
	namespace
	{
		constexpr unsigned Secho1 = 0, Secho3 = 2, RechoFirst = 3; // Param::Mode values
		// A knob moves like a quick turn of the real one: at most this many counts per firmware scan (~24 ms),
		// a full sweep in about half a second. The firmware has no ramps of its own: each scan it takes uploads
		// its coefficients (or, for REPEAT RATE, the echo taps) in one step, so a jump the hardware cannot make
		// would be one large step.
		constexpr int KnobStep = 51;
		constexpr size_t ReverbKnob = size_t(Param::Reverb) - size_t(Param::Warmth);
		// A recall uploads the mode's DSP image and clears the knob values; set the knobs after that.
		constexpr uint32_t RecallSettleFrames = Board::SampleRate / 10;
		constexpr uint32_t RecallTimeoutFrames = Board::SampleRate * 2;
		constexpr uint32_t KnobRetryFrames = Board::SampleRate / 10;
		// A main loop pass (scan, MIDI, display) is a few ms; by then a taken knob's handler has started.
		constexpr uint32_t HandlerStartFrames = Board::SampleRate / 100;
		constexpr uint16_t BatteryChannel = 3, BatteryOk = 1000; // below 200 at boot initialises the RAM
		constexpr double StreamVolts = 0.35; // peak volts at the jacks for host full scale
	} // namespace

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
		if (!m_rom->isDigiSpace())
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "Not an RE-3 firmware image");
		m_board = std::make_unique<Board>(*m_rom);
		m_firmware = std::make_unique<Firmware>(*m_board);
		// The host stream as jack volts, the same reference in and out: a fully dry signal keeps its level at INPUT
		// 34%, and host full scale at INPUT's panel "0" lights all the meter LEDs, the converter clipping 4 dB above.
		Board::AnalogIo::Calibration calibration;
		calibration.inputVoltsPerFullScale = calibration.outputVoltsPerFullScale = StreamVolts;
		// The converter offset trimmed out: in silence the ADC read 500 codes of DC, which the echo and reverb hold in
		// their memory. Whenever that memory changes in a jump, at boot or when the transport clears it, the DC comes
		// out as a thump decaying through the echo and reverb. The converter is linear, so nothing else about the
		// sound changes.
		calibration.comparatorOffsetVolts = 0;
		m_board->configureAnalog(calibration);
		setSamplerate(_params.hostSamplerate > 0 ? _params.hostSamplerate : float(Board::SampleRate));
		m_board->setAnalog(BatteryChannel, BatteryOk);
		// A blank battery RAM is taken as valid and holds no program map: run the firmware's own factory reset.
		m_board->factoryReset();
		if (m_firmware->memory() != 0 || m_firmware->mode() != 1)
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "RE-3 factory reset failed");
		// The boot banner scrolls for about 4.5 s before the unit plays.
		m_board->runStates(6 * Board::CpuStateRate);
		const auto mode = m_firmware->mode();
		m_mode = mode >= 1 && mode <= ModeCount ? mode - 1u : 0u;
		m_patch.set(Param::Mode, int(m_mode));
		for (size_t k = 0; k < KnobCount; ++k)
		{
			// The reading is ffff until a scan takes the pot; the value is the firmware's own after the reset.
			const auto value = m_firmware->knobValue(k);
			m_knobs[k] = value <= 99 ? knobAdc(value) : -1; // otherwise set at the first update
			if (m_knobs[k] >= 0)
			{
				m_patch.set(Param(size_t(Param::Warmth) + k), m_knobs[k]);
				positionKnob(k, uint16_t(m_knobs[k]));
			}
		}
		if (const auto memory = m_rom->factoryMemory(0))
			m_patch = *memory;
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
	uint32_t Device::getInternalLatencyInputToOutput() const { return candyVerbLib::HostLink::latency(); }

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
		uint32_t frames;
		{
			std::lock_guard lock(m_mutex);
			if (m_analogDirty)
				applyAnalog();
			frames = elapsedFrames();
			update(frames);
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
		updateMeter(frames);
	}

	// The meter approximates the six input LED thresholds from the panel spacing, with the top LED 3 dB below ADC clipping.
	void Device::updateMeter(const uint32_t _frames)
	{
		m_meterFrames += _frames;
		if (m_meterFrames < Board::SampleRate / 30)
			return;
		m_meterFrames = 0;
		static constexpr double topLed = 12, topLedDbfs = -3;
		static constexpr std::array<double, 6> thresholdsDb{-6, -3, 0, 3, 6, 12};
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

	void Device::resetOnTransport()
	{
		// the reverb's DRAM, silent: no echo or reverb tail reaches into the next play. The firmware, the patch and the
		// analog path stay as they are
		m_board->clearDram();
	}

	bool Device::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>&)
	{
		if (_ev.sysex.empty())
			return true; // the device owns the program changes: none from the host reaches the firmware
		std::lock_guard lock(m_mutex);
		receive(_ev.sysex);
		return true;
	}

	void Device::receive(const synthLib::SysexBuffer& _sysex)
	{
		const auto message = remote::parse(_sysex);
		if (!message)
			return;
		const auto set = [&](const Param _param, const int _value)
		{
			if (m_patch.set(_param, _value) && _param >= Param::InputLevel)
				m_analogDirty = true;
		};
		if (const auto* param = std::get_if<remote::SetParam>(&*message))
			set(param->param, param->value);
		else if (std::holds_alternative<remote::RequestPatch>(*message))
			emit(remote::makePatch(m_patch));
		else if (const auto* patch = std::get_if<Patch>(&*message))
		{
			for (size_t i = 0; i < ParamCount; ++i)
				set(Param(i), (*patch)[Param(i)]);
		}
	}

	void Device::emit(const remote::Bytes& _sysex)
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
		m_analogDirty = false;
	}

	void Device::update(const uint32_t _frames)
	{
		if (m_recalling)
		{
			// Wait for the recall to land, then for its DSP upload, before the knobs go on top.
			const bool landed = m_firmware->mode() == m_mode + 1 && m_firmware->memory() == 1;
			m_recallFrames += _frames;
			if (landed)
				m_recallSettleFrames += _frames; // from the landing: the recall itself takes ~0.4 s
			if (landed ? m_recallSettleFrames < RecallSettleFrames : m_recallFrames < RecallTimeoutFrames)
				return;
			m_recalling = false;
			if (!landed)
				m_modeRecalled = false; // never arrived: send it again
			m_knobs.fill(-1); // the recall cleared them: set all five again
		}
		if (m_midiRingDirty)
			clearMidiRing();
		for (auto& frames : m_knobFrames)
			frames += _frames;
		// One knob at a time, each handled to the end. The scan notes only the last knob it took, and while a
		// knob's handler runs the timer interrupt scans too: a knob it takes there abandons the running handler
		// by unwinding the stack to the main loop. REVERB computes for ~150 ms before it writes the reverb
		// section, so another knob moved meanwhile left the section as it was, its 0..99 value already shown.
		if (m_armedKnob < KnobCount)
		{
			const auto k = m_armedKnob;
			if (m_firmware->knobBaseline(k) != m_knobs[k]) // the scan copies the reading it takes into the baseline
			{
				if (m_knobFrames[k] > KnobRetryFrames)
					setKnob(k, uint16_t(m_knobs[k])); // a scan landing while the firmware is busy can be lost
				return;
			}
			if (!m_knobTaken)
			{
				m_knobTaken = true; // from here, give the main loop time to start the handler
				m_takenFrames = 0;
				return;
			}
			m_takenFrames += _frames;
			if (m_takenFrames < HandlerStartFrames || m_firmware->handlerRunning())
				return;
			m_armedKnob = KnobCount;
		}
		// The boot left the panel settings of a mode, not one of its memories: recall even that mode once, so a
		// state ends where a mode change does, whatever mode the device booted into.
		const auto mode = m_patch[Param::Mode];
		if (mode != m_mode || !m_modeRecalled)
		{
			// SECHO-3 ignores REVERB, yet runs the reverb section with the words the mode before it left: REVERB at 0
			// there (off) left SECHO-3 7.8 dB from REVERB at 1000. It is entered from a fresh SECHO-1 memory 1, so
			// the section is that memory's, whatever came before.
			if (mode == Secho3 && !m_secho3Prepared)
			{
				if (recallMode(Secho1))
				{
					m_secho3Prepared = true;
					m_modeRecalled = false; // SECHO-1 is a step on the way, not the mode
					return;
				}
			}
			else if (recallMode(mode))
			{
				m_secho3Prepared = false;
				return;
			}
		}
		// The knobs take turns, so a turn of one does not hold the others back.
		for (size_t i = 0; i < KnobCount; ++i)
		{
			const auto k = (m_nextKnob + i) % KnobCount;
			const int value = m_patch[Param(size_t(Param::Warmth) + k)];
			const bool active = knobActive(k, m_mode);
			// For an active knob, the handler shows its value: one that does not after a while is armed again.
			const bool landed = m_knobs[k] >= 0 &&
								(!active || m_firmware->knobValue(k) == knobDisplay(unsigned(m_knobs[k])));
			if (m_knobs[k] == value)
			{
				if (landed || m_knobFrames[k] <= KnobRetryFrames)
					continue;
				setKnob(k, uint16_t(value));
			}
			// Unknown (after a recall) or ignored in this mode: no DSP step to soften, set it at once. REVERB too: its
			// handler computes for ~150 ms before it rewrites the whole section, and a quick turn of the real knob
			// abandons every computation but the last one, so its steps would only slow it down (1.8 s for a sweep).
			else if (m_knobs[k] < 0 || !active || k == ReverbKnob)
				setKnob(k, uint16_t(value));
			// Turning: the next step once the firmware has taken the previous one.
			else if (landed || m_knobFrames[k] > KnobRetryFrames)
				setKnob(k, uint16_t(m_knobs[k] + std::clamp(value - m_knobs[k], -KnobStep, KnobStep)));
			else
				continue;
			m_nextKnob = (k + 1) % KnobCount;
			return;
		}
	}

	// Program change on the basic channel, to the first program the map sends to memory 1 of the mode.
	bool Device::recallMode(const unsigned _mode)
	{
		if (m_board->pendingMidiBytes())
			return true;
		const auto program = m_firmware->programFor(uint8_t(_mode * 5 + 1));
		if (program < 0)
			return false; // no program reaches the mode; keep the current one
		// A SECHO recall gets the RECHO shadows as the boot leaves them, whatever ran before: after RECHO, SECHO-3
		// was 27.7 dB from a unit that never was in RECHO.
		if (_mode < RechoFirst)
			m_firmware->clearRechoShadows();
		const uint8_t message[] = {uint8_t(0xc0 | m_firmware->channel()), uint8_t(program)};
		m_board->receiveMidi(message);
		m_mode = _mode;
		m_modeRecalled = true;
		m_armedKnob = KnobCount; // the recall clears the knobs; all are set again after it
		m_recalling = true;
		m_recallFrames = m_recallSettleFrames = 0;
		m_midiRingDirty = true;
		return true;
	}

	// A unit that only sees its panel has nothing in the MIDI ring; once the parser has taken a program change, the
	// ring goes back to that, so no interrupt can make the firmware read it again (Firmware::clearMidiRing).
	void Device::clearMidiRing()
	{
		if (m_board->pendingMidiBytes() || !m_firmware->midiRingEmpty())
			return; // the parser has not taken it all yet
		m_firmware->clearMidiRing();
		m_midiRingDirty = false;
	}

	// The pot and what the scan holds of it, all at the reading the firmware already has: the knob is where the unit
	// thinks it is, and no scan takes it. A pot left elsewhere is taken by the next scan that notices it.
	void Device::positionKnob(const size_t _knob, const uint16_t _adc)
	{
		const auto adc = std::min<uint16_t>(_adc, KnobMax);
		m_board->setAnalog(knobChannel(_knob), adc);
		m_firmware->settleKnob(_knob, adc);
	}

	void Device::setKnob(const size_t _knob, const uint16_t _adc)
	{
		const auto adc = std::min<uint16_t>(_adc, KnobMax);
		m_board->setAnalog(knobChannel(_knob), adc);
		m_firmware->armKnob(_knob, adc);
		m_knobs[_knob] = adc;
		m_knobFrames[_knob] = 0;
		m_armedKnob = _knob;
		m_knobTaken = false;
	}
} // namespace digiSpaceLib
