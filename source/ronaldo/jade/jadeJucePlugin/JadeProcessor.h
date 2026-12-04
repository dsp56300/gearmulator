#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>

#include "baseLib/event.h"

#include "jadeLib/rom.h"
#include "jadeLib/romloader.h"
#include "jadeLib/srjvCard.h"

#include "jucePluginEditorLib/pluginProcessor.h"

#include "synthLib/midiTypes.h"

namespace jadeLib
{
	class Device;
}

namespace jadeJucePlugin
{
	class AudioPluginAudioProcessor : public jucePluginEditorLib::Processor
	{
	public:
		AudioPluginAudioProcessor();

		jucePluginEditorLib::PluginEditorState* createEditorState() override;
		synthLib::Device* newDevice(const synthLib::DeviceCreateParams& _params) override;
		void getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;

		pluginLib::Controller* createController() override;

		const jadeLib::Rom& getSelectedRom() const;

		// Removable expansions found next to the ROMs (name-sorted, files only —
		// nothing is loaded here). The patch browser also exposes every SR-JV
		// board and refits one when a patch of it is selected. The hardware has one slot
		// of each kind, so exactly one of each list can be fitted at a time;
		// kNoCard leaves the slot empty. Changing either reboots the device.
		// Which card is fitted is per-instance state, saved with the project.
		static constexpr uint32_t kNoCard = 0xffff;

		const std::vector<jadeLib::ExpansionFile>& getSrjvCards() const { return m_srjvCards; }
		uint32_t getSelectedSrjvCard() const { return m_selectedSrjvCard; }

		const std::vector<jadeLib::ExpansionFile>& getPcmCards() const { return m_pcmCards; }
		uint32_t getSelectedPcmCard() const { return m_selectedPcmCard; }
		bool selectPcmCard(uint32_t _index);

		// Fit a card by filename ("none" empties the slot). Portable across
		// machines where the index would not be — used to restore the DAW
		// state and to honour a patch's embedded card reference. A name this
		// machine does not have leaves the slot unchanged.
		bool selectSrjvCardByName(const std::string& _name);
		bool selectPcmCardByName(const std::string& _name);

		// Filename of the fitted card of each kind ("none" when the slot is
		// empty) — what the two *ByName selectors expect back.
		std::string getSelectedSrjvCardName() const;
		std::string getSelectedPcmCardName() const;

		// Fit board / card _index (kNoCard empties the slot). Reboots the device
		// when the selection changes; returns true if it did.
		bool selectSrjvCard(uint32_t _index);

		// Stack: _units whole units (1 to jadeLib::g_stackMaxUnits) run side by
		// side and share the notes, for that many times the voices and that
		// many times the CPU load, see jadeLib::Device. 1 is a single unit.
		// Per-instance state, saved with the project like the fitted cards;
		// changing it reboots the device. Jade FX plays no notes and stays at 1.
		uint32_t getStackUnits() const { return m_stackUnits; }
		bool selectStackUnits(uint32_t _units);

		// Decode all patches of board _index into temp-area DT1 dumps (native
		// JD-990 bank if the board has one, converted JV-80 otherwise). Loads
		// the image transiently; nothing stays in memory.
		// _jv80Bank selects the secondary JV-80 bank of a dual-bank board
		// (otherwise the primary bank: native JD-990 if present, else JV-80).
		bool loadSrjvCardPatches(uint32_t _index, bool _jv80Bank, std::vector<synthLib::SysexBuffer>& _results,
			std::vector<uint8_t>* _categories = nullptr) const;

		// Same, for a PCM-slot data card. SO-PCM1 (and one SO-JD80) carry a
		// JV-80 patch bank in the identical card format, so they decode through
		// exactly the same converter.
		bool loadPcmCardPatches(uint32_t _index, std::vector<synthLib::SysexBuffer>& _results) const;

		// Wave names of a tone's wave source (0 INT, 1 CARD, 2 EXP), index = wave
		// number, read from the internal wave ROM / the card fitted in that slot.
		// Empty when the slot is empty or the ROM holds no directory. Read once
		// per source and fitted card, from any thread.
		using WaveNames = std::shared_ptr<const std::vector<std::string>>;
		WaveNames getWaveNames(uint8_t _source) const;

		// Post-DAC analog output path emulation (LF shelf + reconstruction
		// response of the JD-990's PCM61P output stage). Opt-in: it colours the
		// sound, so a plain unit renders without it. A machine-wide preference
		// (config XML), deliberately NOT carried in the project.
		bool isAnalogEmulationEnabled() const { return m_analogEmulation; }
		void setAnalogEmulation(bool _enabled);

		// True briefly after a project restore. Browser/program-change patch
		// activations are dropped in this window: some hosts chase MIDI program
		// changes right after loading, and obeying one would replace the
		// just-restored temp record with a stored preset.
		bool isRestoreSettling() const;

	protected:
		// DAW-project state: the fitted card of each slot travels with the
		// project (by filename, so it is machine-independent), overriding the
		// machine-wide config default when the project is loaded.
		void saveChunkData(baseLib::BinaryStream& _s) override;
		void loadChunkData(baseLib::ChunkReader& _cr) override;

	private:
		std::vector<std::string> findNewFirmwareImages() override;

		// Once found, the firmware stays valid for readers on the patch loader and message threads.
		mutable std::mutex m_firmwareMutex;
		jadeLib::Rom m_firmware;

		bool loadCardPatches(const std::vector<jadeLib::ExpansionFile>& _cards, uint32_t _index,
			bool _jv80Bank, jadeLib::srjv::CardSlot _slot, std::vector<synthLib::SysexBuffer>& _results,
			std::vector<uint8_t>* _categories = nullptr) const;

		// A project restore refits the cards on the host's thread, the menus
		// and the patch browser on the message thread: the selections are read
		// from both, and a refit (or the live analog switch, which talks to the
		// device) waits for the one in progress.
		std::mutex m_deviceMutex;

		std::vector<jadeLib::ExpansionFile> m_srjvCards;
		std::atomic<uint32_t> m_selectedSrjvCard{0};

		std::vector<jadeLib::ExpansionFile> m_pcmCards;
		std::atomic<uint32_t> m_selectedPcmCard{0};

		std::atomic<uint32_t> m_stackUnits{1};

		// A project restore reads the units (STCK) before the cards (EXPN) and
		// fits everything at once, with one reboot: a project saved before
		// there was a stack has no STCK and gets a single unit.
		uint32_t m_loadedStackUnits = 1;

		// Fit both slots and the stack at once. Reboots the device, once, if
		// anything changed; returns true if it did. The editor then relabels
		// the CARD / EXP waves.
		bool fit(uint32_t _srjvCard, uint32_t _pcmCard, uint32_t _stackUnits);
		// The device part of fit(), under the device lock
		bool refit(uint32_t _srjvCard, uint32_t _pcmCard, uint32_t _stackUnits);

		std::atomic<bool> m_analogEmulation{false};

		// getWaveNames cache: the internal set once, a card's for the card it
		// was read from.
		mutable std::mutex m_waveNamesMutex;
		mutable WaveNames m_intWaveNames;
		mutable std::array<WaveNames, 2> m_cardWaveNames;
		mutable std::array<uint32_t, 2> m_cardWaveNamesCard{kNoCard, kNoCard};

		// Restore-settling window (see isRestoreSettling), armed on every
		// chunk-data load.
		static constexpr uint32_t RestoreSettleMs = 1500;
		std::atomic<uint32_t> m_restoreSettleUntil{0};

		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioPluginAudioProcessor)
	};
}
