#pragma once

#include <vector>

#include "jadeSysex.h"

#include "common/storage.h"

#include "synthLib/midiTypes.h"

namespace jadeLib
{
	// Protocol-native mirror of the device's live state: the System area plus
	// every temporary (edit buffer) area — see sysex::stateBlocks().
	//
	// Incoming DT1s are written byte-addressed into an rLib::Storage, so a dump
	// and a later single-parameter change to the same address collapse onto each
	// other instead of accumulating (the same scheme jeLib::State uses). That
	// makes receive() idempotent, which matters because the same dump can arrive
	// from device output, from a host setState and from the editor.
	class State
	{
	public:
		using Dump = synthLib::SysexBuffer;

		// RQ1 messages for the small blocks an editor needs live (System + temp
		// patch, ~700 bytes of replies). The rhythm setup is deliberately not
		// requested: it is 6.5 KiB of wire time, and the board publishes the
		// live record on its own after every mode reboot.
		static std::vector<Dump> createEssentialRequests();

		bool receive(const std::vector<synthLib::SMidiEvent>& _events);
		bool receive(const synthLib::SMidiEvent& _event);
		bool receive(const synthLib::SysexBuffer& _sysex);

		// Emit everything currently mirrored, for getState(). Blocks that have
		// not been fully received are skipped rather than emitted half-filled.
		void createDumps(std::vector<synthLib::SMidiEvent>& _results) const;

		// Read up to _count mirrored bytes starting at the given protocol
		// address; returns how many were actually present (stops at the first
		// byte never received).
		uint32_t readBytes(uint32_t _address, std::vector<uint8_t>& _out, uint32_t _count) const;

		void clear() { m_storage = {}; }

	private:
		// Read one block back out; returns false if it isn't complete.
		bool readBlock(std::vector<uint8_t>& _data, const sysex::StateBlock& _block) const;

		rLib::Storage m_storage;
	};
}
