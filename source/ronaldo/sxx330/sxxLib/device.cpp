#include "device.h"

#include "board.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <cstring>

#include "dsp56kBase/logging.h"
#include "romloader.h"
#include "srv330patch.h"
#include "srv330sysex.h"

#include "synthLib/deviceException.h"
#include "synthLib/midiBufferParser.h"

#include "custom_chips/csp/csp.h"
#include "cpu/v55/machine.hpp"

namespace sxxLib
{
	namespace
	{
		// Where the firmware keeps its live edit buffer in V55 RAM. Identical on all
		// three devices: 8 bytes of "<model>\0" header at 0x400, then the patch.
		constexpr std::size_t kEditBufferOffset = 0x408;

		// Page carrying the plugin-only parameters (mixer, algorithm selector). It has
		// to sit above any page a device parameter can reach: the description loader
		// splits an index >= 128 into (page + 1, index - 128), so device parameters
		// occupy pages 0 and 1. Kept in step with g_paramPagePluginOnly in
		// sxxController.cpp.
		constexpr uint8_t kPluginOnlyPage = 8;

		Rom loadRom(const synthLib::DeviceCreateParams &_params)
		{
			if (!_params.romData.empty())
				return Rom(_params.romData, _params.romName);

			// None found, or none that is one of the three units: an invalid Rom, the constructor reports it
			for (auto& rom : RomLoader::findROMs())
			{
				if (rom.isValid())
					return std::move(rom);
			}
			return {};
		}

		// The firmware's MIDI parser hands each complete SysEx message to its UI task and
		// marks itself busy in a RAM word until that task has applied it. Before it starts
		// on the next message it waits for the word to become non-zero - for 32 ticks, then
		// it shows "SysEx Over Flow" and flushes everything it has received. The wait loop
		// looks the same in all three firmwares:
		//     cmp ix,20h / ble next     83 FE 20 7E xx      (the 32-tick timeout)
		//     next: inc ix              46
		//     cmp word ptr [flag],0     83 3E lo hi 00
		//     be loop                   74 xx
		// and the data segment is the one the UART receive interrupt loads, mov bp,seg /
		// mov ds0,bp (BD lo hi 8E DD). Returns the word's linear address, 0 if not found.
		uint32_t findSysexReadyFlag(const std::vector<uint8_t>& _rom)
		{
			const auto* d = _rom.data();
			const auto size = _rom.size();

			uint32_t offset = 0;
			for (size_t i = 0; i + 5 <= size; ++i)
			{
				if (d[i] != 0x83 || d[i + 1] != 0xfe || d[i + 2] != 0x20 || d[i + 3] != 0x7e)
					continue;
				const auto t = i + 5 + d[i + 4];
				if (t + 7 > size || d[t] != 0x46 || d[t + 1] != 0x83 || d[t + 2] != 0x3e || d[t + 5] != 0x00 || d[t + 6] != 0x74)
					continue;
				const auto o = static_cast<uint32_t>(d[t + 3] | (d[t + 4] << 8));
				if (offset && offset != o)
					return 0;
				offset = o;
			}

			uint32_t segment = 0;
			for (size_t i = 0; i + 5 <= size; ++i)
			{
				if (d[i] != 0xbd || d[i + 3] != 0x8e || d[i + 4] != 0xdd)
					continue;
				const auto s = static_cast<uint32_t>(d[i + 1] | (d[i + 2] << 8));
				if (segment && segment != s)
					return 0;
				segment = s;
			}

			return offset && segment ? (segment << 4) + offset : 0;
		}

		// A message the parser does not hand over (a request, another device ID) never
		// marks it busy; give up waiting for that this long after its last byte arrived.
		constexpr uint32_t kSysexHandoffTimeout = 44100 / 50;
		// Never wait longer than this for the firmware, whatever state it is in.
		constexpr uint32_t kSysexBusyTimeout = 44100 * 2;

		// The firmware copies a program it was sent into the edit buffer within some 30 ms; after this a load
		// counts as done even if the edit buffer differs, the firmware normalised something
		constexpr uint32_t kPendingLoadTimeout = 44100;

		// How long an edit of the editor is its own: the firmware applies one within 20 ms, the sysex queue can hold
		// it back a little longer
		constexpr uint64_t kEditorEditSamples = 44100 / 4;

		bool sameParameters(const srv330::ProgramBlock& _a, const srv330::ProgramBlock& _b)
		{
			if (_a.algorithm != _b.algorithm || _a.slots.size() != _b.slots.size())
				return false;
			for (size_t i = 0; i < _a.slots.size(); ++i)
			{
				if (_a.slots[i].number != _b.slots[i].number)
					return false;
			}
			return true;
		}
		// After the firmware loaded a restored program: the controller waits as long before it sends the
		// live-only edits again (Controller::postPatchReload)
		constexpr uint32_t kRestoreSettleSamples = 44100 * 3 / 10;

		// How long a message that went to the firmware counts as on its way when the firmware cannot say it applied
		// it (no ready flag, see findSysexReadyFlag)
		constexpr uint32_t kInFlightSamples = 44100 / 10;

		// How long the restore holds BYPASS down, how long it waits for the relay after letting go, how often it
		// tries
		constexpr uint32_t kRestoreKeyHoldSamples = 44100 / 10;
		constexpr uint32_t kRestoreKeyCheckSamples = 44100 * 3 / 10;
		constexpr uint32_t kRestoreKeyTries = 3;

		// The SDE-330's Pre Delay (PrDly in parameterDescriptions_sde330.json)
		constexpr uint8_t kSdePreDelay = 130;

		// srv330::parse takes the SRV-330's Model ID only; the three share the message layout, and the checksum does
		// not cover the Model ID. _scratch holds the message the result points into
		std::optional<srv330::ParsedMessage> parseOwn(const synthLib::SysexBuffer& _sysex, const DeviceType _type,
			std::vector<uint8_t>& _scratch)
		{
			_scratch.assign(_sysex.begin(), _sysex.end());
			if (_scratch.size() > 3 && _scratch[3] == srv330::modelIdFor(_type))
				_scratch[3] = srv330::kModelId;
			return srv330::parse(_scratch.data(), _scratch.size());
		}
	} // namespace

	Device::Device(const synthLib::DeviceCreateParams &_params) : synthLib::Device(_params), m_allRoms(RomLoader::findROMs()), m_rom(loadRom(_params))
	{
		if (!m_rom.isValid())
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing);

		csp0.reset(new CSPDispatcher<CSPVariantSDE>());
		csp1.reset(new CSPDispatcher<CSPVariantSDE>());
		emu.reset(new v55::Machine(v55::Variant::V55));
		board.reset(new Board());

		board->setSdx(m_rom.getDeviceType() == DeviceType::Sdx);

		emu->bus().load(0x80000, m_rom.getData().data(), static_cast<uint32_t>(std::min(m_rom.getData().size(), (size_t)0x80000)));

		m_sysexReadyFlag = findSysexReadyFlag(m_rom.getData());
		if (!m_sysexReadyFlag)
			LOG("SysEx ready flag not found in " << m_rom.getName() << ", SysEx is sent unpaced");

		board->csp0Read = [this](size_t address) { return csp0->hostRead(address); };
		board->csp0Write = [this](size_t address, uint8_t data, bool fromDMA) {
			pauseRecomp0 = fromDMA;
			csp0->hostWrite(address, data);
			if (csp0->isLoadMode() != m_cspLoadMode[0])
				updateReloadHold(0);
		};
		board->csp1Read = [this](size_t address) { return csp1->hostRead(address); };
		board->csp1Write = [this](size_t address, uint8_t data, bool fromDMA) {
			pauseRecomp1 = fromDMA;
			csp1->hostWrite(address, data);
			if (csp1->isLoadMode() != m_cspLoadMode[1])
				updateReloadHold(1);
		};

		board->lcdRead = [this](size_t registerSelect) {
			auto res = m_lcd.exec(registerSelect, true, {});
			if (res)
				return *res;
			return static_cast<uint8_t>(0x00);
		};
		board->lcdWrite = [this](size_t registerSelect, uint8_t data) {
			m_lcd.exec(registerSelect, false, data);
		};

		board->switchRead = [this](uint8_t row) -> uint8_t {
			if (row == 0x7f)
				return ~((m_downButtons >> 0) & 0xff);
			if (row == 0xbf)
				return ~((m_downButtons >> 8) & 0xff);

			// HACK: prevent key long press
			m_downButtons = 0;

			return 0xff;
		};

		board->onOutputsChanged = [this]() {
			bool changed = false;

			const uint8_t p4 = board->getLedPort();

			bool pageLed = (p4 >> 2) & 1;
			bool memoryLed = (p4 >> 1) & 1;
			bool bypassLed = (p4 >> 0) & 1;
			bool editLed = (p4 >> 4) & 1;
			bool systemLed = (p4 >> 3) & 1;

			if (p4 != prev_p4)
			{
				changed = true;
				prev_p4 = p4;
			}

			uint16_t galeds = board->getMeterLeds();
			if (galeds != prev_galeds)
			{
				changed = true;
				prev_galeds = galeds;
			}

			if (changed)
			{
				std::vector<bool> leds{pageLed, memoryLed, bypassLed, editLed, systemLed};
				for (uint32_t i = 0; i < 16; ++i)
					leds.push_back((galeds >> i) & 1);
				synthLib::fp::sendLedMask(m_midiOut, leds);
			}
		};

		board->install(*emu);

		m_lcd.setChangeCallback([this] { emitLcdText(); });

		m_lcd.setCgRamChangeCallback([this] { synthLib::fp::sendLcdCgRam(m_midiOut, m_lcd.getCgRam()); });

		// Capture every byte the V55 firmware writes to its UART. The buffer parser
		// assembles them into complete MIDI events that we hand to the host in
		// readMidiOut.
		emu->periph().set_serial_tx_hook(0, [this](const uint8_t b) { m_v55MidiOutParser.write(b); });

		// a button's index is its bit in ButtonType
		m_frontPanel.evButton.addListener([this](const uint32_t& _index, const bool& _pressed)
		{
			if (_index >= 16)
				return;
			const auto mask = static_cast<uint16_t>(1u << _index);
			m_downButtons = static_cast<uint16_t>(_pressed ? (m_downButtons | mask) : (m_downButtons & ~mask));
		});

		m_frontPanel.evParam.addListener([this](const uint8_t& _page, const uint8_t& _paramIndex, const int32_t& _value) {
			// Plugin-only parameters live on kPluginOnlyPage with small indices, see the
			// parameterDescriptions_*.json (index 0..5: Balance, Volume, SelectRotary,
			// AlgorithmNumber, -, InputGain).
			if (_page != kPluginOnlyPage)
				return;

			switch (_paramIndex)
			{
			case 0:	// Balance
				state.m_WetAmount = static_cast<float>(_value) / 127.0f;
				break;
			case 1:	// Volume
				state.m_Volume = static_cast<float>(_value) / 127.0f;
				break;
			case 5:	// InputGain — value/64 so 64 is unity, see State::m_InputGain
				state.m_InputGain = static_cast<float>(_value) / 64.0f;
				break;
			default:
				break;
			}
		});

		// FAST BOOT
		emu->periph().set_serial_paused(true);
		emu->run_instructions(16 * 44100 * 12);
		emu->periph().set_serial_paused(false);

		// Tell the host about the initial values of the plugin-only mixer parameters
		// (Balance / Volume) so the JUCE knobs reflect the device's actual state
		// before any user interaction. Same pattern je8086 uses for its master
		// volume.
		emitPluginOnlyParameters();
	}

	Device::~Device() = default;

	float Device::getSamplerate() const { return 44100.0f; }

	uint32_t Device::getInternalLatencyInputToOutput() const
	{
		// Allow one sample per CSP. The dual-CSP model adds one sample for the transfer between chips.
		return m_rom.getDeviceType() == DeviceType::Srv ? 3 : 1;
	}

	bool Device::isValid() const
	{
		return m_rom.isValid() /* && myDevice.isValid()..... */;
	}

	bool Device::getState(std::vector<uint8_t> &_state, synthLib::StateType _type)
	{
		return writeState(_state, {});
	}

	bool Device::getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType,
		const std::vector<synthLib::SMidiEvent>& _pendingMidi)
	{
		// What the editor sent since the last audio block belongs to the state, also while the host processes
		// nothing. Neither the firmware nor the queue runs here
		return writeState(_state, _pendingMidi);
	}

	bool Device::writeState(std::vector<uint8_t>& _state, const std::vector<synthLib::SMidiEvent>& _pendingMidi)
	{
		// 128 KiB, not for the stack
		auto s = std::make_unique<State>(state);

		// V55 RAM 0..0x80000 holds the live edit buffer at 0x408 plus all the user
		// slots after it; setState restores those two.
		memcpy(s->ramState, emu->bus().mem(), sizeof(s->ramState));
		s->deviceType = m_rom.getDeviceType();
		s->version = State::kVersion;

		// The program: a load the firmware has not copied in yet, or the edit buffer, then the edits on their way
		const auto patchSize = srv330::romPatchSize(m_rom.getDeviceType());
		const auto* base = m_pendingLoad ? m_pendingLoad->data() : emu->bus().mem() + kEditBufferOffset;
		auto program = srv330::decodeRomPatch(base, patchSize);
		bool changed = m_pendingLoad.has_value();

		auto liveOnly = m_liveOnly;
		auto editBufferWrite = m_editBufferWrite;

		synthLib::FrontPanelTransport remote;
		remote.evParam.addListener([&s](const uint8_t& _page, const uint8_t& _index, const int32_t& _value)
		{
			if (_page != kPluginOnlyPage)
				return;
			switch (_index)
			{
			case 0: s->m_WetAmount = static_cast<float>(_value) / 127.0f; break;
			case 1: s->m_Volume = static_cast<float>(_value) / 127.0f; break;
			case 5: s->m_InputGain = static_cast<float>(_value) / 64.0f; break;
			default: break;
			}
		});

		if (program)
		{
			// until the firmware applied it, or for a while without the ready flag: applying an edit twice is harmless
			if (!m_inFlight.empty() && (m_sysexGate != SysexGate::Idle || m_inFlightSamples))
				changed |= applyPending(m_inFlight, *program, editBufferWrite, liveOnly);
			for (const auto& ev : m_sysexQueue)
				changed |= applyPending(ev.sysex, *program, editBufferWrite, liveOnly);
			for (const auto& ev : _pendingMidi)
			{
				if (ev.sysex.empty() || remote.receive(ev.sysex))
					continue;
				changed |= applyPending(ev.sysex, *program, editBufferWrite, liveOnly);
			}

			if (changed)
			{
				program->romSize = patchSize;
				const auto raw = srv330::encodeRomPatch(*program);
				memcpy(s->ramState + kEditBufferOffset, raw.data(), std::min(raw.size(), patchSize));
			}
		}

		// The BYPASS key: before a restore finished, the one it restores
		s->bypassed = (m_restoreBypass ? *m_restoreBypass : isBypassed()) ? 1 : 0;

		s->liveOnlyCount = 0;
		for (const auto& [param, value] : liveOnly)
		{
			if (s->liveOnlyCount >= State::kMaxLiveOnlyEdits)
				break;
			auto* e = s->liveOnly[s->liveOnlyCount++];
			e[0] = param;
			e[1] = static_cast<uint8_t>(static_cast<uint16_t>(value) & 0xff);
			e[2] = static_cast<uint8_t>(static_cast<uint16_t>(value) >> 8);
		}

		// Plugin::getState pushes a 2-byte version header before calling us;
		// we MUST append rather than resize/assign or the header gets clobbered
		// and the load-side version check falls back to defaults.
		const auto* p = reinterpret_cast<const uint8_t*>(s.get());
		_state.insert(_state.end(), p, p + sizeof(State));
		return true;
	}

	bool Device::applyPending(const synthLib::SysexBuffer& _sysex, srv330::ProgramBlock& _program,
		std::array<uint8_t, srv330::kProgramBlockStride>& _editBufferWrite, LiveOnlyEdits& _liveOnly) const
	{
		std::vector<uint8_t> scratch;
		const auto parsed = parseOwn(_sysex, m_rom.getDeviceType(), scratch);
		if (!parsed || parsed->kind != srv330::ParsedMessage::Kind::DataSet1)
			return false;

		// a parameter edit: the firmware changes the slot the program has for it
		if (parsed->address == srv330::kAddrTemporaryBuffer && parsed->dataSize == 6)
		{
			const auto param = srv330::unpackNibble8(parsed->data);
			const auto value = srv330::unpackNibble16(parsed->data + 2);
			if (isLiveOnlyParam(param))
				_liveOnly[param] = value;
			const auto number = static_cast<srv330::ParamNumber>(param);
			if (!_program.valueOf(number))
				return false;
			_program.setValue(number, value);
			return true;
		}

		// the name, which interceptActiveEditBufferName writes
		if (parsed->address == srv330::kAddrActiveEditBufferName)
		{
			if (parsed->dataSize < srv330::kProgramNameSize)
				return false;
			_program.name = srv330::unpackProgramName(parsed->data);
			return true;
		}

		// a program load, as interceptActiveEditBufferLoad assembles it
		if (parsed->address < srv330::kAddrActiveEditBuffer ||
			parsed->address >= srv330::kAddrActiveEditBuffer + srv330::kProgramBlockStride)
			return false;
		const auto offset = parsed->address - srv330::kAddrActiveEditBuffer;
		const auto n = std::min<std::size_t>(parsed->dataSize, _editBufferWrite.size() - offset);
		memcpy(_editBufferWrite.data() + offset, parsed->data, n);
		if (offset + n < srv330::kProgramBlockStride)
			return false;
		auto block = srv330::decodeProgramBlock(_editBufferWrite.data(), _editBufferWrite.size());
		if (!block)
			return false;
		_program = *block;
		keepLiveOnlyEditsOf(_program, _liveOnly);
		return true;
	}

	bool Device::isLiveOnlyParam(const uint8_t _param) const
	{
		return m_rom.getDeviceType() == DeviceType::Sde && _param == kSdePreDelay;
	}

	void Device::keepLiveOnlyEditsOf(const srv330::ProgramBlock& _program, LiveOnlyEdits& _liveOnly) const
	{
		for (auto it = _liveOnly.begin(); it != _liveOnly.end();)
		{
			const auto value = _program.valueOf(static_cast<srv330::ParamNumber>(it->first));
			if (value && *value == it->second)
				++it;
			else
				it = _liveOnly.erase(it);
		}
	}

	bool Device::isBypassed() const
	{
		// Which line carries bypass is not the same on all three. The SRV-330 and
		// SDE-330 hold it as a level on bit 0 of their relay port. The SDX-330 drives
		// bits 2 and 3 as a complementary pair and flips between them on every press
		// of BYPASS (the routine at 0x98EB4 tests bit 2 and swaps the two), with bit 2
		// low being the bypassed state - it boots with bit 2 set. Its bit 0 is not a
		// relay at all, so reading bit 0 there reported whatever else shares the port.
		const uint8_t relays = board->getRelayPort();
		return m_rom.getDeviceType() == DeviceType::Sdx ? !(relays & 0x04) : !(relays & 0x01);
	}

	void Device::finishRestore()
	{
		for (const auto& [param, value] : m_liveOnly)
		{
			synthLib::SMidiEvent ev(synthLib::MidiEventSource::Host);
			const auto dt1 = srv330::setTemporaryParameter(0, param, value, srv330::modelIdFor(m_rom.getDeviceType()));
			ev.sysex.assign(dt1.begin(), dt1.end());
			queueSysex(ev);
		}
	}

	void Device::restoreBypass(const size_t _samples)
	{
		if (!m_restoreBypass)
			return;

		if (m_restoreKeySamples > _samples)
		{
			m_restoreKeySamples -= static_cast<uint32_t>(_samples);
			return;
		}
		m_restoreKeySamples = 0;

		if (m_restoreKeyDown)
		{
			// the panel scan may have let go already (switchRead); let go, then see whether it took: a key the
			// firmware sees while it still loads the program has no effect
			m_downButtons = 0;
			m_restoreKeyDown = false;
			m_restoreKeySamples = kRestoreKeyCheckSamples;
			return;
		}

		if (*m_restoreBypass == isBypassed() || m_restoreKeyPresses >= kRestoreKeyTries)
		{
			m_restoreBypass.reset();
			return;
		}

		// a press and a release, as the editor's, toggle it
		m_downButtons = ButtonType::SwitchTypeBypass;
		m_restoreKeyDown = true;
		m_restoreKeySamples = kRestoreKeyHoldSamples;
		++m_restoreKeyPresses;
	}

	bool Device::setState(const std::vector<uint8_t> &_state, synthLib::StateType _type)
	{
		// Decode the incoming blob into `state`, dispatching on the serialised format,
		// which the size tells apart: StateV0 (pre-InputGain, no version field),
		// StateV2, and the current State. See state.h.
		LiveOnlyEdits liveOnly;
		std::optional<bool> bypass;

		if (_state.size() == sizeof(StateV0))
		{
			StateV0 v0{};
			memcpy(&v0, _state.data(), sizeof(v0));

			state = State();	// current defaults: m_InputGain = unity, version = kVersion
			state.m_WetAmount = v0.m_WetAmount;
			state.m_Volume    = v0.m_Volume;
			memcpy(state.ramState, v0.ramState, sizeof(state.ramState));
			state.deviceType  = v0.deviceType;
		}
		else if (_state.size() == sizeof(StateV2))
		{
			// 128 KiB, not for the stack
			auto v2 = std::make_unique<StateV2>();
			memcpy(v2.get(), _state.data(), sizeof(StateV2));
			if (v2->version != 2)
			{
				state = State();
				state.deviceType = m_rom.getDeviceType();
				return false;
			}
			state = State();
			state.m_WetAmount = v2->m_WetAmount;
			state.m_Volume    = v2->m_Volume;
			state.m_InputGain = v2->m_InputGain;
			memcpy(state.ramState, v2->ramState, sizeof(state.ramState));
			state.deviceType  = v2->deviceType;
		}
		else if (_state.size() == sizeof(State))
		{
			uint32_t version = 0;
			memcpy(&version, _state.data(), sizeof(version));
			if (version != State::kVersion)
			{
				state = State();
				state.deviceType = m_rom.getDeviceType();
				return false;
			}
			memcpy(&state, _state.data(), sizeof(State));

			bypass = state.bypassed != 0;
			for (uint8_t i = 0; i < std::min<uint8_t>(state.liveOnlyCount, State::kMaxLiveOnlyEdits); ++i)
			{
				const auto* e = state.liveOnly[i];
				liveOnly[e[0]] = static_cast<int16_t>(e[1] | (e[2] << 8));
			}
		}
		else
		{
			state = State();
			state.deviceType = m_rom.getDeviceType();
			return false;
		}

		// Reload the ROM if the restored project targets a different device type than
		// the one currently loaded, using the state.deviceType just decoded above.
		if (state.deviceType != m_rom.getDeviceType())
		{
			Rom* foundRom = nullptr;
			for (auto& r : m_allRoms)
			{
				if (r.getDeviceType() == state.deviceType)
				{
					foundRom = &r;
					break;
				}
			}

			if (!foundRom)
				return false;

			m_rom = *foundRom;
			emu->reset();
			emu->bus().load(0x80000, m_rom.getData().data(), static_cast<uint32_t>(std::min(m_rom.getData().size(), (size_t)0x80000)));
			emu->cpu().invalidate_all();
			board->setSdx(m_rom.getDeviceType() == DeviceType::Sdx);

			m_sysexReadyFlag = findSysexReadyFlag(m_rom.getData());
			m_sysexQueue.clear();
			setSysexGate(SysexGate::Idle);
		}

		// The edit buffer and the user programs. The unit keeps its programs in battery-backed RAM, in a project they
		// belong to the project: without them the instance kept whatever programs it had, and the next save stored those
		const std::size_t restoreEnd = userSlot1() + srv330::userProgramCount(m_rom.getDeviceType()) *
			srv330::romPatchSize(m_rom.getDeviceType());
		memcpy(emu->bus().mem() + 0x400, state.ramState + 0x400, restoreEnd - 0x400);
		emu->cpu().invalidate_range(0x400, static_cast<uint32_t>(restoreEnd - 0x400));

		// Stage the saved edit buffer into the editor's scratch slot (User Program
		// 100) in V55 RAM and PC into it. The firmware doesn't reprogram CSP just
		// because we touched its RAM — only a Program Change does — so we drop the
		// patch straight at the slot's RAM location (no DT1 round-trip needed, since
		// we're already inside the device) and follow with a PC. Slot 100 is the same
		// scratch slot Controller::loadUserPatch uses for the patch-manager flow, so
		// we don't introduce a new convention.
		loadEditBufferIntoScratchSlot(state.ramState + kEditBufferOffset);

		// Once the firmware loaded it: the live-only edits and the BYPASS key. A project saved before version 3
		// does not know the key; it stays as the program sets it
		m_liveOnly = liveOnly;
		m_restoreBypass = bypass;
		m_restoreSamples = kRestoreSettleSamples;
		m_restoreKeySamples = 0;
		m_restoreKeyPresses = 0;
		m_restoreKeyDown = false;
		m_downButtons = 0;

		// Reflect the just-restored mixer state back to the host so the JUCE
		// parameters track. There is no incoming "request" for these — the device
		// is the source of truth.
		emitPluginOnlyParameters();
		return true;
	}

	uint32_t Device::getChannelCountIn()
	{
		return 2;
	}

	uint32_t Device::getChannelCountOut()
	{
		return 2;
	}

	bool Device::setDspClockPercent(uint32_t _percent)
	{
		return false;
	}

	uint32_t Device::getDspClockPercent() const
	{
		return 100;
	}

	uint64_t Device::getDspClockHz() const
	{
		return 88'000'000;
	}

	void Device::emitPluginOnlyParameters()
	{
		// Page kPluginOnlyPage, indices 0..5 — see the parameterDescriptions_*.json.
		// Only the three the device actually consumes (Balance, Volume, InputGain) are
		// emitted; the other entries on that page are no-ops on the device side. The
		// encode must be the exact inverse of the evParam decode so values
		// round-trip stably: Balance/Volume use *127, InputGain uses *64 (unity at 64).
		const auto balance   = static_cast<uint8_t>(std::clamp(state.m_WetAmount * 127.0f + 0.5f, 0.0f, 127.0f));
		const auto volume    = static_cast<uint8_t>(std::clamp(state.m_Volume    * 127.0f + 0.5f, 0.0f, 127.0f));
		const auto inputGain = static_cast<uint8_t>(std::clamp(state.m_InputGain *  64.0f + 0.5f, 0.0f, 127.0f));

		synthLib::fp::sendParam(m_midiOut, kPluginOnlyPage, 0, balance);
		synthLib::fp::sendParam(m_midiOut, kPluginOnlyPage, 1, volume);
		synthLib::fp::sendParam(m_midiOut, kPluginOnlyPage, 5, inputGain);
	}


	void Device::readMidiOut(std::vector<synthLib::SMidiEvent> &_midiOut)
	{
		// Drain whatever the V55 firmware emitted on its UART since the last call
		// (assembled into complete MIDI events by the parser hooked from serial_out).
		if (m_midiActivity)
		{
			frontPanel::sendMidiActivity(m_midiOut);
			m_midiActivity = false;
		}

		m_v55MidiOutParser.getEvents(m_midiOut);

		_midiOut.insert(_midiOut.end(), m_midiOut.begin(), m_midiOut.end());
		m_midiOut.clear();
	}

	void Device::processAudio(const synthLib::TAudioInputs &_inputs, const synthLib::TAudioOutputs &_outputs,
							  size_t _samples)
	{
		// Both follow values that can change between blocks - the host latency setting and
		// the device type behind the internal latency. setLength does nothing while they hold.
		m_outputDelay.setLength(getExtraLatencySamples());
		m_dryAlign.setLength(getInternalLatencyInputToOutput());

		for (size_t sample = 0; sample < _samples; sample++)
		{
			pumpSysex();

			// MCU. The unit runs from a 12.5 MHz crystal: its firmware clamps the sum of 64 MIDI
			// clock intervals to 1,000,000..10,000,000 TM0 counts, exactly 25..250 BPM when TM0
			// counts 12.5 MHz / 8, and its MIDI baud rate and 10 ms timer settings agree. A fixed
			// 16 instructions (320 states) per sample ran it at 14.112 MHz, so MIDI clock read ~13%
			// slow. run() stops at an instruction boundary; what it runs past the budget is paid
			// back on the next sample.
			m_mcuStateRemainder += kMcuStatesPerSecond;
			const auto mcuStates = m_mcuStateRemainder / kDeviceSamplerate;
			m_mcuStateRemainder -= mcuStates * kDeviceSamplerate;
			m_mcuStateBalance += static_cast<int64_t>(mcuStates);
			if (m_mcuStateBalance > 0)
				m_mcuStateBalance -= static_cast<int64_t>(emu->run(static_cast<uint64_t>(m_mcuStateBalance)));

			// CSP
			constexpr int IN_L = 3;
			constexpr int IN_R = 23;
			constexpr int OUT_L = 0;
			constexpr int OUT_R = 20;
			bool enableCsp1 = m_rom.getDeviceType() == DeviceType::Srv;

			if (!pauseRecomp0) csp0->checkTaint();
			if (!pauseRecomp1 && enableCsp1) csp1->checkTaint();

			float inL = _inputs[0][sample];
			float inR = _inputs[1][sample];

			// Input trim — a true front-of-chain gain applied before BOTH the effect
			// DSP feed below and the dry path in the final mix. The SRV-330's DSP
			// overflows easily on hot inputs, so attenuating here (knob below centre)
			// keeps the algorithm out of clipping; above centre boosts quiet sources.
			// Applied in place so the CSP feed, the dry mix and the meter all see the
			// post-trim signal.
			inL *= state.m_InputGain;
			inR *= state.m_InputGain;

			csp0->getSIOInput()[IN_L] = 8388607.0f * inL;
			csp0->getSIOInput()[IN_R] = 8388607.0f * inR;

			// a CSP stands still through the reload's upload, its outputs silent (see m_reloadHold)
			if (m_reloadArmed && --m_reloadArmed == 0)
				m_reloadHold = {};
			const bool run0 = !m_reloadHold[0];
			const bool run1 = enableCsp1 && !m_reloadHold[1];
			if (!run0)
				std::fill_n(csp0->getSIOOutput(), std::size(csp0->runtime().sioOutput), 0);
			if (enableCsp1 && !run1)
				std::fill_n(csp1->getSIOOutput(), std::size(csp1->runtime().sioOutput), 0);

			if (run0) csp0->sync();
			if (run1) csp1->sync();
			if (run0) csp0->runProgram();
			if (run1) csp1->runProgram();

			if (enableCsp1)
			{
				for (size_t i = 0; i < 32; i++)
					csp1->getSIOInput()[i] = csp0->getSIOOutput()[i];
			}

			if (enableCsp1)
			{
				_outputs[0][sample] = (float)csp1->getSIOOutput()[OUT_L] / 8388607.0f;
				_outputs[1][sample] = (float)csp1->getSIOOutput()[OUT_R] / 8388607.0f;
			}
			else
			{
				_outputs[0][sample] = (float)csp0->getSIOOutput()[OUT_L] / 8388607.0f;
				_outputs[1][sample] = (float)csp0->getSIOOutput()[OUT_R] / 8388607.0f;
			}

			if (enableCsp1)
			{
				for (size_t i = 0; i < 32; i++)
					csp0->getSIOInput()[i] = csp1->getSIOOutput()[i];
			}

			const uint8_t relays = board->getRelayPort();
			const bool isSdx = m_rom.getDeviceType() == DeviceType::Sdx;
			const bool bypassEnabled = isBypassed();
			// Only the SRV-330 and SDE-330 have the separate mute relay on bit 1.
			const bool muteEnabled = isSdx ? false : !(relays & 0x02);

			float wet = state.m_WetAmount;
			float dry = 1.0f - wet;
			if (bypassEnabled)
			{
				wet = 0.0f;
				dry = 1.0f;
			}
			if (muteEnabled)
				wet = 0.0f;

			// The DSP path is getInternalLatencyInputToOutput() samples late, so the dry signal
			// is held back by the same amount first - otherwise a partly wet mix would sum two
			// copies of the input that are out of step with each other.
			decltype(m_dryAlign)::Frame dryIn{inL, inR};
			m_dryAlign.process(dryIn);

			// Volume is the master output gain — it scales the dry+wet sum so the
			// knob attenuates both paths together rather than only the effect bus.
			decltype(m_outputDelay)::Frame out{
				(dryIn[0] * dry + _outputs[0][sample] * wet) * state.m_Volume,
				(dryIn[1] * dry + _outputs[1][sample] * wet) * state.m_Volume};

			// The plugin reports getExtraLatencySamples() of latency to the host. Every other
			// device holds its output back by that much through its audio ring buffer; this one
			// did not, so hosts compensated for a delay that was never there and the output
			// landed about one host block early (EMU-105).
			m_outputDelay.process(out);
			_outputs[0][sample] = out[0];
			_outputs[1][sample] = out[1];

			// Meter the post-trim input — the LED stripes show what's actually
			// hitting the unit (after InputGain), not the raw host signal or the
			// post-mixer output, so the meter is the user's guide for the trim.
			const float absL = std::fabs(inL);
			const float absR = std::fabs(inR);
			if (absL > m_meterPeakL) m_meterPeakL = absL;
			if (absR > m_meterPeakR) m_meterPeakR = absR;
		}

		// Coalesce per-sample peaks into a periodic MeterGain sysex so the host
		// LED meter stays visually smooth without flooding the MIDI queue. The
		// held peak decays by kMeterDecayPerEmit per emit instead of resetting,
		// so a louder sample later in the same window can still dominate but
		// the meter eases down once the input quiets.
		m_inFlightSamples = m_inFlightSamples > _samples ? m_inFlightSamples - static_cast<uint32_t>(_samples) : 0;

		// before a load is done: the block it lands in is still the load's
		watchEditBuffer(_samples);

		if (m_pendingLoad)
		{
			const auto patchSize = srv330::romPatchSize(m_rom.getDeviceType());
			m_pendingLoadSamples += static_cast<uint32_t>(_samples);
			if (m_pendingLoadSamples >= kPendingLoadTimeout ||
				!memcmp(emu->bus().mem() + kEditBufferOffset, m_pendingLoad->data(), std::min(patchSize,
					m_pendingLoad->size())))
				m_pendingLoad.reset();
		}

		if (m_restoreSamples && !m_pendingLoad)
		{
			if (m_restoreSamples > _samples)
				m_restoreSamples -= static_cast<uint32_t>(_samples);
			else
			{
				m_restoreSamples = 0;
				finishRestore();
			}
		}
		else if (!m_restoreSamples)
			restoreBypass(_samples);

		m_meterSampleCounter += static_cast<uint32_t>(_samples);
		if (m_meterSampleCounter >= kMeterSamplesPerEmit)
		{
			frontPanel::sendMeterGain(m_midiOut, m_meterPeakL, m_meterPeakR);
			m_meterPeakL *= kMeterDecayPerEmit;
			m_meterPeakR *= kMeterDecayPerEmit;
			m_meterSampleCounter = 0;
		}
	}

	void Device::resetOnTransport()
	{
		// The delay memory, silent: the reverb and delay tails of what played before are gone
		csp0->clearERAM();
		csp1->clearERAM();
		// Reloading the program needs silent firmware time before the first input sample.
		if (!isNonRealtime())
			return;

		// and the program loaded again from clean working memory (see m_reloadHold), so its LFOs restart. Not while
		// something else is on its way to the firmware: the load would drop queued edits
		if (m_pendingLoad || !m_sysexQueue.empty() || m_sysexGate != SysexGate::Idle || m_restoreSamples ||
			m_restoreBypass)
			return;

		const auto patchSize = srv330::romPatchSize(m_rom.getDeviceType());
		const auto* editBuffer = emu->bus().mem() + kEditBufferOffset;
		const std::vector<uint8_t> program(editBuffer, editBuffer + patchSize);
		const bool bypassed = isBypassed();

		m_reloadArmed = kReloadArmSamples;
		m_reloadDone = {};
		loadEditBufferIntoScratchSlot(program.data());

		// once loaded, as after a restore: the live-only edits, which a program load does not apply, and the
		// BYPASS key as it was
		m_restoreBypass = bypassed;
		m_restoreSamples = kRestoreSettleSamples;
		m_restoreKeySamples = 0;
		m_restoreKeyPresses = 0;
		m_restoreKeyDown = false;
	}

	void Device::updateReloadHold(const size_t _csp)
	{
		auto& csp = _csp ? csp1 : csp0;
		const bool load = csp->isLoadMode();
		m_cspLoadMode[_csp] = load;

		if (load && m_reloadArmed && !m_reloadDone[_csp])
		{
			csp->clearIRAM();
			csp->clearERAM();
			m_reloadHold[_csp] = true;
		}
		else if (!load && m_reloadHold[_csp])
		{
			m_reloadHold[_csp] = false;
			m_reloadDone[_csp] = true;
		}
	}

	bool Device::sendMidi(const synthLib::SMidiEvent &_ev, std::vector<synthLib::SMidiEvent> &_response)
	{
		// Any MIDI reaching the device lights the editor's MIDI LED (external input and
		// the editor's own control traffic); the pulse is emitted from readMidiOut.
		m_midiActivity = true;

		if (m_frontPanel.receive(_ev.sysex))
			return true;

		if (interceptActiveEditBufferRequest(_ev))
			return true;

		if (interceptActiveEditBufferLoad(_ev))
			return true;

		if (interceptActiveEditBufferName(_ev))
			return true;

		if (!_ev.sysex.empty())
		{
			LiveOnlyEdits liveOnly;
			srv330::ProgramBlock unused;
			auto editBufferWrite = m_editBufferWrite;
			applyPending(_ev.sysex, unused, editBufferWrite, liveOnly);
			for (const auto& [param, value] : liveOnly)
				m_liveOnly[param] = value;

			// a parameter edit, see watchEditBuffer
			std::vector<uint8_t> scratch;
			const auto parsed = parseOwn(_ev.sysex, m_rom.getDeviceType(), scratch);
			if (parsed && parsed->kind == srv330::ParsedMessage::Kind::DataSet1 &&
				parsed->address == srv330::kAddrTemporaryBuffer && parsed->dataSize >= srv330::kTempBufferSize)
			{
				const auto number = srv330::unpackNibble8(parsed->data + srv330::kTempBufferParamNumber);
				const auto value = srv330::unpackNibble16(parsed->data + srv330::kTempBufferParamValue);
				m_editorEdits[number] = {value, m_watchSamples + kEditorEditSamples};
			}

			queueSysex(_ev);
		}
		else
		{
			const auto length = synthLib::MidiBufferParser::lengthFromStatusByte(_ev.a);

			emu->periph().receive_serial(0, _ev.a);
			if (length > 1)
				emu->periph().receive_serial(0, _ev.b);
			if (length > 2)
				emu->periph().receive_serial(0, _ev.c);
		}
		return true;
	}

	bool Device::interceptActiveEditBufferRequest(const synthLib::SMidiEvent& _ev)
	{
		if (_ev.sysex.empty())
			return false;

		const auto parsed = srv330::parse(_ev.sysex.data(), _ev.sysex.size());
		if (!parsed)
			return false;
		if (parsed->kind != srv330::ParsedMessage::Kind::RequestData1)
			return false;
		if (parsed->address != srv330::kAddrActiveEditBuffer)
			return false;

		// The active edit buffer lives in V55 RAM at kEditBufferOffset on all three
		// devices (the 8 bytes at 0x400 are a "<model>\0" header; the rest is in
		// standard ROM-patch format, only its length differs). Decode it, re-encode in
		// the bulk-program sysex form, and emit the result as a stream of valid Roland
		// DT1 segments addressed at kAddrActiveEditBuffer so the controller can decode
		// it with decodeProgramBlock just like a normal reply.
		const auto block = srv330::decodeRomPatch(emu->bus().mem() + kEditBufferOffset,
		                                          srv330::romPatchSize(m_rom.getDeviceType()));
		if (block)
			emitProgram(parsed->deviceId, *block);
		return true;
	}

	void Device::emitProgram(const uint8_t _deviceId, const srv330::ProgramBlock& _block)
	{
		const auto encoded  = srv330::encodeProgramBlock(_block);
		const auto segments = srv330::buildDataSetSegments(_deviceId, srv330::kAddrActiveEditBuffer,
		                                                    encoded.data(), encoded.size());

		for (const auto& seg : segments)
		{
			synthLib::SMidiEvent out(synthLib::MidiEventSource::Device);
			out.sysex.assign(seg.begin(), seg.end());
			m_midiOut.push_back(std::move(out));
		}
	}

	void Device::emitParameter(const uint8_t _number, const int16_t _value)
	{
		// the message the editor sends for an edit, with the SRV-330's model ID like the program replies
		const auto dt1 = srv330::setTemporaryParameter(0, _number, _value);
		synthLib::SMidiEvent out(synthLib::MidiEventSource::Device);
		out.sysex.assign(dt1.begin(), dt1.end());
		m_midiOut.push_back(std::move(out));
	}

	void Device::watchEditBuffer(const size_t _samples)
	{
		m_watchSamples += _samples;

		const auto patchSize = srv330::romPatchSize(m_rom.getDeviceType());
		const auto* ram = emu->bus().mem() + kEditBufferOffset;

		// The first look, and a program load of the editor's or a restore's: the editor has that program, it sent it.
		// Its edits are looked at once the load is done, it may have overwritten them
		if (m_editShadow.size() != patchSize || m_pendingLoad)
		{
			m_editShadow.assign(ram, ram + patchSize);
			for (auto& [number, edit] : m_editorEdits)
				edit.until = std::max(edit.until, m_watchSamples);
			return;
		}

		const bool changed = memcmp(ram, m_editShadow.data(), patchSize) != 0;
		if (!changed && m_editorEdits.empty())
			return;

		const auto now = srv330::decodeRomPatch(ram, patchSize);
		if (!now)
			return;

		if (changed)
		{
			const auto before = srv330::decodeRomPatch(m_editShadow.data(), patchSize);
			m_editShadow.assign(ram, ram + patchSize);

			// another program, a Program Change the firmware got: all of it
			if (!before || !sameParameters(*before, *now))
			{
				emitProgram(0, *now);
				m_editorEdits.clear();
				return;
			}

			for (size_t i = 0; i < now->slots.size(); ++i)
			{
				const auto& slot = now->slots[i];
				if (slot.value == before->slots[i].value)
					continue;
				const auto number = static_cast<uint8_t>(static_cast<uint16_t>(slot.number) & 0xff);
				const auto it = m_editorEdits.find(number);
				if (it != m_editorEdits.end() && m_watchSamples < it->second.until)
					continue;	// the editor's own, being applied
				emitParameter(number, slot.value);
			}
		}

		// An edit of the editor's, once applied: what the firmware has if that is another value, clamped, not taken
		// at all ("—" on a D-330 note), or overwritten by a program load
		for (auto it = m_editorEdits.begin(); it != m_editorEdits.end();)
		{
			if (m_watchSamples < it->second.until)
			{
				++it;
				continue;
			}
			const auto value = now->valueOf(static_cast<srv330::ParamNumber>(it->first));
			if (value && *value != it->second.value)
				emitParameter(it->first, *value);
			it = m_editorEdits.erase(it);
		}
	}

	bool Device::interceptActiveEditBufferLoad(const synthLib::SMidiEvent& _ev)
	{
		if (_ev.sysex.empty())
			return false;

		const auto parsed = srv330::parse(_ev.sysex.data(), _ev.sysex.size());
		if (!parsed)
			return false;
		if (parsed->kind != srv330::ParsedMessage::Kind::DataSet1)
			return false;
		if (parsed->address < srv330::kAddrActiveEditBuffer ||
		    parsed->address >= srv330::kAddrActiveEditBuffer + srv330::kProgramBlockStride)
			return false;

		// Plugin-internal edit-buffer write — the symmetric counterpart of
		// interceptActiveEditBufferRequest. The controller streams a program block in
		// standard DT1 segments addressed at kAddrActiveEditBuffer; reassemble them
		// into m_editBufferWrite, and once the final segment completes the 0x400-byte
		// block, decode it, convert to the 425-byte raw form and load it via the
		// reliable scratch-slot path. Segments arrive in order over the in-process
		// MIDI queue, so the segment that fills the last byte is the trigger.
		const auto offset = parsed->address - srv330::kAddrActiveEditBuffer;
		if (offset < m_editBufferWrite.size())
		{
			const auto n = std::min<std::size_t>(parsed->dataSize, m_editBufferWrite.size() - offset);
			memcpy(m_editBufferWrite.data() + offset, parsed->data, n);

			if (offset + n >= srv330::kProgramBlockStride)
			{
				if (auto block = srv330::decodeProgramBlock(m_editBufferWrite.data(), m_editBufferWrite.size()))
				{
					// The sysex form carries no patch length, so stamp in this device's.
					block->romSize = srv330::romPatchSize(m_rom.getDeviceType());
					const auto raw = srv330::encodeRomPatch(*block);
					loadEditBufferIntoScratchSlot(raw.data());
				}
			}
		}
		return true;
	}

	void Device::emitLcdText()
	{
		std::array<char, frontPanel::LcdCols * frontPanel::LcdRows> cells{};
		m_lcd.copyVisibleDdRam(cells.data());

		// The play screen keeps its old title until the firmware redraws it. Show the live name
		// there without pressing EXIT, which discards edits. Other screens belong to the firmware.
		if (m_lcdNameBeforeRename)
		{
			auto title = cells.begin() + frontPanel::LcdCols - srv330::kRomNameSize;
			if (std::equal(m_lcdNameBeforeRename->begin(), m_lcdNameBeforeRename->end(), title))
				std::copy_n(emu->bus().mem() + kEditBufferOffset, srv330::kRomNameSize, title);
			else
				m_lcdNameBeforeRename.reset();
		}

		synthLib::fp::sendLcdText(m_midiOut, frontPanel::LcdCols, frontPanel::LcdRows, reinterpret_cast<const uint8_t*>(cells.data()));
	}

	bool Device::interceptActiveEditBufferName(const synthLib::SMidiEvent& _ev)
	{
		if (_ev.sysex.empty())
			return false;

		const auto parsed = srv330::parse(_ev.sysex.data(), _ev.sysex.size());
		if (!parsed || parsed->kind != srv330::ParsedMessage::Kind::DataSet1)
			return false;
		if (parsed->address != srv330::kAddrActiveEditBufferName)
			return false;
		if (parsed->dataSize < srv330::kProgramNameSize)
			return true;

		// The ROM form of the name: kRomNameSize characters, padded with spaces like the
		// names the unit writes itself
		const auto name = srv330::unpackProgramName(parsed->data);
		uint8_t raw[srv330::kRomNameSize];
		for (std::size_t i = 0; i < srv330::kRomNameSize; ++i)
			raw[i] = i < name.size() ? static_cast<uint8_t>(name[i]) : ' ';

		constexpr std::size_t kScratchSlotIndex = 99;	// = User Program 100, see loadEditBufferIntoScratchSlot
		const std::size_t patchSize = srv330::romPatchSize(m_rom.getDeviceType());

		if (!m_lcdNameBeforeRename)
			std::copy_n(emu->bus().mem() + kEditBufferOffset, sizeof(raw), m_lcdNameBeforeRename.emplace().begin());

		for (const auto dst : {kEditBufferOffset, userSlot1() + kScratchSlotIndex * patchSize})
		{
			memcpy(emu->bus().mem() + dst, raw, sizeof(raw));
			emu->cpu().invalidate_range(static_cast<uint32_t>(dst), static_cast<uint32_t>(sizeof(raw)));
		}
		// a load the firmware has not copied in yet would bring the old name back
		if (m_pendingLoad && m_pendingLoad->size() >= sizeof(raw))
			memcpy(m_pendingLoad->data(), raw, sizeof(raw));
		emitLcdText();
		return true;
	}

	void Device::loadEditBufferIntoScratchSlot(const uint8_t* _rawBlock)
	{
		// The firmware only updates its live edit buffer and reprograms the CSP in
		// response to a Program Change — writing its RAM alone has no audible effect.
		// So we stage the raw block in the editor's scratch user slot (User Program 100
		// = slot index 99) and PC into it: the firmware copies the slot into the edit
		// buffer, switches algorithm and reprograms the CSP. The only reliable
		// full-patch load — see this function's header comment for why the slot-DT1 and
		// bare-PC alternatives don't work.
		//
		const std::size_t patchSize = srv330::romPatchSize(m_rom.getDeviceType());
		constexpr std::size_t kScratchSlotIndex = 99;	// = User Program 100

		// Parameter edits still waiting to go out were made to the program this one replaces
		m_sysexQueue.clear();

		// the state has it from now on, until the firmware copied it into the edit buffer
		m_pendingLoad.emplace(_rawBlock, _rawBlock + patchSize);
		// Older saved patches terminate short names with NUL. The firmware stops drawing at
		// that byte, leaving the rest of the previous name on screen. Blank the whole field.
		auto& patch = *m_pendingLoad;
		const auto nameEnd = patch.begin() + srv330::kRomNameSize;
		std::fill(std::find(patch.begin(), nameEnd, 0), nameEnd, ' ');
		if (m_lcdNameBeforeRename)
		{
			m_lcdNameBeforeRename.reset();
			emitLcdText();
		}
		m_pendingLoadSamples = 0;
		if (const auto block = srv330::decodeRomPatch(_rawBlock, patchSize))
			keepLiveOnlyEditsOf(*block, m_liveOnly);
		else
			m_liveOnly.clear();

		const std::size_t dst = userSlot1() + kScratchSlotIndex * patchSize;
		memcpy(emu->bus().mem() + dst, patch.data(), patchSize);
		emu->cpu().invalidate_range(static_cast<uint32_t>(dst), static_cast<uint32_t>(patchSize));

		emu->periph().receive_serial(0, 0xC0);
		emu->periph().receive_serial(0, static_cast<uint8_t>(kScratchSlotIndex));	// PC 99 → User Program 100
	}

	std::size_t Device::userSlot1() const
	{
		// The user bank follows the edit buffer, which the firmware pads to an even
		// length - so the base falls out of the device's patch length: SRV-330 0x5B2
		// (425 -> 426), SDE-330 0x4E6 (221 -> 222), SDX-330 0x518 (272, already even
		// and therefore NOT padded; a blanket +1 put every SDX-330 patch one byte too
		// late, which the firmware read back as a name shifted by one character).
		// Each device's own program-pointer routine confirms all three bases; the slot
		// stride itself is the unpadded patch length.
		const std::size_t patchSize = srv330::romPatchSize(m_rom.getDeviceType());
		return kEditBufferOffset + ((patchSize + 1) & ~static_cast<std::size_t>(1));
	}

	void Device::queueSysex(const synthLib::SMidiEvent& _ev)
	{
		// A parameter the editor keeps turning faster than the unit applies it only needs its
		// latest value: replace a change to the same address that has not gone out yet. Every
		// parameter edit goes to the temporary buffer, the parameter number is in its data
		std::vector<uint8_t> scratch, queuedScratch;
		const auto parsed = parseOwn(_ev.sysex, m_rom.getDeviceType(), scratch);
		if (parsed && parsed->kind == srv330::ParsedMessage::Kind::DataSet1)
		{
			const bool isParameter = parsed->address == srv330::kAddrTemporaryBuffer && parsed->dataSize >= 2;
			for (auto& queued : m_sysexQueue)
			{
				const auto q = parseOwn(queued.sysex, m_rom.getDeviceType(), queuedScratch);
				if (!q || q->kind != srv330::ParsedMessage::Kind::DataSet1 || q->address != parsed->address ||
					queued.sysex.size() != _ev.sysex.size())
					continue;
				if (isParameter && (q->data[0] != parsed->data[0] || q->data[1] != parsed->data[1]))
					continue;
				queued = _ev;
				return;
			}
		}
		m_sysexQueue.push_back(_ev);
	}

	void Device::pumpSysex()
	{
		// The real unit has the same limit - an editor that sends faster than the firmware
		// applies the changes gets "SysEx Over Flow" and loses everything queued behind it.
		// So a message only goes out once the firmware has finished the previous one, see
		// findSysexReadyFlag. Channel messages and MIDI clock are not held back.
		if (m_sysexGate == SysexGate::Idle && m_sysexQueue.empty())
			return;

		++m_sysexGateSamples;

		const bool ready = !m_sysexReadyFlag || readRam16(m_sysexReadyFlag) != 0;

		switch (m_sysexGate)
		{
		case SysexGate::WaitHandoff:
			if (emu->periph().serial_rx_queued(0))
				m_sysexGateSamples = 0;		// still on the wire
			else if (!ready)
				setSysexGate(SysexGate::WaitDone);
			else if (m_sysexGateSamples > kSysexHandoffTimeout)
				setSysexGate(SysexGate::Idle);
			return;
		case SysexGate::WaitDone:
			if (ready || m_sysexGateSamples > kSysexBusyTimeout)
				setSysexGate(SysexGate::Idle);
			return;
		case SysexGate::Idle:
			break;
		}

		if (!ready && m_sysexGateSamples <= kSysexBusyTimeout)
			return;

		for (const auto b : m_sysexQueue.front().sysex)
			emu->periph().receive_serial(0, b);
		m_inFlight = std::move(m_sysexQueue.front().sysex);
		m_inFlightSamples = kInFlightSamples;
		m_sysexQueue.pop_front();

		setSysexGate(m_sysexReadyFlag ? SysexGate::WaitHandoff : SysexGate::Idle);
	}

	void Device::setSysexGate(const SysexGate _gate)
	{
		m_sysexGate = _gate;
		m_sysexGateSamples = 0;
	}

	uint16_t Device::readRam16(const uint32_t _addr) const
	{
		const auto* mem = emu->bus().mem();
		return static_cast<uint16_t>(mem[_addr] | (mem[_addr + 1] << 8));
	}
} // namespace sxxLib
