#include "ol3sliveedit.h"
#include "ol3s_mcu.h"

#include <algorithm>

namespace boss::ol3s
{
	const FirmwareLayout* FirmwareLayout::forHash(const uint64_t _hash)
	{
		static constexpr FirmwareLayout v101{
			"1.01", 0x0254, 0xc41a, 0xc330, 0xdcb0, 0xc6b0, 0xc617,
			0x13e4, 0x0862, 0x473b, 0x4783,
			0x1376e, 0x14220, 0x127d4, 0x14bf6, 0x4c58, 0x1229, 0x123c};
		static constexpr FirmwareLayout v103{
			"1.03", 0x0258, 0xc41e, 0xc334, 0xdcb4, 0xc6b4, 0xc61b,
			0x1402, 0x0870, 0x47af, 0x47f7,
			0x1377c, 0x1422e, 0x127e2, 0x14c04, 0x4c66, 0x1247, 0x125a};
		switch (_hash)
		{
		case 0x676fce9add3a3e7aull: return &v101;
		case 0xbe0094106b6b5580ull: return &v103;
		default: return nullptr;
		}
	}

	Buffer editEnvelope(uint8_t _command, uint32_t _sequence, const uint8_t* _data, size_t _size)
	{
		Buffer result{0xf0, 0x7d, _command};
		for (int shift = 21; shift >= 0; shift -= 7)
			result.push_back(uint8_t((_sequence >> shift) & 127));
		result.insert(result.end(), _data, _data + _size);
		result.push_back(0xf7);
		return result;
	}

	bool readEditEnvelope(const synthLib::SysexBuffer& _message, uint8_t _command, uint32_t& _sequence)
	{
		if (_message.size() < 9 || _message[0] != 0xf0 || _message[1] != 0x7d
			|| _message[2] != _command || _message.back() != 0xf7
			|| std::any_of(_message.begin() + 3, _message.end() - 1, [](uint8_t _v) { return _v >= 128; }))
			return false;
		_sequence = 0;
		for (unsigned i = 3; i < 7; ++i)
			_sequence = (_sequence << 7) | _message[i];
		return _sequence != 0;
	}

	Buffer LiveEdit::message() const
	{
		return {0xf0, 0x7d, 9, uint8_t(algorithm), uint8_t(recordOffset >> 7),
			uint8_t(recordOffset & 127), uint8_t(value >> 7), uint8_t(value & 127), 0xf7};
	}

	bool LiveEdit::isMessage(const synthLib::SysexBuffer& _message)
	{
		return _message.size() >= 3 && _message[0] == 0xf0 && _message[1] == 0x7d && _message[2] == 9;
	}

	std::optional<LiveEdit> LiveEdit::parse(const synthLib::SysexBuffer& _message)
	{
		if (!isMessage(_message) || _message.size() != 9 || _message.back() != 0xf7
			|| std::any_of(_message.begin() + 3, _message.end() - 1, [](uint8_t _v) { return _v >= 128; }))
			return {};
		const auto offset = unpackTwoByte(_message.data() + 4);
		if (_message[3] >= kAlgorithmCount || offset >= 142)
			return {};
		return LiveEdit{Algorithm(_message[3]), uint8_t(offset), unpackTwoByte(_message.data() + 6)};
	}

	const ParameterField* LiveEdit::field(const FactoryPresets& _presets) const
	{
		const auto& layout = _presets.getParameterLayout(algorithm);
		const auto it = std::find_if(layout.begin(), layout.end(), [this](const auto& _field)
		{
			return _field.recordOffset == recordOffset;
		});
		return it == layout.end() ? nullptr : &*it;
	}

	Buffer LiveEdit::dataSet(const FactoryPresets& _presets) const
	{
		const auto* f = field(_presets);
		if (!f || !recordOffset || (f->encoding == ParameterEncoding::Byte && value > 127)
			|| (f->encoding == ParameterEncoding::ByteAsWord14 && value > 255))
			return {};
		return f->encoding == ParameterEncoding::Byte ? setTemporaryByte(kDeviceIdBroadcast, f->address, uint8_t(value))
			: setTemporaryTwoByte(kDeviceIdBroadcast, f->address, value);
	}

	LiveEditCall::LiveEditCall(Ol3sMcu& _mcu) : m_mcu(_mcu)
	{
		uint64_t hash = 14695981039346656037ull;
		for (size_t i = 0; i <= m_mcu.rom2Mask; ++i)
			hash = (hash ^ m_mcu.rom2[i]) * 1099511628211ull;
		m_firmware = FirmwareLayout::forHash(hash);
		m_enabled = m_firmware != nullptr;
		// Unknown ROMs retain the existing native-SysEx behavior, never a call
		// into guessed code. Legacy native panel handling used the v1.01 flag.
		if (!m_firmware)
			m_firmware = FirmwareLayout::forHash(0x676fce9add3a3e7aull);
	}

	std::optional<LiveEditCall::Mapping> LiveEditCall::mapping(const LiveEdit& _edit) const
	{
		if (!m_enabled || uint8_t(_edit.algorithm) >= kAlgorithmCount || !_edit.recordOffset)
			return {};
		// Common Master Level is outside the algorithm's parameter-page table.
		// Its common-page editor calls the gain handler with the clamped level in R0.
		if (_edit.recordOffset == 1)
			return _edit.value <= 100 ? std::optional<Mapping>(Mapping{0, false}) : std::nullopt;
		const auto a = uint8_t(_edit.algorithm);
		const auto offsets = 0x10000 + m_mcu.read16(m_firmware->pageOffsets + 2 * a);
		const auto types = 0x10000 + m_mcu.read16(m_firmware->parameterTypes + 4 * a);
		const auto maxima = 0x10000 + m_mcu.read16(m_firmware->parameterTypes + 2 + 4 * a);
		const auto handlers = 0x70000 + m_mcu.read16(0x787e6 + 2 * a);
		std::optional<Mapping> result;
		for (unsigned page = 0; page < m_mcu.read8(m_firmware->pageCounts + a); ++page)
		{
			const auto offset = m_mcu.read8(offsets + page);
			if (offset + 2 != _edit.recordOffset)
				continue;
			const auto type = m_mcu.read8(types + offset);
			const auto handler = m_mcu.read16(handlers + 4 * page + 2);
			if (!((type == 0 && handler == m_firmware->byteEditor) || (type == 1 && handler == m_firmware->wordEditor)))
				continue;
			const auto maximum = type == 1 ? m_mcu.read16(maxima + offset) : m_mcu.read8(maxima + offset);
			if (_edit.value > maximum || (type == 1 && _edit.recordOffset >= 141))
				return {};
			auto dispatch = m_mcu.read16(m_firmware->updateDescriptors + 2 * a);
			if (dispatch != m_firmware->emptyDescriptor)
				dispatch += 6 * page;
			if (result)
				for (unsigned i = 0; i < 6; ++i)
					if (m_mcu.read8(0x10000 + dispatch + i) != m_mcu.read8(0x10000 + result->dispatch + i))
						return {}; // Same field on context-dependent pages: native fallback.
			result = Mapping{dispatch, type == 1};
		}
		return result;
	}

	bool LiveEditCall::supported(const LiveEdit& _edit) const { return mapping(_edit).has_value(); }

	void LiveEditCall::enter(uint8_t _page, uint16_t _address, bool _far)
	{
		auto& regs = m_mcu.machine().cpu().regs();
		regs = m_saved;
		regs.r[7] -= 2;
		m_mcu.write16((regs.tp << 16) | regs.r[7], m_firmware->mainLoop);
		if (_far)
		{
			regs.r[7] -= 2;
			m_mcu.write16((regs.tp << 16) | regs.r[7], 0);
		}
		regs.cp = _page;
		regs.pc = _address;
		regs.dp = 0;
	}

	bool LiveEditCall::start(const LiveEdit& _edit)
	{
		auto& cpu = m_mcu.machine().cpu();
		const auto& regs = cpu.regs();
		if (active() || regs.cp != 0 || regs.pc != m_firmware->mainLoop || regs.tp != 0
			|| regs.r[7] != 0xfe7e
			|| cpu.exception_pending() || cpu.sleeping() || m_mcu.read8(m_firmware->liveRecord) != uint8_t(_edit.algorithm)
			|| m_mcu.read8(m_firmware->busyFlag) || m_mcu.read8(0xff8d) > 1 || m_mcu.buttons
			|| m_mcu.read16(m_firmware->encoderDelta))
			return false;
		const auto map = mapping(_edit);
		if (!map)
			return false;

		// Never overwrite a partially received native DT1 transaction. The
		// board also waits for SCI input and previous requests to settle.
		for (unsigned i = 0; i < 142; ++i)
			if (m_mcu.read8(m_firmware->liveRecord + i) != m_mcu.read8(0x83778 + i))
				return false;

		m_saved = regs;
		m_dispatch = m_mcu.read16(m_firmware->dispatchSlot);
		m_start = m_mcu.cycles();
		m_faults = cpu.faults_taken();
		m_phase = 1;
		if (_edit.recordOffset == 1)
			enter(0, m_firmware->masterHandler, false); // Same gain update as the Master encoder.
		else
		{
			enter(1, m_firmware->parameterHandler, true);
			m_mcu.write16(m_firmware->dispatchSlot, map->dispatch);
		}
		const auto address = uint16_t(m_firmware->liveRecord + _edit.recordOffset);
		if (map->word)
			m_mcu.write16(address, _edit.value);
		else
			m_mcu.write8(address, uint8_t(_edit.value));
		cpu.regs().r[0] = _edit.value;
		cpu.regs().r[3] = address;
		return true;
	}

	LiveEditCall::Result LiveEditCall::poll()
	{
		auto& cpu = m_mcu.machine().cpu();
		auto& regs = cpu.regs();
		if (!active())
			return Result::Complete;
		if (cpu.faults_taken() != m_faults || cpu.exception_pending() || m_mcu.cycles() - m_start > 2'000'000)
		{
			disable();
			return Result::Failed; // Owner must reset/reload; register restoration is NOT rollback.
		}
		if (regs.cp != 0 || regs.pc != m_firmware->mainLoop)
			return Result::Running;
		if (regs.r[7] != m_saved.r[7])
		{
			disable();
			return Result::Failed;
		}
		if (m_phase == 1)
		{
			m_mcu.write16(m_firmware->dispatchSlot, m_dispatch);
			enter(0, m_firmware->storeHandler, false); // Firmware live -> stored copy, including dependent fields.
			m_phase = 2;
			return Result::Running;
		}
		if (m_phase == 2)
		{
			enter(0, m_firmware->modifiedHandler, false); // Firmware computes the patch-modified flag.
			m_phase = 3;
			return Result::Running;
		}
		regs = m_saved;
		m_mcu.write8(0xff91, m_mcu.read8(0xff91) | 0x0b); // Repaint current page/value and modified marker.
		m_phase = 0;
		return Result::Complete;
	}
}
