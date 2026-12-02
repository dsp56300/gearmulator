#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace boss
{
	// Boss SE-70 firmware ROM. The IC29 dump is always 512 KiB.
	class Rom
	{
	public:
		static constexpr size_t Size = 0x80000;

		Rom() = default;
		explicit Rom(const std::string& _filename);

		const std::vector<uint8_t>& getData() const { return m_data; }
		const std::string&          getName() const { return m_name; }

		bool isValid() const;
		static bool hasRequiredMarkers(const uint8_t* _data, size_t _size);

	private:
		std::string          m_name;
		std::vector<uint8_t> m_data;
	};
}
