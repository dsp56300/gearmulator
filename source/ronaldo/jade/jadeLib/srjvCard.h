#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "synthLib/midiTypes.h"

namespace jadeLib
{
	class Rom;
}

namespace jadeLib::srjv
{
	struct CardInfo
	{
		std::string name;				// header 0x20 bank name, trimmed
		std::string date;				// header 0x30
		uint32_t multisampleCount = 0;
		uint32_t jv80PatchCount = 0;
		uint32_t jv80PatchTable = 0;
		uint32_t jd990PatchCount = 0;	// 0 if the board has no native JD-990 bank
		uint32_t jd990PatchTable = 0;
		uint32_t jv1080PatchCount = 0;	// category/name lookup only; Jade imports the JV-80 bank
		uint32_t jv1080PatchTable = 0;

		bool isValid() const { return jv80PatchCount != 0 || jd990PatchCount != 0; }

		// The browser opens the native bank first on dual-bank boards.
		bool     hasNativeBank() const { return jd990PatchCount != 0; }
		uint32_t patchCount()    const { return hasNativeBank() ? jd990PatchCount : jv80PatchCount; }

		// The JV-80 bank on a dual-bank board contains a separate set of patches.
		bool     hasSecondaryJv80Bank() const { return hasNativeBank() && jv80PatchCount != 0; }
		uint32_t secondaryPatchCount()  const { return hasSecondaryJv80Bank() ? jv80PatchCount : 0; }
	};

	// Parse the block headers of a logical board image.
	CardInfo getCardInfo(const std::vector<uint8_t>& _logical);

	// Wave group 1 uses the wave source of the physical card slot.
	enum class CardSlot : uint8_t
	{
		Expansion,	// SR-JV80 board slot -> wave source EXP
		PcmCard,	// PCM data card slot -> wave source CARD
	};

	// Decode a temporary-patch DT1 from the primary bank. Only JV-80 conversion requires firmware.
	synthLib::SysexBuffer decodePatch(const std::vector<uint8_t>& _logical, const CardInfo& _info, uint32_t _index,
		const Rom& _firmware, CardSlot _slot = CardSlot::Expansion);

	// Decode the JV-80 bank. An invalid index or missing bank or firmware returns an empty dump.
	synthLib::SysexBuffer decodePatchJv80(const std::vector<uint8_t>& _logical, const CardInfo& _info, uint32_t _index,
		const Rom& _firmware, CardSlot _slot = CardSlot::Expansion);
}
