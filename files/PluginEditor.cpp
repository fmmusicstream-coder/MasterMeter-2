#include "PluginEditor.h"

namespace
{
const juce::Colour kBg (0xff0a0b0e), kPanel (0xff111318), kLine (0xff3b1a21), kGrid (0xff2a2e38),
                   kText (0xfff0f1f4), kDim (0xff868c98), kAccent (0xffe5384f),
                   kOk (0xff2fd1a0), kWarn (0xfff5b942), kTrack (0xff1b1e26);

// Las referencias tonales (dB relativos por banda) viven en el procesador y cambian con el preset.
// Valores base y de cada genero: ver applyPreset(). Bandas: 20-120 Hz, 120-2k, 2k-7.5k, 7.5k-20k.
const float kBandTol = 4.0f;

juce::Font F (float h, bool bold = false)
{
    return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain));
}

juce::String fmt (float v, int dec = 1)
{
    return v <= -99.0f ? juce::String ("--") : juce::String (v, dec);
}

float mapRange (float v, float lo, float hi, float a, float b)
{
    return a + (b - a) * juce::jlimit (0.0f, 1.0f, (v - lo) / (hi - lo));
}

void drawPanelBox (juce::Graphics& g, juce::Rectangle<int> r)
{
    g.setColour (kPanel);
    g.fillRoundedRectangle (r.toFloat(), 8.0f);
    g.setColour (kLine);
    g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 8.0f, 1.0f);
}

void drawTitle (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& t)
{
    g.setColour (kText);
    g.setFont (F (11.0f, true));
    g.drawText (t, r, juce::Justification::centredLeft);
}

void drawCenterBar (juce::Graphics& g, juce::Rectangle<float> t, float v, float range, juce::Colour c)
{
    g.setColour (kTrack);
    g.fillRoundedRectangle (t, 3.0f);
    const float cx = t.getCentreX();
    const float x = mapRange (v, -range, range, t.getX(), t.getRight());
    g.setColour (c);
    g.fillRect (juce::Rectangle<float> (juce::jmin (cx, x), t.getY(), std::abs (x - cx), t.getHeight()));
    g.setColour (kDim);
    g.drawLine (cx, t.getY() - 2.0f, cx, t.getBottom() + 2.0f, 1.0f);
}

void drawSegMeter (juce::Graphics& g, juce::Rectangle<float> r, float db, float limitDb)
{
    const int n = 48;
    const float segW = r.getWidth() / (float) n;
    for (int i = 0; i < n; ++i)
    {
        const float segDb = -60.0f + 60.0f * (float) (i + 1) / (float) n;
        juce::Colour c = segDb < -12.0f ? kOk : (segDb < -6.0f ? kWarn : kAccent);
        const bool lit = db > -99.0f && db >= segDb;
        g.setColour (lit ? c : c.withAlpha (0.16f));
        g.fillRect (r.getX() + (float) i * segW + 0.5f, r.getY(), segW - 1.0f, r.getHeight());
    }
    const float lx = mapRange (limitDb, -60.0f, 0.0f, r.getX(), r.getRight());
    g.setColour (kText);
    g.drawLine (lx, r.getY() - 2.0f, lx, r.getBottom() + 2.0f, 1.5f);
}

void drawGonio (juce::Graphics& g, juce::Rectangle<int> r, const MasterMeterProcessor& p)
{
    const auto rf = r.toFloat();
    const float rad = juce::jmin (rf.getWidth() * 0.5f - 2.0f, rf.getHeight() - 4.0f);
    const float cx = rf.getCentreX(), cy = rf.getBottom() - 2.0f;

    juce::Path arc;
    arc.addCentredArc (cx, cy, rad, rad, 0.0f, -juce::MathConstants<float>::halfPi,
                       juce::MathConstants<float>::halfPi, true);
    g.setColour (kGrid);
    g.strokePath (arc, juce::PathStrokeType (1.0f));
    g.drawLine (cx - rad, cy, cx + rad, cy, 1.0f);
    g.drawLine (cx, cy, cx, cy - rad, 1.0f);
    g.drawLine (cx, cy, cx + rad * 0.7071f, cy - rad * 0.7071f, 1.0f);
    g.drawLine (cx, cy, cx - rad * 0.7071f, cy - rad * 0.7071f, 1.0f);

    g.setColour (kDim);
    g.setFont (F (9.0f));
    g.drawText ("L", (int) (cx - rad) - 2, (int) cy - 10, 12, 10, juce::Justification::centred);
    g.drawText ("R", (int) (cx + rad) - 10, (int) cy - 10, 12, 10, juce::Justification::centred);

    g.setColour (kAccent.withAlpha (0.7f));
    for (int i = 0; i < MasterMeterProcessor::scopeSize; ++i)
    {
        const float L = p.scope[(size_t) (i * 2)].load (std::memory_order_relaxed);
        const float R = p.scope[(size_t) (i * 2 + 1)].load (std::memory_order_relaxed);
        float dx = (L - R) * 0.5f * rad;
        float dy = std::abs (L + R) * 0.5f * rad;
        const float len = std::sqrt (dx * dx + dy * dy);
        if (len > rad) { dx *= rad / len; dy *= rad / len; }
        g.fillRect (cx + dx - 1.0f, cy - dy - 1.0f, 2.0f, 2.0f);
    }
}

struct LoudLayout { juce::Rectangle<int> title, big, integ, meta, bar, psr, mom; };
LoudLayout loudLayout (juce::Rectangle<int> panel)
{
    auto a = panel.reduced (12, 10);
    LoudLayout L;
    L.title = a.removeFromTop (18);  a.removeFromTop (6);
    L.big   = a.removeFromTop (52);
    L.integ = a.removeFromTop (30);  a.removeFromTop (6);
    L.meta  = a.removeFromTop (24);  a.removeFromTop (8);
    L.bar   = a.removeFromTop (30);  a.removeFromTop (6);
    L.psr   = a.removeFromTop (22);
    L.mom   = a.removeFromTop (22);
    return L;
}

struct PeakLayout { juce::Rectangle<int> title, vals, limit, mL, mR, scale; };
PeakLayout peakLayout (juce::Rectangle<int> panel)
{
    auto a = panel.reduced (12, 10);
    PeakLayout L;
    L.title = a.removeFromTop (18);  a.removeFromTop (6);
    L.vals  = a.removeFromTop (58);  a.removeFromTop (6);
    L.limit = a.removeFromTop (24);  a.removeFromTop (10);
    L.mL    = a.removeFromTop (22);  a.removeFromTop (6);
    L.mR    = a.removeFromTop (22);  a.removeFromTop (4);
    L.scale = a.removeFromTop (14);
    return L;
}
} // namespace

// ---------------------------------------------------------------------------

MasterMeterEditor::MasterMeterEditor (MasterMeterProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    view = juce::jlimit (0, 2, proc.uiView.load());
    lang = juce::jlimit (0, 1, proc.uiLang.load());

    // Estilo oscuro propio (no toca el estilo global del host)
    lnf.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff171a21));
    lnf.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff4a1620));
    lnf.setColour (juce::TextButton::textColourOffId, kDim);
    lnf.setColour (juce::TextButton::textColourOnId, kText);
    lnf.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff171a21));
    lnf.setColour (juce::ComboBox::textColourId, kText);
    lnf.setColour (juce::ComboBox::outlineColourId, kLine);
    lnf.setColour (juce::ComboBox::arrowColourId, kDim);
    lnf.setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff171a21));
    lnf.setColour (juce::PopupMenu::textColourId, kText);
    lnf.setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff4a1620));
    lnf.setColour (juce::PopupMenu::highlightedTextColourId, kText);
    setLookAndFeel (&lnf);

    presetBox.addItem ("Preset: --", 1);
    presetBox.addSectionHeading ("PLATAFORMAS / PLATFORMS");
    presetBox.addItem ("Spotify (-14)", 2);
    presetBox.addItem ("YouTube (-14)", 3);
    presetBox.addItem ("Apple Music (-16)", 4);
    presetBox.addItem ("Club / Loud (-8)", 5);
    presetBox.addItem ("TV EBU R128 (-23)", 6);
    presetBox.addItem ("Podcast (-16)", 7);
    presetBox.addSectionHeading (juce::String::fromUTF8 ("G\xC3\x89NEROS / GENRES"));
    presetBox.addItem ("Pop", 8);
    presetBox.addItem ("Hip-Hop / Trap", 9);
    presetBox.addItem (juce::String::fromUTF8 ("Reggaet\xC3\xB3n"), 10);
    presetBox.addItem ("Latino / Salsa", 11);
    presetBox.addItem ("EDM", 12);
    presetBox.addItem ("Rock", 13);
    presetBox.addItem ("R&B", 14);
    presetBox.addItem (juce::String::fromUTF8 ("Ac\xC3\xBAstico / Folk"), 15);
    presetBox.addItem ("Jazz", 16);
    presetBox.addItem (juce::String::fromUTF8 ("Cl\xC3\xA1sica / Classical"), 17);
    presetBox.setSelectedId (juce::jmax (1, proc.uiPreset.load()), juce::dontSendNotification);
    presetBox.onChange = [this] { applyPreset (presetBox.getSelectedId()); };
    addAndMakeVisible (presetBox);

    for (int i = 0; i < 3; ++i)
    {
        viewBtn[i].setClickingTogglesState (true);
        viewBtn[i].setRadioGroupId (101);
        viewBtn[i].onClick = [this, i] { setView (i); };
        addAndMakeVisible (viewBtn[i]);
    }
    for (int i = 0; i < 2; ++i)
    {
        langBtn[i].setClickingTogglesState (true);
        langBtn[i].setRadioGroupId (102);
        langBtn[i].onClick = [this, i] { setLang (i); };
        addAndMakeVisible (langBtn[i]);

        specBtn[i].setClickingTogglesState (true);
        specBtn[i].setRadioGroupId (103);
        specBtn[i].onClick = [this, i] { proc.specMode = i; };
        addChildComponent (specBtn[i]);
    }

    resetBtn.onClick = [this] { proc.requestReset(); };
    addAndMakeVisible (resetBtn);
    historyBtn.onClick = [this] { historyOpen = ! historyOpen; repaint(); };
    addAndMakeVisible (historyBtn);

    auto initBar = [this] (juce::Slider& s)
    {
        s.setSliderStyle (juce::Slider::LinearBar);
        s.setColour (juce::Slider::trackColourId, kAccent.withAlpha (0.30f));
        s.setColour (juce::Slider::backgroundColourId, juce::Colour (0xff0a0b0e));
        s.setColour (juce::Slider::textBoxTextColourId, kText);
        s.setColour (juce::Slider::textBoxOutlineColourId, kLine);
        s.valueFromTextFunction = [] (const juce::String& t)
        {
            return t.retainCharacters ("-0123456789.").getDoubleValue();
        };
        addChildComponent (s);
    };
    initBar (targetS);
    initBar (tolS);
    initBar (tpS);
    targetS.textFromValueFunction = [] (double v) { return juce::String (v, 1); };
    tolS.textFromValueFunction    = [] (double v) { return juce::String::fromUTF8 ("\xC2\xB1") + juce::String (v, 1); };
    tpS.textFromValueFunction     = [] (double v) { return juce::String (v, 1); };

    targetAtt = std::make_unique<SliderAtt> (proc.apvts, "target", targetS);
    tolAtt    = std::make_unique<SliderAtt> (proc.apvts, "tol", tolS);
    tpAtt     = std::make_unique<SliderAtt> (proc.apvts, "tplimit", tpS);

    langBtn[lang].setToggleState (true, juce::dontSendNotification);
    specBtn[juce::jlimit (0, 1, proc.specMode.load())].setToggleState (true, juce::dontSendNotification);
    refreshTexts();
    viewBtn[view].setToggleState (true, juce::dontSendNotification);
    setView (view);

    startTimerHz (30);
}

MasterMeterEditor::~MasterMeterEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

juce::String MasterMeterEditor::tr (const char* es, const char* en) const
{
    return juce::String::fromUTF8 (lang == 0 ? es : en);
}

void MasterMeterEditor::refreshTexts()
{
    viewBtn[0].setButtonText ("MINIMAL");
    viewBtn[1].setButtonText (tr ("EST\xC3\x81NDAR", "STANDARD"));
    viewBtn[2].setButtonText (tr ("PRECISI\xC3\x93N", "PRECISION"));
    langBtn[0].setButtonText ("ES");
    langBtn[1].setButtonText ("EN");
    resetBtn.setButtonText (tr ("REINICIAR", "RESET"));
    historyBtn.setButtonText (tr ("HISTORIAL", "HISTORY"));
    specBtn[0].setButtonText (tr ("MEZCLA", "MIX"));
    specBtn[1].setButtonText (tr ("LATERAL", "SIDE"));
}

void MasterMeterEditor::setLang (int l)
{
    lang = l;
    proc.uiLang = l;
    refreshTexts();
    repaint();
}

void MasterMeterEditor::setView (int v)
{
    view = juce::jlimit (0, 2, v);
    proc.uiView = view;
    targetS.setVisible (view > 0);
    tolS.setVisible (view > 0);
    tpS.setVisible (view > 0);
    specBtn[0].setVisible (view == 2);
    specBtn[1].setVisible (view == 2);
    const int h = view == 0 ? 246 : (view == 1 ? 366 : 626);
    setSize (1000, h);
    resized();
    repaint();
}

void MasterMeterEditor::applyPreset (int id)
{
    // objetivo (LUFS), tolerancia (LU), limite true peak (dBTP), referencia tonal por banda (dB relativos).
    // Los valores de genero son puntos de partida orientativos: ajustalos a tu oido y a tu catalogo.
    struct P { float target, tol, tp; float ref[4]; };
    static const P presets[] = {
        // ---- Plataformas (2..7): referencia tonal neutra
        { -14.f, 1.0f, -1.f, { -3.8f, -3.2f, -14.0f, -23.5f } },  // 2  Spotify
        { -14.f, 1.0f, -1.f, { -3.8f, -3.2f, -14.0f, -23.5f } },  // 3  YouTube
        { -16.f, 1.0f, -1.f, { -3.8f, -3.2f, -14.0f, -23.5f } },  // 4  Apple Music
        {  -8.f, 1.0f, -1.f, { -3.8f, -3.2f, -14.0f, -23.5f } },  // 5  Club / Loud
        { -23.f, 1.0f, -1.f, { -3.8f, -3.2f, -14.0f, -23.5f } },  // 6  TV EBU R128
        { -16.f, 1.0f, -1.f, { -3.8f, -3.2f, -14.0f, -23.5f } },  // 7  Podcast
        // ---- Generos (8..17)
        {  -9.f, 1.5f, -1.f, { -4.5f, -2.8f, -13.0f, -22.0f } },  // 8  Pop
        {  -8.f, 1.5f, -1.f, { -2.8f, -4.2f, -15.5f, -25.0f } },  // 9  Hip-Hop / Trap
        { -7.5f, 1.5f, -1.f, { -2.8f, -4.2f, -15.0f, -24.5f } },  // 10 Reggaeton
        { -10.f, 1.5f, -1.f, { -5.0f, -2.5f, -12.5f, -22.0f } },  // 11 Latino / Salsa
        {  -7.f, 1.5f, -1.f, { -3.0f, -4.0f, -14.0f, -22.0f } },  // 12 EDM
        {  -9.f, 1.5f, -1.f, { -5.5f, -2.0f, -11.5f, -21.0f } },  // 13 Rock
        { -10.f, 1.5f, -1.f, { -3.4f, -3.6f, -14.5f, -24.0f } },  // 14 R&B
        { -13.f, 2.0f, -1.f, { -7.5f, -1.5f, -12.0f, -21.0f } },  // 15 Acustico / Folk
        { -15.f, 2.0f, -1.f, { -6.5f, -1.7f, -13.5f, -24.0f } },  // 16 Jazz
        { -20.f, 2.0f, -1.f, { -8.0f, -1.3f, -14.0f, -24.0f } }   // 17 Clasica
    };
    if (id < 2 || id > 17) return;
    const auto& p = presets[id - 2];
    proc.uiPreset = id;
    for (size_t k = 0; k < 4; ++k)
        proc.bandRef[k] = p.ref[k];

    auto setP = [this] (const char* pid, float v)
    {
        if (auto* prm = proc.apvts.getParameter (pid))
            prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    };
    setP ("target", p.target);
    setP ("tol", p.tol);
    setP ("tplimit", p.tp);
}

void MasterMeterEditor::resized()
{
    const int W = getWidth();
    rHeader = juce::Rectangle<int> (0, 0, W, 48);
    const int inner = W - 20;
    int y = 58;

    if (view == 0)
    {
        rBody = juce::Rectangle<int> (10, y, inner, 130);
        y += 140;
        rFooter = juce::Rectangle<int> (10, y, inner, 38);
    }
    else
    {
        rLoud   = juce::Rectangle<int> (10, y, 235, 250);
        rPeaks  = juce::Rectangle<int> (255, y, 235, 250);
        rStereo = juce::Rectangle<int> (500, y, 235, 250);
        rTonal  = juce::Rectangle<int> (745, y, W - 755, 250);
        y += 260;
        rFooter = juce::Rectangle<int> (10, y, inner, 38);
        y += 48;
        rSpec   = juce::Rectangle<int> (10, y, inner, 250);
    }

    auto h = rHeader.reduced (14, 9);
    resetBtn.setBounds (h.removeFromRight (90));
    h.removeFromRight (8);
    langBtn[1].setBounds (h.removeFromRight (40));
    h.removeFromRight (4);
    langBtn[0].setBounds (h.removeFromRight (40));
    h.removeFromRight (14);
    viewBtn[2].setBounds (h.removeFromRight (100));
    viewBtn[1].setBounds (h.removeFromRight (100));
    viewBtn[0].setBounds (h.removeFromRight (100));
    h.removeFromLeft (200);
    presetBox.setBounds (h.removeFromLeft (220));

    historyBtn.setBounds (rFooter.getRight() - 124, rFooter.getY() + 7, 110, 24);

    if (view > 0)
    {
        auto L = loudLayout (rLoud);
        auto m = L.meta;
        m.removeFromLeft (46);
        targetS.setBounds (m.removeFromLeft (62));
        m.removeFromLeft (6);
        tolS.setBounds (m.removeFromLeft (56));

        auto P = peakLayout (rPeaks);
        auto lr = P.limit;
        lr.removeFromLeft (78);
        tpS.setBounds (lr.removeFromLeft (56));
    }
    if (view == 2)
    {
        auto a = rSpec.reduced (12, 10);
        auto bottom = a.removeFromBottom (30);
        specBtn[0].setBounds (bottom.removeFromLeft (84).reduced (0, 3));
        bottom.removeFromLeft (6);
        specBtn[1].setBounds (bottom.removeFromLeft (84).reduced (0, 3));
    }
}

// ---------------------------------------------------------------------------

void MasterMeterEditor::drawLoudness (juce::Graphics& g, juce::Rectangle<int> r, bool full)
{
    const float target = proc.apvts.getRawParameterValue ("target")->load();
    const float tol    = proc.apvts.getRawParameterValue ("tol")->load();
    const float st = proc.shortTermLufs.load(), integ = proc.integratedLufs.load(),
                mom = proc.momentaryLufs.load(), tpMax = proc.truePeakDb.load();

    juce::Colour sc = kDim;
    juce::String status = "--";
    if (st > -99.f)
    {
        if (st > target + tol)      { sc = kAccent; status = tr ("ALTO", "HIGH"); }
        else if (st < target - tol) { sc = kWarn;   status = tr ("BAJO", "LOW"); }
        else                        { sc = kOk;     status = "OK"; }
    }

    if (! full)
    {
        auto a = r;
        auto lab = a.removeFromBottom (20);
        g.setColour (sc);
        g.setFont (F (60.0f, true));
        g.drawText (fmt (st), a, juce::Justification::centredLeft);
        g.setColour (kDim);
        g.setFont (F (11.0f, true));
        g.drawText (tr ("LUFS S  \xC2\xB7  CORTO PLAZO", "LUFS S  \xC2\xB7  SHORT TERM"), lab, juce::Justification::centredLeft);
        return;
    }

    drawPanelBox (g, r);
    auto L = loudLayout (r);
    drawTitle (g, L.title, tr ("LOUDNESS / DIN\xC3\x81MICA", "LOUDNESS / DYNAMICS"));

    // Corto plazo
    {
        auto big = L.big;
        auto left = big.removeFromLeft (140);
        g.setColour (sc);
        g.setFont (F (40.0f, true));
        g.drawText (fmt (st), left, juce::Justification::centredLeft);
        g.setColour (kText);
        g.setFont (F (12.0f, true));
        g.drawText ("LUFS S", big.removeFromTop (26), juce::Justification::bottomLeft);
        g.setColour (kDim);
        g.setFont (F (9.0f));
        g.drawText ("SHORT TERM", big, juce::Justification::topLeft);
    }
    // Integrado
    {
        auto row = L.integ;
        auto left = row.removeFromLeft (110);
        g.setColour (kText);
        g.setFont (F (24.0f, true));
        g.drawText (fmt (integ), left, juce::Justification::centredLeft);
        g.setFont (F (12.0f, true));
        g.drawText ("LUFS I", row, juce::Justification::centredLeft);
    }
    // Meta + estado
    {
        auto m = L.meta;
        g.setColour (kDim);
        g.setFont (F (11.0f, true));
        g.drawText (tr ("META", "TARGET"), m.removeFromLeft (46), juce::Justification::centredLeft);
        m.removeFromLeft (62 + 6 + 56 + 8);
        g.setColour (sc);
        g.setFont (F (11.0f, true));
        g.drawText (status, m, juce::Justification::centredLeft);
    }
    // Barra de objetivo
    {
        auto track = L.bar.reduced (0, 6).removeFromTop (12).toFloat();
        const float lo = -30.0f, hi = 0.0f;
        g.setColour (kTrack);
        g.fillRoundedRectangle (track, 3.0f);

        const float x0 = mapRange (target - tol, lo, hi, track.getX(), track.getRight());
        const float x1 = mapRange (target + tol, lo, hi, track.getX(), track.getRight());
        juce::Rectangle<float> win (x0, track.getY(), juce::jmax (2.0f, x1 - x0), track.getHeight());
        g.setColour (kOk.withAlpha (0.25f));
        g.fillRect (win);
        g.setColour (kOk);
        g.drawRect (win, 1.0f);

        if (st > -99.f)
        {
            const float x = mapRange (st, lo, hi, track.getX(), track.getRight());
            g.setColour (sc);
            g.fillRect (x - 1.5f, track.getY() - 3.0f, 3.0f, track.getHeight() + 6.0f);
        }
        g.setColour (kDim);
        g.setFont (F (9.0f));
        for (int v = -30; v <= 0; v += 10)
        {
            const float x = mapRange ((float) v, lo, hi, track.getX(), track.getRight());
            g.drawText (juce::String (v), (int) x - 14, (int) track.getBottom() + 1, 28, 12, juce::Justification::centred);
        }
    }
    // PSR
    {
        auto row = L.psr;
        g.setColour (kDim);
        g.setFont (F (11.0f, true));
        g.drawText ("PSR", row.removeFromLeft (40), juce::Justification::centredLeft);
        const bool ok = st > -99.f && tpMax > -99.f;
        const float psr = tpMax - st;
        g.setColour (kText);
        g.drawText (ok ? juce::String (psr, 1) + " dB" : juce::String ("--"), row.removeFromLeft (70), juce::Justification::centredLeft);
        auto bar = row.reduced (0, 6).toFloat();
        g.setColour (kTrack);
        g.fillRoundedRectangle (bar, 3.0f);
        if (ok)
        {
            g.setColour (psr < 8.0f ? kWarn : kOk);
            g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, psr / 24.0f)), 3.0f);
        }
    }
    // Momentaneo
    {
        auto row = L.mom;
        g.setColour (kDim);
        g.setFont (F (11.0f, true));
        g.drawText (tr ("MOMENT\xC3\x81NEO", "MOMENTARY"), row.removeFromLeft (100), juce::Justification::centredLeft);
        g.setColour (kText);
        g.drawText (fmt (mom) + " LUFS", row, juce::Justification::centredLeft);
    }
}

void MasterMeterEditor::drawPeaks (juce::Graphics& g, juce::Rectangle<int> r, bool full)
{
    const float sp = proc.samplePeakDb.load(), tp = proc.truePeakDb.load();
    const float limit = proc.apvts.getRawParameterValue ("tplimit")->load();
    const int clips = proc.clipCount.load();
    const bool tpOver = tp > -99.f && (tp > limit || tp >= 0.0f);

    auto drawVals = [&] (juce::Rectangle<int> area, float big)
    {
        auto left = area.removeFromLeft (area.getWidth() / 2);
        auto col = [&] (juce::Rectangle<int> c, const juce::String& label, const juce::String& v,
                        const juce::String& unit, juce::Colour colour)
        {
            g.setColour (kDim);
            g.setFont (F (10.0f, true));
            g.drawText (label, c.removeFromTop (14), juce::Justification::centredLeft);
            g.setColour (colour);
            g.setFont (F (big, true));
            g.drawText (v, c.removeFromTop ((int) big + 8), juce::Justification::centredLeft);
            g.setColour (kDim);
            g.setFont (F (10.0f));
            g.drawText (unit, c, juce::Justification::centredLeft);
        };
        col (left, "PEAK MAX", fmt (sp), "dBFS", sp > -0.01f ? kAccent : kText);
        col (area, "TRUE PEAK", fmt (tp), "dBTP", tpOver ? kAccent : kText);
    };

    if (! full)
    {
        drawVals (r.withTrimmedTop (10), 30.0f);
        return;
    }

    drawPanelBox (g, r);
    auto L = peakLayout (r);
    drawTitle (g, L.title, tr ("PICOS", "PEAKS"));
    drawVals (L.vals, 24.0f);

    // Limite y clips
    {
        auto row = L.limit;
        g.setColour (kDim);
        g.setFont (F (11.0f, true));
        g.drawText (tr ("L\xC3\x8DMITE TP", "TP LIMIT"), row.removeFromLeft (78), juce::Justification::centredLeft);
        row.removeFromLeft (56 + 10);
        g.drawText ("CLIPS", row.removeFromLeft (44), juce::Justification::centredLeft);
        g.setColour (clips > 0 ? kAccent : kText);
        g.drawText (juce::String (clips), row, juce::Justification::centredLeft);
    }
    // Medidores L / R
    auto meter = [&] (juce::Rectangle<int> row, const char* name, float db)
    {
        g.setColour (kDim);
        g.setFont (F (10.0f, true));
        g.drawText (name, row.removeFromLeft (14), juce::Justification::centredLeft);
        drawSegMeter (g, row.toFloat().reduced (0.0f, 3.0f), db, limit);
    };
    meter (L.mL, "L", proc.levelL.load());
    meter (L.mR, "R", proc.levelR.load());

    g.setColour (kDim);
    g.setFont (F (9.0f));
    auto sc = L.scale;
    sc.removeFromLeft (14);
    const auto scf = sc.toFloat();
    const int ticks[] = { -60, -24, -12, -6, 0 };
    for (int t : ticks)
    {
        const float x = mapRange ((float) t, -60.0f, 0.0f, scf.getX(), scf.getRight());
        g.drawText (juce::String (t), (int) x - 14, sc.getY(), 28, sc.getHeight(), juce::Justification::centred);
    }
}

void MasterMeterEditor::drawStereo (juce::Graphics& g, juce::Rectangle<int> r, bool full)
{
    const float corr = proc.correlation.load(), wd = proc.width.load(), bal = proc.balanceDb.load();

    auto corrBar = [&] (juce::Rectangle<int> area)
    {
        g.setColour (kDim);
        g.setFont (F (10.0f, true));
        auto head = area.removeFromTop (14);
        g.drawText (tr ("CORRELACI\xC3\x93N", "CORRELATION"), head, juce::Justification::centredLeft);
        g.setColour (corr < 0.0f ? kAccent : kText);
        g.drawText ((corr > 0.0f ? "+" : "") + juce::String (corr, 2), head, juce::Justification::centredRight);
        drawCenterBar (g, area.reduced (0, 2).toFloat(), corr, 1.0f, corr < 0.0f ? kAccent : kOk);
    };

    if (! full)
    {
        auto a = r;
        auto gon = a.removeFromTop (78);
        drawGonio (g, gon.withSizeKeepingCentre (juce::jmin (gon.getWidth(), 150), gon.getHeight()), proc);
        a.removeFromTop (6);
        corrBar (a.removeFromTop (26));
        return;
    }

    drawPanelBox (g, r);
    auto a = r.reduced (12, 10);
    drawTitle (g, a.removeFromTop (18), tr ("CAMPO EST\xC3\x89REO", "STEREO FIELD"));
    a.removeFromTop (6);
    auto gon = a.removeFromTop (96);
    drawGonio (g, gon.withSizeKeepingCentre (juce::jmin (gon.getWidth(), 190), gon.getHeight()), proc);
    a.removeFromTop (10);

    // Anchura
    {
        auto row = a.removeFromTop (26);
        auto head = row.removeFromTop (14);
        g.setColour (kDim);
        g.setFont (F (10.0f, true));
        g.drawText (tr ("ANCHURA", "WIDTH"), head, juce::Justification::centredLeft);
        g.setColour (kText);
        g.drawText (juce::String (juce::roundToInt (wd * 100.0f)) + " %", head, juce::Justification::centredRight);
        auto t = row.reduced (0, 2).toFloat();
        g.setColour (kTrack);
        g.fillRoundedRectangle (t, 3.0f);
        g.setColour (kOk);
        g.fillRoundedRectangle (t.withWidth (t.getWidth() * wd), 3.0f);
    }
    a.removeFromTop (8);
    // Balance
    {
        auto row = a.removeFromTop (26);
        auto head = row.removeFromTop (14);
        g.setColour (kDim);
        g.setFont (F (10.0f, true));
        g.drawText ("BALANCE L/R", head, juce::Justification::centredLeft);
        g.setColour (kText);
        g.drawText (juce::String (std::abs (bal), 1) + " dB " + (std::abs (bal) < 0.05f ? "" : (bal > 0.0f ? "L" : "R")),
                    head, juce::Justification::centredRight);
        drawCenterBar (g, row.reduced (0, 2).toFloat(), bal, 6.0f, kOk);
    }
    a.removeFromTop (8);
    corrBar (a.removeFromTop (26));
}

void MasterMeterEditor::drawTonal (juce::Graphics& g, juce::Rectangle<int> r, bool full)
{
    juce::Rectangle<int> cols = r, rec;
    if (full)
    {
        drawPanelBox (g, r);
        auto in = r.reduced (12, 10);
        drawTitle (g, in.removeFromTop (18), tr ("BALANCE TONAL", "TONAL BALANCE"));
        in.removeFromTop (6);
        cols = in.removeFromTop (150);
        in.removeFromTop (8);
        rec = in.removeFromTop (26);
    }

    const juce::String namesEs[4] = { "GRAVES", "MEDIOS", "M. ALTOS", "BRILLO" };
    const juce::String namesEn[4] = { "LOWS", "MIDS", "HI MIDS", "HIGHS" };
    const char* ranges[4] = { "20\xE2\x80\x93" "120 Hz", "120 Hz\xE2\x80\x93" "2 kHz",
                              "2\xE2\x80\x93" "7.5 kHz", "7.5\xE2\x80\x93" "20 kHz" };

    const int cw = cols.getWidth() / 4;
    int worstIdx = -1;
    float worst = 0.0f;

    for (int k = 0; k < 4; ++k)
    {
        auto c = cols.removeFromLeft (cw);
        const float v = proc.bandDb[(size_t) k].load();
        const bool valid = v > -99.0f;
        const float dev = valid ? v - proc.bandRef[(size_t) k].load() : 0.0f;
        const bool out = valid && std::abs (dev) > kBandTol;
        if (out && std::abs (dev) > worst) { worst = std::abs (dev); worstIdx = k; }

        g.setColour (out ? kAccent : kText);
        g.setFont (F (10.0f, true));
        g.drawText (lang == 0 ? namesEs[k] : namesEn[k], c.removeFromTop (14), juce::Justification::centred);

        const int extra = full ? 40 : 16;
        auto barArea = c.removeFromTop (c.getHeight() - extra).reduced (cw / 4, 3);
        const auto br = barArea.toFloat();
        g.setColour (kTrack);
        g.fillRect (br);
        g.setColour (out ? kAccent : kGrid);
        g.drawRect (br, 1.0f);
        const float cy = br.getCentreY();
        if (valid)
        {
            const float y = mapRange (dev, -12.0f, 12.0f, br.getBottom(), br.getY());
            g.setColour (out ? kAccent : kOk);
            g.fillRect (juce::Rectangle<float> (br.getX() + 3.0f, juce::jmin (cy, y), br.getWidth() - 6.0f, std::abs (y - cy)));
        }
        g.setColour (kDim);
        g.drawLine (br.getX() - 4.0f, cy, br.getRight() + 4.0f, cy, 1.0f);

        g.setColour (kText);
        g.setFont (F (11.0f, true));
        g.drawText (valid ? juce::String (dev > 0.0f ? "+" : "") + juce::String (dev, 1) + " dB" : juce::String ("--"),
                    c.removeFromTop (16), juce::Justification::centred);
        if (full)
        {
            g.setColour (kDim);
            g.setFont (F (9.0f));
            g.drawText ("VS REF", c.removeFromTop (12), juce::Justification::centred);
            g.drawText (juce::String::fromUTF8 (ranges[k]), c.removeFromTop (12), juce::Justification::centred);
        }
    }

    if (full)
    {
        const bool bad = worstIdx >= 0;
        g.setColour (bad ? kAccent : kOk);
        g.drawRoundedRectangle (rec.toFloat().reduced (0.5f), 4.0f, 1.0f);
        g.setFont (F (11.0f, true));
        const juce::String txt = bad ? (tr ("REVISAR ", "CHECK ") + (lang == 0 ? namesEs[worstIdx] : namesEn[worstIdx]))
                                     : tr ("BALANCE OK", "BALANCE OK");
        g.drawText (txt, rec, juce::Justification::centred);
    }
}

void MasterMeterEditor::drawSpectrum (juce::Graphics& g, juce::Rectangle<int> r)
{
    drawPanelBox (g, r);
    auto a = r.reduced (12, 10);
    auto head = a.removeFromTop (18);
    drawTitle (g, head, tr ("ESPECTRO", "SPECTRUM"));

    // Leyenda
    {
        g.setFont (F (10.0f));
        const float ly = (float) head.getCentreY();
        const float rx = (float) head.getRight();
        g.setColour (kAccent);
        g.fillRect (rx - 190.0f, ly - 1.0f, 18.0f, 2.0f);
        g.setColour (kDim);
        g.drawText (tr ("Espectro", "Spectrum"), (int) rx - 168, head.getY(), 70, head.getHeight(), juce::Justification::centredLeft);
        g.setColour (kText);
        g.fillRect (rx - 96.0f, ly - 1.0f, 18.0f, 2.0f);
        g.setColour (kDim);
        g.drawText (tr ("Promedio", "Average"), (int) rx - 74, head.getY(), 74, head.getHeight(), juce::Justification::centredLeft);
    }

    a.removeFromBottom (30); // espacio para los botones de modo
    auto outer = a;
    outer.removeFromLeft (30);
    outer.removeFromBottom (14);
    const auto plot = outer.toFloat();

    g.setColour (juce::Colour (0xff07080a));
    g.fillRect (plot);

    auto xOf = [&] (float f) { return plot.getX() + plot.getWidth() * std::log10 (f / 20.0f) / 3.0f; };
    auto yOf = [&] (float db) { return plot.getY() + plot.getHeight() * juce::jlimit (0.0f, 1.0f, -db / 80.0f); };

    g.setFont (F (9.0f));
    for (int db = 0; db >= -80; db -= 20)
    {
        g.setColour (kGrid);
        g.drawLine (plot.getX(), yOf ((float) db), plot.getRight(), yOf ((float) db), 1.0f);
        g.setColour (kDim);
        g.drawText (juce::String (db), (int) plot.getX() - 30, (int) yOf ((float) db) - 6, 26, 12, juce::Justification::centredRight);
    }
    const float freqs[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    const char* flab[]  = { "20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k" };
    for (int i = 0; i < 10; ++i)
    {
        const float x = xOf (freqs[i]);
        g.setColour (kGrid);
        g.drawLine (x, plot.getY(), x, plot.getBottom(), 1.0f);
        g.setColour (kDim);
        g.drawText (flab[i], (int) x - 16, (int) plot.getBottom() + 1, 32, 12, juce::Justification::centred);
    }

    // Separadores y nombres de banda
    const float edges[] = { 20.0f, 120.0f, 2000.0f, 7500.0f, 20000.0f };
    const juce::String namesEs[4] = { "GRAVES", "MEDIOS", "M. ALTOS", "BRILLO" };
    const juce::String namesEn[4] = { "LOWS", "MIDS", "HI MIDS", "HIGHS" };
    for (int k = 0; k < 4; ++k)
    {
        const float x0 = xOf (edges[k]), x1 = xOf (edges[k + 1]);
        if (k > 0)
        {
            g.setColour (kLine.brighter (0.4f));
            g.drawLine (x0, plot.getY(), x0, plot.getBottom(), 1.0f);
        }
        g.setColour (kAccent);
        g.setFont (F (9.0f, true));
        g.drawText (lang == 0 ? namesEs[k] : namesEn[k], (int) x0, (int) plot.getY() + 2, (int) (x1 - x0), 12, juce::Justification::centred);
    }

    // Curvas
    juce::Path now, avg;
    for (int p = 0; p < MasterMeterProcessor::specPoints; ++p)
    {
        const float x = plot.getX() + plot.getWidth() * (float) p / (float) (MasterMeterProcessor::specPoints - 1);
        const float yN = yOf (proc.specNow[(size_t) p].load());
        const float yA = yOf (proc.specAvg[(size_t) p].load());
        if (p == 0) { now.startNewSubPath (x, yN); avg.startNewSubPath (x, yA); }
        else        { now.lineTo (x, yN);          avg.lineTo (x, yA); }
    }
    g.setColour (kAccent);
    g.strokePath (now, juce::PathStrokeType (1.6f));
    g.setColour (kText.withAlpha (0.9f));
    g.strokePath (avg, juce::PathStrokeType (1.6f));
}

// ---------------------------------------------------------------------------

void MasterMeterEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBg);

    // Cabecera
    g.setColour (kAccent);
    g.fillRect (14, 14, 3, 20);
    g.setFont (F (18.0f, true));
    g.setColour (kText);
    g.drawText ("MASTER", 26, 10, 84, 28, juce::Justification::centredLeft);
    g.setColour (kAccent);
    g.drawText ("METER", 108, 10, 80, 28, juce::Justification::centredLeft);
    g.setColour (kLine);
    g.drawHorizontalLine (47, 0.0f, (float) getWidth());

    if (view == 0)
    {
        drawPanelBox (g, rBody);
        auto a = rBody.reduced (14, 10);
        auto s1 = a.removeFromLeft (270);
        auto s2 = a.removeFromLeft (200);
        auto s3 = a.removeFromLeft (240);
        auto s4 = a;
        g.setColour (kLine);
        g.drawVerticalLine (s1.getRight() + 2, (float) a.getY(), (float) a.getBottom());
        g.drawVerticalLine (s2.getRight() + 2, (float) a.getY(), (float) a.getBottom());
        g.drawVerticalLine (s3.getRight() + 2, (float) a.getY(), (float) a.getBottom());
        drawLoudness (g, s1.reduced (4, 0), false);
        drawPeaks    (g, s2.reduced (8, 0), false);
        drawStereo   (g, s3.reduced (8, 0), false);
        drawTonal    (g, s4.reduced (6, 0), false);
    }
    else
    {
        drawLoudness (g, rLoud, true);
        drawPeaks    (g, rPeaks, true);
        drawStereo   (g, rStereo, true);
        drawTonal    (g, rTonal, true);
        if (view == 2)
            drawSpectrum (g, rSpec);
    }

    // Pie: avisos
    drawPanelBox (g, rFooter);
    const int tpOv = proc.tpOverCount.load(), clips = proc.clipCount.load(), ph = proc.phaseEvents.load();
    const int total = tpOv + clips + ph;
    auto f = rFooter;
    f.removeFromRight (134);
    g.setFont (F (11.0f, true));
    g.setColour (kDim);
    g.drawText (tr ("AVISOS", "ALERTS"), f.removeFromRight (60), juce::Justification::centredRight);
    g.setColour (total > 0 ? kAccent : kText);
    g.drawText (juce::String (total), f.removeFromRight (36), juce::Justification::centred);
    if (total > 0)
    {
        g.setColour (kDim);
        g.setFont (F (11.0f));
        g.drawText ("TP: " + juce::String (tpOv) + "   CLIPS: " + juce::String (clips)
                        + tr ("   FASE: ", "   PHASE: ") + juce::String (ph),
                    f.withTrimmedLeft (16), juce::Justification::centredLeft);
    }

    // Historial
    if (historyOpen)
    {
        auto box = juce::Rectangle<int> (0, 0, 380, 150).withCentre (getLocalBounds().getCentre());
        g.setColour (kBg.withAlpha (0.97f));
        g.fillRoundedRectangle (box.toFloat(), 8.0f);
        g.setColour (kAccent);
        g.drawRoundedRectangle (box.toFloat().reduced (0.5f), 8.0f, 1.0f);
        auto b = box.reduced (18, 14);
        drawTitle (g, b.removeFromTop (20), tr ("HISTORIAL DE AVISOS (desde el \xC3\xBAltimo reinicio)",
                                                "ALERT HISTORY (since last reset)"));
        b.removeFromTop (8);
        g.setFont (F (13.0f));
        g.setColour (kText);
        g.drawText (tr ("True peak sobre el l\xC3\xADmite: ", "True peak over limit: ") + juce::String (tpOv),
                    b.removeFromTop (24), juce::Justification::centredLeft);
        g.drawText (tr ("Clips (0 dBFS): ", "Clips (0 dBFS): ") + juce::String (clips),
                    b.removeFromTop (24), juce::Justification::centredLeft);
        g.drawText (tr ("Fase negativa: ", "Negative phase: ") + juce::String (ph),
                    b.removeFromTop (24), juce::Justification::centredLeft);
    }
}
