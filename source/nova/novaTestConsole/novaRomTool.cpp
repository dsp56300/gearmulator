#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>
#include <vector>

#include "novaLib/novarom.h"
#include "novaLib/novaromloader.h"
#include "novaLib/novatypes.h"

#include "baseLib/filesystem.h"

namespace
{
	bool hasSuffixCI(const std::string& _s, const std::string& _suffix)
	{
		if(_s.size() < _suffix.size())
			return false;
		return std::equal(_suffix.rbegin(), _suffix.rend(), _s.rbegin(),
			[](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
	}
}

// novaRomTool - build a complete, bootable Nova/Supernova ROM by splicing a target OS image onto a valid
// flash image (one that already carries a working GLOBAL config + factory presets, e.g. an SN2
// "...plus Factory Presets Flash..." .bin).
//
// Why this works: a Nova ROM file is a single image that serves as BOTH the H8 OS code (read from the low
// addresses) AND the device flash (mapped separately). The OS region provides the firmware code and the
// device identity (model string @0x110, which selects the DSP/voice config and output mapping); the flash's
// GLOBAL config + presets, which live above the OS region, are what the firmware needs at boot to un-mute
// its audio engine. So OS-only update images (e.g. n2kos2.mid) boot but stay silent. By keeping a valid
// flash image and overwriting only its OS-code region with the target OS, the result identifies as the
// target device yet carries a valid global + presets - it reports hasFactoryPresets()==true, so the plugin
// loads it as a full flash image with no flash-init special-casing, and the device boots and sounds.
int main(int _argc, char** _argv)
{
	if(_argc < 4)
	{
		std::cout <<
			"novaRomTool - build a working Nova/Supernova ROM\n"
			"Usage: novaRomTool <os(.mid|.bin)> <flash(.bin)> <output(.bin)>\n"
			"  <os>     OS image: a .mid OS-update sysex (decoded automatically) or a raw decoded .bin\n"
			"  <flash>  a valid full flash image (g_flashSize*g_flashCount bytes) providing GLOBAL + presets\n"
			"  <output> destination ROM file\n";
		return 1;
	}

	const std::string osPath = _argv[1];
	const std::string flashPath = _argv[2];
	const std::string outPath = _argv[3];

	// --- OS image (decode an OS-update .mid, or read a raw decoded .bin) ---
	std::vector<uint8_t> os;
	if(hasSuffixCI(osPath, ".mid"))
	{
		if(!nova::RomLoader::loadFromMidi(os, osPath))
		{
			std::cout << "ERROR: failed to decode OS update from '" << osPath << "'\n";
			return 1;
		}
		std::cout << "Decoded OS from .mid: " << os.size() << " bytes\n";
	}
	else
	{
		if(!baseLib::filesystem::readFile(os, osPath))
		{
			std::cout << "ERROR: failed to read OS image '" << osPath << "'\n";
			return 1;
		}
		std::cout << "Read OS image: " << os.size() << " bytes\n";
	}

	// --- Flash image (source of the GLOBAL config + presets) ---
	constexpr size_t flashSize = static_cast<size_t>(nova::g_flashSize) * nova::g_flashCount;
	std::vector<uint8_t> flash;
	if(!baseLib::filesystem::readFile(flash, flashPath))
	{
		std::cout << "ERROR: failed to read flash image '" << flashPath << "'\n";
		return 1;
	}
	if(flash.size() != flashSize)
	{
		std::cout << "ERROR: flash image must be exactly " << flashSize << " bytes (got " << flash.size() << ")\n";
		return 1;
	}
	if(os.empty() || os.size() > flash.size())
	{
		std::cout << "ERROR: OS size " << os.size() << " invalid for flash size " << flash.size() << "\n";
		return 1;
	}

	// --- Splice: keep the flash image, overwrite its OS-code region with the target OS ---
	std::vector<uint8_t> out = flash;
	std::copy(os.begin(), os.end(), out.begin());

	// --- Truncate to the target device's flash size: the Nova II Keyboard has 2 preset-flash chips (1.0MB),
	//     the SN2 has 3 (1.5MB). The OS identity (model string @0x110) selects the size; a Nova II ROM drops
	//     the SN2's 3rd flash chip (program banks E-H). ---
	{
		const auto deviceType = nova::Rom(std::vector<uint8_t>(out), outPath).getDeviceType();
		const size_t flashChips = deviceType == nova::DeviceType::Nova2
			? nova::DeviceProps<nova::DeviceType::Nova2>::FlashCount
			: nova::DeviceProps<nova::DeviceType::Sn2>::FlashCount;
		const size_t deviceFlashSize = static_cast<size_t>(nova::DeviceProps<nova::DeviceType::Sn2>::FlashSize) * flashChips;
		if(out.size() > deviceFlashSize)
		{
			std::cout << "Device flash = " << flashChips << " x 0x"
				<< std::hex << nova::DeviceProps<nova::DeviceType::Sn2>::FlashSize << " = 0x" << deviceFlashSize
				<< std::dec << " bytes; truncating from " << out.size() << "\n";
			out.resize(deviceFlashSize);
		}
	}

	// --- Validate the result ---
	nova::Rom rom(std::vector<uint8_t>(out), outPath);
	std::cout << "Result: model='" << rom.getModelString() << "' valid=" << (rom.isValid() ? "yes" : "no")
		<< " factoryPresets=" << (rom.hasFactoryPresets() ? "yes" : "no") << " size=" << out.size() << "\n";
	if(!rom.hasFactoryPresets())
		std::cout << "WARNING: result reports no factory presets - the plugin will zero the flash and the device may be silent.\n";

	if(!baseLib::filesystem::writeFile(outPath, out))
	{
		std::cout << "ERROR: failed to write '" << outPath << "'\n";
		return 1;
	}
	std::cout << "Wrote " << out.size() << " bytes -> " << outPath << "\n";
	return 0;
}
