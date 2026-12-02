#include "rom.h"

#include "baseLib/filesystem.h"

#include <algorithm>
#include <iterator>
#include <string_view>

namespace boss
{
	Rom::Rom(const std::string& _filename)
	{
		baseLib::filesystem::readFile(m_data, _filename);
		m_name = baseLib::filesystem::getFilenameWithoutPath(_filename);

		if (m_data.size() != Size)
			m_data.clear();
	}

	bool Rom::isValid() const
	{
		return hasRequiredMarkers(m_data.data(), m_data.size());
	}

	bool Rom::hasRequiredMarkers(const uint8_t* _data, const size_t _size)
	{
		static constexpr std::string_view g_requiredMarkers[] =
		{
			"SE-70",
			"Feedback EXP"
		};

		if (_data == nullptr || _size == 0)
			return false;

		return std::all_of(std::begin(g_requiredMarkers), std::end(g_requiredMarkers),
			[_data, _size](const std::string_view _marker)
			{
				return std::search(_data, _data + _size, _marker.begin(), _marker.end()) != _data + _size;
			});
	}
}
