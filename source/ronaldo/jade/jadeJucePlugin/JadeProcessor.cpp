#include "JadeProcessor.h"

#include "JadeController.h"
#include "JadePatchManager.h"
#include "JadePluginEditorState.h"

// ReSharper disable once CppUnusedIncludeDirective
#include "BinaryData.h"

#include "jadeLib/device.h"
#include "jadeLib/jadeSysex.h"
#include "jadeLib/jadetypes.h"
#include "jadeLib/romloader.h"
#include "jadeLib/srjvCard.h"
#include "jadeLib/srjvCategories.h"

#include "jucePluginEditorLib/pluginEntry.h"

#include "jucePluginLib/processorPropertiesInit.h"

#include "baseLib/binarystream.h"

#include "synthLib/deviceException.h"

#include <algorithm>

namespace jadeJucePlugin
{
	AudioPluginAudioProcessor::AudioPluginAudioProcessor() :
		Processor(BusesProperties()
#if !JucePlugin_IsSynth
			.withInput("Input", juce::AudioChannelSet::stereo(), true)
#endif
			.withOutput("Out", juce::AudioChannelSet::stereo(), true)
			, {}, pluginLib::initProcessorProperties())
	{
		m_firmware = jadeLib::RomLoader::findROM();

		// Removable expansions next to the ROMs (name-only scan): SR-JV80 boards
		// and PCM-slot data cards (SO-PCM1 / SO-JD80).
		for (auto& f : jadeLib::RomLoader::findExpansionFiles())
		{
			if (f.kind == jadeLib::ExpansionRom::Kind::SrJv)
				m_srjvCards.push_back(std::move(f));
			else
				m_pcmCards.push_back(std::move(f));
		}

		// The fitted cards are per-instance project state (the EXPN chunk), so
		// nothing is restored here: a fresh instance fits the first board and
		// card it found, and loading a project overrides that.
		m_analogEmulation = getConfig().getBoolValue("analogEmulation", false);

		// Jade's editor shows every value next to its control, so the parameter
		// value tooltips start disabled. Only the default: a choice made in the
		// settings is kept.
		if (!getConfig().containsKey("disableTooltips"))
			getConfig().setValue("disableTooltips", true);

		setPatchManager(new PatchManager(*this));
	}

	jucePluginEditorLib::PluginEditorState* AudioPluginAudioProcessor::createEditorState()
	{
		return new PluginEditorState(*this);
	}

	synthLib::Device* AudioPluginAudioProcessor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		// The device is only valid with the firmware AND the 3 wave ROMs; a
		// valid firmware (getRemoteDeviceParams checked it) but invalid device
		// therefore means the wave ROMs are missing.
		auto* d = new jadeLib::Device(_params);
		if (!d->isValid())
		{
			delete d;
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing,
				"The three wave ROMs are required, but were not found.");
		}
		d->setAnalogEmulation(m_analogEmulation);
		return d;
	}

	void AudioPluginAudioProcessor::setAnalogEmulation(const bool _enabled)
	{
		std::lock_guard lock(m_deviceMutex);

		if (m_analogEmulation == _enabled)
			return;

		m_analogEmulation = _enabled;

		getConfig().setValue("analogEmulation", _enabled);
		getConfig().saveIfNeeded();

		// Live switch - the filters are the last stage of the audio chain, so
		// nothing has to reboot. A remote (bridged) device is not a jadeLib one;
		// there the flag travels with the next device creation instead.
		if (auto* d = dynamic_cast<jadeLib::Device*>(m_device.get()))
			d->setAnalogEmulation(_enabled);
	}

	void AudioPluginAudioProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		Processor::getRemoteDeviceParams(_params);

		const auto& rom = getSelectedRom();

		if (!rom.isValid())
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing,
				"A firmware ROM (a single 512k .bin file) is required, but was not found.");

		const auto& data = rom.getData();
		_params.romData.assign(data.begin(), data.end());
		_params.romName = rom.getName();

		// The wave ROMs and the fitted expansions, one slot each (kNoCard = slot left empty)
		std::vector<jadeLib::ExpansionFile> fitted;
		if (const uint32_t srjv = m_selectedSrjvCard; srjv < m_srjvCards.size())
			fitted.push_back(m_srjvCards[srjv]);
		if (const uint32_t pcm = m_selectedPcmCard; pcm < m_pcmCards.size())
			fitted.push_back(m_pcmCards[pcm]);
		_params.extraRoms = jadeLib::RomLoader::getDeviceRoms(fitted);

		// The units of the stack
		jadeLib::DeviceConfig config;
		config.stackUnits = m_stackUnits;

		// Jade FX: the input plays through the patch's effects, see jadeLib::Jade::setAudioInputEnabled
#if !JucePlugin_IsSynth
		config.audioInput = true;
#endif

		_params.customData = config.pack();
	}

	pluginLib::Controller* AudioPluginAudioProcessor::createController()
	{
		return new Controller(*this);
	}

	std::vector<std::string> AudioPluginAudioProcessor::findNewFirmwareImages()
	{
		{
			// read again once the wave ROMs are there, the device finds them itself
			std::lock_guard lock(m_waveNamesMutex);
			if (m_intWaveNames && m_intWaveNames->empty())
				m_intWaveNames.reset();
		}

		// the patch manager follows evFirmwareChanged, which the reboot after this invokes
		std::lock_guard lock(m_firmwareMutex);
		if (!m_firmware.isValid())
			m_firmware = jadeLib::RomLoader::findROM();
		return {};
	}

	const jadeLib::Rom& AudioPluginAudioProcessor::getSelectedRom() const
	{
		static const jadeLib::Rom empty;
		std::lock_guard lock(m_firmwareMutex);
		return m_firmware.isValid() ? m_firmware : empty;
	}


	bool AudioPluginAudioProcessor::fit(const uint32_t _srjvCard, const uint32_t _pcmCard, const uint32_t _stackUnits)
	{
		if (!refit(_srjvCard, _pcmCard, _stackUnits))
			return false;

		// The patch stays, the waves its CARD / EXP tones name are the new
		// card's: the editor relabels them, and nothing else would tell it
		if (hasController())
			static_cast<Controller&>(getController()).notifyCardsChanged();
		return true;
	}

	bool AudioPluginAudioProcessor::refit(uint32_t _srjvCard, uint32_t _pcmCard, uint32_t _stackUnits)
	{
		std::lock_guard lock(m_deviceMutex);

		// a card this machine does not have leaves its slot as it is
		if (_srjvCard >= m_srjvCards.size() && _srjvCard != kNoCard)
			_srjvCard = m_selectedSrjvCard;
		if (_pcmCard >= m_pcmCards.size() && _pcmCard != kNoCard)
			_pcmCard = m_selectedPcmCard;

		_stackUnits = getProperties().isSynth ? std::clamp(_stackUnits, 1u, jadeLib::g_stackMaxUnits) : 1;

		if (_srjvCard == m_selectedSrjvCard && _pcmCard == m_selectedPcmCard && _stackUnits == m_stackUnits)
			return false;

		m_selectedSrjvCard = _srjvCard;
		m_selectedPcmCard = _pcmCard;
		m_stackUnits = _stackUnits;

		// Recreate the device with the new board and card fitted and that many
		// units. The plugin transfers the state mirror across the swap, so the
		// session survives; the boot (headless factory reset) runs inside the
		// device constructor.
		setDeviceType(getDeviceType(), true);
		return true;
	}

	bool AudioPluginAudioProcessor::selectPcmCard(const uint32_t _index)
	{
		if (_index >= m_pcmCards.size() && _index != kNoCard)
			return false;
		return fit(m_selectedSrjvCard, _index, m_stackUnits);
	}

	bool AudioPluginAudioProcessor::selectSrjvCard(const uint32_t _index)
	{
		if (_index >= m_srjvCards.size() && _index != kNoCard)
			return false;
		return fit(_index, m_selectedPcmCard, m_stackUnits);
	}

	bool AudioPluginAudioProcessor::selectStackUnits(const uint32_t _units)
	{
		return fit(m_selectedSrjvCard, m_selectedPcmCard, _units);
	}

	AudioPluginAudioProcessor::WaveNames AudioPluginAudioProcessor::getWaveNames(const uint8_t _source) const
	{
		std::lock_guard lock(m_waveNamesMutex);

		if (_source == 0)
		{
			// The device holds its own copy, possibly on a remote bridge: read the
			// chips here, once. They are hash-checked, so the set never changes.
			if (!m_intWaveNames)
			{
				m_intWaveNames = std::make_shared<const std::vector<std::string>>(
					jadeLib::RomLoader::readWaveNames(jadeLib::RomLoader::findWaveRom()));
			}
			return m_intWaveNames;
		}

		if (_source > 2)
			return {};

		const auto slot = _source - 1u;
		const auto& cards = slot == 0 ? m_pcmCards : m_srjvCards;
		const uint32_t card = slot == 0 ? m_selectedPcmCard : m_selectedSrjvCard;

		if (card >= cards.size())
			return {};

		if (!m_cardWaveNames[slot] || m_cardWaveNamesCard[slot] != card)
		{
			m_cardWaveNames[slot] = std::make_shared<const std::vector<std::string>>(
				jadeLib::RomLoader::readWaveNames(cards[card]));
			m_cardWaveNamesCard[slot] = card;
		}
		return m_cardWaveNames[slot];
	}

	bool AudioPluginAudioProcessor::loadCardPatches(const std::vector<jadeLib::ExpansionFile>& _cards, const uint32_t _index,
		const bool _jv80Bank, const jadeLib::srjv::CardSlot _slot, std::vector<synthLib::SysexBuffer>& _results,
		std::vector<uint8_t>* _categories) const
	{
		if (_index >= _cards.size())
			return false;

		const auto rom = jadeLib::RomLoader::loadExpansion(_cards[_index]);
		if (!rom.isValid())
			return false;

		const auto info = jadeLib::srjv::getCardInfo(rom.getData());
		if (!info.isValid())
			return false;

		const auto count = _jv80Bank ? info.secondaryPatchCount() : info.patchCount();
		if (!count)
			return false;

		const auto& firmware = getSelectedRom();
		const auto categories = _categories ? jadeLib::srjv::readPatchCategories(rom.getData(), info)
			: jadeLib::srjv::PatchCategories{};
		if (_categories)
			_categories->resize(_results.size(), 0);
		_results.reserve(_results.size() + count);
		for (uint32_t i = 0; i < count; ++i)
		{
			auto dump = _jv80Bank ? jadeLib::srjv::decodePatchJv80(rom.getData(), info, i, firmware, _slot)
			                      : jadeLib::srjv::decodePatch(rom.getData(), info, i, firmware, _slot);
			if (dump.empty())
				return false;
			if (_categories)
				_categories->push_back(jadeLib::srjv::patchCategory(categories, jadeLib::sysex::patchName(dump)));
			_results.emplace_back(std::move(dump));
		}
		return true;
	}

	namespace
	{
		uint32_t indexOfCardName(const std::vector<jadeLib::ExpansionFile>& _cards, const std::string& _name)
		{
			for (uint32_t i = 0; i < static_cast<uint32_t>(_cards.size()); ++i)
				if (_cards[i].name == _name)
					return i;
			return AudioPluginAudioProcessor::kNoCard;
		}
		std::string nameOfSelection(const std::vector<jadeLib::ExpansionFile>& _cards, const uint32_t _sel)
		{
			return _sel == AudioPluginAudioProcessor::kNoCard || _sel >= _cards.size() ? std::string("none") : _cards[_sel].name;
		}
	}

	std::string AudioPluginAudioProcessor::getSelectedSrjvCardName() const { return nameOfSelection(m_srjvCards, m_selectedSrjvCard); }
	std::string AudioPluginAudioProcessor::getSelectedPcmCardName()  const { return nameOfSelection(m_pcmCards,  m_selectedPcmCard); }

	bool AudioPluginAudioProcessor::selectSrjvCardByName(const std::string& _name)
	{
		if (_name == "none")
			return selectSrjvCard(kNoCard);
		const auto i = indexOfCardName(m_srjvCards, _name);
		return i != kNoCard && selectSrjvCard(i);	// unknown card: leave the slot untouched
	}

	bool AudioPluginAudioProcessor::selectPcmCardByName(const std::string& _name)
	{
		if (_name == "none")
			return selectPcmCard(kNoCard);
		const auto i = indexOfCardName(m_pcmCards, _name);
		return i != kNoCard && selectPcmCard(i);
	}

	// DAW state: append after the base chunks so the patch (MIDI chunk) restores
	// first; refitting a card here reboots the device, and the plugin carries the
	// just-restored patch mirror across that reboot, so order is safe.
	//
	// Only the fitted cards and the stack live here — the play mode and every
	// temp record travel inside the device state blob instead.
	void AudioPluginAudioProcessor::saveChunkData(baseLib::BinaryStream& _s)
	{
		jucePluginEditorLib::Processor::saveChunkData(_s);

		// One scope per chunk: ChunkWriter back-patches its length on destruction,
		// so two live at once would nest the second inside the first.
		//
		// STCK before EXPN, which fits the units along with the cards when it
		// is read. A build from before there was a stack skips it.
		{
			baseLib::ChunkWriter cw(_s, "STCK", 1);
			_s.write<uint8_t>(static_cast<uint8_t>(m_stackUnits.load()));
		}
		{
			baseLib::ChunkWriter cw(_s, "EXPN", 1);
			_s.write(getSelectedSrjvCardName());
			_s.write(getSelectedPcmCardName());
		}
	}

	void AudioPluginAudioProcessor::loadChunkData(baseLib::ChunkReader& _cr)
	{
		jucePluginEditorLib::Processor::loadChunkData(_cr);

		// Some hosts chase/replay MIDI program changes right after loading a
		// project; an activation obeyed inside this window would replace the
		// just-restored temp record with a stored preset. See isRestoreSettling.
		m_restoreSettleUntil = juce::Time::getMillisecondCounter() + RestoreSettleMs;

		m_loadedStackUnits = 1;

		_cr.add("STCK", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			m_loadedStackUnits = _bs.read<uint8_t>();
		});

		_cr.add("EXPN", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			// "none" empties a slot, a name this machine does not have leaves it as it is
			const auto card = [](const std::vector<jadeLib::ExpansionFile>& _cards, const std::string& _name, const uint32_t _current)
			{
				if (_name == "none")
					return kNoCard;
				const auto i = indexOfCardName(_cards, _name);
				return i != kNoCard ? i : _current;
			};

			const auto srjv = card(m_srjvCards, _bs.readString(), m_selectedSrjvCard);
			const auto pcm = card(m_pcmCards, _bs.readString(), m_selectedPcmCard);

			fit(srjv, pcm, m_loadedStackUnits);
		});
	}

	bool AudioPluginAudioProcessor::isRestoreSettling() const
	{
		return juce::Time::getMillisecondCounter() < m_restoreSettleUntil;
	}

	bool AudioPluginAudioProcessor::loadSrjvCardPatches(const uint32_t _index, const bool _jv80Bank,
		std::vector<synthLib::SysexBuffer>& _results, std::vector<uint8_t>* _categories) const
	{
		return loadCardPatches(m_srjvCards, _index, _jv80Bank, jadeLib::srjv::CardSlot::Expansion, _results, _categories);
	}

	bool AudioPluginAudioProcessor::loadPcmCardPatches(const uint32_t _index, std::vector<synthLib::SysexBuffer>& _results) const
	{
		return loadCardPatches(m_pcmCards, _index, false, jadeLib::srjv::CardSlot::PcmCard, _results);
	}
}

TUS_PLUGIN_ENTRY(jadeJucePlugin::AudioPluginAudioProcessor)
