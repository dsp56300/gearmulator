#include "novapal.h"

#include "novahardware.h"
#include "novatypes.h"
#include "dsp56kBase/logging.h"

namespace nova
{
	Pal::Pal(Hardware& _hardware, const uint32_t _baseAddr)
	: m_hardware(_hardware)
	, m_baseAddr(_baseAddr)
	{
	}

	uint8_t Pal::read8(uint32_t _addr)
	{
		return 0;
	}

	void Pal::write8(const uint32_t _addr, const uint8_t _val)
	{
		if(_addr == g_dspResetAddrH)
		{
			m_dspResetHi = _val;
			updateDspReset();
		}
		else if(_addr == g_dspResetAddrL)
		{
			m_dspResetLo = _val;
			updateDspReset();
		}
	}

	void Pal::updateDspReset()
	{
		setDspReset(m_dspResetHi > 1 || m_dspResetLo > 1);
	}

	void Pal::setDspReset(const bool _reset)
	{
		if(m_dspReset == _reset)
			return;
		m_dspReset = _reset;
		LOG("DSP RESET: " << m_dspReset << ", hi=" << HEXN(m_dspResetHi,2) << ", lo=" << HEXN(m_dspResetLo,2));
		if(!m_dspReset)
			m_hardware.resetDsps();
	}
}
