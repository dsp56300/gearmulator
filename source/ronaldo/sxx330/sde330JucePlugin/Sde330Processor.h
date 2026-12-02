#pragma once

#include "sxxJucePlugin/sxxPluginProcessor.h"

class Sde330Processor : public sxxJucePlugin::Processor
{
public:
	Sde330Processor();
	~Sde330Processor() override;

	jucePluginEditorLib::PluginEditorState* createEditorState() override;
};
