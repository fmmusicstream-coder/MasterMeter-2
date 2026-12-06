#include "PluginProcessor.h"
#include "PluginEditor.h"

MasterMeterProcessor::MasterMeterProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    for (auto& b : bandDb) b = -100.f;
    for (auto& s : scope) s = 0.f;
    histCount.assign ((size_t) histBins, 0);
    histEnergy.assign ((size_t) histBins, 0.0);
}

juce::AudioProcessorValueTreeState::ParameterLayout MasterMeterProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "target", 1 }, "Objetivo LUFS",
                                                       NormalisableRange<float> (-30.f, -5.f, 0.1f), -14.f));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "tol", 1 }, "Tolerancia LU",
                                                       NormalisableRange<float> (0.1f, 3.f, 0.1f), 1.f));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "tplimit", 1 }, "Limite True Peak",
                                                       NormalisableRange<float> (-6.f, 0.f, 0.1f), -1.f));
    return layout;
}

bool MasterMeterProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono())
           && out == l.getMainInputChannelSet();
}

void MasterMeterProcessor::computeKWeighting()
{
    const double pi = juce::MathConstants<double>::pi;

    // Etapa 1: filtro shelving (BS.1770)
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (pi * f0 / sr);
        const double Vh = std::pow (10.0, G / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        Biquad s;
        s.b0 = (Vh + Vb * K / Q + K * K) / a0;
        s.b1 = 2.0 * (K * K - Vh) / a0;
        s.b2 = (Vh - Vb * K / Q + K * K) / a0;
        s.a1 = 2.0 * (K * K - 1.0) / a0;
        s.a2 = (1.0 - K / Q + K * K) / a0;
        shelf[0] = shelf[1] = s;
    }
    // Etapa 2: paso alto (RLB)
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (pi * f0 / sr);
        const double a0 = 1.0 + K / Q + K * K;
        Biquad h;
        h.b0 = 1.0; h.b1 = -2.0; h.b2 = 1.0;
        h.a1 = 2.0 * (K * K - 1.0) / a0;
        h.a2 = (1.0 - K / Q + K * K) / a0;
        hp[0] = hp[1] = h;
    }
}

void MasterMeterProcessor::resetState()
{
    for (auto& f : shelf) { f.z1 = f.z2 = 0; }
    for (auto& f : hp)    { f.z1 = f.z2 = 0; }
    subEnergy = 0; subCount = 0;
    history.fill (0.0); histIdx = 0; histFilled = 0;
    std::fill (histCount.begin(), histCount.end(), 0LL);
    std::fill (histEnergy.begin(), histEnergy.end(), 0.0);
    samplePkHold = truePkHold = 0.0;
    sLR = sLL = sRR = sMM = sSS = 0.0;
    for (auto& e : bandE) e = 0.0;
    momentaryLufs = shortTermLufs = integratedLufs = -100.f;
    samplePeakDb = truePeakDb = -100.f;
}

void MasterMeterProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    maxBlock = juce::jmax (samplesPerBlock, 64);
    subBlockSize = (int) std::round (sr * 0.1);
    computeKWeighting();

    os = std::make_unique<juce::dsp::Oversampling<float>> (
        2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
    os->initProcessing ((size_t) maxBlock);
    os->reset();
    scratch.setSize (2, maxBlock);

    juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 1 };
    lr1.prepare (spec); lr2.prepare (spec); lr3.prepare (spec);
    lr1.setCutoffFrequency (150.0f);
    lr2.setCutoffFrequency (1500.0f);
    lr3.setCutoffFrequency (6000.0f);

    corrCoef = std::exp (-1.0 / (0.3 * sr));
    bandCoef = std::exp (-1.0 / (0.5 * sr));
    resetState();
}

void MasterMeterProcessor::endSubBlock()
{
    const double ms = subEnergy / (double) subBlockSize;
    subEnergy = 0.0;
    subCount = 0;

    history[(size_t) histIdx] = ms;
    histIdx = (histIdx + 1) % 30;
    histFilled = juce::jmin (histFilled + 1, 30);

    auto meanLast = [this] (int count)
    {
        double s = 0.0;
        for (int k = 0; k < count; ++k)
            s += history[(size_t) ((histIdx - 1 - k + 60) % 30)];
        return s / (double) count;
    };

    if (histFilled >= 4)
    {
        const double m = meanLast (4);          // ventana de 400 ms
        momentaryLufs = (float) toLufs (m);

        const double lufs = toLufs (m);
        if (lufs >= -70.0 && lufs < 20.0)       // puerta absoluta
        {
            const int bin = juce::jlimit (0, histBins - 1, (int) ((lufs + 70.0) * 10.0));
            histCount[(size_t) bin] += 1;
            histEnergy[(size_t) bin] += m;
        }
    }

    if (histFilled >= 30)
        shortTermLufs = (float) toLufs (meanLast (30)); // ventana de 3 s

    // Integrado con puerta relativa de -10 LU
    double sumE = 0.0; long long cnt = 0;
    for (int b = 0; b < histBins; ++b) { sumE += histEnergy[(size_t) b]; cnt += histCount[(size_t) b]; }
    if (cnt > 0)
    {
        const double rel = toLufs (sumE / (double) cnt) - 10.0;
        const int start = juce::jmax (0, (int) std::ceil ((rel + 70.0) * 10.0));
        double e2 = 0.0; long long c2 = 0;
        for (int b = start; b < histBins; ++b) { e2 += histEnergy[(size_t) b]; c2 += histCount[(size_t) b]; }
        integratedLufs = c2 > 0 ? (float) toLufs (e2 / (double) c2) : -100.f;
    }
}

void MasterMeterProcessor::processTruePeak (const float* l, const float* r, int n)
{
    scratch.copyFrom (0, 0, l, n);
    scratch.copyFrom (1, 0, r, n);
    juce::dsp::AudioBlock<float> block (scratch.getArrayOfWritePointers(), 2, (size_t) n);
    auto up = os->processSamplesUp (block); // 4x sobremuestreo

    for (size_t ch = 0; ch < up.getNumChannels(); ++ch)
    {
        const float* p = up.getChannelPointer (ch);
        for (size_t i = 0; i < up.getNumSamples(); ++i)
            truePkHold = juce::jmax (truePkHold, (double) std::abs (p[i]));
    }
}

void MasterMeterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    if (resetRequested.exchange (false))
        resetState();

    const int n = buffer.getNumSamples();
    const int nch = buffer.getNumChannels();
    if (nch == 0 || n == 0) return;

    const float* l = buffer.getReadPointer (0);
    const float* r = buffer.getReadPointer (nch > 1 ? 1 : 0);

    for (int i = 0; i < n; ++i)
    {
        const double xl = l[i], xr = r[i];

        samplePkHold = juce::jmax (samplePkHold, std::abs (xl), std::abs (xr));

        // Loudness (ponderacion K)
        const double kl = hp[0].process (shelf[0].process (xl));
        const double kr = hp[1].process (shelf[1].process (xr));
        subEnergy += kl * kl + kr * kr;
        if (++subCount >= subBlockSize)
            endSubBlock();

        // Estereo
        const double mid = 0.5 * (xl + xr), side = 0.5 * (xl - xr);
        const double a = 1.0 - corrCoef;
        sLR = corrCoef * sLR + a * xl * xr;
        sLL = corrCoef * sLL + a * xl * xl;
        sRR = corrCoef * sRR + a * xr * xr;
        sMM = corrCoef * sMM + a * mid * mid;
        sSS = corrCoef * sSS + a * side * side;

        if ((++scopeCounter & 15) == 0)
        {
            const int idx = scopePos.load (std::memory_order_relaxed);
            scope[(size_t) (idx * 2)].store ((float) xl, std::memory_order_relaxed);
            scope[(size_t) (idx * 2 + 1)].store ((float) xr, std::memory_order_relaxed);
            scopePos.store ((idx + 1) % scopeSize, std::memory_order_relaxed);
        }

        // Balance tonal (4 bandas sobre la suma mono)
        float lo1, hi1, lo2, hi2, lo3, hi3;
        lr1.processSample (0, (float) mid, lo1, hi1);
        lr2.processSample (0, hi1, lo2, hi2);
        lr3.processSample (0, hi2, lo3, hi3);
        const float bands[4] = { lo1, lo2, lo3, hi3 };
        const double b = 1.0 - bandCoef;
        for (int k = 0; k < 4; ++k)
            bandE[k] = bandCoef * bandE[k] + b * (double) bands[k] * (double) bands[k];
    }

    // True peak en bloques
    for (int off = 0; off < n; off += maxBlock)
        processTruePeak (l + off, r + off, juce::jmin (maxBlock, n - off));

    // Publicar lecturas
    samplePeakDb = samplePkHold > 1.0e-6 ? (float) juce::Decibels::gainToDecibels (samplePkHold) : -100.f;
    truePeakDb   = truePkHold   > 1.0e-6 ? (float) juce::Decibels::gainToDecibels (truePkHold)   : -100.f;

    correlation = (float) (sLR / std::sqrt (sLL * sRR + 1.0e-20));
    width = (float) std::sqrt (sSS / (sMM + sSS + 1.0e-20));

    const double tot = bandE[0] + bandE[1] + bandE[2] + bandE[3];
    for (int k = 0; k < 4; ++k)
        bandDb[(size_t) k] = tot > 1.0e-10 ? (float) (10.0 * std::log10 (bandE[k] / tot + 1.0e-10)) : -100.f;
}

juce::AudioProcessorEditor* MasterMeterProcessor::createEditor()
{
    return new MasterMeterEditor (*this);
}

void MasterMeterProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void MasterMeterProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MasterMeterProcessor();
}
