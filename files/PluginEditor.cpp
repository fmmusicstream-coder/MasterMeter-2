#include "PluginEditor.h"

namespace
{
const juce::Colour kBg (0xff14161a), kPanel (0xff1e2127), kTrack (0xff2a2e36),
                   kText (0xffe6e8eb), kDim (0xff8a919b),
                   kOk (0xff3ecf8e), kWarn (0xfff2c14e), kBad (0xffef5350);

juce::String U (const char* s) { return juce::String::fromUTF8 (s); }
juce::String fmt (float v, int dec = 1) { return v <= -99.f ? juce::String ("--") : juce::String (v, dec); }

float mapX (float v, float lo, float hi, juce::Rectangle<float> r)
{
    return r.getX() + r.getWidth() * juce::jlimit (0.f, 1.f, (v - lo) / (hi - lo));
}

void drawBig (juce::Graphics& g, juce::Rectangle<int> a, const juce::String& title,
              const juce::String& value, juce::Colour c)
{
    g.setColour (kDim);
    g.setFont (11.0f);
    g.drawText (title, a.removeFromTop (16), juce::Justification::left);
    g.setColour (c);
    g.setFont (juce::Font (juce::FontOptions (36.0f, juce::Font::bold)));
    g.drawText (value, a.removeFromTop (46), juce::Justification::left);
}
} // namespace

MasterMeterEditor::MasterMeterEditor (MasterMeterProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    setSize (700, 440);

    auto setup = [this] (juce::Slider& s, const juce::String& suffix)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
        s.setTextValueSuffix (suffix);
        s.setColour (juce::Slider::textBoxTextColourId, kText);
        s.setColour (juce::Slider::textBoxOutlineColourId, kTrack);
        s.setColour (juce::Slider::thumbColourId, kOk);
        addAndMakeVisible (s);
    };
    setup (targetSlider, " LUFS");
    setup (tolSlider, " LU");
    setup (tpSlider, " dBTP");

    targetAtt = std::make_unique<SliderAtt> (proc.apvts, "target", targetSlider);
    tolAtt    = std::make_unique<SliderAtt> (proc.apvts, "tol", tolSlider);
    tpAtt     = std::make_unique<SliderAtt> (proc.apvts, "tplimit", tpSlider);

    resetButton.onClick = [this] { proc.requestReset(); };
    addAndMakeVisible (resetButton);

    startTimerHz (30);
}

void MasterMeterEditor::resized()
{
    auto b = getLocalBounds().reduced (10);
    auto top = b.removeFromTop (150);
    lufsArea = top.removeFromLeft (340);
    top.removeFromLeft (10);
    peakArea = top;
    b.removeFromTop (10);
    auto mid = b.removeFromTop (170);
    scopeArea = mid.removeFromLeft (200);
    mid.removeFromLeft (10);
    bandArea = mid;
    b.removeFromTop (10);
    controlsArea = b;

    auto c = controlsArea.reduced (12, 8);
    resetButton.setBounds (c.removeFromRight (80).withSizeKeepingCentre (80, 28));
    c.removeFromRight (10);
    const int w = c.getWidth() / 3;
    auto col = [&] (juce::Rectangle<int>& cap, juce::Slider& s)
    {
        auto x = c.removeFromLeft (w).reduced (6, 0);
        cap = x.removeFromTop (18);
        s.setBounds (x.removeFromTop (28));
    };
    col (capTarget, targetSlider);
    col (capTol, tolSlider);
    col (capTp, tpSlider);
}

void MasterMeterEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBg);

    const float target = proc.apvts.getRawParameterValue ("target")->load();
    const float tol    = proc.apvts.getRawParameterValue ("tol")->load();
    const float tpLim  = proc.apvts.getRawParameterValue ("tplimit")->load();

    const float st = proc.shortTermLufs.load(), integ = proc.integratedLufs.load(),
                mom = proc.momentaryLufs.load(), tp = proc.truePeakDb.load(),
                sp = proc.samplePeakDb.load(), corr = proc.correlation.load(),
                wd = proc.width.load();

    auto status = [&] (float v) -> juce::Colour
    {
        if (v <= -99.f) return kDim;
        if (v > target + tol) return kBad;
        if (v < target - tol) return kWarn;
        return kOk;
    };

    for (auto* r : { &lufsArea, &peakArea, &scopeArea, &bandArea, &controlsArea })
    {
        g.setColour (kPanel);
        g.fillRoundedRectangle (r->toFloat(), 8.0f);
    }

    // ---- Loudness ----
    {
        auto a = lufsArea.reduced (14, 10);
        auto barArea = a.removeFromBottom (32);
        auto left = a.removeFromLeft (a.getWidth() / 2);
        drawBig (g, left, "CORTO PLAZO (LUFS)", fmt (st), status (st));
        drawBig (g, a, "INTEGRADO (LUFS)", fmt (integ), status (integ));

        g.setColour (kDim);
        g.setFont (11.0f);
        g.drawText (U ("MOMENTÁNEO  ") + fmt (mom) + " LUFS", barArea.removeFromTop (14), juce::Justification::left);
        auto track = barArea.reduced (0, 2).toFloat();
        g.setColour (kTrack);
        g.fillRoundedRectangle (track, 3.0f);
        if (mom > -99.f)
        {
            g.setColour (status (mom));
            g.fillRoundedRectangle (track.withRight (mapX (mom, -40.f, 0.f, track)), 3.0f);
        }
        const float tx = mapX (target, -40.f, 0.f, track);
        g.setColour (kText);
        g.drawLine (tx, track.getY() - 2, tx, track.getBottom() + 2, 1.5f);
    }

    // ---- Picos ----
    {
        auto a = peakArea.reduced (14, 10);
        const bool over = tp > -99.f && (tp > tpLim || tp >= 0.f);
        drawBig (g, a.removeFromTop (66), "TRUE PEAK (dBTP)", fmt (tp), tp <= -99.f ? kDim : (over ? kBad : kOk));
        g.setColour (kDim);
        g.setFont (12.0f);
        g.drawText ("Pico: " + fmt (sp) + " dBFS", a.removeFromTop (20), juce::Justification::left);
        g.drawText (U ("Límite: ") + juce::String (tpLim, 1) + " dBTP", a.removeFromTop (20), juce::Justification::left);
        g.drawText ("Anchura: " + juce::String (juce::roundToInt (wd * 100.f)) + " %", a.removeFromTop (20),
                    juce::Justification::left);
    }

    // ---- Vectorscopio + correlacion ----
    {
        auto a = scopeArea.reduced (10, 8);
        auto corrArea = a.removeFromBottom (28);
        auto sq = a.withSizeKeepingCentre (juce::jmin (a.getWidth(), a.getHeight()),
                                           juce::jmin (a.getWidth(), a.getHeight())).toFloat();
        const float cx = sq.getCentreX(), cy = sq.getCentreY(), rad = sq.getWidth() * 0.5f;

        g.setColour (kTrack);
        g.drawEllipse (sq, 1.0f);
        g.drawLine (cx, sq.getY(), cx, sq.getBottom(), 1.0f);
        g.drawLine (sq.getX(), cy, sq.getRight(), cy, 1.0f);

        g.setColour (kOk.withAlpha (0.55f));
        for (int i = 0; i < MasterMeterProcessor::scopeSize; ++i)
        {
            const float L = proc.scope[(size_t) (i * 2)].load (std::memory_order_relaxed);
            const float R = proc.scope[(size_t) (i * 2 + 1)].load (std::memory_order_relaxed);
            const float x = juce::jlimit (sq.getX(), sq.getRight(), cx + (L - R) * 0.5f * rad);
            const float y = juce::jlimit (sq.getY(), sq.getBottom(), cy - (L + R) * 0.5f * rad);
            g.fillRect (x - 1.0f, y - 1.0f, 2.0f, 2.0f);
        }

        g.setColour (kDim);
        g.setFont (11.0f);
        g.drawText ("CORRELACION  " + juce::String (corr, 2), corrArea.removeFromTop (13), juce::Justification::left);
        auto track = corrArea.reduced (0, 2).toFloat();
        g.setColour (kTrack);
        g.fillRoundedRectangle (track, 3.0f);
        const float px = mapX (corr, -1.f, 1.f, track);
        g.setColour (corr < 0.f ? kBad : kOk);
        g.fillRoundedRectangle (juce::Rectangle<float> (px - 3.0f, track.getY() - 1.0f, 6.0f, track.getHeight() + 2.0f), 2.0f);
    }

    // ---- Balance tonal ----
    {
        // Rangos orientativos de energia relativa por banda (dB). Ajustalos a tu gusto/genero.
        struct Band { const char* name; float lo, hi; };
        static const Band bands[4] = {
            { "Graves  <150 Hz",        -5.f,  -1.5f },
            { "Medios  150-1.5k",       -8.f,  -4.f  },
            { "Med. altos  1.5k-6k",   -15.f,  -9.f  },
            { "Brillo  >6 kHz",        -26.f, -17.f  } };

        auto a = bandArea.reduced (14, 10);
        g.setColour (kDim);
        g.setFont (11.0f);
        g.drawText ("BALANCE TONAL (energia relativa, dB)", a.removeFromTop (16), juce::Justification::left);
        const int rowH = a.getHeight() / 4;
        for (int k = 0; k < 4; ++k)
        {
            auto row = a.removeFromTop (rowH);
            auto lab = row.removeFromLeft (130);
            g.setColour (kText);
            g.setFont (12.0f);
            g.drawText (bands[k].name, lab, juce::Justification::centredLeft);

            auto track = row.reduced (0, 10).toFloat();
            g.setColour (kTrack);
            g.fillRoundedRectangle (track, 3.0f);

            const float x0 = mapX (bands[k].lo, -30.f, 0.f, track), x1 = mapX (bands[k].hi, -30.f, 0.f, track);
            g.setColour (kDim.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float> (x0, track.getY(), x1 - x0, track.getHeight()));

            const float v = proc.bandDb[(size_t) k].load();
            if (v > -99.f)
            {
                const bool inRange = v >= bands[k].lo && v <= bands[k].hi;
                g.setColour (inRange ? kOk : kWarn);
                g.fillRoundedRectangle (track.withRight (mapX (v, -30.f, 0.f, track)).reduced (0, 3), 2.0f);
            }
        }
    }

    // ---- Controles ----
    g.setColour (kDim);
    g.setFont (11.0f);
    g.drawText ("OBJETIVO", capTarget, juce::Justification::left);
    g.drawText ("TOLERANCIA", capTol, juce::Justification::left);
    g.drawText ("LIMITE TRUE PEAK", capTp, juce::Justification::left);
}
