#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "baseLib/md5.h"

namespace jadeLib
{
	// The JD-990 v1.05 program ROM, normalized to CPU byte order from either dump orientation.
	class Rom
	{
	public:
		static constexpr size_t Size = 0x80000;	// 512 KiB

		// Hash of the image in CPU byte order.
		static constexpr baseLib::MD5 SupportedOsHash{"be3afccc67e5de6e44b81675819569d9"};
		static constexpr char         SupportedOsName[] = "1.05";	// for user-facing messages

		Rom() = default;
		explicit Rom(const std::string& _filename);
		Rom(std::vector<uint8_t> _data, std::string _name);

		// Firmware in CPU byte order (byte-swap already applied if needed).
		const std::vector<uint8_t>& getData() const { return m_data; }
		const std::string&          getName() const { return m_name; }

		// A usable firmware: right size AND the supported OS version.
		bool isValid() const { return hasValidSize() && isSupportedOsVersion(); }

		// The two halves of isValid(), so a caller can tell "no 512 KiB image at
		// all" apart from "an image, but the wrong OS version".
		bool hasValidSize() const { return m_data.size() == Size; }
		bool isSupportedOsVersion() const { return m_hash == SupportedOsHash; }

	private:
		// Detect + apply the mask-ROM byte-swap so m_data ends up in CPU order,
		// then hash the result.
		void normalize();
		static bool needsByteswap(const std::vector<uint8_t>& _data);

		std::string          m_name;
		std::vector<uint8_t> m_data;
		baseLib::MD5         m_hash;
	};

	// Wave/sound ROM: the three internal 2 MiB PCM chips that hold
	// the sample data the EP tone generator plays. The emulator can't make
	// sound without them.
	//
	// Each chip must be a known-good dump: a truncated or corrupt one is
	// rejected up front instead of being de-scrambled into garbage PCM.
	class WaveRom
	{
	public:
		static constexpr size_t ChipSize  = 0x200000;				// 2 MiB per chip
		static constexpr size_t ChipCount = 3;						// wa/wb/wc (D10/D11/D12)
		static constexpr size_t Size      = ChipSize * ChipCount;	// 6 MiB logical

		// MD5 of each raw (still scrambled, physical pin order) chip dump.
		static constexpr baseLib::MD5 ChipHashes[ChipCount] =
		{
			baseLib::MD5("f11ddecc8638b7c384170b79c58c035b"),	// chip 0 - wa
			baseLib::MD5("15f7111543fa9e5686a1e5cbd329d63e"),	// chip 1 - wb
			baseLib::MD5("68aba5ad943a52b00dcb1d3491a3bc0b")	// chip 2 - wc
		};

		// Identify which internal wave chip a dump is, by content hash rather than
		// by filename: a renamed or oddly-labelled dump still lands in the right
		// slot. Returns 0/1/2, or -1 if it isn't one of ours.
		static int chipIndex(const std::vector<uint8_t>& _data);

		WaveRom() = default;
		// _chips[c] = the raw physical-pin-order dump of chip c (2 MiB each).
		// Stays invalid unless all three are known-good dumps of that very chip.
		explicit WaveRom(const std::array<std::vector<uint8_t>, ChipCount>& _chips);

		// De-scrambled 6 MiB logical PCM, ready for the EP.
		const std::vector<uint8_t>& getData() const { return m_data; }

		bool isValid() const { return m_data.size() == Size; }

		// Roland JV/JD de-scramble of one 1-MiB-block-aligned region (physical chip
		// pin order -> EP logical byte order). Shared with ExpansionRom — the same
		// permutation applies to the internal chips, a PCM card, and an SR-JV board.
		static void unscramble(const uint8_t* _raw, size_t _rawLen, uint8_t* _dst, size_t _dstCap);

		// The same permutation for single bytes, for seek-based header probing
		// without loading a whole image: physical file offset of a logical
		// address, and the data-bit de-scramble of the byte found there.
		static size_t physicalAddress(size_t _logical);
		static uint8_t unscrambleByte(uint8_t _raw);

		// Autodetect whether a dump is still in physical pin order (needs
		// de-scrambling) or has already been de-scrambled into logical/EP order.
		// A genuine physical Roland dump begins with the manufacturer string
		// "Roland" burned at offset 0 ("Roland JV80 O.S." / "RolandJD-800"); an
		// already-de-scrambled image starts with binary (its ASCII header only
		// appears at logical 0x20). Same idea as the ROM byte-swap autodetect —
		// only de-scramble the ones that actually need it.
		static bool needsUnscramble(const uint8_t* _raw, size_t _len);

	private:
		std::vector<uint8_t> m_data;
	};

	// A removable Roland wave expansion mapped into the EP's PCM address space
	// above the three internal chips (banks 0-5): an SR-JV80-series expansion
	// board (chip-selects CS4-7, EP bank 8, up to 8 MiB) or an SO-PCM / PCM data
	// card (CS3, EP bank 6, up to 2 MiB). Dumps are raw physical-pin-order chip
	// images, de-scrambled the same way as the internal chips at load. Once a
	// valid expansion is present the board reports it on the firmware's presence
	// port so its waveforms are exposed (see Jade).
	class ExpansionRom
	{
	public:
		enum class Kind { PcmCard, SrJv };

		static constexpr size_t   BankSize    = 0x100000;		// 1 MiB per EP bank
		static constexpr uint32_t PcmCardBank = 6;				// CS3
		static constexpr uint32_t SrJvBank    = 8;				// CS4-7
		static constexpr size_t   PcmCardMax  = 2 * BankSize;	// 2 MiB
		static constexpr size_t   SrJvMax     = 8 * BankSize;	// 8 MiB

		ExpansionRom() = default;
		ExpansionRom(Kind _kind, const std::vector<uint8_t>& _raw, std::string _name);

		Kind                        kind()    const { return m_kind; }
		uint32_t                    bank()    const { return m_kind == Kind::PcmCard ? PcmCardBank : SrJvBank; }
		const std::vector<uint8_t>& getData() const { return m_data; }	// de-scrambled logical bytes
		const std::string&          getName() const { return m_name; }
		bool                        isValid() const { return !m_data.empty(); }

	private:
		Kind                 m_kind = Kind::SrJv;
		std::string          m_name;
		std::vector<uint8_t> m_data;
	};
}
