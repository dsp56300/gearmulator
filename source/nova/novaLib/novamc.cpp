#include "novamc.h"

#include "novahardware.h"
#include "novatypes.h"

#include "novadsp.h"
#include "novahdi08.h"
#include "novamiditypes.h"
#include "dsp56kBase/logging.h"
#include "synthLib/frontPanelSysex.h"
#include "synthLib/os.h"
#include "synthLib/midiToSysex.h"

namespace nova
{
	namespace
	{
		// How many audio frames the H8 may catch up per sync. Historically the H8 could fall far behind the
		// audio whenever a DSP handshake let the audio race ahead (the old blocking waitForDsp lifted bound
		// #2), and a small cap here throttled its RECOVERY, so a burst of handshakes piled up a note backlog -
		// ~71 ms in the 4-instance stress repro, ~100 ms in a real Cubase offline export, audible as smeared
		// timing. The UC<->DSP HDI08 path is now non-blocking (dsp56k::HDI08Queue), so the H8 never parks on a
		// DSP and bound #2 keeps it within g_mcCatchupThreshold of the audio at all times: the per-sync delta
		// is ~16 regardless of this cap. It is kept as a generous 1-second ceiling purely to bound a
		// pathological catch-up (e.g. after a long stall) from granting an unbounded cycle budget in one go.
		constexpr int64_t g_mcMaxDeltaPerSync = g_samplerate;	// 1 second safety ceiling

		// The H8 runs in slices of this many states, in step with the DSPs: Hardware paces it per audio frame and,
		// during the boot, per DSP frame, and the firmware's waits for a DSP are counted in H8 time
		constexpr uint64_t g_sliceStates = 64;

		// Unmapped addresses reported before the rest goes unmentioned
		constexpr size_t g_maxCatchAllReports = 64;

		// The mapped flash size is device-specific: the Nova II Keyboard has 2 preset-flash chips (1.0MB), the
		// SN2 has 3 (1.5MB). The Flash object is sized for the larger config at compile time; we map only this
		// many banks into the H8 address space, so a Nova II sees exactly its 1.0MB (its 3rd-bank range is left
		// unmapped, matching the missing chip).
		uint32_t flashBankCountForDevice(const DeviceType _type)
		{
			switch(_type)
			{
			case DeviceType::Nova2:	return DeviceProps<DeviceType::Nova2>::FlashCount;	// 2 -> 1.0MB
			default:				return DeviceProps<DeviceType::Sn2>::FlashCount;	// 3 -> 1.5MB
			}
		}
	}

	void DspBus::setHdi08(const uint32_t _slot, Hdi08* _hdi08)
	{
		if(_slot < m_slots.size())
			m_slots[_slot] = _hdi08;
	}

	Hdi08* DspBus::find(const uint32_t _addr) const
	{
		const auto offset = _addr - g_dsp0Addr;
		if((offset >> g_addrShift) >= 8)
			return nullptr;
		const auto slotOffset = offset & ((1u << g_addrShift) - 1);
		if(slotOffset % g_dspOffset)
			return nullptr;
		const auto slot = slotOffset / g_dspOffset;
		return slot < m_slots.size() ? m_slots[slot] : nullptr;
	}

	uint8_t DspBus::read8(const uint32_t _addr)
	{
		auto* hdi08 = find(_addr);
		return hdi08 ? hdi08->read(_addr) : 0;
	}

	void DspBus::write8(const uint32_t _addr, const uint8_t _val)
	{
		if(auto* hdi08 = find(_addr))
			hdi08->write(_addr, _val);
	}

	uint8_t CatchAll::read8(const uint32_t _addr)
	{
		report("read", _addr);
		return 0;
	}

	void CatchAll::write8(const uint32_t _addr, const uint8_t _val)
	{
		report("write", _addr);
	}

	void CatchAll::report(const char* _access, const uint32_t _addr)
	{
		if(m_reported.size() < g_maxCatchAllReports && m_reported.insert(_addr).second)
			LOG("H8 " << _access << " at unmapped address " << HEXN(_addr, 6));
	}

	Mc::Mc(Hardware& _hardware)
		: m_hardware(_hardware)
		, m_frontPanel(_hardware.getRom().getDeviceType())
		, m_adc(m_machine, [this](const unsigned _channel) { return m_frontPanel.analogInput(_channel); })
		, m_flash(g_flashAddr)
		, m_pal(_hardware, g_palAddrL)
		, m_midi(m_machine.periph())
	{
		if(!_hardware.isValid())
			return;

		const auto& rom = _hardware.getRom();
		const auto& romData = rom.data();

		const uint32_t romSize = std::min(g_romSize, static_cast<uint32_t>(romData.size()));

		// Why the image is loaded at BOTH 0 and g_romAddr, and why 0x000000..0x0FFFFF is writable:
		//
		// On hardware the PAL maps the flash at 0 on power-up. The firmware copies itself from the flash to RAM, switches
		// address 0 from the flash to that RAM and starts over, so from then on it runs from RAM and everything the
		// image covers is RAM that holds its initial values. Loading the image at 0 and leaving the region writable
		// reproduces that state, write-protecting it would be wrong.
		//
		// Two simplifications: the PAL switch is not modelled (Pal::write ignores it, the preloaded image keeps
		// running), and the windows at 0 and 0x200000 are separate where hardware has the same bytes. The firmware
		// uses no variable through both of them. If that ever stops being true, this is the reason why.
		//
		// Mapped as RAM: 0, the RAM at 0x200000 the boot copies to, and g_romAddr, which holds the image as well.
		// Everything nothing else is mapped at goes to m_catchAll, which reports it.
		auto& bus = m_machine.bus();
		m_machine.map_ram(0, g_romSize);
		m_machine.map_ram(DeviceProps<g_deviceType>::RamAddr, g_romSize);
		m_machine.map_ram(g_romAddr, g_romSize);
		bus.load(0, romData.data(), romSize);
		bus.load(g_romAddr, romData.data(), romSize);
		bus.set_unmapped_device(&m_catchAll);

		m_machine.map_register(h8300h::Adc::kBase, h8300h::Adc::kSize, &m_adc);
		m_machine.map_register(PortLatches::Base, PortLatches::Size, &m_portLatches);
		for(const auto port : {FrontPanel::P6dr, FrontPanel::P7dr, FrontPanel::P8dr, FrontPanel::Padr, FrontPanel::Pbdr})
			m_machine.map_register(port, 1, &m_frontPanel);

		// Pass the panel LEDs on to the editor, as the IO DSP does with the LCD text. An LED has its key's number and
		// the editor speaks the rack's key codes (see mapKeyCode), so each LED goes under the rack code of its key -
		// and not at all if the editor has no such key. The frame carries all of them, editor only like the LCD text
		m_leds.resize(KeyCodeCount);

		m_frontPanel.setLedCallback([this, type = rom.getDeviceType()](const uint8_t _led, const bool _on)
		{
			bool changed = false;
			for(uint8_t key = 0; key < KeyCodeCount; ++key)
			{
				if(mapKeyCode(type, key) != _led || m_leds[key] == _on)
					continue;
				m_leds[key] = _on;
				changed = true;
			}
			if(!changed)
				return;

			std::vector<synthLib::SMidiEvent> frames;
			synthLib::fp::sendLedMask(frames, m_leds);
			for(const auto& ev : frames)
				m_midi.writeToHost(ev);
		});

		m_machine.map_device(g_flashAddr, g_flashSize * flashBankCountForDevice(rom.getDeviceType()), &m_flash);

		// a PAL register at the start of every 64K block, nothing else is decoded in their lines
		for(uint32_t a=g_palAddrL; a < g_palAddrH + (g_palAddrH - g_palAddrL); a += 1<<g_addrShift)
			m_machine.map_device(a, h8300h::Bus::kLineSize, &m_pal);

		// The ROM image is a complete flash image (OS + global + presets, e.g. built by novaRomTool); the whole
		// image IS the flash content.
		m_flash.setData(romData);

		m_machine.map_device(g_dsp0Addr, DspBus::Size, &m_dspBus);

		m_machine.reset();
	}

	void Mc::exec()
	{
		if(m_remainingCycles <= 0)
			syncToDSPs();

		// The slice may end an instruction late, the budget carries that over to the next sync
		const auto start = m_machine.now();
		m_machine.run(g_sliceStates);
		m_remainingCycles -= static_cast<int64_t>(m_machine.now() - start);

		// Publish where the H8 is so queued MIDI is released into it at the audio frame the host placed the
		// event on, instead of arriving in a burst whenever the H8 next gets to run (see Midi::process).
		m_midi.setH8Position(m_lastTotalFrameCount, m_remainingCycles);
		m_midi.process(m_machine.now());
	}

	void Mc::syncToDSPs()
	{
		if(!m_hardware.getTotalFrameCount())
		{
			// No audio yet: this covers the whole boot (the single-threaded ctor boot loop drives exec()) and
			// the idle gap before the host starts its audio engine. The H8 still steps here and exec() subtracts
			// each step from m_remainingCycles, but there is no audio-frame budget to replenish it - left alone it
			// accrues a large negative "cycle debt" (~the entire boot). Once audio starts the H8 is throttled to
			// pay that debt off before it gets real budget, so it runs massively underclocked for seconds (slow
			// LCD repaint, unreliable state-restore mode-key). Zero it so the H8 boots un-throttled and enters
			// steady state with a clean slate.
			m_remainingCycles = 0;
			return;
		}

		// syncToDSPs runs once the previous cycle budget is spent, so m_lastTotalFrameCount is the frame the
		// H8 has actually reached. Publish it so the audio producer throttle (Hardware bound #2) bounds
		// itself to the H8's real position and cannot race arbitrarily far ahead during offline rendering.
		m_hardware.notifyMcProgress(m_lastTotalFrameCount);

		int64_t delta = static_cast<int64_t>(m_hardware.getTotalFrameCount()) - m_lastTotalFrameCount;

		if(delta == 0 && !m_hardware.isBeingDestroyed())
		{
			m_hardware.waitForFrameCountChanged(static_cast<uint64_t>(m_lastTotalFrameCount));
			delta = static_cast<int64_t>(m_hardware.getTotalFrameCount()) - m_lastTotalFrameCount;
		}

		// Advance in small steps in lockstep with the audio throttle instead of one giant catch-up batch.
		if(delta > g_mcMaxDeltaPerSync)
			delta = g_mcMaxDeltaPerSync;

		m_lastTotalFrameCount += delta;

		m_remainingCycles += delta * 16'000'000 / g_samplerate;
	}
}
