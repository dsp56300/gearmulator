#include "ol3s.h"

#include "synthLib/midiToSysex.h"
#include "ol3s_mcu.h"
#include "rom.h"

#include "synthLib/midiTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace boss
{	double g_ol3sDevInAcc = 0, g_ol3sDevOutAcc = 0; long g_ol3sDevN = 0;

	namespace
	{
		// SE-70 TR-bus slot mapping. The chip supports two sample rates
		// (32 kHz and 48 kHz) and the CSP program publishes outputs into
		// a different slot pair for each rate. The firmware selects the
		// converter clock on port 4 (see Ol3sMcu::sampleClock32), which also
		// picks the live output pair. The right input is shared between the
		// two rates and also doubles as the internal feedback path from the
		// analog-distortion stage.
		//
		// Physical TR-bus indices (0..31). Different from the SXX-330,
		// which uses {3, 23} in / {0, 20} out.
		// The input L/R assignment is pinned by the analog-distortion loop:
		// the clipper is fed from the guitar (L/MONO) channel, and its return
		// shares an ADC with the OTHER input via the odDsOff switch — so the
		// guitar must be the per-rate pair {2, 28} and the muxed slot 18 the
		// R jack. The output pairs carry no such constraint; their L/R was
		// wrong at first and is assigned to match the hardware jacks.
		constexpr int kCspInL_32  = 2;
		constexpr int kCspInL_48  = 28;
		constexpr int kCspInR     = 18;	// in common for both

		constexpr int kCspOutL_32 = 27;
		constexpr int kCspOutR_32 = 11;
		constexpr int kCspOutL_48 = 24;
		constexpr int kCspOutR_48 = 2;

		// CSP output slots carry the 24-bit audio and drive signals. The analog distortion output returns in volts to the right input.
		constexpr int kCspOut_OdDrive = 12;
		constexpr int kCspOut_OdInput = 28;

		// The return amplifier inverts and scales IC20 pin 7 by 0.670. The ADC channel inverts again,
		// so the net gain into the CSP is positive.
		constexpr double kOdReturnInvGain = 0.670;		// return amp × ADC digital sense

		// One-pole coefficient for the C111 return high-pass: 10 uF against
		// 100k || 3.9k = 3.75k -> fc = 4.24 Hz.
		constexpr double kOdRetHpOmega = 2.0 * 3.14159265358979323846 * 4.24;

		// The H8/510 divides its 16 MHz crystal by two. Its system clock paces the on-chip timers, including the tuner.
		constexpr float kH8ClockHz = 8'000'000.f;

		constexpr float kCsp24bitMax = 8388607.0f;

		// Main ADC: AK5339 (second source of the CS5339), ±3.68 V full scale,
		// clipping digitally above it. The input reaches it from IC16a through
		// IC16b at R79 / R80 = 0.27, so ADC full scale is 13.6 V at IC16a — about
		// where the ±15 V op-amps run out of swing too.
		constexpr double kAdcFullScaleV  = 3.68;
		constexpr double kIc16FullScaleV = kAdcFullScaleV / (2.7 / 10.0);

		// IC19 / IC16a output swing on ±15 V (the rail ol3sdistortion assumes
		// for the same M5218), in ADC full-scale units
		constexpr double kOpampSwing = 14.0 / kIc16FullScaleV;

		// OVERLOAD: R83 47k / R145 15k divide IC16a into a Q10/Q11 Darlington
		// (two Vbe, ~1.08 V at the base for a visibly lit LED), so positive
		// peaks from ~4.5 V at IC16a, 9.6 dB under ADC full scale. C130 on the
		// Darlington's midpoint only discharges into Q11's base, so the LED
		// current falls off as beta*C130*Vt/t: fully on for ~5 ms, under a fifth
		// by ~25 ms.
		constexpr double kOverloadThreshold = 4.5 / kIc16FullScaleV;
		constexpr float  kOverloadHoldSec   = 0.025f;

	}

	Ol3s::Ol3s()
		: Ol3s(synthLib::DeviceCreateParams{})
	{
	}

	Ol3s::Ol3s(const synthLib::DeviceCreateParams& _params)
		: synthLib::Device(_params)
		, m_mcu(std::make_unique<Ol3sMcu>())
		, m_csp(std::make_unique<CSPDispatcher<CSPVariantOl3s>>())
	{
		// Hides the old program's delay lines when a program change unmutes into them (not hardware).
		m_csp->setClearEramOnMute(true);
		initializeWiring();

		updateSampleRate(m_samplerate);
		// If the host handed us ROM bytes (plugin path), load them. The
		// test console uses loadRomFromFile() instead.
		if(!_params.romData.empty())
		{
			m_mcu->loadRom(_params.romData.data(), _params.romData.size());
			m_valid = Rom::hasRequiredMarkers(_params.romData.data(), _params.romData.size());
		}

		initState();

		m_mcu->reset();
	}

	bool Ol3s::setSamplerate(const float _rate)
	{
		if (!std::isfinite(_rate) || _rate < 8000 || _rate > 768000)
			return false;
		if (_rate == m_hostRate)
			return true;
		const auto rate = uint32_t(std::lround(_rate));
		// At least 16 samples at the lower native clock on either side. Use the
		// same host delay for both algorithms; changing CSP rate never changes PDC.
		const auto halfWidth = 16u * std::max(1u, (rate + 31999) / 32000);
		m_host32.setRate(rate, 32000, halfWidth);
		m_host48.setRate(rate, 48000, halfWidth);
		m_hostDryDelay.setLength(2 * halfWidth);
		m_hostRate = _rate;
		m_analogL.setSampleRate(_rate);
		m_analogR.setSampleRate(_rate);
		return true;
	}

	Ol3s::~Ol3s() = default;

	void Ol3s::initializeWiring()
	{
		// CSP DSP window (page-0 0x8000-0xBFFF) — H8 reads/writes are
		// forwarded to the dispatcher.
		m_mcu->cspReadCb = [this](uint16_t _off) -> uint8_t
		{
			if(_off == 0)
				return 0x01;	// "ready" status the firmware polls before talking to PRAM
			return m_csp->hostRead(_off);
		};
		m_mcu->cspWriteCb = [this](uint16_t _off, uint8_t _val)
		{
			m_cspWritten = true;	// patch apply / parameter edit in progress, see updateStateRefresh()
			m_csp->hostWrite(_off, _val);
			if (m_csp->isLoadMode() != m_cspLoadMode)
			{
				m_cspLoadMode = !m_cspLoadMode;
				updateReloadHold();
			}
			else if (m_reloadUploaded && _off < kCspCoefficientsEnd)
			{
				releaseReloadHold();
			}
		};

		// SCI2 TX (firmware → host MIDI). The H8 emits one byte at a
		// time; the buffer parser reassembles them into complete events.
		m_mcu->midiOutCallback = [this](uint8_t _byte)
		{
			m_midiOutParser.write(_byte);
		};

		// HD44780 LCD: route MCU accesses into our internal hwLib::Hd44780 model.
		m_mcu->lcdWrite = [this](uint8_t _rs, uint8_t _val)
		{
			m_lcd.exec(_rs != 0, false, _val);
		};
		m_mcu->lcdRead = [this](uint8_t _rs) -> uint8_t
		{
			const auto v = m_lcd.exec(_rs != 0, true, 0);
			return v.value_or(0);
		};

		// LCD change → emit a SysEx update for the editor.
		m_lcd.setChangeCallback([this]
		{
			sendLcdText();
		});
		m_lcd.setCgRamChangeCallback([this]
		{
			synthLib::fp::sendLcdCgRam(m_pendingMidiOut, m_lcd.getCgRam());
		});
		m_lcd.setCursorChangeCallback([this]
		{
			sendLcdCursor();
		});

		// Editor-side input. A button's index is its bit in setButtons()
		m_frontPanel.evButton.addListener([this](const uint32_t& _index, const bool& _pressed)
		{
			if (_index >= 16)
				return;
			const auto mask = static_cast<uint16_t>(1u << _index);
			setButtons(static_cast<uint16_t>(_pressed ? (m_buttons | mask) : (m_buttons & ~mask)));
		});
		m_frontPanel.evEncoder.addListener([this](const uint32_t&, const int32_t& _delta)
		{
			for (int32_t i = 0; i < std::abs(_delta); ++i)
				turnEncoder(_delta > 0);
		});
		m_frontPanel.evRequestState.addListener([this](const uint8_t&)
		{
			emitFullState();
		});
		m_frontPanel.evParam.addListener([this](const uint8_t& _page, const uint8_t& _index, const int32_t& _value)
		{
			if (_page == frontPanel::ParamPage && _index == frontPanel::ParamInputVolume)
				setInputVolume(frontPanel::decodeInputVolume(_value));
		});
	}

	void Ol3s::sendLcdText()
	{
		std::array<uint8_t, frontPanel::LcdCols * frontPanel::LcdRows> cells{};
		for (uint32_t row = 0; row < frontPanel::LcdRows; ++row)
		{
			for (uint32_t col = 0; col < frontPanel::LcdCols; ++col)
				cells[row * frontPanel::LcdCols + col] = m_lcd.getVisibleCharacter(row, col);
		}
		synthLib::fp::sendLcdText(m_pendingMidiOut, frontPanel::LcdCols, frontPanel::LcdRows, cells.data());
	}

	void Ol3s::sendLcdCursor()
	{
		// DDRAM: the first line starts at 0, the second at 0x40. An address past the 16 columns has no cell
		const auto address = m_lcd.getCursorAddress() & 0x7f;
		const auto col = address & 0x3f;
		const bool visible = col < frontPanel::LcdCols;
		synthLib::fp::sendLcdCursor(m_pendingMidiOut, visible ? static_cast<int32_t>(col) : -1,
			visible ? static_cast<int32_t>(address >> 6) : -1,
			m_lcd.isDisplayOn(), m_lcd.isCursorOn(), m_lcd.isCursorBlinking());
	}

	void Ol3s::sendLeds(const uint8_t _state)
	{
		std::vector<bool> leds(frontPanel::LedCount);
		for (size_t i = 0; i < leds.size(); ++i)
			leds[i] = (_state >> i) & 1;
		synthLib::fp::sendLedMask(m_pendingMidiOut, leds);
	}

	void Ol3s::setInputVolume(const float _knob)
	{
		m_inputVolume = std::clamp(_knob, 0.0f, 1.0f);
		m_inputGain = static_cast<float>(ol3s::inputVolumeGain(m_inputVolume));
	}

	bool Ol3s::isValid() const
	{
		return m_valid;
	}

	bool Ol3s::getState(std::vector<uint8_t>& _state, synthLib::StateType /*_type*/)
	{
		return writeState(_state, m_state, m_inputVolume);
	}

	bool Ol3s::writeState(std::vector<uint8_t>& _state, const ol3s::State& _mirror, float _volume) const
	{
		// Serialise the sysex mirror, never the firmware's RAM: the blob is a
		// sequence of messages any SE-70 accepts on the play screen —
		//   [System Function DT1] [temp record DT1] [SCR] [INPUT volume, a front panel frame]
		// The mirror fills from the firmware's own RQ1 replies (the board
		// requests them itself after every patch apply / menu return, see
		// updateStateRefresh) and from every host write, so no firmware
		// access is needed here and this is safe while audio runs.
		std::vector<ol3s::Buffer> dumps;
		_mirror.createDumps(dumps, ol3s::kDeviceIdBroadcast);

		if (dumps.empty())
			return false;

		for (const auto& d : dumps)
			_state.insert(_state.end(), d.begin(), d.end());

		std::vector<synthLib::SMidiEvent> gain;
		frontPanel::sendInputVolume(gain, _volume);
		for (const auto& g : gain)
			_state.insert(_state.end(), g.sysex.begin(), g.sysex.end());

		return true;
	}

	bool Ol3s::mirrorEvent(ol3s::State& _state, const synthLib::SMidiEvent& _event) const
	{
		uint32_t sequence;
		if (ol3s::readEditEnvelope(_event.sysex, 11, sequence))
		{
			synthLib::SMidiEvent inner(_event);
			inner.sysex = {0xf0};
			inner.sysex.insert(inner.sysex.end(), _event.sysex.begin() + 7, _event.sysex.end());
			if (inner.sysex.size() >= 3 && inner.sysex[1] == 0x7d && inner.sysex[2] == 11)
				return false;
			return mirrorEvent(_state, inner);
		}
		if (!ol3s::LiveEdit::isMessage(_event.sysex))
			return _state.receive(_event);
		const auto edit = ol3s::LiveEdit::parse(_event.sysex);
		if (!edit || !m_factoryPresets || !_state.isTemporaryComplete() || _state.getAlgorithm() != edit->algorithm)
			return false;
		const auto* field = edit->field(*m_factoryPresets);
		if (!field || !edit->recordOffset || (field->encoding == ol3s::ParameterEncoding::Byte && edit->value > 127)
			|| (field->encoding == ol3s::ParameterEncoding::ByteAsWord14 && edit->value > 255))
			return false;
		uint8_t data[2]{uint8_t(edit->value), 0};
		if (field->wireSize() == 2)
			ol3s::packTwoByte(edit->value, data);
		return _state.writeTemporary(field->address, data, field->wireSize());
	}

	bool Ol3s::getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType,
		const std::vector<synthLib::SMidiEvent>& _pendingMidi)
	{
		// Do not execute firmware or consume events while saving. Include edits
		// still in the plugin's MIDI queue, even when the host has stopped audio.
		auto mirror = m_state;
		auto volume = m_inputVolume;
		synthLib::FrontPanelTransport frontPanel;
		frontPanel.evParam.addListener([&volume](const uint8_t& _page, const uint8_t& _index, const int32_t& _value)
		{
			if (_page == frontPanel::ParamPage && _index == frontPanel::ParamInputVolume)
				volume = frontPanel::decodeInputVolume(_value);
		});
		for (const auto& event : _pendingMidi)
		{
			if (!frontPanel.receive(event.sysex))
				mirrorEvent(mirror, event);
		}
		return writeState(_state, mirror, volume);
	}

	bool Ol3s::setState(const std::vector<uint8_t>& _state, synthLib::StateType /*_type*/)
	{
		synthLib::SysexBuffer buffer(_state.begin(), _state.end());
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, buffer);

		if (messages.empty())
			return false;

		m_holdStateReplies = m_refreshAfterEdits = true;

		// Replay through the regular host path: the front panel frame sets
		// the INPUT volume, DT1s are mirrored and handed to the
		// firmware — held back until it is on the play screen like any other
		// host write. A getState() right after this, without any audio in
		// between, already sees the restored mirror.
		std::vector<synthLib::SMidiEvent> response;
		for (auto& message : messages)
		{
			// A project saved before the first release: the INPUT volume as F0 7D 08 <msb> <lsb> F7
			if (message.size() == 6 && message[1] == 0x7d && message[2] == 8)
			{
				setInputVolume(frontPanel::decodeInputVolume((message[3] << 7) | message[4]));
				continue;
			}
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Host);
			e.sysex = std::move(message);
			sendMidi(e, response);
		}

		// like the LCD/LED state, tell an already-open editor about the
		// restored value so its knob doesn't go stale
		frontPanel::sendInputVolume(m_pendingMidiOut, m_inputVolume);
		return true;
	}

	void Ol3s::initState()
	{
		// The temp record's length is algorithm dependent; the same firmware
		// tables that size the factory presets size the mirror.
		std::string error;
		m_factoryPresets = ol3s::FactoryPresets::extract(m_mcu->rom2.data(), m_mcu->rom2.size(), &error);
		m_liveEdit = std::make_unique<ol3s::LiveEditCall>(*m_mcu);
		m_temporaryRevision.fill(0);
		m_editRevision = m_activeEditRevision = 0;
		m_editQueue.clear();
		m_tailLiveEdits = 0;
		m_pendingHostSysex.clear();
		m_midiOutParser = synthLib::MidiBufferParser(synthLib::MidiEventSource::Device);
		m_wireQuietAfter = m_editWaitStart = m_recoveryUntil = 0;
		m_holdStateReplies = m_refreshAfterEdits = false;
		m_reloadArmed = 0;
		m_reloadHold = m_reloadUploaded = m_reloadRelease = false;
		m_reloadRunSamples = -1;
		m_state.clear();
		m_state.setFactoryPresets(m_factoryPresets ? &*m_factoryPresets : nullptr);
	}

	void Ol3s::queueHostSysex(const uint8_t* _data, const size_t _size)
	{
		if (!m_pendingHostSysex.empty())
		{
			m_pendingHostSysex.emplace_back(_data, _data + _size);
			return;
		}
		deliverToFirmware(_data, _size);
	}

	void Ol3s::deliverToFirmware(const uint8_t* _data, const size_t _size)
	{
		m_wireQuietAfter = m_mcu->cycles() + 1'600'000;
		const bool isSystemDataSet = _size > 8 &&
			_data[1] == ol3s::kManufacturerRoland && _data[3] == ol3s::kModelId &&
			_data[4] == ol3s::kCmdDataSet1 && _data[5] == 0x65;	// System Function area MSB

		if (isSystemDataSet)
		{
			// System DT1 requires Bulk Load standby (mode flag bit 1). Raise it for delivery and clear only a flag set here.
			const auto flag = m_mcu->read8(m_liveEdit->firmware().sysexModeFlag);
			if (!(flag & kSysexModeBulkLoad))
			{
				m_mcu->write8(m_liveEdit->firmware().sysexModeFlag, static_cast<uint8_t>(flag | kSysexModeBulkLoad));
				m_bulkLoadOverride = true;
			}
			m_bulkLoadHold = static_cast<int>(kBulkLoadHoldSamples * m_samplerate / 32000.0f);
		}

		for (size_t i = 0; i < _size; ++i)
			m_mcu->uart2Receive(_data[i]);
	}

	void Ol3s::updateBulkLoadOverride(const size_t _samples)
	{
		if (m_bulkLoadHold <= 0)
			return;

		m_bulkLoadHold -= static_cast<int>(_samples);
		if (m_bulkLoadHold > 0)
			return;

		m_bulkLoadHold = 0;
		if (!m_bulkLoadOverride)
			return;
		m_bulkLoadOverride = false;
		const auto flag = m_mcu->read8(m_liveEdit->firmware().sysexModeFlag);
		m_mcu->write8(m_liveEdit->firmware().sysexModeFlag, static_cast<uint8_t>(flag & ~kSysexModeBulkLoad));
	}

	void Ol3s::updateStateRefresh(const size_t _samples)
	{
		if (!m_editQueue.empty() || m_liveEdit->active() || m_recoveryUntil || m_holdStateReplies)
			return;
		const bool playScreen = (m_mcu->read8(m_liveEdit->firmware().sysexModeFlag) & 0x01) != 0;

		if (m_cspWritten)
		{
			// CSP traffic means an apply is running; (re)start the settle timer
			m_cspWritten = false;
			m_stateRefreshCountdown = static_cast<int>(kStateRefreshDelaySamples * m_samplerate / 32000.0f);
		}

		if (playScreen && !m_lastPlayScreen)
		{
			// back from a menu page (utility settings live there)
			m_stateRefreshSystem = true;
			if (m_stateRefreshCountdown < 0)
				m_stateRefreshCountdown = static_cast<int>(kStateRefreshDelaySamples * m_samplerate / 32000.0f);
		}
		m_lastPlayScreen = playScreen;

		if (m_stateRefreshCountdown < 0)
			return;

		if (m_stateRefreshCountdown > static_cast<int>(_samples))
		{
			m_stateRefreshCountdown -= static_cast<int>(_samples);
			return;
		}

		m_stateRefreshCountdown = -1;

		const auto temp = ol3s::requestTemporaryBuffer(ol3s::kDeviceIdBroadcast);
		queueHostSysex(temp.data(), temp.size());

		if (m_stateRefreshSystem)
		{
			m_stateRefreshSystem = false;
			const auto system = ol3s::requestSystemFunction(ol3s::kDeviceIdBroadcast);
			queueHostSysex(system.data(), system.size());
		}
	}

	void Ol3s::setButtons(uint16_t _btns)
	{
		m_buttons     = _btns;
		m_mcu->buttons = _btns;
	}

	uint8_t Ol3s::leds() const { return m_mcu->leds; }

	void Ol3s::encoderTrigger(bool _clockwise) { m_mcu->encoderTrigger(_clockwise); }

	void Ol3s::turnEncoder(const bool _clockwise)
	{
		if (!m_liveEdit->enabled())
		{
			encoderTrigger(_clockwise);
			return;
		}
		const auto address = m_liveEdit->firmware().encoderDelta;
		m_mcu->write16(address, static_cast<uint16_t>(m_mcu->read16(address) + (_clockwise ? 1 : -1)));
	}

	void Ol3s::factoryReset(bool guitarMode)
	{
		// Bit positions match the documented port-5 / port-6 layout in
		// Ol3sMcu (and Ol3sButtons.h on the editor side).
		constexpr uint16_t kBtnParamLeft   = 1u << 5;	// PARAMETER ◄
		constexpr uint16_t kBtnWrite       = 1u << 6;	// WRITE
		constexpr uint16_t kBtnEncoderPush = 1u << 8;	// VALUE knob (ENTER)

		const uint16_t prevButtons = m_buttons;
		initState(); // Cancel any previous call/transaction before the explicit reset.

		// Power-cycle the MCU. The firmware samples VALUE during early boot
		// and enters the factory-reset menu instead of the normal patch
		// screen if it's held. The state counter is monotonic across a
		// reset, so rebase the wall-clock target onto it rather than onto
		// zero — otherwise the next processSample spins millions of cycles
		// trying to "catch up".
		m_mcu->reset();
		m_h8CyclesTarget = static_cast<double>(m_mcu->cycles());

		auto runFor = [this](float _seconds)
		{
			const auto samples = static_cast<size_t>(_seconds * getSamplerate());
			float oL = 0.f, oR = 0.f;
			for(size_t i = 0; i < samples; ++i)
				processSample(0.f, 0.f, oL, oR);
		};

		// Phase 1: hold VALUE through power-on so the firmware latches the
		// factory-reset entry path. ~2 s is enough; we add a small margin.
		setButtons(kBtnEncoderPush);
		runFor(3.5f);

		// Phase 2: release, brief idle so the keyup is observed before the
		// next press.
		setButtons(0);
		runFor(0.5f);

		// Phase 3: tap PARAMETER◄.
		setButtons(kBtnParamLeft);
		runFor(0.5f);
		setButtons(0);
		runFor(0.5f);
		
		// Select guitar mode if requested
		if (guitarMode)
		{
			encoderTrigger(true);
			runFor(0.5f);
		}

		// Phase 4: tap WRITE — commits the reset.
		setButtons(kBtnWrite);
		runFor(0.5f);
		setButtons(0);

		// Phase 5: let the firmware finish writing factory defaults to SRAM
		// before handing control back to the caller.
		runFor(3.5f);

		setButtons(prevButtons);

		// Phase 6: power-cycle and boot, offline as well. A host write that
		// arrives while the firmware is still on its splash screens is lost,
		// so the host must find the unit on the play screen: a session the
		// DAW restores right after instantiation lands then.
		m_mcu->reset();
		m_h8CyclesTarget = static_cast<double>(m_mcu->cycles());
		bootOffline();
	}

	void Ol3s::bootOffline()
	{
		// processAudio() rather than processSample(), so the board asks the
		// firmware for its state as it does when running live and the mirror
		// is complete on return. The rate may switch to 48 kHz on the way.
		constexpr size_t kBlock = 256;
		std::array<float, kBlock> silence {}, left {}, right {};
		synthLib::TAudioInputs inputs {};
		synthLib::TAudioOutputs outputs {};
		inputs[0] = inputs[1] = silence.data();
		outputs[0] = left.data();
		outputs[1] = right.data();

		// What the panel and the firmware emit meanwhile is setup, not
		// output. An open editor gets the final panel state instead.
		std::vector<synthLib::SMidiEvent> discarded;
		for (float t = 0.f; t < kBootSeconds; t += static_cast<float>(kBlock) / getSamplerate())
		{
			processAudio(inputs, outputs, kBlock);
			readMidiOut(discarded);
			discarded.clear();
		}
		emitFullState();
	}

	void Ol3s::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		// firmware output — its DT1 replies (RQ1 answers, bulk dumps) feed the
		// session-state mirror on the way out
		std::vector<synthLib::SMidiEvent> firmwareOut;
		m_midiOutParser.getEvents(firmwareOut);
		for (const auto& event : firmwareOut)
		{
			const auto parsed = ol3s::parse(event.sysex.data(), event.sysex.size());
			// An old RQ1 may be in flight when a new edit or preset arrives.
			// Never let that reply overwrite newer intent in either UI or state.
			if (m_holdStateReplies && parsed && parsed->kind == ol3s::ParsedMessage::Kind::DataSet1)
				continue;
			m_state.receive(event);
			_midiOut.push_back(event);
			if (m_editSequence && parsed && parsed->kind == ol3s::ParsedMessage::Kind::DataSet1
				&& parsed->address == ol3s::kAddrTemporaryBuffer
				&& m_state.getTemporaryRecordSize() && parsed->dataSize >= m_state.getTemporaryRecordSize())
			{
				const auto message = ol3s::editEnvelope(10, m_editSequence, parsed->data, m_state.getTemporaryRecordSize());
				synthLib::SMidiEvent snapshot(synthLib::MidiEventSource::Device);
				snapshot.sysex.assign(message.begin(), message.end());
				_midiOut.push_back(std::move(snapshot));
			}
		}

		if (!m_pendingMidiOut.empty())
		{
			_midiOut.insert(_midiOut.end(), m_pendingMidiOut.begin(), m_pendingMidiOut.end());
			m_pendingMidiOut.clear();
		}
	}

	bool Ol3s::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& /*_response*/)
	{
		if (_ev.sysex.size() >= 3 && _ev.sysex[1] == 0x7d && _ev.sysex[2] == 11)
		{
			uint32_t sequence;
			if (!ol3s::readEditEnvelope(_ev.sysex, 11, sequence))
				return true;
			synthLib::SMidiEvent inner(_ev);
			inner.sysex = {0xf0};
			inner.sysex.insert(inner.sysex.end(), _ev.sysex.begin() + 7, _ev.sysex.end());
			const auto native = ol3s::parse(inner.sysex.data(), inner.sysex.size());
			if (!ol3s::LiveEdit::parse(inner.sysex)
				&& (!native || (native->kind != ol3s::ParsedMessage::Kind::DataSet1
					&& native->kind != ol3s::ParsedMessage::Kind::RequestData1)))
				return true;
			m_editSequence = sequence;
			m_holdStateReplies = m_refreshAfterEdits = true;
			std::vector<synthLib::SMidiEvent> ignored;
			return sendMidi(inner, ignored);
		}
		const bool live = ol3s::LiveEdit::isMessage(_ev.sysex);
		if (live && !mirrorEvent(m_state, _ev))
			return true; // Malformed/stale internal commands never reach SCI.
		if (!live && mirrorEvent(m_state, _ev))
			// Raw native DT1 writes need the same stale-reply protection as the
			// controller's ordered envelopes. An older RQ1 may still be in flight.
			m_holdStateReplies = m_refreshAfterEdits = true;

		// Input gain is outside the emulated MCU and can apply immediately.
		if (synthLib::fp::isFrontPanel(_ev.sysex)
			&& _ev.sysex[synthLib::fp::g_typeIndex] == static_cast<uint8_t>(synthLib::fp::Type::Param))
			return m_frontPanel.receive(_ev.sysex);

		// Revisions protect later intent when an earlier firmware call completes.
		// Work is proportional to the patch size, never to the queue length.
		++m_editRevision;
		uint32_t offset = 0;
		size_t count = 0;
		if (live)
		{
			const auto edit = ol3s::LiveEdit::parse(_ev.sysex);
			const auto* field = edit->field(*m_factoryPresets);
			offset = field->address;
			count = field->wireSize();
		}
		else if (const auto native = ol3s::parse(_ev.sysex.data(), _ev.sysex.size()); native
			&& native->kind == ol3s::ParsedMessage::Kind::DataSet1
			&& native->address >= ol3s::kAddrTemporaryBuffer
			&& native->address < ol3s::kAddrTemporaryBuffer + m_temporaryRevision.size())
		{
			offset = native->address - ol3s::kAddrTemporaryBuffer;
			count = std::min(native->dataSize, m_temporaryRevision.size() - offset);
		}
		std::fill_n(m_temporaryRevision.begin() + offset, count, m_editRevision);

		if (live || !m_editQueue.empty() || m_liveEdit->active() || m_recoveryUntil)
		{
			queueEdit(_ev, live);
			m_holdStateReplies = m_refreshAfterEdits = true;
			return true;
		}
		return sendMidiDirect(_ev);
	}

	void Ol3s::queueEdit(const synthLib::SMidiEvent& _event, const bool _live)
	{
		if (_live && !m_editQueue.empty())
		{
			auto& last = m_editQueue.back();
			const auto previous = ol3s::LiveEdit::parse(last.event.sysex);
			const auto next = ol3s::LiveEdit::parse(_event.sysex);
			if (previous && previous->algorithm == next->algorithm && previous->recordOffset == next->recordOffset)
			{
				last.event = _event;
				last.revision = m_editRevision;
				return;
			}
			if (last.snapshot)
			{
				// This snapshot and the edit share an algorithm: nothing can change
				// it without inserting a barrier. Update its payload/checksum in place.
				const auto* field = next->field(*m_factoryPresets);
				uint8_t data[2]{uint8_t(next->value), 0};
				if (field->wireSize() == 2)
					ol3s::packTwoByte(next->value, data);
				auto& message = last.event.sysex;
				auto& checksum = message[message.size() - 2];
				for (unsigned i = 0; i < field->wireSize(); ++i)
				{
					auto& byte = message[8 + field->address + i]; // DT1 header: F0 + ID/model/command + address.
					checksum = (checksum + byte - data[i]) & 127;
					byte = data[i];
				}
				last.revision = m_editRevision;
				return;
			}
			if (m_tailLiveEdits >= kMaxLiveEdits && collapseEditTail())
				return;
		}
		m_editQueue.push_back({_event, m_editRevision, false});
		m_tailLiveEdits = _live ? m_tailLiveEdits + 1 : 0;
	}

	bool Ol3s::collapseEditTail()
	{
		ol3s::Buffer data;
		if (!m_tailLiveEdits || !m_state.readTemporary(data))
			return false;
		// Only the trailing uninterrupted run is replaced. All accepted intent
		// up to this point belongs in its snapshot, including a new overflow edit.
		for (size_t i = 0; i < m_tailLiveEdits; ++i)
			m_editQueue.pop_back();
		synthLib::SMidiEvent event(synthLib::MidiEventSource::Host);
		const auto dump = ol3s::setTemporaryBlock(ol3s::kDeviceIdBroadcast, 0, data.data(), data.size());
		event.sysex.assign(dump.begin(), dump.end());
		m_editQueue.push_back({std::move(event), m_editRevision, true});
		std::fill_n(m_temporaryRevision.begin(), data.size(), m_editRevision);
		m_tailLiveEdits = 0;
		return true;
	}

	void Ol3s::popEdit()
	{
		if (m_tailLiveEdits == m_editQueue.size())
			--m_tailLiveEdits;
		m_editQueue.pop_front();
	}

	bool Ol3s::sendMidiDirect(const synthLib::SMidiEvent& _ev)
	{
		// Front panel frames are handled here, not forwarded to the
		// firmware's SCI2 RX.
		if (m_frontPanel.receive(_ev.sysex))
			return true;

		// Push the event's bytes into the SCI2 RX FIFO. The H8 firmware
		// will pick them up via its UART IRQ on the next tick.
		if(!_ev.sysex.empty())
		{
			// The firmware only accepts DT1 data writes while the panel shows
			// the play screen: its sysex parser gates them on a firmware-specific RAM flag
			// (bit 0 = temp buffer, cleared by every edit/menu page, restored
			// by the play-screen return). So the editor can edit parameters no
			// matter where the user navigated the panel, do what a user would:
			// hold the message back and press EXIT until the firmware is back
			// on the play screen, then deliver (see updateAutoExit()). While a
			// queue exists, everything queues behind it to preserve ordering.
			const bool isDataSet = _ev.sysex.size() > 5 &&
				_ev.sysex[1] == 0x41 && _ev.sysex[3] == 0x61 && _ev.sysex[4] == 0x12;

			if (isDataSet && !(m_mcu->read8(m_liveEdit->firmware().sysexModeFlag) & 0x01))
			{
				m_pendingHostSysex.emplace_back(_ev.sysex.begin(), _ev.sysex.end());
				return true;
			}

			queueHostSysex(_ev.sysex.data(), _ev.sysex.size());
			return true;
		}

		const auto length = synthLib::MidiBufferParser::lengthFromStatusByte(_ev.a);
		m_mcu->uart2Receive(_ev.a);
		if(length > 1) m_mcu->uart2Receive(_ev.b);
		if(length > 2) m_mcu->uart2Receive(_ev.c);
		return true;
	}

	void Ol3s::serviceEditQueue()
	{
		const auto& firmware = m_liveEdit->firmware();
		if (m_liveEdit->active())
			return;
		if (m_recoveryUntil)
		{
			if (m_mcu->cycles() < m_recoveryUntil)
				return;
			m_recoveryUntil = 0;
			// Recovery replays the latest desired state, including events that
			// arrived during reboot. Do not replay obsolete intermediate edits.
			std::vector<ol3s::Buffer> dumps;
			m_state.createDumps(dumps, ol3s::kDeviceIdBroadcast);
			m_editQueue.clear();
			m_tailLiveEdits = 0;
			for (const auto& dump : dumps)
			{
				synthLib::SMidiEvent event(synthLib::MidiEventSource::Host);
				event.sysex.assign(dump.begin(), dump.end());
				sendMidiDirect(event);
			}
		}
		for (unsigned serviced = 0; serviced < 8 && !m_editQueue.empty(); ++serviced)
		{
			// Do not transfer a backlog into the UART/auto-exit queues at once.
			if (m_mcu->machine().sci(1).rx_pending() || !m_pendingHostSysex.empty())
				break;
			if (m_editQueue.front().snapshot && (m_mcu->cycles() < m_wireQuietAfter
				|| (m_liveEdit->enabled() && (m_csp->base().muted || m_mcu->read8(firmware.busyFlag)))))
				break;
			const auto edit = ol3s::LiveEdit::parse(m_editQueue.front().event.sysex);
			if (edit)
			{
				if (m_liveEdit->enabled() && (m_mcu->machine().sci(1).rx_pending() || !m_pendingHostSysex.empty()
					|| m_mcu->cycles() < m_wireQuietAfter || m_csp->base().muted || m_mcu->read8(firmware.busyFlag)))
					break;
				if (m_liveEdit->enabled() && m_mcu->read8(firmware.liveRecord) != uint8_t(edit->algorithm)
					&& m_mcu->read8(0x83778) != uint8_t(edit->algorithm))
				{
					popEdit(); // Stale command after a native program change.
					m_editWaitStart = 0;
					continue;
				}
				if (!m_editWaitStart)
					m_editWaitStart = m_mcu->cycles();
				if (m_liveEdit->supported(*edit) && m_mcu->cycles() - m_editWaitStart < 16'000'000)
					break;
				// A native reload is already necessary. If all remaining work is
				// one live-edit run, apply its final state once instead of repeating
				// a full reload for every field. Never cross any other MIDI event.
				if (m_tailLiveEdits == m_editQueue.size() && m_tailLiveEdits > 1 && collapseEditTail())
				{
					m_editWaitStart = 0;
					continue;
				}
				// Unsupported firmware/field or a busy/incompatible panel: retain
				// the native DT1 + SCR path, in the original event order.
				if (m_factoryPresets)
				{
					const auto data = edit->dataSet(*m_factoryPresets);
					const auto scr = ol3s::setTemporarySoundChangeRequest(ol3s::kDeviceIdBroadcast,
						m_factoryPresets->getSoundChangeRequestOffset(edit->algorithm), edit->algorithm);
					for (const auto& message : {data, scr})
					{
						synthLib::SMidiEvent event(synthLib::MidiEventSource::Host);
						event.sysex.assign(message.begin(), message.end());
						sendMidiDirect(event);
					}
				}
			}
			else
			{
				const auto& queued = m_editQueue.front();
				sendMidiDirect(queued.event);
				if (queued.snapshot)
				{
					const auto native = ol3s::parse(queued.event.sysex.data(), queued.event.sysex.size());
					synthLib::SMidiEvent scr(synthLib::MidiEventSource::Host);
					const auto data = ol3s::setTemporarySoundChangeRequest(ol3s::kDeviceIdBroadcast,
						native->dataSize, ol3s::Algorithm(native->data[0]));
					scr.sysex.assign(data.begin(), data.end());
					sendMidiDirect(scr);
				}
			}
			popEdit();
			m_editWaitStart = 0;
		}
		if (m_editQueue.empty() && m_pendingHostSysex.empty() && !m_mcu->machine().sci(1).rx_pending()
			&& m_mcu->cycles() >= m_wireQuietAfter && m_refreshAfterEdits)
		{
			// Previous replies have had time to drain. Request a new firmware
			// snapshot now; this also reconciles dependent/clamped values.
			m_holdStateReplies = m_refreshAfterEdits = false;
			m_stateRefreshCountdown = 0;
		}
	}

	void Ol3s::runMcu(const uint64_t _target)
	{
		const auto& firmware = m_liveEdit->firmware();
		if (m_mcu->machine().sci(1).rx_pending() || !m_pendingHostSysex.empty())
			m_wireQuietAfter = m_mcu->cycles() + 1'600'000; // 200 ms after the final MIDI byte.
		const bool waiting = !m_editQueue.empty() && ol3s::LiveEdit::isMessage(m_editQueue.front().event.sysex)
			&& !m_recoveryUntil && m_liveEdit->enabled() && m_mcu->cycles() >= m_wireQuietAfter
			&& !m_csp->base().muted && !m_mcu->buttons && !m_mcu->read8(firmware.busyFlag)
			&& m_mcu->read8(0xff8d) <= 1;
		if (!m_liveEdit->active() && !waiting)
		{
			if (_target > m_mcu->cycles())
				m_mcu->run(_target - m_mcu->cycles());
			return;
		}
		while (m_mcu->cycles() < _target)
		{
			if (m_liveEdit->active())
			{
				const auto result = m_liveEdit->poll();
				if (result == ol3s::LiveEditCall::Result::Failed)
				{
					recoverLiveEdit();
					return;
				}
				if (result == ol3s::LiveEditCall::Result::Complete)
				{
					m_refreshAfterEdits = true;
					// Capture firmware values only where no newer edit owns the byte.
					// Saves never need a UART reply or a replay of the pending queue.
					const auto algorithm = ol3s::Algorithm(m_mcu->read8(firmware.liveRecord));
					if (m_factoryPresets && uint8_t(algorithm) < ol3s::kAlgorithmCount)
					{
						std::array<uint8_t, ol3s::State::kTemporaryWindow> data{};
						for (const auto& field : m_factoryPresets->getParameterLayout(algorithm))
						{
							const auto address = firmware.liveRecord + field.recordOffset;
							if (field.encoding == ol3s::ParameterEncoding::Byte)
								data[field.address] = m_mcu->read8(address) & 127;
							else
								ol3s::packTwoByte(field.encoding == ol3s::ParameterEncoding::Word14
									? m_mcu->read16(address) : m_mcu->read8(address), data.data() + field.address);
						}
						if (m_temporaryRevision[0] <= m_activeEditRevision && m_state.getAlgorithm() == algorithm)
							for (unsigned i = 0; i < m_factoryPresets->getSoundChangeRequestOffset(algorithm); ++i)
								if (m_temporaryRevision[i] <= m_activeEditRevision)
									m_state.writeTemporary(i, data.data() + i, 1);
					}
					break;
				}
			}
			else if (waiting && !m_csp->base().muted)
			{
				const auto edit = ol3s::LiveEdit::parse(m_editQueue.front().event.sysex);
				if (edit && m_liveEdit->start(*edit))
				{
					m_activeEditRevision = m_editQueue.front().revision;
					popEdit();
					m_editWaitStart = 0;
				}
			}
			// If admission failed at the boundary, execute that instruction once
			// before arming the stop again. Otherwise run cached instructions in
			// batches, retaining normal peripheral deadlines and sample budgets.
			const auto& regs = m_mcu->machine().cpu().regs();
			if (regs.cp == 0 && regs.pc == firmware.mainLoop)
				m_mcu->run(1);
			else
				m_mcu->run(_target - m_mcu->cycles(), firmware.mainLoop);
		}
	}

	void Ol3s::recoverLiveEdit()
	{
		// A timed-out/faulted handler may have changed RAM and DSP state.
		// Reboot and replay a complete native snapshot; never resume a saved
		// register context and pretend the partial effects were rolled back.
		m_liveEdit->disable();
		m_editQueue.clear();
		m_tailLiveEdits = 0;
		m_pendingHostSysex.clear();
		m_autoExitPhase = m_autoExitCountdown = m_autoExitAttempts = 0;
		setButtons(0);
		m_midiOutParser = synthLib::MidiBufferParser(synthLib::MidiEventSource::Device);
		m_mcu->reset();
		m_h8CyclesTarget = double(m_mcu->cycles());
		m_recoveryUntil = m_mcu->cycles() + uint64_t(kH8ClockHz * kBootSeconds);
		m_wireQuietAfter = m_recoveryUntil + 1'600'000;
		m_holdStateReplies = m_refreshAfterEdits = true;
	}

	void Ol3s::updateSampleRate(const float _rate)
	{
		const auto ratio = _rate / m_samplerate;
		// Preserve the remaining wall time of firmware/UI delays.
		m_bulkLoadHold = static_cast<int>(m_bulkLoadHold * ratio);
		if(m_stateRefreshCountdown >= 0)
			m_stateRefreshCountdown = static_cast<int>(m_stateRefreshCountdown * ratio);
		m_autoExitCountdown = static_cast<int>(m_autoExitCountdown * ratio);
		m_overloadHoldL = static_cast<int>(m_overloadHoldL * ratio);
		m_overloadHoldR = static_cast<int>(m_overloadHoldR * ratio);
		m_samplerate = _rate;
		m_pitchComparator.setSampleRate(_rate);
		m_dist.setSampleRate(_rate);
		if (m_hostRate <= 0)
		{
			m_analogL.setSampleRate(_rate);
			m_analogR.setSampleRate(_rate);
		}
		else
		{
			// The tables were prepared in setSamplerate; only discard the old wet
			// stream on a clock change. The host-rate dry history remains continuous.
			(_rate == 48000 ? m_host48 : m_host32).reset();
		}
		m_odRetHpB = kOdRetHpOmega / _rate;
	}

	void Ol3s::updateCspOutputRate()
	{
		// The firmware switches the clock right after muting the CSP, before it uploads the new program. The
		// output pair follows the select on every sample (processConverterSample), so the old pair, which the new
		// program no longer refreshes, is never heard; the clock itself changes here, between blocks.
		if(!m_mcu->sampleClockKnown())
			return;
		const auto rate = m_mcu->sampleClock32() ? 32000.0f : 48000.0f;
		if(rate != m_samplerate)
			updateSampleRate(rate);
	}

	void Ol3s::updateAutoExit(const size_t _samples)
	{
		if (m_pendingHostSysex.empty())
			return;

		if (m_mcu->read8(m_liveEdit->firmware().sysexModeFlag) & 0x01)
		{
			// Play screen reached (or firmware gave up below and we flushed) —
			// release our synthetic EXIT and deliver the held messages in order.
			m_mcu->buttons = static_cast<uint16_t>(m_mcu->buttons & ~kAutoExitButtonMask);
			m_autoExitPhase = 0;
			m_autoExitCountdown = 0;
			m_autoExitAttempts = 0;
			for (const auto& sysex : m_pendingHostSysex)
				deliverToFirmware(sysex.data(), sysex.size());
			m_pendingHostSysex.clear();
			return;
		}

		if (m_autoExitAttempts >= kAutoExitMaxAttempts)
		{
			// The firmware refuses to return to the play screen (e.g. a modal
			// state). Deliver anyway — worst case the firmware drops the write,
			// which is what would have happened without the auto-EXIT.
			m_mcu->buttons = static_cast<uint16_t>(m_mcu->buttons & ~kAutoExitButtonMask);
			m_autoExitPhase = 0;
			m_autoExitCountdown = 0;
			m_autoExitAttempts = 0;
			for (const auto& sysex : m_pendingHostSysex)
				deliverToFirmware(sysex.data(), sysex.size());
			m_pendingHostSysex.clear();
			return;
		}

		if (m_autoExitCountdown > static_cast<int>(_samples))
		{
			m_autoExitCountdown -= static_cast<int>(_samples);
			return;
		}

		if (m_autoExitPhase == 0)
		{
			// press EXIT long enough for the firmware's key scan to see it
			m_mcu->buttons = static_cast<uint16_t>(m_mcu->buttons | kAutoExitButtonMask);
			m_autoExitPhase = 1;
			m_autoExitCountdown = static_cast<int>(kAutoExitPressSamples * m_samplerate / 32000.0f);
		}
		else
		{
			m_mcu->buttons = static_cast<uint16_t>(m_mcu->buttons & ~kAutoExitButtonMask);
			m_autoExitPhase = 0;
			m_autoExitCountdown = static_cast<int>(kAutoExitReleaseSamples * m_samplerate / 32000.0f);
			++m_autoExitAttempts;
		}
	}

	void Ol3s::resetOnTransport()
	{
		// The delay memory, silent: the reverb and delay tails of what played before are gone
		m_csp->clearERAM();
		// Reloading the program needs silent firmware time before the first input sample.
		if (!isNonRealtime())
			return;

		// and the patch loaded again from clean working memory (see m_reloadHold), so its LFOs restart. Only on the
		// play screen with nothing in flight: anywhere else the reload would wait for an EXIT the user did not press
		if (!m_liveEdit || !m_state.isTemporaryComplete() || !m_editQueue.empty() || m_liveEdit->active()
			|| m_recoveryUntil || !m_pendingHostSysex.empty()
			|| !(m_mcu->read8(m_liveEdit->firmware().sysexModeFlag) & 0x01))
			return;

		std::vector<ol3s::Buffer> dumps;
		m_state.createDumps(dumps, ol3s::kDeviceIdBroadcast);

		m_reloadArmed = static_cast<int>(kReloadArmSamples * m_samplerate / 32000.0f);
		m_reloadRunSamples = -1;
		std::vector<synthLib::SMidiEvent> response;
		for (const auto& d : dumps)
		{
			// the temp record and the SCR that applies it; the System block is not part of the patch
			if (d.size() > 5 && d[4] == ol3s::kCmdDataSet1 && d[5] == 0x65)
				continue;
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Host);
			e.sysex.assign(d.begin(), d.end());
			sendMidi(e, response);
		}
	}

	void Ol3s::resetOnTransportSettled()
	{
		// The firmware took its time to start the reload, a little more or less on every play. The CSP runs on to the
		// same sample count from its release on every play, and the host rate converters start over: the play
		// begins at the same point of every LFO
		if (m_reloadRunSamples < 0)
			return;
		const auto target = static_cast<int64_t>(static_cast<float>(getResetOnTransportSettleMs()) * m_samplerate / 1000.0f);
		double wetL, wetR;
		while (m_reloadRunSamples >= 0 && m_reloadRunSamples < target)
			processConverterSample(0.0, 0.0, wetL, wetR);
		m_reloadRunSamples = -1;
		m_host48.reset();
		m_host32.reset();
	}

	void Ol3s::updateReloadHold()
	{
		if (m_cspLoadMode && m_reloadArmed > 0)
		{
			m_csp->clearIRAM();
			m_csp->clearERAM();
			m_reloadHold = true;
		}
		else if (!m_cspLoadMode && m_reloadHold)
		{
			m_reloadUploaded = true;
		}
	}

	void Ol3s::releaseReloadHold()
	{
		// The sample that is running stays held, the firmware's write is in the first one the CSP runs. The
		// samples count from this write on, wherever in a sample it came
		m_reloadUploaded = false;
		m_reloadRelease = true;
		m_h8CyclesTarget = static_cast<double>(m_mcu->cycles());
	}

	void Ol3s::processAudio(const synthLib::TAudioInputs& _inputs,
	                             const synthLib::TAudioOutputs& _outputs, size_t _samples)
	{
		if (m_hostRate > 0)
		{
			processHostAudio(_inputs, _outputs, _samples);
			return;
		}

		serviceEditQueue();
		updateAutoExit(_samples);
		updateBulkLoadOverride(_samples);
		updateStateRefresh(_samples);
		updatePanelMode();

		const float* inL  = _inputs[0];
		const float* inR  = _inputs[1];
		float*       outL = _outputs[0];
		float*       outR = _outputs[1];

		// The plugin reports getExtraLatencySamples() of latency to the host.
		// The board runs on the audio thread and has no buffer of its own to
		// hold the output back, so without this the host would compensate for
		// a delay that is not there and the output would land early (EMU-105
		// on the SXX-330). Zero by default, see Ol3sProcessor.
		m_outputDelay.setLength(getExtraLatencySamples());

		for(size_t s = 0; s < _samples; ++s)
		{
			// INPUT volume is the IC19 gain, in front of everything the
			// processSample() input stage models
			const float l = (inL ? inL[s] : 0.f) * m_inputGain;
			const float r = (inR ? inR[s] : 0.f) * m_inputGain;

			std::array<float, 2> out {};
			processSample(l, r, out[0], out[1]);
			m_outputDelay.process(out);

			if(outL) outL[s] = out[0];
			if(outR) outR[s] = out[1];
		}

		updateLedState(_samples);
		// Publish the rate for the next conversion block.
		updateCspOutputRate();
	}

	uint8_t Ol3s::computePanelModeByte() const
	{
		// b0 = the firmware's sysex mode flag bit 0, set only while the play
		// screen is up. That is also the "main patch view" the editor needs for
		// its inline patch rename — see frontPanel::PanelModePlayScreen.
		return static_cast<uint8_t>(m_mcu->read8(m_liveEdit->firmware().sysexModeFlag) & 0x01);
	}

	void Ol3s::updatePanelMode()
	{
		const auto mode = computePanelModeByte();
		if(mode == m_lastPanelMode)
			return;
		frontPanel::sendPanelMode(m_pendingMidiOut, mode);
		m_lastPanelMode = mode;
	}

	uint8_t Ol3s::computeLedByte() const
	{
		// b0..2 are the three firmware-driven front-panel LEDs on P4DR:
		// b0 = UTILITY, b1 = CONTROL 1, b2 = EFFECT (encoder). b3/b4 are the
		// computed OVERLOAD L/R indicators.
		auto state = static_cast<uint8_t>(leds() & 0x07);
		if(m_overloadHoldL > 0) state |= 0x08;	// b3 = OVERLOAD L (computed)
		if(m_overloadHoldR > 0) state |= 0x10;	// b4 = OVERLOAD R (computed)
		return state;
	}

	void Ol3s::updateLedState(const size_t _samples)
	{
		// OVERLOAD from the block's positive input peak (see kOverloadThreshold).
		// Initial sync for a freshly-opened editor is handled by emitFullState()
		// (RequestState), so we only emit on change here.
		const int holdSamples = static_cast<int>(kOverloadHoldSec * m_samplerate);
		const int dec = static_cast<int>(_samples);

		if(m_overloadPeakL >= kOverloadThreshold) m_overloadHoldL = holdSamples;
		else                                      m_overloadHoldL = std::max(0, m_overloadHoldL - dec);
		if(m_overloadPeakR >= kOverloadThreshold) m_overloadHoldR = holdSamples;
		else                                      m_overloadHoldR = std::max(0, m_overloadHoldR - dec);
		m_overloadPeakL = m_overloadPeakR = 0.0;

		const auto state = computeLedByte();
		if(state != m_lastLedState)
		{
			sendLeds(state);
			m_lastLedState = state;
		}
	}

	void Ol3s::emitFullState()
	{
		// Editor just connected (or reconnected): push the complete LCD + LED
		// state so it doesn't sit on stale/blank content until the next change.
		synthLib::fp::sendLcdCgRam(m_pendingMidiOut, m_lcd.getCgRam());
		sendLcdText();
		sendLcdCursor();

		const auto state = computeLedByte();
		sendLeds(state);
		m_lastLedState = state;

		frontPanel::sendInputVolume(m_pendingMidiOut, m_inputVolume);

		const auto mode = computePanelModeByte();
		frontPanel::sendPanelMode(m_pendingMidiOut, mode);
		m_lastPanelMode = mode;
	}

	void Ol3s::processSample(float _inL, float _inR, float& _outL, float& _outR)
	{
		// Input jack -> IC19 pre-emphasis (and INPUT volume) -> IC16a. The
		// pitch detector taps the left IC16a output, ahead of the ADC.
		// Host full scale is half the ADC's; values are in ADC full-scale
		// units from here on. The op-amps clip just above ADC full scale.
		// The dry tap for the output stage is this analog signal, so bypass
		// and a unity CSP pass-through come out equally loud.
		const double preL = std::clamp(0.5 * m_analogL.preEmphasis(_inL), -kOpampSwing, kOpampSwing);
		const double preR = std::clamp(0.5 * m_analogR.preEmphasis(_inR), -kOpampSwing, kOpampSwing);

		double wetL, wetR;
		processConverterSample(preL, preR, wetL, wetR);

		// IC23 sums the DAC output (effect MOSFET) and the dry tap (Q29). The
		// firmware drives the two gates separately: both open mutes, both
		// closed mixes.
		double sumL = 0.0, sumR = 0.0;
		if (m_mcu->analogRouting().effectOn)
		{
			sumL += wetL;
			sumR += wetR;
		}
		if (m_mcu->analogRouting().effectOff)
		{
			sumL += preL;
			sumR += preR;
		}
		_outL = static_cast<float>(m_analogL.output(sumL));
		_outR = static_cast<float>(m_analogR.output(sumR));
	}

	void Ol3s::processConverterSample(const double _preL, const double _preR, double& _wetL, double& _wetR)
	{
		m_overloadPeakL = std::max(m_overloadPeakL, _preL);
		m_overloadPeakR = std::max(m_overloadPeakR, _preR);

		// Pitch-detection: feed the input through the analog comparator and
		// report any output edge to the H8's FTI1 pin. Done before stepping
		// the H8 so the input-capture latch sees the edge during this audio
		// frame's instructions.
		const auto pitchEdge = m_pitchComparator.processSample(static_cast<float>(_preL * kIc16FullScaleV));
		if(pitchEdge.occurred)
			m_mcu->frtSignalCapture(0, pitchEdge.rising);

		// Drive the H8 forward by however many cycles fit in one audio
		// sample of wall-clock time. We accumulate the (non-integer)
		// target so 44.1 kHz / 48 kHz don't drift over time. run()
		// stops at the first instruction boundary past the target and
		// the next sample absorbs the overshoot.
		m_h8CyclesTarget += kH8ClockHz / m_samplerate;
		const uint64_t target = static_cast<uint64_t>(m_h8CyclesTarget);
		runMcu(target);

		// Re-cache the CSP program if the H8 just wrote PRAM.
		m_csp->checkTaint();

		auto* sioIn  = m_csp->getSIOInput();
		auto* sioOut = m_csp->getSIOOutput();
		auto& analogRouting = m_mcu->analogRouting();

		// The CSP routes the analog clipper into its right input when odDsOn is set. Skip the disconnected path.
		// Its DC-blocking stages can take about 10 ms to settle when reconnected.
		const bool distActive = analogRouting.odDsOn;

		double inDist = 0.0;
		if(distActive)
		{
			const float odVolts = m_dist.process(
				static_cast<int32_t>(sioOut[kCspOut_OdInput]),
				static_cast<int32_t>(sioOut[kCspOut_OdDrive]),
				!analogRouting.dsGain,
				!analogRouting.odOn);

			// Return coupling: pin 7 -> C111 10u -> (100k shunt) -> MOSFET
			// -> 3.9k -> ADC virtual ground. The cap against 100k || 3.9k
			// is a ~4.2 Hz high-pass that blocks the clipper's DC.
			m_odRetHpState += m_odRetHpB * (odVolts - m_odRetHpState);
			const double odAc = odVolts - m_odRetHpState;

			// volts -> ADC full-scale units via the return amp (R79 / R85 on
			// IC16b) and the ADC scale; it can overdrive the ADC, see below
			inDist = odAc * kOdReturnInvGain / kAdcFullScaleV;
		}

		// IC16b is a virtual-ground summer in front of the right ADC: the
		// input through Q26 (odDsOff) and the distortion return through Q25
		// (odDsOn), mixed when both are on. The ADC clips at its full scale.
		double adcR = 0.0;
		if (analogRouting.odDsOff)
			adcR += _preR;
		if (distActive)
			adcR += inDist;

		const int32_t scaledL = static_cast<int32_t>(std::clamp(_preL, -1.0, 1.0) * kCsp24bitMax);
		const int32_t scaledR = static_cast<int32_t>(std::clamp(adcR, -1.0, 1.0) * kCsp24bitMax);

		sioIn[kCspInL_32] = scaledL;	// 32 kHz left
		sioIn[kCspInL_48] = scaledL;	// 48 kHz left
		sioIn[kCspInR]    = scaledR;	// shared right + distortion return

		if (m_reloadArmed > 0 && --m_reloadArmed == 0)
			m_reloadHold = m_reloadUploaded = m_reloadRelease = false;

		if (m_reloadRelease)
		{
			m_reloadRelease = m_reloadHold = false;
			m_reloadArmed = 0;
			m_reloadRunSamples = 0;
		}

		if (m_reloadRunSamples >= 0)
			++m_reloadRunSamples;

		if (m_reloadHold)
		{
			// the CSP stands still through the reload's upload, its outputs silent (see m_reloadHold)
			std::fill_n(sioOut, std::size(m_csp->runtime().sioOutput), 0);
		}
		else
		{
			m_csp->sync();
			m_csp->runProgram();
		}

		// Emit the output pair of the selected clock (see
		// updateCspOutputRate). Until the firmware selects one, mute the CSP
		// output instead of mixing stale slots from different rates.
		int32_t cspL, cspR;
		if (m_mcu->sampleClockKnown())
		{
			const bool clock32 = m_mcu->sampleClock32();
			cspL = clock32 ? sioOut[kCspOutL_32] : sioOut[kCspOutL_48];
			cspR = clock32 ? sioOut[kCspOutR_32] : sioOut[kCspOutR_48];
		}
		else
		{
			cspL = cspR = 0;
		}

		_wetL = cspL / kCsp24bitMax;
		_wetR = cspR / kCsp24bitMax;
	}

	void Ol3s::processHostAudio(const synthLib::TAudioInputs& _inputs,
		const synthLib::TAudioOutputs& _outputs, const size_t _samples)
	{
		auto& bridge = m_samplerate == 48000 ? m_host48 : m_host32;
		const auto nativeSamples = bridge.ticksForHostSamples(_samples);
		serviceEditQueue();
		updateAutoExit(nativeSamples);
		updateBulkLoadOverride(nativeSamples);
		updateStateRefresh(nativeSamples);
		updatePanelMode();
		m_outputDelay.setLength(getExtraLatencySamples());
		for (size_t s = 0; s < _samples; ++s)
		{
			const float left = (_inputs[0] ? _inputs[0][s] : 0.f) * m_inputGain;
			const float right = (_inputs[1] ? _inputs[1][s] : 0.f) * m_inputGain;
			std::array<double, 2> dry{
				std::clamp(0.5 * m_analogL.preEmphasis(left), -kOpampSwing, kOpampSwing),
				std::clamp(0.5 * m_analogR.preEmphasis(right), -kOpampSwing, kOpampSwing)};
			const auto wet = bridge.process(dry, [this](const auto& _feed)
			{
				std::array<double, 2> output{};
				processConverterSample(_feed[0], _feed[1], output[0], output[1]);
				return output;
			});
			m_hostDryDelay.process(dry);
			const auto& routing = m_mcu->analogRouting();
			const double l = (routing.effectOn ? wet[0] : 0) + (routing.effectOff ? dry[0] : 0);
			const double r = (routing.effectOn ? wet[1] : 0) + (routing.effectOff ? dry[1] : 0);
			std::array<float, 2> output{float(m_analogL.output(l)), float(m_analogR.output(r))};
			m_outputDelay.process(output);
			if (_outputs[0]) _outputs[0][s] = output[0];
			if (_outputs[1]) _outputs[1][s] = output[1];
		}
		updateLedState(nativeSamples);
		updateCspOutputRate();
	}
}
