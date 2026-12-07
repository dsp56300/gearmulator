#include "romloader.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>

#include "baseLib/filesystem.h"
#include "baseLib/md5.h"

namespace jadeLib
{
	namespace
	{
		// Classify an expansion .bin by filename: an SR-JV80 board or a data
		// card for the PCM slot (SO-PCM1 and the SO-JD80 JD-800 sound library
		// share that slot). Returns false if the name matches neither.
		bool expansionKind(const std::string& _path, ExpansionRom::Kind& _out)
		{
			std::string n = baseLib::filesystem::getFilenameWithoutPath(_path);
			std::transform(n.begin(), n.end(), n.begin(), [](unsigned char _c) { return static_cast<char>(std::tolower(_c)); });
			const auto has = [&n](const char* _s) { return n.find(_s) != std::string::npos; };
			if(has("sr-jv") || has("srjv"))
			{
				_out = ExpansionRom::Kind::SrJv;
				return true;
			}
			if(has("pcm-card") || has("pcmcard") || has("pcm_card") || has("so-pcm") || has("sopcm") ||
			   has("so-jd80") || has("sojd80"))
			{
				_out = ExpansionRom::Kind::PcmCard;
				return true;
			}
			return false;
		}

		// An expansion file read one logical byte at a time, without loading the
		// image. The card may be a raw physical dump or already de-scrambled;
		// decided once from the header so reads see what the EP eventually will
		// (see WaveRom::needsUnscramble).
		class LogicalFile
		{
		public:
			explicit LogicalFile(const std::string& _path) : m_file(fopen(_path.c_str(), "rb"))
			{
				if(!m_file)
					return;

				fseek(m_file, 0, SEEK_END);
				m_size = static_cast<size_t>(ftell(m_file));

				uint8_t head[8] = {};
				fseek(m_file, 0, SEEK_SET);
				const size_t headLen = fread(head, 1, sizeof(head), m_file);
				m_scrambled = WaveRom::needsUnscramble(head, headLen);
			}

			~LogicalFile()
			{
				if(m_file)
					fclose(m_file);
			}

			LogicalFile(const LogicalFile&) = delete;
			LogicalFile& operator=(const LogicalFile&) = delete;

			bool isOpen() const { return m_file != nullptr; }
			size_t size() const { return m_size; }

			uint8_t operator()(const size_t _logical) const
			{
				const auto physical = m_scrambled ? WaveRom::physicalAddress(_logical) : _logical;
				if(physical >= m_size)
					return 0;
				fseek(m_file, static_cast<long>(physical), SEEK_SET);
				uint8_t raw = 0;
				if(fread(&raw, 1, 1, m_file) != 1)
					return 0;
				return m_scrambled ? WaveRom::unscrambleByte(raw) : raw;
			}

		private:
			FILE* m_file = nullptr;
			size_t m_size = 0;
			bool m_scrambled = false;
		};

		// The wave directory every wave ROM of this generation carries in its
		// first bank header (logical addresses): multisample count at 0x62
		// (BE16), table pointer at 0x84 (BE32, absolute), 60-byte entries that
		// open with a 12-char name. The firmware caches both per bank at boot,
		// bounds a tone's wave number by the count and indexes the table with
		// it, so entry n is wave n. The internal chips, PCM cards and SR-JV
		// boards all have it; empty if the header holds none.
		template<typename TRead>
		std::vector<std::string> readWaveDirectory(const TRead& _read, const size_t _size)
		{
			constexpr size_t entrySize = 60;
			constexpr size_t nameSize = 12;

			const uint32_t count = static_cast<uint32_t>(_read(0x62)) << 8 | _read(0x63);
			uint32_t table = 0;
			for(size_t i = 0; i < 4; ++i)
				table = table << 8 | _read(0x84 + i);

			if(!count || !table || table + static_cast<size_t>(count) * entrySize > _size)
				return {};

			std::vector<std::string> names;
			names.reserve(count);

			for(uint32_t w = 0; w < count; ++w)
			{
				std::string name;
				for(size_t i = 0; i < nameSize; ++i)
				{
					const auto c = static_cast<char>(_read(table + w * entrySize + i));
					name.push_back(c >= 0x20 && c < 0x7f ? c : ' ');
				}
				while(!name.empty() && name.back() == ' ')
					name.pop_back();
				names.push_back(std::move(name));
			}
			return names;
		}
	}

	Rom RomLoader::findROM()
	{
		auto roms = findROMs();
		if (roms.empty())
			return {};
		return roms.front();
	}

	std::vector<Rom> RomLoader::findROMs()
	{
		std::vector<Rom> roms;

		// Identify supported firmware by its normalized contents so the dump can have any .bin filename.
		const auto files = synthLib::RomLoader::findFiles(".bin", Rom::Size, Rom::Size);
		for (const auto& f : files)
		{
			Rom r(f);
			if (r.isValid())
				roms.push_back(std::move(r));
		}

		std::sort(roms.begin(), roms.end(), [](const Rom& _a, const Rom& _b)
		{
			return _a.getName() < _b.getName();
		});

		return roms;
	}

	namespace
	{
		// Scan the 2 MiB .bin files and slot the three internal PCM chips by hash.
		std::array<synthLib::RomFile, WaveRom::ChipCount> findWaveChips()
		{
			std::array<synthLib::RomFile, WaveRom::ChipCount> chips;
			size_t found = 0;

			const auto files = synthLib::RomLoader::findFiles(".bin", WaveRom::ChipSize, WaveRom::ChipSize);
			for (const auto& f : files)
			{
				std::vector<uint8_t> data;
				if (!baseLib::filesystem::readFile(data, f))
					continue;

				const int chip = WaveRom::chipIndex(data);
				if (chip < 0 || !chips[chip].data.empty())
					continue;

				chips[chip].name = baseLib::filesystem::getFilenameWithoutPath(f);
				chips[chip].data = std::move(data);

				if (++found == WaveRom::ChipCount)	// all three slotted, no need to hash the rest
					break;
			}
			return chips;
		}
	}

	WaveRom RomLoader::findWaveRom()
	{
		auto files = findWaveChips();

		std::array<std::vector<uint8_t>, WaveRom::ChipCount> chips;
		for (size_t i = 0; i < chips.size(); ++i)
			chips[i] = std::move(files[i].data);

		// WaveRom de-scrambles the three chips (or stays invalid if any is missing
		// or is not a known-good dump).
		return WaveRom(chips);
	}

	std::vector<synthLib::RomFile> RomLoader::getDeviceRoms(const std::vector<ExpansionFile>& _fitted)
	{
		std::vector<synthLib::RomFile> files;

		for (auto& chip : findWaveChips())
		{
			if (!chip.data.empty())
				files.push_back(std::move(chip));
		}

		for (const auto& e : _fitted)
		{
			synthLib::RomFile f;
			f.name = e.name;
			if (baseLib::filesystem::readFile(f.data, e.path))
				files.push_back(std::move(f));
		}
		return files;
	}

	void RomLoader::loadDeviceRoms(const std::vector<synthLib::RomFile>& _files, WaveRom& _waveRom, std::vector<ExpansionRom>& _expansions)
	{
		std::array<std::vector<uint8_t>, WaveRom::ChipCount> chips;

		for (const auto& f : _files)
		{
			ExpansionRom::Kind kind;

			if (const int chip = WaveRom::chipIndex(f.data); chip >= 0)
				chips[chip] = f.data;
			else if (expansionKind(f.name, kind))
			{
				ExpansionRom e(kind, f.data, f.name);
				if (e.isValid())
					_expansions.push_back(std::move(e));
			}
		}

		_waveRom = WaveRom(chips);
	}

	std::vector<ExpansionFile> RomLoader::findExpansionFiles()
	{
		std::vector<ExpansionFile> expansions;

		// Scan .bin files spanning one expansion bank up to a full SR-JV board.
		// Name-only: nothing is loaded here.
		const auto files = synthLib::RomLoader::findFiles(".bin", ExpansionRom::BankSize, ExpansionRom::SrJvMax);
		for(const auto& f : files)
		{
			ExpansionRom::Kind kind;
			if(!expansionKind(f, kind))	// filename doesn't match a known expansion
				continue;

			ExpansionFile e;
			e.kind = kind;
			e.path = f;
			e.name = baseLib::filesystem::getFilenameWithoutPath(f);

			// The same board dropped into several search paths shows up once.
			const auto exists = std::any_of(expansions.begin(), expansions.end(),
				[&e](const ExpansionFile& _other) { return _other.name == e.name; });
			if(!exists)
				expansions.push_back(std::move(e));
		}

		std::sort(expansions.begin(), expansions.end(), [](const ExpansionFile& _a, const ExpansionFile& _b)
		{
			return _a.name < _b.name;
		});

		return expansions;
	}

	ExpansionRom RomLoader::loadExpansion(const ExpansionFile& _file)
	{
		std::vector<uint8_t> raw;
		if(!baseLib::filesystem::readFile(raw, _file.path))
			return {};

		if(WaveRom::chipIndex(raw) >= 0)	// one of the internal wave chips, not an expansion
			return {};

		return ExpansionRom(_file.kind, raw, _file.name);
	}

	RomLoader::CardBanks RomLoader::probeCardBanks(const ExpansionFile& _file)
	{
		CardBanks banks;

		const LogicalFile readLogical(_file.path);
		if(!readLogical.isOpen())
			return banks;

		const auto size = readLogical.size();

		constexpr size_t blockSize = 0x100000;

		for(size_t block = 0; block * blockSize < size; ++block)
		{
			const size_t h = block * blockSize;
			const uint8_t model = readLogical(h + 0x53);

			// record stride per model; 0 = a model we cannot size (so cannot trust)
			uint32_t stride = 0;
			switch(model)
			{
			case 0x01: stride = 216; break;	// JD-800
			case 0x02: stride = 362; break;	// JV-80
			case 0x03: stride = 379; break;	// native JD-990
			default: continue;
			}

			const uint32_t numPatches = static_cast<uint32_t>(readLogical(h + 0x66)) << 8 | readLogical(h + 0x67);
			uint32_t patchTbl = 0;
			for(int i = 0; i < 4; ++i)
				patchTbl = patchTbl << 8 | readLogical(h + 0x8C + i);

			if(!numPatches || !patchTbl || patchTbl >= size)
				continue;
			if(patchTbl + static_cast<size_t>(numPatches) * stride > size)
				continue;

			switch(model)
			{
			case 0x01: if(!banks.jd800Patches) banks.jd800Patches = numPatches; break;
			case 0x02: if(!banks.jv80Patches)  banks.jv80Patches  = numPatches; break;
			case 0x03: if(!banks.jd990Patches) banks.jd990Patches = numPatches; break;
			default: break;
			}
		}

		return banks;
	}

	std::vector<std::string> RomLoader::readWaveNames(const WaveRom& _rom)
	{
		if(!_rom.isValid())
			return {};
		const auto& data = _rom.getData();
		return readWaveDirectory([&data](const size_t _a) { return data[_a]; }, data.size());
	}

	std::vector<std::string> RomLoader::readWaveNames(const ExpansionFile& _file)
	{
		const LogicalFile readLogical(_file.path);
		if(!readLogical.isOpen())
			return {};
		return readWaveDirectory(readLogical, readLogical.size());
	}

	bool RomLoader::srjvHasDualBanks(const ExpansionFile& _file)
	{
		if(_file.kind != ExpansionRom::Kind::SrJv)
			return false;
		const auto banks = probeCardBanks(_file);
		return banks.jv80Patches && banks.jd990Patches;
	}
}
