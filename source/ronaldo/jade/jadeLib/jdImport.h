#pragma once

#include <cstdint>
#include <vector>

#include "synthLib/midiTypes.h"

// Multi-format patch importer for the Jade plugin.
//
// Converts any supported Roland JD-800-family patch file into a list of Jade
// patch / performance dumps (each a temporary-area DT1 SysEx stream ready for
// the patch manager and sendable to the emulated device). Built on the vendored
// JDTools converter (source/ronaldo/jade/jdtools, BSD 3-clause).
//
// Supported inputs, auto-detected by content (file extension is irrelevant):
//   * JD-990 SysEx / Standard MIDI File (model 57H) — patches + performances
//   * JD-800 SysEx / Standard MIDI File (model 3DH) — patches → JD-990
//   * JD-800 VST / Zenology "SVZa" plugin bank (BIN)
//   * ZC1 / hardware "SVZa" SVZ bank
//   * JD-08 backup "SVD5" SVD
//   * Roland Cloud "VEXP" SDZ expansion
namespace jadeLib::jdImport
{
	// _fileData is the raw file contents. Empty result if the data isn't a
	// recognized format (or contains no patches).
	std::vector<synthLib::SysexBuffer> importPatches(const synthLib::SysexBuffer& _fileData);
}
