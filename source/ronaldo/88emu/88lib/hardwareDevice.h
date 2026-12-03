#pragma once

#include "88lib/analog/analogOutput.h"
#include "88lib/boards/mv30types.h"
#include "88lib/deviceModel.h"

#include "synthLib/device.h"
#include "synthLib/midiBufferParser.h"
#include "synthLib/midiRateLimiter.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace emu88Lib
{
	class Sc88;
	class Sc88Pro;
	class Sc8850;
	class Sc8820;
	class Cm32p;
	class LaBoard;
	class Cm64;
	class Sc55Board;
	class Nu10b;
	class Nu20b;
	class Miig5;
	class Mv30;
	class ProE;

	// Offline work the device does at construction, before anyone can hear or see it.
	struct BootOptions
	{
		// Drive the firmware's own factory initialization on the boards that have one; they then
		// power-cycle and boot from it.
		bool factoryReset = true;
		// Then keep the board running for another 10 s, so it starts past its power-on intro.
		bool fastBoot = false;
		// Held switches at power-on; bypass automatic initialization and intro skipping.
		uint64_t initialPanelButtons = 0;
	};

	// Runs a board and exposes audio, MIDI and front-panel snapshots.
	class HardwareDevice final : public synthLib::Device
	{
	public:
		struct DisplaySnapshot
		{
			enum class Type : uint8_t { None, Character, Graphic };

			// One display panel. A Character screen hands over the controller's memory for the
			// SC-88 panel renderer; a Graphic one is already a dot grid, width x height, row major.
			struct Screen
			{
				Type type = Type::None;
				std::array<uint8_t, 80> ddRam{};
				std::array<uint8_t, 64> cgRam{};
				std::array<uint8_t, 25> dseg{};  //  SC-880 digital segment
				std::vector<uint8_t> mono;
				// The visible characters of a character display, one string per line, in the
				// controller's character set (ASCII for the printable range). Empty on a
				// graphic display.
				std::vector<std::string> text;
				uint16_t width = 0;
				uint16_t height = 0;
				bool displayOn = false;
				// Whether the panel has its supply. The boards with a standby switch cut it there, which
				// leaves the glass dark, where a display that is merely off still shows its backlight.
				// displayOn is false as well then.
				bool powered = true;
				bool hasDigitalSegment = false;
			};

			// Only a board with two panels fills the second - see deviceHasSecondLcd(), which is
			// the CM-64 and its two service displays.
			std::array<Screen, 2> screens;
			uint32_t leds = 0;
			uint64_t revision = 0;
		};

		// _pcmCard is a raw card image for a board with a PCM card slot (the CM-32P, the CM-64's
		// PCM half, the MV-30's card A), _styleCard one for a board with a style card slot (the
		// PRO-E); empty leaves the slot empty.
		explicit HardwareDevice(const synthLib::DeviceCreateParams& _params, const BootOptions& _boot = {},
		                        const std::vector<uint8_t>& _pcmCard = {},
		                        const std::vector<uint8_t>& _styleCard = {});
		// Whether the CM-32P can read _image as a PCM card.
		static bool isPcmCardImage(const std::vector<uint8_t>& _image);
		// The style cards the PRO-E can read in _image: 1 for a card, more for a multi-card's dump, 0 for none.
		static size_t styleCardCount(const std::vector<uint8_t>& _image);
		~HardwareDevice() override;

		float getSamplerate() const override;
		void getSupportedSamplerates(std::vector<float>& _dst) const override;
		bool setSamplerate(float _samplerate) override;
		bool isValid() const override;
		bool getState(std::vector<uint8_t>&, synthLib::StateType) override { return false; }
		bool setState(const std::vector<uint8_t>&, synthLib::StateType) override { return false; }
		uint32_t getChannelCountIn() override { return 0; }
		uint32_t getChannelCountOut() override { return 2; }
		uint64_t getDspClockHz() const override;
		DeviceModel model() const { return m_model; }
		void setPanelButtons(uint64_t _buttons);
		// The MV-30's front panel: its switches, bit n = Mv30Button n, and the footswitch
		void setMv30Panel(uint64_t _buttons, bool _footswitch);
		// The SC-8850's VALUE encoder, or the MT-32's VOLUME/VALUE knob, which a detent turns
		// by a 32nd of its travel.
		void turnPanelEncoder(int32_t _detents);
		DisplaySnapshot displaySnapshot() const;
		// The MV-30's part settings and timbre names, see Mv30Parts; invalid on any other board. The revision moves
		// when they change.
		Mv30Parts mv30Parts(uint64_t& _revision) const;
		// The messages that silence a sounding channel on this board, as a transport jump
		// sends them to every active channel: All Sound Off, or hold pedal up and All Notes
		// Off where the firmware predates All Sound Off. Controller numbers with their values.
		static std::vector<std::pair<uint8_t, uint8_t>> silenceControllers(DeviceModel _model);

		// Selects the circuit after the DAC. A model with the current oversampling takes over at
		// once; one that changes it waits for the engine to set the matching rate through
		// setSamplerate(). Must not run concurrently with process().
		void setAnalogOutputMode(AnalogOutputMode _mode);
		AnalogModel analogModel() const { return m_analogOutput.model(); }

	protected:
		void onTransportDiscontinuity(const synthLib::SMidiEvent& _event) override { m_midiIn.push_back(_event); }
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs&, const synthLib::TAudioOutputs& _outputs,
		                  size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _event,
		              std::vector<synthLib::SMidiEvent>&) override;

	private:
		enum class PanelCommandType : uint8_t { Buttons, Encoder, Mv30Panel };
		struct PanelCommand
		{
			PanelCommandType type = PanelCommandType::Buttons;
			int32_t value = 0;
			// Buttons: the switches; Mv30Panel: the switches, and value the footswitch
			uint64_t wide = 0;
		};

		float dacSamplerate() const;
		void activateAnalogModel(AnalogModel _model);
		// Renders one DAC frame into m_heldFrame. The CM boards hand their fractional analog
		// samples over beside it, see writeOutputSample().
		void renderBoardFrame();
		void writeOutputSample(const synthLib::TAudioOutputs& _outputs, size_t _index);
		void sendMidiToBoard(const synthLib::SMidiEvent& _event);
		void readMidiOutFromBoard(std::vector<synthLib::SMidiEvent>& _midiOut);
		void collectPanelCommands();
		void applyDuePanelCommand();
		void publishDisplaySnapshot();
		void handleTransportDiscontinuity(uint32_t generation);
		void silenceActiveChannels();
		void trackMidiActivity(const synthLib::SMidiEvent& event);

		DeviceModel m_model = DeviceModel::Sc88Pro;
		std::unique_ptr<Sc88> m_sc88;
		std::unique_ptr<Sc88Pro> m_sc88Pro;
		std::unique_ptr<Sc8850> m_sc8850;
		std::unique_ptr<Sc8820> m_sc8820;
		std::unique_ptr<Cm32p> m_cm32p;
		std::unique_ptr<LaBoard> m_la;
		std::unique_ptr<Cm64> m_cm64;
		std::unique_ptr<Sc55Board> m_sc55;
		std::unique_ptr<Nu10b> m_nu10b;
		std::unique_ptr<Nu20b> m_nu20b;
		std::unique_ptr<Miig5> m_miig5;
		std::unique_ptr<Mv30> m_mv30;
		std::unique_ptr<ProE> m_proe;
		std::unique_ptr<synthLib::MidiRateLimiter> m_sc55MidiIn;
		std::array<synthLib::MidiBufferParser, 2> m_sc88ProMidiOut{
			synthLib::MidiBufferParser{synthLib::MidiEventSource::Device},
			synthLib::MidiBufferParser{synthLib::MidiEventSource::Device}};
		std::array<size_t, 2> m_sc88ProMidiOutOffsets{};
		synthLib::MidiBufferParser m_sc55MidiOut{synthLib::MidiEventSource::Device};
		std::vector<uint8_t> m_sc55MidiOutBytes;
		std::vector<synthLib::SMidiEvent> m_sc88MidiOut;
		std::vector<synthLib::SMidiEvent> m_midiIn;
		std::vector<synthLib::SMidiEvent> m_midiOut;

		mutable std::mutex m_panelMutex;
		std::deque<PanelCommand> m_pendingPanelCommands;
		std::deque<PanelCommand> m_panelCommands;
		uint64_t m_nextPanelCommandSample = 0;
		uint64_t m_renderedSamples = 0;
		uint32_t m_transportGeneration = 0;
		uint64_t m_activeChannels = 0;
		uint64_t m_heldChannels = 0;

		mutable std::mutex m_displayMutex;
		DisplaySnapshot m_display;
		Mv30Parts m_mv30Parts;
		uint64_t m_mv30PartsRevision = 0;
		// Read on the audio thread, compared with what was published
		Mv30Parts m_mv30PartsScratch;

		AnalogOutput m_analogOutput;
		// The board's own output amplifiers, applied whatever the analog setting is: switching
		// the circuit emulation off should change the tone, not the volume.
		BoardOutputGain m_boardGain;
		AnalogModel m_selectedAnalogModel = AnalogModel::None;
		uint8_t m_dacBits = synthLib::DacInterfaceBits;
		// Output samples already produced from the held DAC frame.
		uint32_t m_holdPhase = 0;
		std::pair<int32_t, int32_t> m_heldFrame{};
	};
}
