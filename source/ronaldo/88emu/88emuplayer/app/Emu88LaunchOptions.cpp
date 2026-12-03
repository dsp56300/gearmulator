#include "88emuplayer/app/Emu88LaunchOptions.h"
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string_view>
#include "88lib/hardwareDevice.h"
#include "88lib/rom/romloader.h"
#include "baseLib/filesystem.h"
#include "synthLib/romLoader.h"
#if JUCE_WINDOWS
#include <filesystem>
#include <system_error>
#else
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#if JUCE_WINDOWS
#include <windows.h>
#else
#include <unistd.h>
#if JUCE_MAC
#include <sys/stdio.h>
#endif
#endif

namespace emu88Player
{
    std::pair<int, int> parseOutputChannels(const std::string& value)
    {
        const auto comma = value.find(',');
        const auto parseIndex = [](const std::string_view text)
        {
            int index = 0;
            const auto result = std::from_chars(text.data(), text.data() + text.size(), index);
            if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || index < 1 || index > 1024)
                throw std::runtime_error("--output-channels requires two different channels between 1 and 1024.");
            return index - 1;
        };
        if (comma == std::string::npos)
            throw std::runtime_error("--output-channels requires two 1-based indices, e.g. 3,4.");
        const std::string_view text(value);
        const auto left = parseIndex(text.substr(0, comma));
        const auto right = parseIndex(text.substr(comma + 1));
        if (left == right)
            throw std::runtime_error("Choose two different output channels.");
        return {left, right};
    }

    std::string defaultDataFolder()
    {
        const auto* root = std::getenv("TUS_DATA_FOLDER");
        return baseLib::filesystem::validatePath(root && *root
                                                     ? root
                                                     : baseLib::filesystem::getSpecialFolderPath(
                                                           baseLib::filesystem::SpecialFolderType::UserDocuments)) +
            "The Usual Suspects/88emuPlayer/";
    }

    juce::File romSearchFolder(const LaunchOptions& options)
    {
        return launchFile(options.has("rom-dir") ? options.get("rom-dir") : defaultDataFolder());
    }

    void configureRomSearchPaths(const LaunchOptions& options)
    {
        // Only one folder, searched recursively: --rom-dir, else the player's own data folder.
        // Every file of a ROM's size is hashed on each launch, and searching all of "The Usual
        // Suspects" hashed every other product's ROMs too - seconds before the window appeared.
        synthLib::RomLoader::setSearchPath(romSearchFolder(options).getFullPathName().toStdString());
    }

    std::string romFolderAccessError(const LaunchOptions& options)
    {
        const auto folder = romSearchFolder(options).getFullPathName().toStdString();
        std::string reason;
#if JUCE_WINDOWS
        std::error_code error;
        const std::filesystem::directory_iterator entries(
            std::filesystem::path(juce::String::fromUTF8(folder.c_str()).toWideCharPointer()), error);
        if (!error || error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory)
            return {};
        reason = error.message();
#else
        if (auto* directory = ::opendir(folder.c_str()))
        {
            ::closedir(directory);
            return {};
        }
        // A folder that is not there holds no ROMs, which the requirements list already says.
        if (errno == ENOENT || errno == ENOTDIR)
            return {};
        reason = std::strerror(errno);
#endif
        const auto hint = privacySettingsHint({folder});
        return "Cannot read the ROM folder " + folder + ": " + reason + (hint.empty() ? "" : "\n\n" + hint);
    }

    bool blockedByPrivacySettings(const std::string& path)
    {
#if JUCE_MAC
        // An ordinary permission problem is EACCES.
        const auto handle = ::open(path.c_str(), O_RDONLY);
        if (handle >= 0)
        {
            ::close(handle);
            return false;
        }
        return errno == EPERM;
#else
        (void)path;
        return false;
#endif
    }

    std::string privacySettingsHint(const std::vector<std::string>& paths)
    {
        if (std::none_of(paths.begin(), paths.end(), [](const std::string& path) { return blockedByPrivacySettings(path); }))
            return {};
        return "The macOS privacy settings do not let 88emuPlayer read there. Allow it in System Settings > "
               "Privacy & Security > Files and Folders, or add it to Full Disk Access, then restart 88emuPlayer.";
    }

    const char* deviceId(const emu88Lib::DeviceModel model)
    {
        static constexpr const char* ids[] = {"sc88",   "sc88vl", "sc88pro", "sc8850",  "sc55mk2", "sc55",
                                              "sc55st", "cm300",  "scb55",   "rlp3237", "sc155",   "sc155mk2",
                                              "xpgs",   "sc8820", "cm32p",   "vegspro", "scc1a",   "cm64",
                                              "cm32l",  "nu10b",  "miig5",   "mt32old", "mt32new", "cm32ln",
                                              "mv30",   "sk88pro", "sc880",  "proe",    "nu20b"};
        static_assert(std::size(ids) == emu88Lib::g_deviceMenuOrder.size(), "one ID per device model, in enum order");
        return ids[static_cast<size_t>(model)];
    }

    emu88Lib::DeviceModel parseDevice(const std::string& id)
    {
        for (const auto model : emu88Lib::g_deviceMenuOrder)
            if (id == deviceId(model))
                return model;
        throw std::runtime_error("Unknown device '" + id + "'; use --list-devices.");
    }

    jucePlayer::MidiPlayer::ResetMode parseReset(const std::string& name)
    {
        if (name == "off")
            return jucePlayer::MidiPlayer::ResetMode::Off;
        if (name == "gm")
            return jucePlayer::MidiPlayer::ResetMode::Gm;
        if (name == "gm2")
            return jucePlayer::MidiPlayer::ResetMode::Gm2;
        if (name == "gs")
            return jucePlayer::MidiPlayer::ResetMode::Gs;
        if (name == "mt32")
            return jucePlayer::MidiPlayer::ResetMode::Mt32;
        throw std::runtime_error("--reset must be off, gm, gm2, gs or mt32 (MT-32 tones on GS devices).");
    }

    juce::File launchFile(const std::string& path)
    {
        return juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(path.c_str()));
    }

    bool publishFile(const juce::TemporaryFile& temporary, const juce::File& output, const bool overwrite)
    {
        if (overwrite)
            return temporary.overwriteTargetFileWithTemporary();
#if JUCE_WINDOWS
        return MoveFileExW(temporary.getFile().getFullPathName().toWideCharPointer(),
                           output.getFullPathName().toWideCharPointer(), MOVEFILE_WRITE_THROUGH) != 0;
#else
        const auto source = temporary.getFile().getFullPathName();
        const auto destination = output.getFullPathName();
#if JUCE_MAC
        if (::renamex_np(source.toRawUTF8(), destination.toRawUTF8(), RENAME_EXCL) == 0)
            return true;
        if (errno != ENOTSUP && errno != EINVAL)
            return false;
#endif
        // Linking within the destination directory atomically refuses an existing name.
        return ::link(source.toRawUTF8(), destination.toRawUTF8()) == 0;
#endif
    }

    std::vector<uint8_t> loadPcmCard(const LaunchOptions& options)
    {
        if (!options.has("pcm-card"))
            return {};
        return loadPcmCard(launchFile(options.get("pcm-card")));
    }

    std::vector<uint8_t> loadPcmCard(const juce::File& file)
    {
        juce::MemoryBlock data;
        if (!file.existsAsFile() || !file.loadFileAsData(data))
            throw std::runtime_error("PCM card not found: " + file.getFullPathName().toStdString());
        const auto* bytes = static_cast<const uint8_t*>(data.getData());
        std::vector<uint8_t> card(bytes, bytes + data.getSize());
        if (!emu88Lib::HardwareDevice::isPcmCardImage(card))
            throw std::runtime_error("Not a PCM card image (up to 512 KiB, with a tone list): " +
                                     file.getFullPathName().toStdString());
        return card;
    }

    std::vector<uint8_t> loadStyleCard(const juce::File& file)
    {
        juce::MemoryBlock data;
        if (!file.existsAsFile() || !file.loadFileAsData(data))
            throw std::runtime_error("Style card not found: " + file.getFullPathName().toStdString());
        const auto* bytes = static_cast<const uint8_t*>(data.getData());
        std::vector<uint8_t> card(bytes, bytes + data.getSize());
        if (emu88Lib::HardwareDevice::styleCardCount(card) == 0)
            throw std::runtime_error("Not a PRO-E or E-20 style card image (32 or 64 KiB, or 32 KiB cards back to "
                                     "back, each starting with \"Roland PROE\" or \"Roland E-20\"): " +
                                     file.getFullPathName().toStdString());
        return card;
    }

    std::string LaunchOptions::get(const std::string& key, const std::string& fallback) const
    {
        const auto found = values.find(key);
        return found == values.end() ? fallback : found->second;
    }

    double LaunchOptions::number(const std::string& key, const double fallback) const
    {
        return has(key) ? std::stod(get(key)) : fallback;
    }

    bool LaunchOptions::sessionOverrides() const
    {
        for (const auto& [key, value] : values)
            if (key != "config" && key != "save-settings")
                return true;
        return !files.empty() || !midiInputs.empty();
    }

    LaunchOptions LaunchOptions::parse(const juce::StringArray& args, const bool cli)
    {
        const std::set<std::string> common{"rom-dir",       "config",      "device",  "reset",
                                           "song-gap-ms",   "sample-rate", "gain",    "limiter",
                                           "factory-reset", "fast-boot",   "pcm-card"};
        const std::set<std::string> render{"output",      "bits",  "boot-ms",    "tail-ms", "max-seconds",
                                           "video",       "fps",   "video-scale", "video-size", "ffmpeg"};
        const std::set<std::string> gui{"audio-backend",     "audio-device", "buffer-size",
                                        "midi-in",           "midi-in-a",    "midi-in-b",
                                        "midi-in-c",         "midi-in-d",    "midi-out",
                                        "virtual-ports",     "virtual-port-name", "playlist",
                                        "output-channels"};
        const std::set<std::string> flags = cli
            ? std::set<std::string>{"help", "list-devices", "overwrite", "quiet"}
            : std::set<std::string>{"help", "list-devices", "list-endpoints", "play", "save-settings"};
        LaunchOptions result;
        bool positional = false;
        for (int i = 0; i < args.size(); ++i)
        {
            const auto arg = args[i].toStdString();
            if (!positional && arg == "--")
            {
                positional = true;
                continue;
            }
            if (positional || arg.empty() || arg[0] != '-')
            {
                result.files.push_back(arg);
                continue;
            }
            if (arg.rfind("--", 0) != 0)
                throw std::runtime_error("Unknown option '" + arg + "'; use --help.");
            const auto equals = arg.find('=');
            const auto key = arg.substr(2, equals == std::string::npos ? equals : equals - 2);
            std::string value;
            if (flags.count(key))
            {
                if (equals != std::string::npos)
                    throw std::runtime_error("--" + key + " takes no value.");
                value = "true";
            }
            else
            {
                if (!common.count(key) && !(cli ? render : gui).count(key))
                    throw std::runtime_error("Unknown option '--" + key + "'; use --help.");
                if (equals != std::string::npos)
                    value = arg.substr(equals + 1);
                else if (i + 1 < args.size() && !args[i + 1].startsWith("--"))
                    value = args[++i].toStdString();
                if (value.empty())
                    throw std::runtime_error("--" + key + " requires a value.");
            }
            if (key == "playlist")
            {
                result.files.push_back(value);
                continue;
            }
            if (key == "midi-in" || (key.size() == 9 && key.starts_with("midi-in-") &&
                                      key.back() >= 'a' && key.back() <= 'd'))
            {
                const auto group = key == "midi-in" ? 0 : static_cast<unsigned>(key.back() - 'a');
                result.midiInputs.push_back({value, static_cast<uint8_t>(1u << group)});
                continue;
            }
            if (!result.values.emplace(key, value).second)
                throw std::runtime_error("Duplicate option --" + key);
        }
        if (result.has("device"))
            (void)parseDevice(result.get("device"));
        if (result.has("output-channels"))
            (void)parseOutputChannels(result.get("output-channels"));
        if (result.has("reset"))
            (void)parseReset(result.get("reset"));
        for (const auto& [key, range] :
             std::map<std::string, std::pair<double, double>>{{"sample-rate", {8000, 192000}},
                                                              {"buffer-size", {16, 32768}},
                                                              {"gain", {0, 4}},
                                                              {"song-gap-ms", {0, 60000}},
                                                              {"boot-ms", {0, 60000}},
                                                              {"tail-ms", {0, 600000}},
                                                              {"max-seconds", {0.001, 86400}},
                                                              {"fps", {1, 120}},
                                                              {"video-scale", {25, 400}},
                                                              {"bits", {16, 32}}})
        {
            if (!result.has(key))
                continue;
            const auto value = result.get(key);
            size_t end = 0;
            double n = 0;
            try
            {
                n = std::stod(value, &end);
            }
            catch (...)
            {
                end = 0;
            }
            if (end != value.size() || !std::isfinite(n) || n < range.first || n > range.second ||
                (key != "gain" && key != "max-seconds" && key != "fps" && std::floor(n) != n))
                throw std::runtime_error("Invalid value for --" + key + ": " + value);
        }
        if (result.has("bits") && result.get("bits") != "16" && result.get("bits") != "24" &&
            result.get("bits") != "32")
            throw std::runtime_error("--bits must be 16, 24 or 32 (16/24-bit integer PCM or 32-bit float).");
        if (result.midiInputs.size() > 1 &&
            std::any_of(result.midiInputs.begin(), result.midiInputs.end(),
                        [](const MidiInputOption& input) { return input.value == "none"; }))
            throw std::runtime_error("--midi-in none cannot be combined with MIDI inputs.");
        for (const auto* key : {"virtual-ports", "limiter", "factory-reset", "fast-boot"})
            if (result.has(key) && result.get(key) != "on" && result.get(key) != "off")
                throw std::runtime_error(std::string("--") + key + " must be on or off.");
        if (cli && !result.has("help") && !result.has("list-devices") &&
            (result.files.size() != 1 || !(result.has("output") || result.has("video"))))
            throw std::runtime_error("Supply one MIDI/RCP input and --output WAV or --video MP4; use --help.");
        // The video options only mean something for a video, and --bits picks the format of a WAV
        // that a video render only writes when one was asked for.
        if (!result.has("video"))
            for (const auto* key : {"fps", "video-scale", "video-size", "ffmpeg"})
                if (result.has(key))
                    throw std::runtime_error(std::string("--") + key + " needs --video.");
        return result;
    }

    std::string LaunchOptions::help(const bool cli)
    {
        return std::string(cli ? "88EmuCli [options] INPUT --output OUTPUT.wav [--video OUTPUT.mp4]\n"
                               : "88emuPlayer [options] [MIDI/RCP files...]\n") +
            "  --help                 Show this help\n"
            "  --list-devices         List stable device IDs and ROM availability\n"
            "  --rom-dir PATH         Use only this ROM folder (recursive)\n"
            "  --config PATH          Read this settings file\n"
            "  --device ID            Initial emulated device (default sc88pro)\n"
            "  --reset MODE           Before each song: off, gm, gm2, gs or mt32 (MT-32 tones on GS);\n"
            "                         on the MT-32 and CM boards every mode but off sends their own reset\n"
            "  --song-gap-ms N        Automatic song gap, 0..60000 milliseconds (default 1000)\n"
            "  --sample-rate HZ       Output sample rate, 8000..192000\n"
            "  --limiter on|off       Output peak limiter (default off)\n"
            "  --factory-reset on|off Factory reset when the device loads (default on)\n"
            "  --fast-boot on|off     Boot 10 s longer to start past the intro (default off)\n"
            "  --pcm-card PATH        CM-32P/CM-64/MV-30: PCM card image in the card slot (SN-U110 series)\n"
            "  --gain N               Linear output gain (CLI 0..4, GUI 0..2)\n" +
            (cli ? "  --output PATH          Stereo WAV output; existing files are protected\n"
                   "  --video PATH           Also render the player UI to this video file (needs ffmpeg)\n"
                   "  --fps N                Video frame rate, 1..120 (default 30)\n"
                   "  --video-scale PERCENT  UI size, 25..400 percent of 1040x318 (default 200)\n"
                   "  --video-size WxH       Scale and pad the video to exactly this size\n"
                   "  --ffmpeg PATH          The ffmpeg executable (default: ffmpeg on PATH)\n"
                   "  --bits 16|24|32        16/24-bit PCM or 32-bit float (default 24)\n"
                   "  --boot-ms N            Discard boot audio before playback (default 5000)\n"
                   "  --tail-ms N            Release tail after final MIDI event (default 4000)\n"
                   "  --max-seconds N        Truncate output to this duration\n"
                   "  --overwrite            Replace an existing output after successful rendering\n"
                   "  --quiet                Suppress progress\n"
                   "Exit codes: 0 success, 2 arguments, 3 input/ROM/config, 4 output/render failure.\n"
                 : "  --playlist PATH        Add a file, repeatable; positional files work too\n"
                   "  --play                 Start the preloaded playlist\n"
                   "  --audio-backend NAME   Exact backend name from --list-endpoints\n"
                   "  --audio-device NAME    Exact output name, 'none', or 'system'\n"
                   "  --buffer-size N        Audio callback frames\n"
                   "  --output-channels L,R  Two distinct 1-based hardware output channels\n"
                   "  --midi-in ID_OR_NAME   Repeatable input for group A; 'none' disables saved inputs\n"
                   "  --midi-in-a/b/c/d ID   Repeatable input for the named part group\n"
                   "  --midi-out ID_OR_NAME  Output endpoint, or 'none'\n"
                   "  --virtual-ports on|off Enable or disable virtual MIDI ports\n"
                   "  --virtual-port-name N Prefix for virtual MIDI IN/OUT A-D names\n"
                   "  --list-endpoints      List audio backends/devices and MIDI IDs\n"
                   "  --save-settings       Allow this launch's overrides to persist\n"
                   "Overrides are session-local by default. Preloading does not start playback.\n") +
            "Use -- before filenames beginning with '-'. Quote paths containing spaces.\n";
    }

    void listDevices(const LaunchOptions& options)
    {
        if (const auto error = romFolderAccessError(options); !error.empty())
            std::cerr << error << '\n';
        for (const auto model : emu88Lib::g_deviceMenuOrder)
            std::cout << deviceId(model) << "\t" << emu88Lib::getDeviceProfile(model).displayName << "\t"
                      << (emu88Lib::RomLoader::isDeviceAvailable(model) ? "available" : "missing ROMs") << '\n';
    }
} // namespace emu88Player
