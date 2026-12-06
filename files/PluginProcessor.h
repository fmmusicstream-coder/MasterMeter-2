#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

// Medidor de master: LUFS (BS.1770 / EBU R128), true peak, campo estereo y balance tonal.
// No modifica el audio.
class MasterMeterProcessor : public juce::AudioProcessor
{
public:
    MasterMeterProcessor();
    ~MasterMeterProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "MasterMeter"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    juce::AudioProcessorValueTreeState apvts;

    // Lecturas para la interfaz (escritas en el hilo de audio, leidas en el de GUI)
    std::atomic<float> momentaryLufs { -100.f }, shortTermLufs { -100.f }, integratedLufs { -100.f };
    std::atomic<float> samplePeakDb { -100.f }, truePeakDb { -100.f };
    std::atomic<float> correlation { 0.f }, width { 0.f };
    std::array<std::atomic<float>, 4> bandDb;
    static constexpr int scopeSize = 256;
    std::array<std::atomic<float>, scopeSize * 2> scope;
    std::atomic<int> scopePos { 0 };

    void requestReset() { resetRequested = true; }

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        double process (double x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    void computeKWeighting();
    void resetState();
    void endSubBlock();
    void processTruePeak (const float* l, const float* r, int n);
    static double toLufs (double meanSquare)
    {
        return meanSquare > 1.0e-12 ? -0.691 + 10.0 * std::log10 (meanSquare) : -100.0;
    }

    std::atomic<bool> resetRequested { false };

    double sr = 44100.0;
    int maxBlock = 512, subBlockSize = 4410, subCount = 0;

    // Loudness
    Biquad shelf[2], hp[2];
    double subEnergy = 0.0;
    std::array<double, 30> history {};
    int histIdx = 0, histFilled = 0;
    static constexpr int histBins = 900; // -70 .. +20 LUFS en pasos de 0.1
    std::vector<long long> histCount;
    std::vector<double> histEnergy;

    // Picos
    double samplePkHold = 0.0, truePkHold = 0.0;
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    juce::AudioBuffer<float> scratch;

    // Estereo
    double sLR = 0, sLL = 0, sRR = 0, sMM = 0, sSS = 0, corrCoef = 0;
    int scopeCounter = 0;

    // Balance tonal
    juce::dsp::LinkwitzRileyFilter<float> lr1, lr2, lr3;
    double bandE[4] {};
    double bandCoef = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterMeterProcessor)
};
