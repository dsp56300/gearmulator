#pragma once

#include <array>
#include <map>
#include <string>

#include "juce_events/juce_events.h"

#include "baseLib/event.h"

#include "synthLib/midiTypes.h"

namespace pluginLib
{
	class Parameter;
}

namespace mqJucePlugin
{
	class Controller;

	/*	Xphorm (Q): while the Mod Wheel or Pressure moves, a sound blends toward another sound, which the Q reads
		from its program memory - the sound only names its bank and number.

		The plugin keeps that sound for every part and stores it into a program of the part's own, C100 for part 1,
		C099 for part 2 and so on, and points the part's sound to it. A program that a part plays must not be used:
		storing into it replaces the part's sound. The emulated program memory is built anew at every start, so the
		device state saves the programs that sounds blend toward, and a saved preset carries its target after the
		sound, see PatchManager.
	*/
	class Xphorm
	{
	public:
		static constexpr uint8_t g_bank = 2;						// C
		static constexpr uint8_t g_presetTargetLocation = 0x7f;	// location of a preset's target, which the Q ignores

		explicit Xphorm(Controller& _controller);
		~Xphorm();

		Xphorm(const Xphorm&) = delete;
		Xphorm(Xphorm&&) = delete;
		Xphorm& operator=(const Xphorm&) = delete;
		Xphorm& operator=(Xphorm&&) = delete;

		static uint8_t getNumber(uint8_t _part) { return static_cast<uint8_t>(99 - _part); }

		// true if the Q blends this sound parameter
		static bool isBlended(const pluginLib::Parameter& _param);

		// the value the part's sound blends toward, -1 while the target is not known
		int getValue(uint8_t _part, const pluginLib::Parameter& _param);
		void setValue(uint8_t _part, const pluginLib::Parameter& _param, uint8_t _value);

		// makes the part's target a copy of its sound, which does not change the sound at any Mod Wheel position
		void initTarget(uint8_t _part);

		// makes the part's target a copy of another sound, which may be a microQ sound or one in an older format. Xphorm
		// is switched on, with the Mod Wheel, if it was off
		void setTarget(uint8_t _part, const synthLib::SysexBuffer& _sound);

		// the name of the sound that the part's sound blends toward, empty if it does not blend or the target is not known
		std::string getTargetName(uint8_t _part);

		// the part's sound blends toward a program of its own that is known or on its way
		bool hasOwnTarget(uint8_t _part) const;

		// the part's target to be saved with a preset, empty if the sound does not blend
		synthLib::SysexBuffer getPresetTarget(uint8_t _part);

		// uses a preset's target for a part and points the preset's sound to it
		void applyPresetTarget(uint8_t _part, synthLib::SysexBuffer& _single, const synthLib::SysexBuffer& _target);

		// a program dump from the device, true if it was taken
		bool receive(const synthLib::SysexBuffer& _dump);

		// the part's Xphorm mode has been set by the user or the host
		void onModeChanged(uint8_t _part, uint8_t _mode);

		// a sound arrived for the part
		void onSoundReceived(uint8_t _part);

		// a project was loaded, the device's programs are asked for again
		void onStateLoaded();

		baseLib::Event<uint8_t> onTargetChanged;

	private:
		static uint32_t getSlot(uint8_t _bank, uint8_t _number) { return _bank * 100u + _number; }

		// the program the part's sound blends toward, or ~0 if the sound names none that we can read
		uint32_t getReferencedSlot(uint8_t _part) const;
		uint32_t getOwnSlot(uint8_t _part) const { return getSlot(g_bank, getNumber(_part)); }

		// the part's target, requested from the device if it is not known yet
		synthLib::SysexBuffer* getTarget(uint8_t _part);

		// stores the target into the part's program and, unless a sound that names it follows anyway, points the
		// part's sound to it and sends the sound again
		void storeTarget(uint8_t _part, synthLib::SysexBuffer _target, bool _sendSound = true);
		void storePending();

		// points the part's sound to the part's program and sends the sound again
		void useOwnTarget(uint8_t _part);

		// blends toward the part's program, Xphorm is switched on if it was off
		void startBlending(uint8_t _part);

		// The Q blends all parameters toward a new target when it receives the sound, the device state makes it
		// read the target first. Writing a single parameter does not blend it.
		void sendSound(uint8_t _part) const;

		Controller& m_controller;

		// programs by slot (bank * 100 + number); an empty dump is requested and not answered yet
		std::map<uint32_t, synthLib::SysexBuffer> m_programs;

		// edits are stored once the value has settled, a store writes the flash memory of the Q
		struct StoreTimer final : juce::Timer
		{
			explicit StoreTimer(Xphorm& _xphorm) : xphorm(_xphorm) {}
			void timerCallback() override { stopTimer(); xphorm.storePending(); }
			Xphorm& xphorm;
		};

		StoreTimer m_storeTimer{*this};
		std::array<bool, 16> m_storePending{};
		std::array<bool, 16> m_conversionPending{};	// a sound chosen as the target is being converted by the Q
	};
}
