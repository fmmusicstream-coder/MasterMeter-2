#include "PluginProcessor.h"
#include "PluginEditor.h"

MasterMeterProcessor::MasterMeterProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    for (auto& b : bandDb) b = -100.f;
    {
        const float defRef[4] = { -3.8f, -3.2f, -14.0f, -23.5f };
        for (size_t k = 0; k < 4; ++k) bandRef[k] = defRef[k];
    }
    for (auto& s : scope) s = 0.f;
    for (auto& s : specNow) s = -100.f;
    for (auto& s : specAvg) s = -100.f;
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
    envL = envR = 0.0;
    inClip = tpWasOver = phaseWasBad = false;
    sLR = sLL = sRR = sMM = sSS = 0.0;
    for (auto& e : bandE) e = 0.0;
    fftIdx = 0;
    for (auto& s : specNow) s = -100.f;
    for (auto& s : specAvg) s = -100.f;
    momentaryLufs = shortTermLufs = integratedLufs = -100.f;
    samplePeakDb = truePeakDb = -100.f;
    levelL = levelR = -100.f;
    clipCount = 0; tpOverCount = 0; phaseEvents = 0;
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
    lr1.setCutoffFrequency (120.0f);
    lr2.setCutoffFrequency (2000.0f);
    lr3.setCutoffFrequency (7500.0f);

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

double MasterMeterProcessor::processTruePeak (const float* l, const float* r, int n)
{
    scratch.copyFrom (0, 0, l, n);
    scratch.copyFrom (1, 0, r, n);
    juce::dsp::AudioBlock<float> block (scratch.getArrayOfWritePointers(), 2, (size_t) n);
    auto up = os->processSamplesUp (block); // 4x sobremuestreo

    double mx = 0.0;
    for (size_t ch = 0; ch < up.getNumChannels(); ++ch)
    {
        const float* p = up.getChannelPointer (ch);
        for (size_t i = 0; i < up.getNumSamples(); ++i)
            mx = juce::jmax (mx, (double) std::abs (p[i]));
    }
    truePkHold = juce::jmax (truePkHold, mx);
    return mx;
}

void MasterMeterProcessor::computeSpectrum()
{
    std::copy (fftFifo.begin(), fftFifo.end(), fftData.begin());
    std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
    window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (fftData.data());

    const float scale = 4.0f / (float) fftSize;
    for (int p = 0; p < specPoints; ++p)
    {
        const double fLo = 20.0 * std::pow (1000.0, ((double) p - 0.5) / (double) (specPoints - 1));
        const double fHi = 20.0 * std::pow (1000.0, ((double) p + 0.5) / (double) (specPoints - 1));
        const int b0 = juce::jlimit (1, fftSize / 2 - 1, (int) std::floor (fLo * (double) fftSize / sr));
        const int b1 = juce::jlimit (1, fftSize / 2 - 1, (int) std::ceil  (fHi * (double) fftSize / sr));

        float m = 0.0f;
        for (int b = b0; b <= b1; ++b)
            m = juce::jmax (m, fftData[(size_t) b]);

        const float db = juce::Decibels::gainToDecibels (m * scale, -100.0f);

        const float oldNow = specNow[(size_t) p].load();
        const float nv = (oldNow <= -99.f || db > oldNow) ? db : oldNow * 0.85f + db * 0.15f;
        specNow[(size_t) p].store (nv);

        const float oldAvg = specAvg[(size_t) p].load();
        specAvg[(size_t) p].store (oldAvg <= -99.f ? db : oldAvg * 0.97f + db * 0.03f);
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
    const int mode = specMode.load (std::memory_order_relaxed);

    double pkL = 0.0, pkR = 0.0;

    for (int i = 0; i < n; ++i)
    {
        const double xl = l[i], xr = r[i];
        const double axl = std::abs (xl), axr = std::abs (xr);

        samplePkHold = juce::jmax (samplePkHold, axl, axr);
        pkL = juce::jmax (pkL, axl);
        pkR = juce::jmax (pkR, axr);

        // Clips (muestras a 0 dBFS o mas); una racha seguida cuenta como uno
        const bool clipping = axl >= 0.99999 || axr >= 0.99999;
        if (clipping && ! inClip)
            clipCount.fetch_add (1);
        inClip = clipping;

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

        // Espectro: mezcla (L+R) o lateral (L-R)
        fftFifo[(size_t) fftIdx++] = (float) (mode == 0 ? mid : side);
        if (fftIdx >= fftSize)
        {
            computeSpectrum();
            fftIdx = 0;
        }
    }

    // True peak en bloques
    double blockTp = 0.0;
    for (int off = 0; off < n; off += maxBlock)
        blockTp = juce::jmax (blockTp, processTruePeak (l + off, r + off, juce::jmin (maxBlock, n - off)));

    const double limGain = juce::Decibels::decibelsToGain ((double) apvts.getRawParameterValue ("tplimit")->load());
    const bool over = blockTp > limGain;
    if (over && ! tpWasOver)
        tpOverCount.fetch_add (1);
    tpWasOver = over;

    // Niveles L/R con caida suave
    const double decay = std::exp (-(double) n / (0.4 * sr));
    envL = juce::jmax (pkL, envL * decay);
    envR = juce::jmax (pkR, envR * decay);
    levelL = envL > 1.0e-6 ? (float) juce::Decibels::gainToDecibels (envL) : -100.f;
    levelR = envR > 1.0e-6 ? (float) juce::Decibels::gainToDecibels (envR) : -100.f;

    // Publicar lecturas
    samplePeakDb = samplePkHold > 1.0e-6 ? (float) juce::Decibels::gainToDecibels (samplePkHold) : -100.f;
    truePeakDb   = truePkHold   > 1.0e-6 ? (float) juce::Decibels::gainToDecibels (truePkHold)   : -100.f;

    const float corr = (float) (sLR / std::sqrt (sLL * sRR + 1.0e-20));
    correlation = corr;
    const bool badPhase = corr < -0.3f;
    if (badPhase && ! phaseWasBad)
        phaseEvents.fetch_add (1);
    phaseWasBad = badPhase;

    width = (float) juce::jmin (1.0, 2.0 * sSS / (sMM + sSS + 1.0e-20));
    balanceDb = (float) juce::jlimit (-12.0, 12.0, 10.0 * std::log10 ((sLL + 1.0e-12) / (sRR + 1.0e-12)));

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
    auto state = apvts.copyState();
    for (int k = 0; k < 4; ++k)
        state.setProperty ("ref" + juce::String (k), (double) bandRef[(size_t) k].load(), nullptr);
    state.setProperty ("preset", uiPreset.load(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void MasterMeterProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
            auto st = apvts.state;
            for (int k = 0; k < 4; ++k)
            {
                const juce::String key = "ref" + juce::String (k);
                if (st.hasProperty (key))
                    bandRef[(size_t) k] = (float) (double) st.getProperty (key);
            }
            if (st.hasProperty ("preset"))
                uiPreset = (int) st.getProperty ("preset");
        }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MasterMeterProcessor();
}
