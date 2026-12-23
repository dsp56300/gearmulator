#include "container.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <utility>

namespace samplerLib
{
	namespace
	{
		uint16_t crc16(const uint8_t* _data, const size_t _size, uint16_t _crc = 0xffff)
		{
			for (size_t i = 0; i < _size; ++i)
			{
				_crc ^= static_cast<uint16_t>(_data[i] << 8);
				for (uint8_t bit = 0; bit < 8; ++bit)
					_crc = static_cast<uint16_t>(_crc & 0x8000 ? (_crc << 1) ^ 0x1021 : _crc << 1);
			}
			return _crc;
		}

		// ---- EDM, EDA, EDT

		bool isEdm(const Data& _data)
		{
			if (_data.size() < 512 || _data[0] != 0x0d || _data[1] != 0x0a)
				return false;
			const auto id = _data[0x1ff];
			return id == 0x00 || id == 0x03 || id == 0x04 || id == 0x07;	// unidentified, or one of the double density disks
		}

		bool decodeEdm(Data& _data, FloppyGeometry& _geometry, std::string& _error)
		{
			constexpr size_t blockSize = 512;
			constexpr size_t blocks = 80 * 2 * 10;
			constexpr size_t bitmap = 0xa0;

			const auto present = [&_data](const size_t _block)
			{
				return (_data[bitmap + _block / 8] & (0x80u >> (_block % 8))) == 0;
			};

			if (_data[0x1ff] == 0x00)
			{
				// Unidentified: the bitmap has to account for the payload.
				size_t count = 0;
				for (size_t b = 0; b < blocks; ++b)
					count += present(b);
				if (_data.size() != (count + 1) * blockSize)
				{
					_error = "Unrecognized EDM/EDA disk geometry";
					return false;
				}
			}

			Data raw(blocks * blockSize);
			size_t pos = blockSize;
			for (size_t b = 0; b < blocks; ++b)
			{
				auto* out = raw.data() + b * blockSize;
				if (present(b))
				{
					if (pos + blockSize > _data.size())
					{
						_error = "EDM/EDT image payload is truncated";
						return false;
					}
					std::memcpy(out, _data.data() + pos, blockSize);
					pos += blockSize;
					continue;
				}
				// What a formatted, never written sector holds
				for (size_t i = 0; i < blockSize; ++i)
					out[i] = i & 1 ? 0xb6 : 0x6d;
			}
			_data = std::move(raw);
			_geometry = {80, 2, 10, 512, 0};
			return true;
		}

		// ---- HFE

		constexpr std::array<uint8_t, 8> g_hfeSignature = {'H', 'X', 'C', 'P', 'I', 'C', 'F', 'E'};
		constexpr std::array<uint8_t, 8> g_hfeV3Signature = {'H', 'X', 'C', 'H', 'F', 'E', 'V', '3'};

		bool isHfe(const Data& _data)
		{
			return _data.size() >= 512 && (std::equal(g_hfeSignature.begin(), g_hfeSignature.end(), _data.begin()) ||
				std::equal(g_hfeV3Signature.begin(), g_hfeV3Signature.end(), _data.begin()));
		}

		struct Sector
		{
			uint8_t cylinder = 0;
			uint8_t head = 0;
			uint8_t number = 0;
			Data data;
		};

		// The sectors on one side of a track, off its MFM bit cells (least significant bit first).
		std::vector<Sector> decodeMfm(const Data& _cells)
		{
			const auto bitCount = _cells.size() * 8;
			const auto bit = [&_cells](const size_t _pos)
			{
				return static_cast<uint8_t>((_cells[_pos >> 3] >> (_pos & 7)) & 1);
			};
			const auto byteAt = [&bit](const size_t _pos)
			{
				uint8_t value = 0;
				for (uint8_t i = 0; i < 8; ++i)
					value = static_cast<uint8_t>((value << 1) | bit(_pos + i * 2 + 1));
				return value;
			};

			std::vector<Sector> sectors;
			std::optional<std::array<uint8_t, 4>> id;
			constexpr uint64_t syncMask = (uint64_t(1) << 48) - 1;
			constexpr uint64_t sync = 0x448944894489ull;
			uint64_t shift = 0;
			for (size_t i = 0; i < bitCount; ++i)
			{
				shift = ((shift << 1) | bit(i)) & syncMask;
				if (i < 47 || shift != sync)
					continue;
				const auto pos = i + 1;
				if (pos + 16 > bitCount)
					break;

				const auto mark = byteAt(pos);
				const size_t payload = mark == 0xfe ? 4 : id ? size_t(128) << ((*id)[3] & 7) : 0;
				if ((mark != 0xfe && mark != 0xfb && mark != 0xf8) || !payload || pos + (payload + 3) * 16 > bitCount)
					continue;

				Data record(3 + 1 + payload + 2, 0xa1);
				for (size_t b = 3; b < record.size(); ++b)
					record[b] = byteAt(pos + (b - 3) * 16);
				const bool good = crc16(record.data(), record.size()) == 0;	// the CRC of data and CRC is zero
				if (mark == 0xfe)
				{
					id.reset();
					if (good)
						id = {record[4], record[5], record[6], record[7]};
					continue;
				}
				if (good)
					sectors.push_back({(*id)[0], (*id)[1], (*id)[2], Data(record.begin() + 4, record.end() - 2)});
				id.reset();
			}
			return sectors;
		}

		bool decodeHfe(Data& _data, FloppyGeometry& _geometry, std::string& _error)
		{
			if (_data[3] != 'P' || _data[8] != 0)
			{
				_error = "HFE v2/v3 opcode streams are not supported yet";
				return false;
			}
			const uint16_t tracks = _data[9];
			const auto heads = _data[10];
			const auto trackList = static_cast<size_t>(le16(&_data[0x12])) * 512;
			if (!tracks || !heads || heads > 2 || _data[11] != 0 || trackList + tracks * size_t(4) > _data.size())
			{
				_error = "Unsupported or invalid HFE geometry/encoding";
				return false;
			}
			for (uint8_t head = 0; head < heads; ++head)
			{
				if (!_data[0x16 + head * 2] && _data[0x17 + head * 2])
				{
					_error = "HFE track 0 uses a non-MFM alternate encoding";
					return false;
				}
			}

			Data raw;
			FloppyGeometry geometry;
			for (uint16_t track = 0; track < tracks; ++track)
			{
				const auto* entry = _data.data() + trackList + track * size_t(4);
				const auto offset = static_cast<size_t>(le16(entry)) * 512;
				const size_t length = le16(entry + 2);
				const auto stored = (length + 511) & ~size_t(511);
				if (!length || (length & 1) || offset + stored > _data.size())
				{
					_error = "HFE track table points outside the image";
					return false;
				}

				for (uint8_t head = 0; head < heads; ++head)
				{
					// The two sides alternate every 256 bytes
					Data cells;
					cells.reserve(stored / 2);
					for (size_t block = 0; block < stored; block += 512)
					{
						const auto begin = _data.begin() + static_cast<std::ptrdiff_t>(offset + block + head * size_t(256));
						cells.insert(cells.end(), begin, begin + 256);
					}
					cells.resize(length / 2);

					auto sectors = decodeMfm(cells);
					std::sort(sectors.begin(), sectors.end(), [](const Sector& _a, const Sector& _b) { return _a.number < _b.number; });

					// Images often carry tracks past the last one the machine formatted
					if (sectors.empty() && geometry.isValid() && head == 0 && track >= 40)
					{
						geometry.tracks = track;
						break;
					}
					if (sectors.empty() || sectors.size() > 36)
					{
						_error = "HFE track does not contain supported MFM sectors";
						return false;
					}
					if (!geometry.sectors)
					{
						geometry = {tracks, heads, static_cast<uint8_t>(sectors.size()),
							static_cast<uint16_t>(sectors.front().data.size()), sectors.front().number};
					}
					if (sectors.size() != geometry.sectors)
					{
						_error = "HFE tracks have inconsistent sector counts";
						return false;
					}
					for (size_t i = 0; i < sectors.size(); ++i)
					{
						const auto& s = sectors[i];
						if (s.cylinder != track || s.head != head || s.number != geometry.firstSector + i ||
							s.data.size() != geometry.sectorSize)
						{
							_error = "HFE sector IDs do not match the track geometry";
							return false;
						}
						raw.insert(raw.end(), s.data.begin(), s.data.end());
					}
				}
				if (geometry.tracks == track)
					break;
			}
			_data = std::move(raw);
			_geometry = geometry;
			return true;
		}
	}

	bool decodeFloppy(Data& _data, FloppyGeometry& _geometry, std::string& _container, std::string& _error)
	{
		_geometry = {};
		_container = "raw";
		if (isEdm(_data))
		{
			_container = "EDM";
			return decodeEdm(_data, _geometry, _error);
		}
		if (isHfe(_data))
		{
			_container = "HFE";
			return decodeHfe(_data, _geometry, _error);
		}
		_geometry = guessGeometry(_data.size());
		return true;
	}

	FloppyGeometry guessGeometry(const size_t _size)
	{
		constexpr size_t perSector = 80 * 2 * 512;
		if (!_size || _size % perSector || _size / perSector > 36)
			return {};
		const auto sectors = static_cast<uint8_t>(_size / perSector);
		// 10 and 20 sectors are the Ensoniq formats
		return {80, 2, sectors, 512, static_cast<uint8_t>(sectors == 10 || sectors == 20 ? 0 : 1)};
	}
}
