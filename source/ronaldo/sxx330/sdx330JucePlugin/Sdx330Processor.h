#pragma once

#include "sxxJucePlugin/sxxPluginProcessor.h"

class Sdx330Processor : public sxxJucePlugin::Processor
{
public:
	Sdx330Processor();
	~Sdx330Processor() override;

	jucePluginEditorLib::PluginEditorState* createEditorState() override;
};
