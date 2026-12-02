#include "ol3sstate.h"

#include "ol3sfactorypresets.h"

#include <algorithm>

namespace boss::ol3s
{
	namespace
	{
		// Copy one DT1's payload into a mirrored block. The protocol address
		// space is linear 7-bit arithmetic, which parse() already unpacked, so
		// plain subtraction yields the byte offset inside the area.
		template<size_t N>
		bool writeBlock(std::array<uint8_t, N>& _data, std::array<bool, N>& _valid,
			const uint32_t _areaBase, const ParsedMessage& _message)
		{
			if (_message.address < _areaBase || _message.address >= _areaBase + N)
				return false;

			const auto offset = static_cast<size_t>(_message.address - _areaBase);
			const auto count = std::min(_message.dataSize, N - offset);

			for (size_t i = 0; i < count; ++i)
			{
				_data[offset + i] = _message.data[i];
				_valid[offset + i] = true;
			}
			return count > 0;
		}

		template<size_t N>
		bool allValid(const std::array<bool, N>& _valid, const size_t _count)
		{
			if (_count == 0 || _count > N)
				return false;
			return std::all_of(_valid.begin(), _valid.begin() + static_cast<std::ptrdiff_t>(_count), [](const bool _v) { return _v; });
		}
	}

	bool State::receive(const uint8_t* _sysex, const size_t _size)
	{
		const auto message = parse(_sysex, _size);

		if (!message || message->kind != ParsedMessage::Kind::DataSet1 || !message->data || message->dataSize == 0)
			return false;

		if (writeBlock(m_temporary, m_temporaryValid, kAddrTemporaryBuffer, *message))
			return true;

		// Patch memory and the program mapping are the device's permanent
		// memory, not per-session state — deliberately not mirrored.
		return writeBlock(m_system, m_systemValid, kAddrSystemFunction, *message);
	}

	bool State::receive(const std::vector<synthLib::SMidiEvent>& _events)
	{
		bool any = false;
		for (const auto& e : _events)
			any |= receive(e);
		return any;
	}

	std::optional<Algorithm> State::getAlgorithm() const
	{
		if (!m_temporaryValid[kPatchAlgorithm] || m_temporary[kPatchAlgorithm] >= kAlgorithmCount)
			return std::nullopt;
		return static_cast<Algorithm>(m_temporary[kPatchAlgorithm]);
	}

	uint32_t State::getTemporaryRecordSize() const
	{
		if (!m_presets)
			return 0;
		const auto algorithm = getAlgorithm();
		if (!algorithm)
			return 0;
		const auto size = m_presets->getSoundChangeRequestOffset(*algorithm);
		return size <= kTemporaryWindow ? size : 0;
	}

	bool State::isTemporaryComplete() const
	{
		return allValid(m_temporaryValid, getTemporaryRecordSize());
	}

	bool State::isSystemComplete() const
	{
		return allValid(m_systemValid, kSystemFunctionSize);
	}

	bool State::writeTemporary(uint32_t _offset, const uint8_t* _data, size_t _size)
	{
		if (_offset >= kTemporaryWindow || _size > kTemporaryWindow - _offset)
			return false;
		std::copy_n(_data, _size, m_temporary.begin() + _offset);
		std::fill_n(m_temporaryValid.begin() + _offset, _size, true);
		return _size != 0;
	}

	bool State::readTemporary(std::vector<uint8_t>& _data) const
	{
		_data.clear();
		if (!isTemporaryComplete())
			return false;
		const auto size = getTemporaryRecordSize();
		_data.assign(m_temporary.begin(), m_temporary.begin() + size);
		return true;
	}

	bool State::readSystem(std::vector<uint8_t>& _data) const
	{
		_data.clear();
		if (!isSystemComplete())
			return false;
		_data.assign(m_system.begin(), m_system.end());
		return true;
	}

	void State::createDumps(std::vector<Buffer>& _dumps, const uint8_t _deviceId) const
	{
		std::vector<uint8_t> data;

		// System first: it is mode-neutral utility data and does not disturb
		// the temp record that follows.
		if (readSystem(data))
			_dumps.push_back(buildDataSet(_deviceId, kAddrSystemFunction, data.data(), data.size()));

		if (readTemporary(data))
		{
			const auto algorithm = *getAlgorithm();
			_dumps.push_back(buildDataSet(_deviceId, kAddrTemporaryBuffer, data.data(), data.size()));
			_dumps.push_back(setTemporarySoundChangeRequest(_deviceId, static_cast<uint32_t>(data.size()), algorithm));
		}
	}

	void State::clear()
	{
		m_temporaryValid.fill(false);
		m_systemValid.fill(false);
	}
}
