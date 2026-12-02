#pragma once

#include "ol3sLib/ol3sassigntargets.h"
#include "ol3sLib/ol3sfactorypresets.h"

#include "jucePluginLib/controller.h"

#include <atomic>
#include <mutex>
#include <optional>

namespace ol3sJucePlugin
{
	class Ol3sProcessor;

	class Ol3sController : public pluginLib::Controller
	{
	public:
		explicit Ol3sController(Ol3sProcessor& _processor);
		~Ol3sController() override;

		uint8_t getPartCount() const override { return 1; }

		void sendParameterChange(const pluginLib::Parameter& _parameter,
		                         pluginLib::ParamValue _value,
		                         pluginLib::Parameter::Origin _origin) override;

		bool parseSysexMessage(const pluginLib::SysEx& _sysex,
		                       synthLib::MidiEventSource _source) override;

		void onStateLoaded() override;

		void requestEditBuffer();
		// the factory presets and the assign targets of the ROM, also of one a reboot found
		void readRom(const boss::Rom& _rom);
		bool hasFactoryPresets() const { return m_factoryPresets.has_value(); }
		const boss::ol3s::FactoryPresets::Bank* getFactoryBank(boss::ol3s::FactoryBank _bank) const;
		void loadFactoryPreset(boss::ol3s::FactoryBank _bank, uint8_t _index);
		bool getCurrentTemporaryData(std::vector<uint8_t>& _data) const;
		bool loadTemporaryPatch(const std::vector<uint8_t>& _data);

		// Assign Targets of an algorithm (name, Min/Max range and display), read
		// from the ROM; empty if the ROM tables were not found.
		const std::vector<boss::ol3s::AssignTarget>& getAssignTargets(boss::ol3s::Algorithm _algorithm) const;

		// Name of the patch in the temporary buffer, as the 12 PatchName
		// parameters currently hold it (trailing spaces removed).
		std::string getPatchName() const;

		// Rename the patch in the temporary buffer. Returns false if the current
		// algorithm's layout is unknown. The firmware only accepts this while the
		// panel is on the play screen — callers gate on that (see Ol3sLcd).
		bool setPatchName(const std::string& _name);

		std::vector<uint8_t> getPartsForMidiChannel(uint8_t /*_channel*/) override
		{
			return { 0 };
		}

		using pluginLib::Controller::sendSysEx;

	private:
		using ParameterField = boss::ol3s::ParameterField;
		using ParameterFields = std::vector<const ParameterField*>;

		boss::ol3s::Algorithm getCurrentAlgorithm() const;
		ParameterFields getAlgorithmParameterFields(boss::ol3s::Algorithm _algorithm) const;
		const ParameterField* findField(boss::ol3s::Algorithm _algorithm, uint8_t _recordOffset) const;
		void applyTemporaryEdit();
		void sendOrderedSysEx(const pluginLib::SysEx& _message);
		std::mutex m_editSendMutex;
		std::atomic<uint32_t> m_editSequence{0};
		void sendTemporaryField(const ParameterField& _field, int _value, const pluginLib::Description& _description);
		void applyTemporaryData(uint32_t _offset, const uint8_t* _data, size_t _size);
		void setParameterFromSynth(uint8_t _page, uint8_t _index, int _value);
		void updateTemporaryCache(uint32_t _offset, const uint8_t* _data, size_t _size);
		void updateTemporaryCacheLocked(uint32_t _offset, const uint8_t* _data, size_t _size);

		// Automating the Algorithm reaches sendParameterChange on the audio thread. Switching loads a whole
		// factory preset and rewrites every parameter, which is message thread work, so it is posted there; a
		// burst of automation collapses into one switch to the latest value.
		void postAlgorithmChange(uint8_t _algorithm);

		std::optional<boss::ol3s::FactoryPresets> m_factoryPresets;
		std::optional<boss::ol3s::AssignTargets> m_assignTargets;
		// Written on the message thread together with m_currentTemporaryData, under its mutex. Parameter
		// changes read it on the audio thread too.
		std::atomic<boss::ol3s::Algorithm> m_loadedAlgorithm{boss::ol3s::Algorithm::Hall};
		mutable std::mutex m_temporaryDataMutex;
		boss::ol3s::Buffer m_currentTemporaryData;

		std::atomic<uint8_t> m_pendingAlgorithm{0};
		std::atomic<bool> m_algorithmChangePosted{false};

		// The INPUT volume the device reports, also while no editor is open
		baseLib::EventListener<uint8_t, uint8_t, int32_t> m_onParamChanged;
	};
}
