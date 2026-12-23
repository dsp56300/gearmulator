#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "jucePluginLib/controller.h"

namespace wJucePlugin
{
	// What the controllers of the Waldorf products share: the device id their messages carry, bulk transfers, the parts
	// a MIDI channel reaches and the single parameter changes the device sends
	class Controller : public pluginLib::Controller
	{
	public:
		struct Patch
		{
			std::string name;
			synthLib::SysexBuffer data;
		};

		Controller(pluginLib::Processor& _processor, const std::string& _parameterDescJsonFilename, uint8_t _deviceId);

		virtual bool isMultiMode() const = 0;
		virtual void setPlayMode(bool _multiMode) = 0;

		// the Multi of the multi edit buffer, as the device sent it
		const Patch& getMultiEditBuffer() const { return m_multiEditBuffer; }

		// a Multi dump into the multi edit buffer
		virtual void sendMulti(const synthLib::SysexBuffer& _sysex) = 0;

		// Sending a dump is followed by a request that reads it back, which keeps the editor in
		// sync with the device. That does not work while several dumps are sent in one go: the
		// device answers a request with the content it had when the request was issued, so
		// answers to requests made before or during the transfer arrive late and overwrite the
		// dumps that were just sent. Bracket a Multi or Arrangement with this instead, it asks
		// for everything once when the last dump is out. Nesting is allowed.
		void setBulkTransfer(bool _bulk);
		bool isBulkTransfer() const { return m_bulkTransferCount > 0; }

		// in Multi mode the parts whose MIDI channel parameter (MI<part>MidiChannel) is omni, global or _channel
		std::vector<uint8_t> getPartsForMidiChannel(uint8_t _channel) override;

	protected:
		// asks the device for everything the editor shows, see setBulkTransfer
		virtual void requestAllPatches() const = 0;

		// a single parameter change from the device or from outside, applied to the parameters of its part, page and index
		void applySingleParameterChange(pluginLib::MidiPacket::Data& _data, synthLib::MidiEventSource _source);

		const uint8_t m_deviceId;

		Patch m_multiEditBuffer;

	private:
		uint32_t m_bulkTransferCount = 0;
	};
}
