#include "microq.h"

#include "synthLib/midiTypes.h"
#include "synthLib/deviceException.h"

#include "dsp56kBase/audioworkgroup.h"
#include "dsp56kBase/threadtools.h"

#include "mqhardware.h"
#include "qrom.h"
#include "romloader.h"

#include "mc68k/logging.h"

namespace mqLib
{
	ROM initRom(const std::vector<uint8_t>& _romData, const std::string& _romName)
	{
		if(_romData.empty())
			return RomLoader::findROM();
		ROM rom(_romData, _romName);
		if(rom.isValid())
			return rom;
		return RomLoader::findROM();
	}

	MicroQ::MicroQ(BootMode _bootMode/* = BootMode::Default*/, const std::vector<uint8_t>& _romData, const std::string& _romName, const DeviceModel _model, const bool _qVoiceExpansion)
	{
		if (_model == DeviceModel::Q)
		{
			// boot from the image passed in if there is one: a DSP bridge server has no ROM files of its own
			QROM qrom = _romData.empty() ? QROM() : QROM(_romData, _romName);

			if (!qrom.isValid())
			{
				MCLOG("Searching for Q ROM files...");
				qrom = RomLoader::findQROM();
			}

			if (!qrom.isValid())
			{
				throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, qrom.getError().empty()
					? "Failed to find Waldorf Q ROM files (boot + OS .bin or .mid)." : qrom.getError());
			}

			MCLOG("Boot using Q ROM, initialPC=" << MCHEXN(qrom.getInitialPC(), 5));

			const ROM romFile(qrom.getData(), qrom.getFilename(), DeviceModel::Q);
			MCLOG("Creating Q Hardware" << (_qVoiceExpansion ? " with voice expansion" : ""));
			m_hw.reset(new Hardware(romFile, _model, _qVoiceExpansion));
			MCLOG("Q Hardware created, starting UC thread...");
		}
		else
		{
			const ROM romFile = initRom(_romData, _romName);

			if(!romFile.isValid())
				throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "Failed to find device operating system file mq_2_23.mid.");

			MCLOG("Boot using ROM " << romFile.getFilename());

			m_hw.reset(new Hardware(romFile, _model));
		}

		if(!isValid())
			return;

		if(_bootMode != BootMode::Default)
			m_hw->setBootMode(_bootMode);

		m_midiOutBuffer.reserve(1024);

		m_ucThread.reset(new std::thread([&]()
		{
			dsp56k::ThreadTools::setCurrentThreadPriority(dsp56k::ThreadPriority::Highest);
			dsp56k::ThreadTools::setCurrentThreadName("MC68331");
			dsp56k::AudioWorkgroup::Member workgroup;
			while(!m_destroy)
			{
				workgroup.update();
				processUcThread();
			}
			m_destroy = false;
			m_hw->ucThreadTerminated();
		}));

		m_hw->getUC().getLeds().setChangeCallback([this]()
		{
			onLedsChanged();
		});

		m_hw->getUC().getLcd().setChangeCallback([this]()
		{
			onLcdChanged();
		});

		m_hw->getUC().getLcd().setCgRamChangeCallback([this]()
		{
			onLcdCgRamChanged();
		});

		// The Q drives its LCD through the PIC (QSPI), not the MC68k-mapped HD44780 the
		// microQ uses, so the UC LCD change callbacks above never fire for it. Hook the
		// PIC's dirty callback instead so the editor still gets LCD refreshes.
		if (m_hw->getModel() == DeviceModel::Q)
		{
			if (auto* pic = m_hw->getQPic())
				pic->setLcdDirtyCallback([this]() { onLcdChanged(); });
		}

		// Confirm the microQ's "uninitialized ROM area" prompt at boot (its OS is loaded
		// from an update .mid). Strictly microQ-only: the Q boots from flash images and
		// has no such prompt - and a Play press held into the booting firmware
		// intermittently starts its step sequencer (random notes playing after boot).
		if (m_hw->getModel() != DeviceModel::Q)
			setButton(Buttons::ButtonType::Play, true);

		m_hw->initVoiceExpansion();
		// VE init is done (ESAI chain handed to steady state): allow the UC thread
		// to start clocking itself to the DSPs and halting any that race ahead.
		m_hw->setVoiceExpansionReady();
	}

	MicroQ::~MicroQ()
	{
		if(!isValid())
			return;

		// we need to have passed the boot stage
		m_hw->processAudio(1);

		m_destroy = true;

		// The UC thread only notices m_destroy between batches. While it is parked in ucYieldLoop the
		// predicates there are written for a running device, and teardown does not satisfy them, so the
		// loop below would wait for a thread that never comes back. This is what the escape hatch in
		// ucYieldLoop is for, and nobody called it.
		m_hw->requestUcTermination();

		// DSP needs to run to let the uc thread wake up
		const auto& esai = m_hw->getDSP().getPeriph().getEsai();
		while(m_destroy)
		{
			if(!esai.getAudioOutputs().empty())
				m_hw->processAudio(1);
			else
				std::this_thread::yield();
		}

		m_ucThread->join();
		m_ucThread.reset();
		m_hw.reset();
	}

	bool MicroQ::isValid() const
	{
		return m_hw && m_hw->isValid();
	}

	void MicroQ::process(const float** _inputs, float** _outputs, uint32_t _frames, uint32_t _latency)
	{
		std::lock_guard lock(m_mutex);

		m_hw->ensureBufferSize(_frames);

		// convert inputs from float to DSP words
		auto& dspIns = m_hw->getAudioInputs();

		for(size_t c=0; c<dspIns.size(); ++c)
		{
			for(uint32_t i=0; i<_frames; ++i)
				dspIns[c][i] = dsp56k::sample2dsp(_inputs[c][i]);
		}

		internalProcess(_frames, _latency);

		// convert outputs from DSP words to float
		const auto& dspOuts = m_hw->getAudioOutputs();

		for(size_t c=0; c<dspOuts.size(); ++c)
		{
			for(uint32_t i=0; i<_frames; ++i)
				_outputs[c][i] = dsp56k::dsp2sample<float>(dspOuts[c][i]);
		}
	}

	void MicroQ::process(uint32_t _frames, uint32_t _latency)
	{
		std::lock_guard lock(m_mutex);
		internalProcess(_frames, _latency);
	}

	void MicroQ::internalProcess(uint32_t _frames, uint32_t _latency)
	{
		// process audio
		m_hw->processAudio(_frames, _latency);

		// receive midi output
		m_hw->receiveMidi(m_midiOutBuffer);
	}

	TAudioInputs& MicroQ::getAudioInputs()
	{
		return m_hw->getAudioInputs();
	}

	TAudioOutputs& MicroQ::getAudioOutputs()
	{
		return m_hw->getAudioOutputs();
	}

	void MicroQ::sendMidiEvent(const synthLib::SMidiEvent& _ev)
	{
		m_hw->sendMidi(_ev);
	}

	void MicroQ::receiveMidi(std::vector<uint8_t>& _buffer)
	{
		std::lock_guard lock(m_mutex);
		std::swap(_buffer, m_midiOutBuffer);
		m_midiOutBuffer.clear();
	}

	bool MicroQ::getButton(Buttons::ButtonType _button)
	{
		return m_hw->getUC().getButtons().getButtonState(_button) != 0;
	}

	void MicroQ::setButton(Buttons::ButtonType _button, bool _pressed)
	{
		// The Q's front panel buttons go through the keyboard PIC, not the UC GPIO
		// button matrix. Map the few buttons that exist on both panels; Play doubles
		// as the step sequencer Start/Stop on the Q.
		if (m_hw->getModel() == DeviceModel::Q)
		{
			if (auto* pic = m_hw->getQPic())
			{
				switch (_button)
				{
				case Buttons::ButtonType::Play:
					// Start/Stop toggles the sequencer, track it on the press to be able to display the run state
					if (_pressed)
						m_seqRunning = !m_seqRunning;
					pic->setButtonState(QKeyboardButton::StartStop, _pressed);
					break;
				case Buttons::ButtonType::Multimode:	pic->setButtonState(QKeyboardButton::Multimode, _pressed);	break;
				case Buttons::ButtonType::Peek:			pic->setButtonState(QKeyboardButton::Peek, _pressed);		break;
				default:
					break;	// no equivalent on the Q keyboard panel (yet)
				}
			}
			return;
		}

		m_hw->getUC().getButtons().setButton(_button, _pressed);
	}

	uint8_t MicroQ::getEncoder(Buttons::Encoders _encoder)
	{
		return m_hw->getUC().getButtons().getEncoderState(_encoder);
	}

	void MicroQ::rotateEncoder(Buttons::Encoders _encoder, int _amount)
	{
		std::lock_guard lock(m_mutex);
		m_hw->getUC().getButtons().rotate(_encoder, _amount);
	}

	bool MicroQ::getLedState(Leds::Led _led)
	{
		return m_hw->getUC().getLeds().getLedState(_led) != 0;
	}

	void MicroQ::readLCD(std::array<char, 40>& _data)
	{
		// The Q's LCD lives in the PIC (it captures the already-rendered characters the
		// OS streams over QSPI); the microQ's lives in the MC68k-mapped HD44780. Read the
		// matching source so the Q reports its real LCD instead of the empty UC LCD.
		if (m_hw->getModel() == DeviceModel::Q)
		{
			if (auto* pic = m_hw->getQPic())
				_data = pic->getLcdContent();
			return;
		}
		_data = m_hw->getUC().getLcd().getDdRam();
	}

	bool MicroQ::readCustomLCDCharacter(std::array<uint8_t, 8>& _data, uint32_t _characterIndex)
	{
		std::lock_guard lock(m_mutex);
		// The Q's PIC reports already-rendered characters and has no emulated CG RAM, so
		// there are no custom characters to report for it.
		if (m_hw->getModel() == DeviceModel::Q)
			return false;
		return m_hw->getUC().getLcd().getCgData(_data, _characterIndex);
	}

	MicroQ::DirtyFlags MicroQ::getDirtyFlags()
	{
		const auto f = m_dirtyFlags.exchange(0);
		return static_cast<DirtyFlags>(f);
	}

	Hardware* MicroQ::getHardware()
	{
		return m_hw.get();
	}

	bool MicroQ::isBootCompleted() const
	{
		return m_hw && m_hw->isBootCompleted();
	}

	void MicroQ::onLedsChanged()
	{
		m_dirtyFlags.fetch_or(static_cast<uint32_t>(DirtyFlags::Leds));
	}

	void MicroQ::onLcdChanged()
	{
		m_dirtyFlags.fetch_or(static_cast<uint32_t>(DirtyFlags::Lcd));
	}

	void MicroQ::onLcdCgRamChanged()
	{
		m_dirtyFlags.fetch_or(static_cast<uint32_t>(DirtyFlags::LcdCgRam));
	}

	void MicroQ::processUcThread() const
	{
		for(size_t i=0; i<32; ++i)
		{
			m_hw->process();
			m_hw->process();
			m_hw->process();
			m_hw->process();
			m_hw->process();
			m_hw->process();
			m_hw->process();
			m_hw->process();
		}
	}
}
