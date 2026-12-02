#include "rom.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "baseLib/filesystem.h"
#include "common/romDescramble.h"

namespace jadeLib
{
	namespace
	{
		// Score how well a candidate image's low vectors look like the H8/500
		// exception table: each live big-endian entry is a 24-bit address into an
		// early page-0 handler (0x0000_0xxx); 0xffffffff = unused slot. A byte-
		// swapped image scores far lower.
		int vectorScore(const uint8_t* _b, const int _nVectors)
		{
			int score = 0;
			for(int v = 0; v < _nVectors; ++v)
			{
				const uint8_t* p = _b + v * 4;
				if(p[0] == 0xff && p[1] == 0xff && p[2] == 0xff && p[3] == 0xff)
					continue;
				if(p[0] == 0x00 && p[1] <= 0x07 && p[2] <= 0x0f)
					++score;
			}
			return score;
		}
	}

	bool Rom::needsByteswap(const std::vector<uint8_t>& _data)
	{
		static constexpr int kVectors = 60;	// stay within the exception table
		if(_data.size() < static_cast<size_t>(kVectors) * 4)
			return false;
		std::vector<uint8_t> swapped(kVectors * 4);
		for(int i = 0; i < kVectors * 4; i += 2)
		{
			swapped[i]     = _data[i + 1];
			swapped[i + 1] = _data[i];
		}
		return vectorScore(swapped.data(), kVectors) > vectorScore(_data.data(), kVectors);
	}

	void Rom::normalize()
	{
		if(needsByteswap(m_data))
			for(size_t i = 0; i + 1 < m_data.size(); i += 2)
				std::swap(m_data[i], m_data[i + 1]);

		// Hashed in CPU order so the same firmware identifies identically no
		// matter which of the two dump orientations it arrived in.
		m_hash = baseLib::MD5(m_data);
	}

	Rom::Rom(const std::string& _filename)
	{
		std::vector<uint8_t> data;
		if(!baseLib::filesystem::readFile(data, _filename))
			return;

		if(data.size() != Size)
			return;

		m_data = std::move(data);
		m_name = baseLib::filesystem::getFilenameWithoutPath(_filename);
		normalize();
	}

	Rom::Rom(std::vector<uint8_t> _data, std::string _name)
		: m_name(std::move(_name)), m_data(std::move(_data))
	{
		if(m_data.size() != Size)
		{
			m_data.clear();
			return;
		}
		normalize();
	}

	// -------------------------------------------------------------------------
	// WaveRom
	// -------------------------------------------------------------------------
	// Roland JV/JD wave-ROM de-scramble (physical chip pin order -> EP logical
	// byte order), matching sr-jv-quick's unscrambleWaveJV: rLib::rom::Pcm8.
	// The 20-bit permutation is applied within each 1 MiB block (bits >= 20
	// pass through), so it works for any whole number of 1 MiB banks.
	size_t WaveRom::physicalAddress(const size_t _logical)
	{
		return rLib::rom::Pcm8::physicalAddress(_logical);
	}

	uint8_t WaveRom::unscrambleByte(const uint8_t _raw)
	{
		return rLib::rom::Pcm8::descrambleByte(_raw);
	}

	bool WaveRom::needsUnscramble(const uint8_t* _raw, const size_t _len)
	{
		static constexpr char magic[] = {'R', 'o', 'l', 'a', 'n', 'd'};
		if(_len < sizeof(magic))
			return false;
		return std::memcmp(_raw, magic, sizeof(magic)) == 0;
	}

	void WaveRom::unscramble(const uint8_t* _raw, const size_t _rawLen, uint8_t* _dst, const size_t _dstCap)
	{
		rLib::rom::Pcm8::descramble(_raw, _rawLen, _dst, _dstCap);
	}

	int WaveRom::chipIndex(const std::vector<uint8_t>& _data)
	{
		if(_data.size() != ChipSize)
			return -1;

		const baseLib::MD5 hash(_data);

		for(size_t i=0; i<ChipCount; ++i)
		{
			if(hash == ChipHashes[i])
				return static_cast<int>(i);
		}
		return -1;
	}

	WaveRom::WaveRom(const std::array<std::vector<uint8_t>, ChipCount>& _chips)
	{
		// All three internal chips are required, and each must be a known-good
		// dump of the chip it is slotted as — a wrong or damaged image would
		// de-scramble into garbage PCM rather than fail audibly.
		for(size_t chip = 0; chip < ChipCount; ++chip)
			if(chipIndex(_chips[chip]) != static_cast<int>(chip))
				return;

		m_data.resize(Size);
		for(size_t chip = 0; chip < ChipCount; ++chip)
			unscramble(_chips[chip].data(), ChipSize, m_data.data() + chip * ChipSize, ChipSize);
	}

	// -------------------------------------------------------------------------
	// ExpansionRom
	// -------------------------------------------------------------------------
	ExpansionRom::ExpansionRom(const Kind _kind, const std::vector<uint8_t>& _raw, std::string _name)
		: m_kind(_kind)
		, m_name(std::move(_name))
	{
		const size_t cap = _kind == Kind::PcmCard ? PcmCardMax : SrJvMax;

		// The de-scramble works on whole 1 MiB banks; cap to the region size and
		// round down to a bank boundary (ignore any trailing partial bank).
		size_t len = std::min(_raw.size(), cap);
		len -= len % BankSize;
		if(len == 0)
			return;

		m_data.resize(len);

		// A raw physical dump is de-scrambled into logical/EP order; a dump that
		// was already de-scrambled (no "Roland" header) is taken as-is, so a user
		// can drop in either form. See WaveRom::needsUnscramble.
		if(WaveRom::needsUnscramble(_raw.data(), _raw.size()))
			WaveRom::unscramble(_raw.data(), len, m_data.data(), len);
		else
			std::copy_n(_raw.data(), len, m_data.data());
	}
}
