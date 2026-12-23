#pragma once

#include "types.h"

#include <cstddef>
#include <string>

namespace samplerLib
{
	struct FloppyGeometry
	{
		uint16_t tracks = 0;
		uint8_t heads = 0;
		uint8_t sectors = 0;		// per track and side
		uint16_t sectorSize = 512;
		uint8_t firstSector = 1;	// the lowest sector ID: 1 on most disks, 0 on Ensoniq ones

		bool isValid() const { return tracks && heads && sectors; }
	};

	// Replaces a floppy image in a container by its raw sectors:
	//   HFE v1 (HxC, Gotek) with MFM tracks
	//   EDM, EDA, EDT (Giebler's Ensoniq images, which leave out the unused blocks), double density
	// A raw image only gets its geometry looked up by size. _container names what it was.
	// False if the container is damaged or of a kind that cannot be read.
	bool decodeFloppy(Data& _data, FloppyGeometry& _geometry, std::string& _container, std::string& _error);

	// The geometry of a raw image of a known size; not valid for any other size.
	FloppyGeometry guessGeometry(size_t _size);
}
