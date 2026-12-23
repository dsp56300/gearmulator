#pragma once

#include <cstdint>
#include <cstddef>

namespace hwLib
{
	// Atmel AT29C040A flash and compatibles
	template<size_t Size> class AtmelFlash
	{
	public:
		enum class ProtectionState
		{
			Invalid,

			Protect0,			// $AA at $5555
			Protect1,			// $55 at $2aaa
			Protect2,			// $a0 at $5555 for enable or $80 at $5555 for disable
			ProtectDisable3,	// $aa at $5555
			ProtectDisable4,	// $55 at $2aaa
			ProtectDisable5,	// $20 at $5555

			PageReceive			// 256 bytes
		};

		AtmelFlash(uint8_t* _buffer = nullptr) : m_data(_buffer)
		{
		}

		uint8_t read(const uint32_t _addr) const
		{
			return m_data[_addr];
		}

		void write(const uint32_t _addr, const uint8_t _val)
		{
			internalWrite(_addr, _val);
		}

		static constexpr size_t size() { return Size; }

		auto& data() { return m_data; }
		const auto& data() const { return m_data; }

		void setBuffer(uint8_t* _buffer) { m_data = _buffer; }

	private:
		bool internalWrite(uint32_t _addr, uint8_t _val)
		{
			auto protect = [&](const uint32_t _expectedAddr, const uint8_t _expectedValue, const ProtectionState _newState)
			{
				return protectStep(_expectedAddr, _expectedValue, _addr, _val, _newState);
			};

			switch (m_state)
			{
			case ProtectionState::PageReceive:
				m_data[_addr] = _val;
				if(--m_pageReceiveRemaining == 0)
				{
					m_state = ProtectionState::Protect0;
				}
				return true;
			case ProtectionState::Protect0:			return	protect(0x5555, 0xaa, ProtectionState::Protect1);
			case ProtectionState::Protect1:			return	protect(0x2aaa, 0x55, ProtectionState::Protect2);
			case ProtectionState::Protect2:			return	protect(0x5555, 0xa0, ProtectionState::PageReceive) ||
															protect(0x5555, 0x80, ProtectionState::ProtectDisable3);
			case ProtectionState::ProtectDisable3:	return	protect(0x5555, 0xaa, ProtectionState::ProtectDisable4);
			case ProtectionState::ProtectDisable4:	return	protect(0x2aaa, 0x55, ProtectionState::ProtectDisable5);
			case ProtectionState::ProtectDisable5:	return	protect(0x5555, 0x20, ProtectionState::PageReceive);
			case ProtectionState::Invalid:
				return false;
			}
			return false;
		}
		bool protectStep(const uint32_t _expectedAddr, const uint8_t _expectedValue, const uint32_t _addr, const uint8_t _value, ProtectionState _state)
		{
			if(_addr != _expectedAddr)
				return false;

			if(_value != _expectedValue)
				return false;

			m_state = _state;

			if(m_state == ProtectionState::PageReceive)
				m_pageReceiveRemaining = 256;

			return true;
		}

		uint8_t* m_data;
		uint32_t m_pageReceiveRemaining = 0;
		ProtectionState m_state = ProtectionState::Protect0;
	};
}
