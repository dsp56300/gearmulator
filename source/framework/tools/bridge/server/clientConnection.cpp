#include "clientConnection.h"

#include "server.h"
#include "bridgeLib/error.h"
#include "networkLib/logging.h"
#include "baseLib/filesystem.h"

namespace bridgeServer
{
	static constexpr uint32_t g_audioBufferSize = 16384;

	ClientConnection::ClientConnection(Server& _server, std::unique_ptr<networkLib::TcpStream>&& _stream, std::string _name)
		: TcpConnection(std::move(_stream))
		, m_server(_server)
		, m_name(std::move(_name))
	{
		for(size_t i=0; i<m_audioInputBuffers.size(); ++i)
		{
			auto& buf = m_audioInputBuffers[i];
			buf.resize(g_audioBufferSize);
			m_audioInputs[i] = buf.data();
		}

		for(size_t i=0; i<m_audioOutputBuffers.size(); ++i)
		{
			auto& buf = m_audioOutputBuffers[i];
			buf.resize(g_audioBufferSize);
			m_audioOutputs[i] = buf.data();
		}

		m_midiIn.reserve(1024);

		// last, the thread dispatches to us and fills our members as soon as the client's first command is in
		start();
	}

	ClientConnection::~ClientConnection()
	{
		shutdown();
		destroyDevice();
	}

	void ClientConnection::handleMidi(const synthLib::SMidiEvent& _e)
	{
		m_midiIn.push_back(_e);
	}

	void ClientConnection::handleData(const bridgeLib::PluginDesc& _desc)
	{
		// A client that found us via UDP has been checked already, one that connected to a configured host has not
		if(_desc.protocolVersion != bridgeLib::g_protocolVersion)
		{
			errorClose(bridgeLib::ErrorCode::WrongProtocolVersion, "The plugin uses bridge protocol " + std::to_string(_desc.protocolVersion) +
				" but this server uses " + std::to_string(bridgeLib::g_protocolVersion) + ". Update the plugin or the server so that both use the same.");
			return;
		}

		m_pluginDesc = _desc;
		LOGNET(networkLib::LogLevel::Info, "Client " << m_name << " identified as plugin " << _desc.pluginName << ", version " << _desc.pluginVersion);
		m_name = m_pluginDesc.pluginName + '-' + m_name;
		createDevice();
	}

	void ClientConnection::handleData(const bridgeLib::DeviceCreateParams& _params)
	{
		auto p = _params.params;

		// The client sends the data of its ROMs, the firmware and the extra ones, only when we ask for it, and then
		// all of them. Before, we take what the pool has
		const bool sent = !p.romData.empty();
		bool missing = false;

		const auto resolve = [&](const std::string& _name, std::vector<uint8_t>& _data, const baseLib::MD5& _hash)
		{
			if(sent)
			{
				// Validate transmission by comparing hashes
				const baseLib::MD5 calculatedHash(_data);
				if(calculatedHash != _hash)
				{
					LOGNET(networkLib::LogLevel::Error, "Calculated hash " << calculatedHash.toString() << " of ROM " << _name << " does not match sent hash " <<  _hash.toString() << ", transfer error");
					return false;
				}
				LOGNET(networkLib::LogLevel::Info, "Adding ROM " << _name << " with hash " << _hash.toString() << " to pool");
				m_server.getRomPool().addRom(_name, _data);
				return true;
			}

			const auto& romData = m_server.getRomPool().getRom(_hash);
			if(romData.empty())
			{
				LOGNET(networkLib::LogLevel::Info, "ROM " << _name << " with hash " << _hash.toString() << " not found, requesting client to send it");
				missing = true;
				return true;
			}
			LOGNET(networkLib::LogLevel::Info, "ROM " << _name << " with hash " << _hash.toString() << " found, transfer skipped");
			_data = romData;
			return true;
		};

		bool valid = resolve(p.romName, p.romData, p.romHash);
		for(auto& rom : p.extraRoms)
			valid = valid && resolve(rom.name, rom.data, rom.hash);

		if(!valid)
		{
			close();
			return;
		}

		if(missing)
		{
			if(m_romRequested)
			{
				LOGNET(networkLib::LogLevel::Warning, "Client " << m_name << " failed to provide rom that we asked for, disconnecting");
				close();
				return;
			}

			send(bridgeLib::Command::RequestRom);
			m_romRequested = true;
			return;
		}

		m_deviceCreateParams = std::move(p);
		createDevice();
	}

	void ClientConnection::handleAudio(baseLib::BinaryStream& _in)
	{
		if(!m_device)
		{
			errorClose(bridgeLib::ErrorCode::UnexpectedCommand, "Audio data without valid device");
			return;
		}

		const auto numSamples = TcpConnection::handleAudio(const_cast<float* const*>(m_audioInputs.data()), _in);

		// The server's periodic state backup reads the device from its own thread
		std::scoped_lock lock(m_mutexDeviceState);

		const auto& midiOuts = m_device->bridgeProcess(m_audioInputs, m_audioOutputs, numSamples, m_midiIn);

		for (const auto& midiOut : midiOuts)
			send(midiOut);

		sendAudio(m_audioOutputs.data(), std::min(static_cast<uint32_t>(m_audioOutputs.size()), m_device->getChannelCountOut()), numSamples);

		m_midiIn.clear();
	}

	void ClientConnection::sendDeviceState(const synthLib::StateType _type)
	{
		std::scoped_lock lock(m_mutexDeviceState);

		if(!m_device)
			return;

		auto& state = getDeviceState();
		state.type = _type;

		state.state = m_device->bridgeGetState(_type);

		send(bridgeLib::Command::DeviceState, state);
	}

	void ClientConnection::handleRequestDeviceState(bridgeLib::RequestDeviceState& _requestDeviceState)
	{
		if(!m_device)
		{
			errorClose(bridgeLib::ErrorCode::UnexpectedCommand, "Device state request without valid device");
			return;
		}

		sendDeviceState(_requestDeviceState.type);
	}

	void ClientConnection::handleDeviceState(bridgeLib::DeviceState& _in)
	{
		if(!m_device)
		{
			errorClose(bridgeLib::ErrorCode::UnexpectedCommand, "Device state without valid device");
			return;
		}

		m_device->setState(_in.state, _in.type);
		sendDeviceInfo();
	}

	void ClientConnection::handleDeviceState(baseLib::BinaryStream& _in)
	{
		std::scoped_lock lock(m_mutexDeviceState);
		TcpConnection::handleDeviceState(_in);
	}

	bridgeLib::DeviceState ClientConnection::getLastDeviceState()
	{
		std::scoped_lock lock(m_mutexDeviceState);
		return getDeviceState();
	}

	void ClientConnection::handleException(const networkLib::NetException& _e)
	{
		exit(true);
		m_server.onClientException(*this, _e);
	}

	void ClientConnection::handleData(const bridgeLib::SetSamplerate& _params)
	{
		if(!m_device)
		{
			errorClose(bridgeLib::ErrorCode::UnexpectedCommand, "Set samplerate request without valid device");
			return;
		}

		std::scoped_lock lock(m_mutexDeviceState);
		m_device->setSamplerate(_params.samplerate);
		sendDeviceInfo();
	}

	void ClientConnection::handleData(const bridgeLib::SetDspClockPercent& _params)
	{
		if(!m_device)
		{
			errorClose(bridgeLib::ErrorCode::UnexpectedCommand, "Set DSP clock request without valid device");
			return;
		}

		std::scoped_lock lock(m_mutexDeviceState);
		m_device->setDspClockPercent(_params.percent);
		sendDeviceInfo();
	}

	void ClientConnection::handleData(const bridgeLib::SetUnknownCustomData& _params)
	{
		if(!m_device)
		{
			errorClose(bridgeLib::ErrorCode::UnexpectedCommand, "Set custom data request without valid device");
			return;
		}

		std::scoped_lock lock(m_mutexDeviceState);
		m_device->setStateFromUnknownCustomData(_params.data);
		sendDeviceInfo();
	}

	void ClientConnection::sendDeviceInfo()
	{
		bridgeLib::DeviceDesc deviceDesc;

		deviceDesc.samplerate = m_device->getSamplerate();
		deviceDesc.outChannels = m_device->getChannelCountOut();
		deviceDesc.inChannels = m_device->getChannelCountIn();
		deviceDesc.dspClockPercent = m_device->getDspClockPercent();
		deviceDesc.dspClockHz = m_device->getDspClockHz();
		deviceDesc.latencyInToOut = m_device->getInternalLatencyInputToOutput();
		deviceDesc.latencyMidiToOut = m_device->getInternalLatencyMidiToOutput();

		deviceDesc.preferredSamplerates = m_device->bridgeGetPreferredSamplerates();
		deviceDesc.supportedSamplerates = m_device->bridgeGetSupportedSamplerates();

		send(bridgeLib::Command::DeviceInfo, deviceDesc);
	}

	void ClientConnection::createDevice()
	{
		if(m_pluginDesc.pluginVersion == 0 || m_deviceCreateParams.romData.empty())
			return;

		// a folder of its own on this machine, as a local device has the plugin's data folder. Not inside the ROM folder,
		// the pool loads every file there (EMU-100: JE8086 keeps its RAM in roms/ram_dump.bin of it)
		m_deviceCreateParams.homePath = m_server.getConfig().devicesPath + m_pluginDesc.pluginName + '/';
		baseLib::filesystem::createDirectory(m_deviceCreateParams.homePath + "roms/");

		std::string error;
		auto* device = m_server.getPlugins().createDevice(m_deviceCreateParams, m_pluginDesc, error);

		if(!device)
		{
			errorClose(bridgeLib::ErrorCode::FailedToCreateDevice, error);
			return;
		}

		const auto& d = m_pluginDesc;
		LOGNET(networkLib::LogLevel::Info, "Created new device for plugin '" << d.pluginName << "', version " << d.pluginVersion << ", id " << d.plugin4CC);

		// recover a previously lost connection if possible
		const auto cachedDeviceState = m_server.getCachedDeviceState(d.sessionId);

		std::scoped_lock lock(m_mutexDeviceState);

		m_device = device;

		if(cachedDeviceState.isValid())
		{
			LOGNET(networkLib::LogLevel::Info, m_name << ": Recovering previous device state for session id " << d.sessionId);
			send(bridgeLib::Command::DeviceState, cachedDeviceState);
			m_device->setState(cachedDeviceState.state, cachedDeviceState.type);
		}

		sendDeviceInfo();
	}

	void ClientConnection::destroyDevice()
	{
		if(!m_device)
			return;

		if(isValid())
		sendDeviceState(synthLib::StateTypeGlobal);

		m_server.getPlugins().destroyDevice(m_pluginDesc, m_device);
		m_device = nullptr;
	}

	void ClientConnection::errorClose(const bridgeLib::ErrorCode _code, const std::string& _err)
	{
		LOGNET(networkLib::LogLevel::Error, m_name + ": " + _err);

		bridgeLib::Error err;
		err.code = _code;
		err.msg = _err;

		send(bridgeLib::Command::Error, err);
		std::this_thread::sleep_for(std::chrono::seconds(1));
		close();
	}
}
