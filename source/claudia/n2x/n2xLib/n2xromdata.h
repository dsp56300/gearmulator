#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace n2x
{
	constexpr uint32_t g_programPackedSize = 50;
	constexpr uint32_t g_performancePackedSize = 4*g_programPackedSize + 48;
	constexpr uint32_t g_programUnpackedSize = 66;
	constexpr uint32_t g_performanceUnpackedSize = 4*g_programUnpackedSize + 90;

	template<uint32_t Size>
	class RomData
	{
	public:
		using Performance = std::array<uint8_t, g_performanceUnpackedSize>;
		using Program = std::array<uint8_t, g_programUnpackedSize>;

		static constexpr uint32_t MySize = Size;
		RomData();
		RomData(const std::string& _filename);
		RomData(const std::vector<uint8_t>& _data, const std::string& _filename);

		bool isValid() const { return !m_filename.empty(); }
		const auto& data() const { return m_data; }
		auto& data() { return m_data; }

		void saveAs(const std::string& _filename) const;

		const auto& getFilename() const { return m_filename; }

		void invalidate()
		{
			m_filename.clear();
		}
	protected:
		static void unpackPerformance(const uint8_t* _packed, uint8_t* _unpacked);
		static void unpackProgram(const uint8_t* _packed, uint8_t* _unpacked);
	private:
		std::vector<uint8_t> m_data;
		std::string m_filename;
	};
}
