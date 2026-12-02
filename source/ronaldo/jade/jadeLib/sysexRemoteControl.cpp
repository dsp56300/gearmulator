#include "sysexRemoteControl.h"

#include "jadeSysex.h"
#include "jadetypes.h"

#include <algorithm>

namespace jadeLib
{
	namespace
	{
		uint16_t encodeFixedPixels(const int _pixels)
		{
			return static_cast<uint16_t>(std::max(-8191, std::min(8191, _pixels)) + 8192);
		}

		int decodeFixedPixels(const uint8_t* _src)
		{
			return (((_src[0] & 0x7f) << 7) | (_src[1] & 0x7f)) - 8192;
		}
	}

	void SysexRemoteControl::sendSysexButton(std::vector<synthLib::SMidiEvent>& _dst, const uint32_t _buttonIndex, const bool _pressed)
	{
		auto& s = begin(_dst, CommandType::Button);
		pushNibbles(s, _buttonIndex, 4);
		s.push_back(_pressed ? 1 : 0);
		end(s);
	}

	void SysexRemoteControl::sendSysexRotary(std::vector<synthLib::SMidiEvent>& _dst, const bool _clockwise)
	{
		auto& s = begin(_dst, CommandType::Rotary);
		s.push_back(_clockwise ? 1 : 0);
		end(s);
	}

	void SysexRemoteControl::sendSysexUiClick(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _cellY, const uint8_t _cellX)
	{
		auto& s = begin(_dst, CommandType::UiClick);
		s.push_back(_cellY & 0x7f);
		s.push_back(_cellX & 0x7f);
		end(s);
	}

	void SysexRemoteControl::sendSysexUiDoubleClick(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _cellY,
		const uint8_t _cellX, const uint8_t* _initPatch, const std::size_t _initPatchSize)
	{
		auto& s = begin(_dst, CommandType::UiDoubleClick);
		s.push_back(_cellY & 0x7f);
		s.push_back(_cellX & 0x7f);
		if (_initPatch && _initPatchSize == sysex::PatchSize)
			s.insert(s.end(), _initPatch, _initPatch + _initPatchSize);
		end(s);
	}

	void SysexRemoteControl::sendSysexUiHover(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _cellY, const uint8_t _cellX)
	{
		auto& s = begin(_dst, CommandType::UiHover);
		s.push_back(_cellY & 0x7f);
		s.push_back(_cellX & 0x7f);
		end(s);
	}

	void SysexRemoteControl::sendSysexUiJump(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _screenId)
	{
		auto& s = begin(_dst, CommandType::UiJump);
		pushNibbles(s, _screenId, 2);
		end(s);
	}

	void SysexRemoteControl::sendSysexSetPlayMode(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _mode)
	{
		auto& s = begin(_dst, CommandType::SetPlayMode);
		s.push_back(_mode & 0x7f);
		end(s);
	}

	bool SysexRemoteControl::parseSetPlayMode(const synthLib::SysexBuffer& _sysex, uint8_t& _mode)
	{
		if (_sysex.size() != 5)
			return false;
		if (_sysex[0] != 0xf0 || _sysex[1] != ManufacturerId ||
		    _sysex[2] != static_cast<uint8_t>(CommandType::SetPlayMode) || _sysex[4] != 0xf7)
			return false;
		_mode = _sysex[3];
		return true;
	}

	void SysexRemoteControl::sendSysexInputGain(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _step)
	{
		auto& s = begin(_dst, CommandType::InputGain);
		s.push_back(std::min(_step, g_inputGainSteps));
		end(s);
	}

	bool SysexRemoteControl::parseInputGain(const synthLib::SysexBuffer& _sysex, uint8_t& _step)
	{
		if (_sysex.size() != 5)
			return false;
		if (_sysex[0] != 0xf0 || _sysex[1] != ManufacturerId ||
		    _sysex[2] != static_cast<uint8_t>(CommandType::InputGain) || _sysex[4] != 0xf7)
			return false;
		_step = std::min(_sysex[3], g_inputGainSteps);
		return true;
	}

	bool SysexRemoteControl::isRequestState(const synthLib::SysexBuffer& _sysex)
	{
		return _sysex.size() == 4 && _sysex[0] == 0xf0 && _sysex[1] == ManufacturerId &&
		    _sysex[2] == static_cast<uint8_t>(CommandType::RequestState) && _sysex[3] == 0xf7;
	}

	void SysexRemoteControl::sendSysexUiDrag(std::vector<synthLib::SMidiEvent>& _dst, const int _detents)
	{
		auto& s = begin(_dst, CommandType::UiDrag);
		s.push_back(static_cast<uint8_t>(std::max(-63, std::min(63, _detents)) + 64));
		end(s);
	}

	void SysexRemoteControl::sendSysexUiDragFixed(std::vector<synthLib::SMidiEvent>& _dst, const bool _start, const int _pixels)
	{
		const auto encoded = encodeFixedPixels(_pixels);
		auto& s = begin(_dst, CommandType::UiDragFixed);
		s.push_back(_start ? 1 : 0);
		s.push_back(static_cast<uint8_t>((encoded >> 7) & 0x7f));
		s.push_back(static_cast<uint8_t>(encoded & 0x7f));
		end(s);
	}

	void SysexRemoteControl::sendSysexUiDragAt(std::vector<synthLib::SMidiEvent>& _dst, const int _detents,
		const uint8_t _cellY, const uint8_t _cellX)
	{
		auto& s = begin(_dst, CommandType::UiDragAt);
		s.push_back(static_cast<uint8_t>(std::max(-63, std::min(63, _detents)) + 64));
		s.push_back(_cellY & 0x7f);
		s.push_back(_cellX & 0x7f);
		end(s);
	}

	void SysexRemoteControl::sendSysexUiDragFixedAt(std::vector<synthLib::SMidiEvent>& _dst, const bool _start,
		const int _pixels, const uint8_t _cellY, const uint8_t _cellX)
	{
		const auto encoded = encodeFixedPixels(_pixels);
		auto& s = begin(_dst, CommandType::UiDragFixedAt);
		s.push_back(_start ? 1 : 0);
		s.push_back(static_cast<uint8_t>((encoded >> 7) & 0x7f));
		s.push_back(static_cast<uint8_t>(encoded & 0x7f));
		s.push_back(_cellY & 0x7f);
		s.push_back(_cellX & 0x7f);
		end(s);
	}

	void SysexRemoteControl::sendSysexRequestState(std::vector<synthLib::SMidiEvent>& _dst)
	{
		sendCommand(_dst, CommandType::RequestState);
	}

	void SysexRemoteControl::sendSysexRequestTempPatch(std::vector<synthLib::SMidiEvent>& _dst)
	{
		sendCommand(_dst, CommandType::RequestTempPatch);
	}

	void SysexRemoteControl::sendSysexLcd(std::vector<synthLib::SMidiEvent>& _dst, const uint16_t _width, const uint16_t _height, const std::vector<uint8_t>& _mono)
	{
		auto& s = begin(_dst, CommandType::LcdVram);
		pushLcdVram(s, _width, _height, _mono);
		end(s);
	}

	void SysexRemoteControl::sendSysexLeds(std::vector<synthLib::SMidiEvent>& _dst, const uint32_t _ledBitmap)
	{
		auto& s = begin(_dst, CommandType::Leds);
		pushNibbles(s, _ledBitmap, 8);
		end(s);
	}

	void SysexRemoteControl::sendSysexLiveRecordBegin(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _area)
	{
		auto& s = begin(_dst, CommandType::LiveRecordBegin);
		s.push_back(_area & 0x7f);
		end(s);
	}

	void SysexRemoteControl::sendSysexLiveRecordBegin(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _area, const uint32_t _mark)
	{
		auto& s = begin(_dst, CommandType::LiveRecordBegin);
		s.push_back(_area & 0x7f);
		pushNibbles(s, _mark, 8);
		end(s);
	}

	void SysexRemoteControl::sendSysexStateMark(std::vector<synthLib::SMidiEvent>& _dst, const uint32_t _mark)
	{
		auto& s = begin(_dst, CommandType::StateMark);
		pushNibbles(s, _mark, 8);
		end(s);
	}

	bool SysexRemoteControl::onCommand(const uint8_t _command, const uint8_t* _payload, const size_t _size) const
	{
		switch (static_cast<CommandType>(_command))
		{
		case CommandType::Button:
			if (_size != 5)	// 4 nibbles + pressed
				return false;
			evButtonChanged(static_cast<uint32_t>(readNibbles(_payload, 4)), _payload[4] != 0);
			return true;

		case CommandType::Rotary:
			if (_size != 1)
				return false;
			evRotaryChanged(_payload[0] != 0);
			return true;

		case CommandType::RequestState:
			evRequestState();
			return true;

		case CommandType::RequestTempPatch:
			evRequestTempPatch();
			return true;

		case CommandType::UiClick:
			if (_size != 2)
				return false;
			evUiClick(_payload[0] & 0x7f, _payload[1] & 0x7f);
			return true;

		case CommandType::UiDoubleClick:
			if (_size != 2 && _size != 2 + sysex::PatchSize)
				return false;
			m_initPatchScratch.assign(_payload + 2, _payload + _size);
			evUiDoubleClick(_payload[0] & 0x7f, _payload[1] & 0x7f, m_initPatchScratch);
			return true;

		case CommandType::UiHover:
			if (_size != 2)
				return false;
			evUiHover(_payload[0] & 0x7f, _payload[1] & 0x7f);
			return true;

		case CommandType::UiJump:
			if (_size != 2)
				return false;
			evUiJump(static_cast<uint8_t>(readNibbles(_payload, 2)));
			return true;

		case CommandType::SetPlayMode:
			if (_size != 1)
				return false;
			evSetPlayMode(_payload[0]);
			return true;

		case CommandType::UiDrag:
			if (_size != 1)	// detents + 64
				return false;
			evUiDrag(static_cast<int>(_payload[0] & 0x7f) - 64);
			return true;

		case CommandType::UiDragFixed:
			if (_size != 3)
				return false;
			evUiDragFixed(_payload[0] != 0, decodeFixedPixels(_payload + 1));
			return true;

		case CommandType::LiveRecordBegin:
			if (_size != 1 && _size != 9)	// area [+ 8 nibbles state mark]
				return false;
			if (_size == 9)
				evLiveRecordMark(static_cast<uint32_t>(readNibbles(_payload + 1, 8)));
			evLiveRecordBegin(_payload[0] & 0x7f);
			return true;

		case CommandType::StateMark:
			if (_size != 8)
				return false;
			evStateMark(static_cast<uint32_t>(readNibbles(_payload, 8)));
			return true;

		case CommandType::InputGain:
			if (_size != 1)
				return false;
			evInputGain(std::min(_payload[0], g_inputGainSteps));
			return true;

		case CommandType::UiDragAt:
			if (_size != 3)
				return false;
			evUiDragAt(static_cast<int>(_payload[0] & 0x7f) - 64, _payload[1] & 0x7f, _payload[2] & 0x7f);
			return true;

		case CommandType::UiDragFixedAt:
			if (_size != 5)
				return false;
			evUiDragFixedAt(_payload[0] != 0, decodeFixedPixels(_payload + 1), _payload[3] & 0x7f, _payload[4] & 0x7f);
			return true;

		case CommandType::Leds:
			if (_size != 8)
				return false;
			evLedsChanged(static_cast<uint32_t>(readNibbles(_payload, 8)));
			return true;

		case CommandType::LcdVram:
			{
				uint16_t width = 0, height = 0;
				const auto* mono = readLcdVram(_payload, _size, width, height);
				if (!mono)
					return false;
				evLcdChanged(width, height, *mono);
			}
			return true;

		default:
			return false;
		}
	}

	bool SysexRemoteControl::receive(const synthLib::SMidiEvent& _input) const
	{
		return !_input.sysex.empty() && receive(_input.sysex);
	}

	bool SysexRemoteControl::receive(const synthLib::SysexBuffer& _input) const
	{
		constexpr size_t headerSize = 3;	// F0 7D <command>

		if(_input.size() < headerSize + 1 || _input[0] != 0xf0 || _input[1] != ManufacturerId || _input.back() != 0xf7)
			return false;

		return onCommand(_input[headerSize - 1], _input.data() + headerSize, _input.size() - headerSize - 1);
	}

	void SysexRemoteControl::pushNibbles(synthLib::SysexBuffer& _dst, const uint64_t _value, const uint32_t _count)
	{
		for(uint32_t i = _count; i-- > 0;)
			_dst.push_back(static_cast<uint8_t>((_value >> (i * 4)) & 0xf));
	}

	uint64_t SysexRemoteControl::readNibbles(const uint8_t* _src, const uint32_t _count)
	{
		uint64_t v = 0;
		for(uint32_t i = 0; i < _count; ++i)
			v = (v << 4) | (_src[i] & 0xf);
		return v;
	}

	void SysexRemoteControl::pushLcdVram(synthLib::SysexBuffer& _dst, const uint16_t _width, const uint16_t _height,
		const std::vector<uint8_t>& _mono)
	{
		pushNibbles(_dst, _width, 3);
		pushNibbles(_dst, _height, 3);

		const size_t pixels = static_cast<size_t>(_width) * _height;
		const size_t count = std::min(pixels, _mono.size());
		_dst.reserve(_dst.size() + ((pixels + 7) / 8) * 2 + 1);

		uint8_t packed = 0;
		for(size_t i = 0; i < pixels; ++i)
		{
			const uint8_t bit = i & 7;
			if(i < count && _mono[i])
				packed |= static_cast<uint8_t>(1u << bit);
			if(bit == 7 || i + 1 == pixels)
			{
				_dst.push_back(packed & 0xf);
				_dst.push_back((packed >> 4) & 0xf);
				packed = 0;
			}
		}
	}

	const std::vector<uint8_t>* SysexRemoteControl::readLcdVram(const uint8_t* _src, const size_t _size, uint16_t& _width,
		uint16_t& _height) const
	{
		if(_size < 6)
			return nullptr;

		_width = static_cast<uint16_t>(readNibbles(_src, 3));
		_height = static_cast<uint16_t>(readNibbles(_src + 3, 3));

		const size_t pixels = static_cast<size_t>(_width) * _height;
		if(_size != 6 + ((pixels + 7) / 8) * 2)
			return nullptr;

		m_lcdScratch.assign(pixels, 0);
		const uint8_t* src = _src + 6;
		for(size_t px = 0; px < pixels;)
		{
			const auto packed = static_cast<uint8_t>((src[0] & 0xf) | ((src[1] & 0xf) << 4));
			src += 2;
			for(uint8_t bit = 0; bit < 8 && px < pixels; ++bit, ++px)
				m_lcdScratch[px] = (packed >> bit) & 1;
		}
		return &m_lcdScratch;
	}
}
