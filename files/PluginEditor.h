#pragma once
#include "PluginProcessor.h"

class MasterMeterEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MasterMeterEditor (MasterMeterProcessor&);
    ~MasterMeterEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override { repaint(); }
    void setView (int v);
    void setLang (int l);
    void refreshTexts();
    void applyPreset (int id);
    juce::String tr (const char* es, const char* en) const;

    void drawLoudness (juce::Graphics&, juce::Rectangle<int>, bool full);
    void drawPeaks    (juce::Graphics&, juce::Rectangle<int>, bool full);
    void drawStereo   (juce::Graphics&, juce::Rectangle<int>, bool full);
    void drawTonal    (juce::Graphics&, juce::Rectangle<int>, bool full);
    void drawSpectrum (juce::Graphics&, juce::Rectangle<int>);

    MasterMeterProcessor& proc;
    int view = 1, lang = 0;
    bool historyOpen = false;

    juce::LookAndFeel_V4 lnf;
    juce::Rectangle<int> rHeader, rBody, rLoud, rPeaks, rStereo, rTonal, rFooter, rSpec;

    juce::ComboBox presetBox;
    juce::TextButton viewBtn[3], langBtn[2], specBtn[2], resetBtn, historyBtn;
    juce::Slider targetS, tolS, tpS;

    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    std::unique_ptr<SliderAtt> targetAtt, tolAtt, tpAtt;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterMeterEditor)
};
