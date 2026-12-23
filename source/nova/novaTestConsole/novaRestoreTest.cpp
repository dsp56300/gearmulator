// Headless end-to-end check of the state-restore fix: construct the real nova::Device (as the plugin does),
// boot it, feed it a real saved state via Device::setState, and confirm the device actually reaches the saved
// mode (LCD shows Perf + the patch name) instead of getting stuck in Prog. Pass the plugin-state .bin as argv[1];
// the device-level state is the "MIDI" chunk inside it.

#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "novaLib/novadevice.h"
#include "novaLib/novahardware.h"
#include "novaLib/novamiditypes.h"

#include "synthLib/deviceTypes.h"
#include "synthLib/midiTypes.h"

int main(int argc, char** argv)
{
	if(argc < 2)
	{
		std::cout << "Usage: novaRestoreTest <plugin state .bin>" << std::endl;
		return 1;
	}

	const std::unique_ptr<nova::Device> devp(new nova::Device({}));
	nova::Device& dev = *devp;
	if(!dev.isValid())
	{
		std::cout << "device invalid (ROM not found?)\n";
		return -1;
	}

	constexpr uint32_t bs = 64;
	std::vector<float> inBuf[4], outBuf[12];
	synthLib::TAudioInputs in{};
	synthLib::TAudioOutputs out{};
	for(int c = 0; c < 4; ++c) { inBuf[c].assign(bs, 0.f); in[c] = inBuf[c].data(); }
	for(int c = 0; c < 12; ++c) { outBuf[c].assign(bs, 0.f); out[c] = outBuf[c].data(); }

	std::string lastLcd;
	const auto pump = [&](const double _secs)
	{
		const auto blocks = static_cast<uint32_t>(_secs * nova::g_samplerate / bs);
		for(uint32_t i = 0; i < blocks; ++i)
		{
			std::vector<synthLib::SMidiEvent> mi, mo;
			dev.process(in, out, bs, mi, mo);
			for(const auto& e : mo)
			{
				std::string s;
				if(nova::getLcdText(e.sysex, s))
					lastLcd = s;
			}
		}
	};

	std::cout << "booting 10s..." << std::endl;
	pump(10);
	std::cout << "LCD after boot:    [" << lastLcd << "]" << std::endl;

	const char* path = argv[1];
	std::ifstream f(path, std::ios::binary);
	if(!f) { std::cout << "cannot open state file: " << path << std::endl; return -1; }
	const std::vector<uint8_t> full((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
	std::cout << "state file " << full.size() << " bytes" << std::endl;

	// Plugin-state layout: [len=8]["DSP56300"][ver=2][customLen] then chunks. The "MIDI" chunk (name+ver+len)
	// sits at offset 20; its data (= the device state Device::setState wants) starts at 32.
	if(full.size() < 32 || full[20] != 'M' || full[21] != 'I' || full[22] != 'D' || full[23] != 'I')
	{
		std::cout << "no MIDI chunk at offset 20" << std::endl;
		return -1;
	}
	const uint32_t chunkLen = full[28] | (full[29] << 8) | (full[30] << 16) | (static_cast<uint32_t>(full[31]) << 24);
	std::cout << "MIDI chunk len=" << chunkLen << std::endl;
	if(full.size() < 32 + chunkLen) { std::cout << "chunk exceeds file" << std::endl; return -1; }
	const std::vector<uint8_t> deviceState(full.begin() + 32, full.begin() + 32 + chunkLen);

	std::cout << "calling Device::setState (" << deviceState.size() << " bytes)..." << std::endl;
	const bool ok = dev.setState(deviceState, synthLib::StateTypeGlobal);
	std::cout << "setState returned " << ok << std::endl;

	std::cout << "processing 8s (deferred restore + mode switch)..." << std::endl;
	pump(8);
	std::cout << "LCD after restore: [" << lastLcd << "]" << std::endl;
	const bool perf = lastLcd.find("Perf") != std::string::npos;
	std::cout << (perf ? "=> PERF mode reached - RESTORE WORKED" : "=> still Prog - RESTORE FAILED") << std::endl;
	return perf ? 0 : 2;
}
