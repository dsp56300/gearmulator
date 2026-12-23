#pragma once

#include "novarom.h"

#include "synthLib/romLoader.h"

namespace nova
{
	class RomLoader : synthLib::RomLoader
	{
	public:
		static Rom findRom();

		// Every valid ROM that is found, in the order findRom prefers them: flash images, ROM images, OS updates
		static std::vector<Rom> findRoms();
		static bool isValidRom(const std::vector<uint8_t>& _data);
		static bool loadFromMidi(std::vector<uint8_t>& _data, const std::string& _filename);
		static bool decodeSysex(std::vector<uint8_t>& _data, const std::vector<std::vector<uint8_t>>& _messages);

	private:
		static bool decodeLump(std::vector<uint8_t>& _data, const uint8_t* _src);
	};
}
