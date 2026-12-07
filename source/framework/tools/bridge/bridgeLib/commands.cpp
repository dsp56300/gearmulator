#include "commands.h"

#include <array>

#include "baseLib/binarystream.h"

#include "synthLib/midiTypes.h"

namespace bridgeLib
{
	std::string commandToString(const Command _command)
	{
		std::array<char, 5> temp;
		commandToBuffer(temp, _command);
		return {temp.data()};
	}

	void commandToBuffer(std::array<char, 5>& _buffer, Command _command)
	{
		const auto c = static_cast<uint32_t>(_command);
		_buffer[0] = static_cast<char>((c >> 24) & 0xff);
		_buffer[1] = static_cast<char>((c >> 16) & 0xff);
		_buffer[2] = static_cast<char>((c >> 8) & 0xff);
		_buffer[3] = static_cast<char>((c) & 0xff);
		_buffer[4] = 0;
	}

	baseLib::BinaryStream& Error::write(baseLib::BinaryStream& _s) const
	{
		_s.write<uint32_t>(static_cast<uint32_t>(code));
		_s.write(msg);
		return _s;
	}

	baseLib::BinaryStream& Error::read(baseLib::BinaryStream& _s)
	{
		code = static_cast<ErrorCode>(_s.read<uint32_t>());
		msg = _s.readString();
		return _s;
	}

	baseLib::BinaryStream& ServerInfo::write(baseLib::BinaryStream& _s) const
	{
		_s.write(protocolVersion);
		_s.write(portUdp);
		_s.write(portTcp);
		return _s;
	}

	baseLib::BinaryStream& ServerInfo::read(baseLib::BinaryStream& _s)
	{
		_s.read(protocolVersion);
		_s.read(portUdp);
		_s.read(portTcp);
		return _s;
	}

	baseLib::BinaryStream& PluginDesc::write(baseLib::BinaryStream& _s) const
	{
		_s.write(protocolVersion);
		_s.write(pluginName);
		_s.write(pluginVersion);
		_s.write(plugin4CC);
		_s.write(sessionId);
		return _s;
	}

	baseLib::BinaryStream& PluginDesc::read(baseLib::BinaryStream& _s)
	{
		_s.read(protocolVersion);
		pluginName = _s.readString();
		_s.read(pluginVersion);
		plugin4CC = _s.readString();
		_s.read(sessionId);
		return _s;
	}

	baseLib::BinaryStream& DeviceCreateParams::read(baseLib::BinaryStream& _s)
	{
		_s.read(params.preferredSamplerate);
		_s.read(params.hostSamplerate);
		params.romName = _s.readString();
		_s.read(params.romData);
		_s.read(params.romHash);
		_s.read(params.customData);
		params.extraRoms.resize(_s.read<uint32_t>());
		for (auto& rom : params.extraRoms)
		{
			rom.name = _s.readString();
			_s.read(rom.data);
			_s.read(rom.hash);
		}
		return _s;
	}

	baseLib::BinaryStream& DeviceCreateParams::write(baseLib::BinaryStream& _s) const
	{
		_s.write(params.preferredSamplerate);
		_s.write(params.hostSamplerate);
		_s.write(params.romName);
		_s.write(params.romData);
		_s.write(params.romHash);
		_s.write(params.customData);
		_s.write(static_cast<uint32_t>(params.extraRoms.size()));
		for (const auto& rom : params.extraRoms)
		{
			_s.write(rom.name);
			_s.write(rom.data);
			_s.write(rom.hash);
		}
		return _s;
	}

	baseLib::BinaryStream& DeviceDesc::write(baseLib::BinaryStream& _s) const
	{
		_s.write(samplerate);
		_s.write(outChannels);
		_s.write(inChannels);
		_s.write(dspClockPercent);
		_s.write(dspClockHz);
		_s.write(latencyInToOut);
		_s.write(latencyMidiToOut);
		_s.write(preferredSamplerates);
		_s.write(supportedSamplerates);
		return _s;
	}

	baseLib::BinaryStream& DeviceDesc::read(baseLib::BinaryStream& _s)
	{
		_s.read(samplerate);
		_s.read(outChannels);
		_s.read(inChannels);
		_s.read(dspClockPercent);
		_s.read(dspClockHz);
		_s.read(latencyInToOut);
		_s.read(latencyMidiToOut);
		_s.read(preferredSamplerates);
		_s.read(supportedSamplerates);
		return _s;
	}

	baseLib::BinaryStream& RequestDeviceState::write(baseLib::BinaryStream& _s) const
	{
		_s.write(static_cast<uint32_t>(type));
		return _s;
	}

	baseLib::BinaryStream& RequestDeviceState::read(baseLib::BinaryStream& _s)
	{
		type = static_cast<synthLib::StateType>(_s.read<uint32_t>());
		return _s;
	}

	baseLib::BinaryStream& DeviceState::write(baseLib::BinaryStream& _s) const
	{
		_s.write(static_cast<uint32_t>(type));
		_s.write(state);
		return _s;
	}

	baseLib::BinaryStream& DeviceState::read(baseLib::BinaryStream& _s)
	{
		type = static_cast<synthLib::StateType>(_s.read<uint32_t>());
		_s.read(state);
		return _s;
	}

	baseLib::BinaryStream& SetSamplerate::write(baseLib::BinaryStream& _s) const
	{
		_s.write(samplerate);
		return _s;
	}

	baseLib::BinaryStream& SetSamplerate::read(baseLib::BinaryStream& _s)
	{
		_s.read(samplerate);
		return _s;
	}

	baseLib::BinaryStream& SetUnknownCustomData::write(baseLib::BinaryStream& _s) const
	{
		_s.write(data);
		return _s;
	}

	baseLib::BinaryStream& SetUnknownCustomData::read(baseLib::BinaryStream& _s)
	{
		_s.read(data);
		return _s;
	}

	baseLib::BinaryStream& SetDspClockPercent::write(baseLib::BinaryStream& _s) const
	{
		_s.write(percent);
		return _s;
	}

	baseLib::BinaryStream& SetDspClockPercent::read(baseLib::BinaryStream& _s)
	{
		_s.read(percent);
		return _s;
	}

	void writeMidiEvent(baseLib::BinaryStream& _s, const synthLib::SMidiEvent& _ev)
	{
		_s.write(_ev.a);
		_s.write(_ev.b);
		_s.write(_ev.c);
		_s.write(_ev.sysex);
		_s.write(_ev.offset);
		_s.write(static_cast<uint8_t>(_ev.source));
		_s.write(static_cast<uint8_t>(_ev.replyTo));
		_s.write(static_cast<uint8_t>(_ev.type));

		if(_ev.type == synthLib::MidiEventType::HostTransport)
		{
			_s.write(_ev.transport.ppqPos);
			_s.write(_ev.transport.bpm);
			_s.write(static_cast<uint8_t>(_ev.transport.isPlaying));
			_s.write(static_cast<uint8_t>(_ev.transport.hasPpqPosition));
		}
	}

	void readMidiEvent(baseLib::BinaryStream& _s, synthLib::SMidiEvent& _ev)
	{
		_s.read(_ev.a);
		_s.read(_ev.b);
		_s.read(_ev.c);
		_s.read(_ev.sysex);
		_s.read(_ev.offset);
		_ev.source = static_cast<synthLib::MidiEventSource>(_s.read<uint8_t>());
		_ev.replyTo = static_cast<synthLib::MidiEventSource>(_s.read<uint8_t>());
		_ev.type = static_cast<synthLib::MidiEventType>(_s.read<uint8_t>());

		// The receiver reuses one event, nothing of the last one may stay
		_ev.transport = {};

		if(_ev.type == synthLib::MidiEventType::HostTransport)
		{
			_s.read(_ev.transport.ppqPos);
			_s.read(_ev.transport.bpm);
			_ev.transport.isPlaying = _s.read<uint8_t>() != 0;
			_ev.transport.hasPpqPosition = _s.read<uint8_t>() != 0;
		}
	}
}
