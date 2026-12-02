#include "jdImport.h"

#include "jadeSysex.h"

// Vendored JDTools converter (BSD 3-clause, (C) 2022-2024 Johannes Schultz).
#include "JD-800.hpp"
#include "JD-990.hpp"
#include "JD-08.hpp"
#include "JDTools.hpp"
#include "SVZ.hpp"

#include "synthLib/midiToSysex.h"

#include <cstring>
#include <iostream>
#include <sstream>
#include <streambuf>
#include <string>

namespace jadeLib::jdImport
{
	namespace
	{
		static_assert(sizeof(Patch800) == 384, "unexpected JDTools Patch800 layout");
		static_assert(sizeof(Patch990) == sysex::PatchSize, "Patch990 must match the JD-990 patch payload size");

		// The JDTools converters print "LOSSY CONVERSION!" style notices to
		// std::cout / std::cerr. Mute them for the duration of an import so a
		// bank load doesn't flood the host's console (restored by RAII).
		class QuietStreams
		{
		public:
			QuietStreams()
				: m_out(std::cout.rdbuf(&m_null))
				, m_err(std::cerr.rdbuf(&m_null))
				, m_log(std::clog.rdbuf(&m_null))
			{
			}
			~QuietStreams()
			{
				std::cout.rdbuf(m_out);
				std::cerr.rdbuf(m_err);
				std::clog.rdbuf(m_log);
			}
			QuietStreams(const QuietStreams&) = delete;
			QuietStreams& operator=(const QuietStreams&) = delete;
		private:
			struct NullBuf : std::streambuf { int overflow(int _c) override { return _c; } } m_null;
			std::streambuf* m_out;
			std::streambuf* m_err;
			std::streambuf* m_log;
		};

		// Emit one decoded JD-990 patch as a temporary-area DT1 dump, split on the
		// firmware's sub-block bases (common 0x76 + four 0x5C tones) — the same
		// shape the ROM decoder produces, so the patch manager treats imported and
		// factory patches identically.
		synthLib::SysexBuffer emitPatch990(const Patch990& _p990)
		{
			const auto* raw = reinterpret_cast<const uint8_t*>(&_p990);
			const uint32_t base = sysex::makeAddress(sysex::AreaTempPatch, 0, 0, 0);
			static const uint32_t offs[5] = {0x00, 0x76, 0xD2, 0x12E, 0x18A};
			static const uint32_t lens[5] = {0x76, 0x5C, 0x5C, 0x5C, 0x5C};

			synthLib::SysexBuffer dump;
			for (int i = 0; i < 5; ++i)
			{
				const auto dt1 = sysex::buildDT1(base + offs[i], raw + offs[i], lens[i]);
				dump.insert(dump.end(), dt1.begin(), dt1.end());
			}
			return dump;
		}

		// Run one of the JDTools stream readers over an in-memory file.
		std::vector<PatchVST> readContainer(const synthLib::SysexBuffer& _data, std::vector<PatchVST> (*_reader)(std::istream&))
		{
			std::string s(reinterpret_cast<const char*>(_data.data()), _data.size());
			std::istringstream stream(std::move(s), std::ios::in | std::ios::binary);
			return _reader(stream);
		}

		// VST / SVZ / SVD / SDZ patches → JD-990 dumps (VST → JD-800 → JD-990).
		std::vector<synthLib::SysexBuffer> fromVST(const std::vector<PatchVST>& _vst)
		{
			std::vector<synthLib::SysexBuffer> out;
			out.reserve(_vst.size());
			for (const auto& pVST : _vst)
			{
				Patch800 p800;
				ConvertPatchVSTTo800(pVST, p800);
				Patch990 p990;
				ConvertPatch800To990(p800, p990);
				out.push_back(emitPatch990(p990));
			}
			return out;
		}

		// JD-800 SysEx (model 3DH) → JD-990 dumps. Rebuilds the JD-800 address
		// space from the DT1 messages, capturing every temporary-patch export (as
		// each one completes) plus every present internal-bank slot.
		std::vector<synthLib::SysexBuffer> fromJD800(const std::vector<synthLib::SysexBuffer>& _messages)
		{
			constexpr uint8_t  Undefined = 0xFE;			// "slot not written" sentinel (JDTools convention)
			constexpr uint32_t BaseTemp  = 0x00u << 14;		// temporary patch
			constexpr uint32_t BaseInt   = 0x05u << 14;		// internal patch bank
			constexpr uint32_t Stride    = 0x03u << 7;		// 384 bytes / patch

			std::vector<uint8_t> mem(0x20000, Undefined);
			std::vector<synthLib::SysexBuffer> out;

			const auto convertAt = [&](uint32_t _addr)
			{
				Patch800 p800;
				std::memcpy(&p800, mem.data() + _addr, sizeof(Patch800));
				Patch990 p990;
				ConvertPatch800To990(p800, p990);
				out.push_back(emitPatch990(p990));
			};

			for (const auto& msg : _messages)
			{
				// F0 41 <dev> 3D 12 a0 a1 a2 data... checksum F7
				if (msg.size() < 10 || msg.front() != 0xF0 || msg.back() != 0xF7)
					continue;
				if (msg[1] != 0x41 || msg[3] != 0x3D || msg[4] != 0x12)
					continue;
				const uint32_t addr = (static_cast<uint32_t>(msg[5] & 0x7F) << 14) |
				                      (static_cast<uint32_t>(msg[6] & 0x7F) << 7) | (msg[7] & 0x7F);
				const size_t len = msg.size() - 10;	// minus 8-byte header and checksum+F7
				if (static_cast<size_t>(addr) + len > mem.size())
					continue;
				std::memcpy(mem.data() + addr, msg.data() + 8, len);

				// A temporary patch is sent as three 128-byte blocks (offsets 0/128/
				// 256); the final one completes it (matches JDTools). This captures
				// each temp patch in a stream of several.
				if (addr == BaseTemp + 256)
					convertAt(BaseTemp);
			}

			// Internal patch bank: convert every written slot.
			for (uint32_t p = 0; p < 64; ++p)
			{
				const uint32_t addr = BaseInt + p * Stride;
				if (mem[addr] != Undefined)
					convertAt(addr);
			}
			return out;
		}

		// Model byte of the first Roland (41H) SysEx in the stream: 57H JD-990,
		// 3DH JD-800, 0 if none.
		uint8_t detectModel(const std::vector<synthLib::SysexBuffer>& _messages)
		{
			for (const auto& msg : _messages)
			{
				if (msg.size() >= 5 && msg.front() == 0xF0 && msg[1] == 0x41)
					return msg[3];
			}
			return 0;
		}
	}

	std::vector<synthLib::SysexBuffer> importPatches(const synthLib::SysexBuffer& _fileData)
	{
		if (_fileData.size() < 4)
			return {};

		const QuietStreams quiet;	// silence the vendored converter's stdout/stderr chatter

		// 1. Binary container formats, detected by magic (see JDTools InputFile).
		const uint8_t* m = _fileData.data();
		std::vector<PatchVST> vst;
		if (std::memcmp(m, "SVZa", 4) == 0)
			vst = readContainer(_fileData, ReadSVZ);		// JD-800 VST BIN + ZC1 hardware SVZ
		else if (std::memcmp(m, "VEXP", 4) == 0)
			vst = readContainer(_fileData, ReadSDZ);		// Roland Cloud expansion
		else if (m[2] == 'S' && m[3] == 'V')
			vst = readContainer(_fileData, ReadSVD);		// JD-08 backup

		if (!vst.empty())
			return fromVST(vst);

		// 2. SysEx / Standard MIDI File — JD-990 (native) or JD-800.
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::extractSysexFromData(messages, _fileData);
		if (messages.empty())
			return {};

		const uint8_t model = detectModel(messages);
		if (model == sysex::Model)		// 57H — JD-990: patches + performances, already native
			return sysex::groupRecords(messages);
		if (model == 0x3D)				// JD-800
			return fromJD800(messages);
		return {};
	}
}
