#pragma once
#include "PluginProcessor.h"

class MasterMeterEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MasterMeterEditor (MasterMeterProcessor&);
    ~MasterMeterEditor() override { stopTimer(); }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override { repaint(); }

    MasterMeterProcessor& proc;
    juce::Rectangle<int> lufsArea, peakArea, scopeArea, bandArea, controlsArea;
    juce::Rectangle<int> capTarget, capTol, capTp;

    juce::Slider targetSlider, tolSlider, tpSlider;
    juce::TextButton resetButton { "Reiniciar" };

    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    std::unique_ptr<SliderAtt> targetAtt, tolAtt, tpAtt;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterMeterEditor)
};
