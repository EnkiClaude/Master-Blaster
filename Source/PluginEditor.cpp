#include "PluginEditor.h"

using namespace juce;
namespace mbgui
{
//==============================================================================
LookAndFeel::LookAndFeel()
{
    setColour (ResizableWindow::backgroundColourId, colours::bg);
    setColour (Slider::textBoxTextColourId, colours::text);
    setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    setColour (Slider::textBoxBackgroundColourId, Colours::transparentBlack);
    setColour (Slider::textBoxHighlightColourId, colours::accent.withAlpha (0.4f));
    setColour (Label::textColourId, colours::dim);
    setColour (ComboBox::backgroundColourId, colours::bg);
    setColour (ComboBox::outlineColourId, colours::panelEdge);
    setColour (ComboBox::textColourId, colours::text);
    setColour (ComboBox::arrowColourId, colours::accent);
    setColour (PopupMenu::backgroundColourId, colours::panel);
    setColour (PopupMenu::highlightedBackgroundColourId, colours::accent.withAlpha (0.3f));
    setColour (TextButton::buttonColourId, colours::panelEdge);
    setColour (TextButton::textColourOffId, colours::text);
    setColour (ToggleButton::textColourId, colours::text);
    setColour (TextButton::buttonOnColourId, colours::accent.withAlpha (0.35f));
    setColour (TextButton::textColourOnId, colours::text);
    setColour (TooltipWindow::backgroundColourId, colours::panel.brighter (0.15f));
    setColour (TooltipWindow::textColourId, colours::text);
    setColour (TooltipWindow::outlineColourId, colours::panelEdge);
    setColour (AlertWindow::backgroundColourId, colours::panel);
    setColour (AlertWindow::textColourId, colours::text);
    setColour (TextEditor::backgroundColourId, colours::bg);
    setColour (TextEditor::textColourId, colours::text);
    setColour (TextEditor::outlineColourId, colours::panelEdge);
}

void LookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float start, float end, Slider& s)
{
    const auto bounds = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
    const float r = jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    const float lineW = 3.5f;
    const float angle = start + pos * (end - start);
    const bool enabled = s.isEnabled();
    const auto acc = (enabled ? colours::accent : colours::dim);

    Path track;
    track.addCentredArc (c.x, c.y, r - lineW, r - lineW, 0.0f, start, end, true);
    g.setColour (colours::panelEdge);
    g.strokePath (track, PathStrokeType (lineW, PathStrokeType::curved, PathStrokeType::rounded));

    // Bipolar parameters (for example gains from -12 to +12) draw their arc from the centre.
    const auto range = s.getRange();
    const bool bipolar = range.getStart() < 0.0 && range.getEnd() > 0.0;
    const float from = bipolar ? start + (float) s.valueToProportionOfLength (0.0) * (end - start) : start;
    Path val;
    val.addCentredArc (c.x, c.y, r - lineW, r - lineW, 0.0f, jmin (from, angle), jmax (from, angle), true);
    g.setColour (acc);
    g.strokePath (val, PathStrokeType (lineW, PathStrokeType::curved, PathStrokeType::rounded));

    g.setColour (colours::bg);
    g.fillEllipse (Rectangle<float> (r * 1.25f, r * 1.25f).withCentre (c));
    const Point<float> tip (c.x + std::sin (angle) * r * 0.55f, c.y - std::cos (angle) * r * 0.55f);
    g.setColour (colours::text);
    g.drawLine ({ c.getPointOnCircumference (r * 0.15f, angle), tip }, 2.0f);
}

void LookAndFeel::drawToggleButton (Graphics& g, ToggleButton& b, bool highlighted, bool)
{
    const auto area = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool on = b.getToggleState();
    g.setColour (on ? colours::accent.withAlpha (0.18f) : colours::bg);
    g.fillRoundedRectangle (area, 4.0f);
    g.setColour (on ? colours::accent : (highlighted ? colours::dim : colours::panelEdge));
    g.drawRoundedRectangle (area, 4.0f, 1.0f);
    g.setColour (on ? colours::text : colours::dim);
    g.setFont (FontOptions (12.0f));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (4, 0), Justification::centred, 1);
}

//==============================================================================
// Band audition for an Alt-dragged frequency knob (defined after the editor). Returns false
// when the knob is not one that can be auditioned.
static bool knobAudition (Component& knob, const String& paramId, double value, bool active);

Knob::Knob (mbp::APVTS& s, const String& paramId, const String& text)
{
    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::TextBoxBelow, false, 72, 16);
    slider.setRotaryParameters (MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
    slider.setDoubleClickReturnValue (true, (double) s.getParameterRange (paramId).convertFrom0to1 (s.getParameter (paramId)->getDefaultValue()));
    const auto tip = mbp::tooltipFor (paramId);
    const auto base = paramId.endsWith ("_2") ? paramId.dropLastCharacters (2) : paramId;
    const bool canAudition = StringArray { "lowShelfHz", "lowMidHz", "highMidHz", "highShelfHz", "dyn0Hz", "dyn1Hz" }.contains (base);
    slider.setTooltip (tip + (tip.isEmpty() ? "" : "\n") + "Double-click: reset. Click the value to type one."
                       + (canAudition ? "\nHold Alt (Option on Mac) while dragging to hear only this band." : ""));
    addAndMakeVisible (slider);
    label.setText (text, dontSendNotification);
    label.setJustificationType (Justification::centred);
    label.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (label);
    att = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (s, paramId, slider);
    id = paramId;
    slider.onDragStart = [this]
    {
        auditioning = ModifierKeys::currentModifiers.isAltDown() && knobAudition (*this, id, slider.getValue(), true);
    };
    slider.onValueChange = [this] { if (auditioning) knobAudition (*this, id, slider.getValue(), true); };
    slider.onDragEnd = [this]
    {
        if (auditioning) knobAudition (*this, id, slider.getValue(), false);
        auditioning = false;
    };
}

void Knob::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (16));
    slider.setBounds (r);
}

Toggle::Toggle (mbp::APVTS& s, const String& paramId, const String& text)
{
    button.setButtonText (text);
    button.setClickingTogglesState (true);
    button.setTooltip (mbp::tooltipFor (paramId));
    addAndMakeVisible (button);
    att = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (s, paramId, button);
}

Choice::Choice (mbp::APVTS& s, const String& paramId, const String& text)
{
    if (auto* p = dynamic_cast<AudioParameterChoice*> (s.getParameter (paramId)))
        box.addItemList (p->choices, 1);
    box.setTooltip (mbp::tooltipFor (paramId));
    addAndMakeVisible (box);
    label.setText (text, dontSendNotification);
    label.setJustificationType (Justification::centred);
    addAndMakeVisible (label);
    att = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (s, paramId, box);
}

void Choice::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (16));
    box.setBounds (r.withSizeKeepingCentre (r.getWidth() - 4, 24));
}

//==============================================================================
GrStrip::GrStrip (std::vector<Item> i, float maxDbIn) : items (std::move (i)), shown (items.size(), 0.0f), maxDb (maxDbIn)
{
    setInterceptsMouseClicks (false, false);
    startTimerHz (30);
}

void GrStrip::timerCallback()
{
    for (size_t i = 0; i < items.size(); ++i)
    {
        // Positive = reduction, negative = boost (Dynamic EQ "Boost below"); both fall back slowly.
        const float v = items[i].value();
        if (v >= 0.0f) shown[i] = v > shown[i] ? v : jmax (v, shown[i] - 0.5f);
        else           shown[i] = v < shown[i] ? v : jmin (v, shown[i] + 0.5f);
    }
    repaint();
}

void GrStrip::paint (Graphics& g)
{
    const int n = (int) items.size();
    const float w = (float) getWidth() / (float) n;
    // Active items are drawn right-aligned in their order; hidden ones leave the space on the left empty.
    int shownCount = 0;
    for (const auto& it : items) if (! it.active || it.active()) ++shownCount;
    int slot = n - shownCount;
    for (int i = 0; i < n; ++i)
    {
        if (items[(size_t) i].active && ! items[(size_t) i].active()) continue;
        auto cell = Rectangle<float> (w * (float) slot++, 0.0f, w, (float) getHeight()).reduced (3.0f, 0.0f);
        g.setColour (colours::dim);
        g.setFont (FontOptions (10.0f));
        g.drawText (items[(size_t) i].name, cell.removeFromLeft (22.0f), Justification::centredLeft);
        auto txt = cell.removeFromRight (26.0f);
        auto track = cell.withSizeKeepingCentre (cell.getWidth(), 6.0f);
        g.setColour (colours::bg);
        g.fillRoundedRectangle (track, 2.0f);
        const float sv = shown[(size_t) i];
        const float frac = jlimit (0.0f, 1.0f, std::abs (sv) / maxDb);
        g.setColour (sv < 0.0f ? colours::accent : colours::accent2);
        if (sv < 0.0f) g.fillRoundedRectangle (track.withWidth (track.getWidth() * frac), 2.0f); // boost grows from the left
        else           g.fillRoundedRectangle (track.withLeft (track.getRight() - track.getWidth() * frac), 2.0f);
        g.setColour (colours::text);
        g.drawText (std::abs (sv) < 0.05f ? String ("0.0") : (sv < 0.0f ? "+" + String (-sv, 1) : String (-sv, 1)), txt, Justification::centredRight);
    }
}

//==============================================================================
Panel::Panel (mbp::APVTS& s, const String& t, const String& powerParam, int cols) : state (s), title (t), columns (cols)
{
    powerId = powerParam;
    if (powerParam.isNotEmpty())
    {
        power = std::make_unique<ToggleButton> ("ON");
        power->setClickingTogglesState (true);
        power->setTooltip (mbp::tooltipFor (powerParam));
        addAndMakeVisible (*power);
        powerAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (s, powerParam, *power);
        power->onStateChange = [this] { updateDim(); };
    }
}

void Panel::updateDim()
{
    const bool on = power == nullptr || power->getToggleState();
    for (auto& c : items) c->setAlpha (on ? 1.0f : 0.4f);
    if (header) header->setAlpha (on ? 1.0f : 0.4f);
}

void Panel::addKnob (const String& id, const String& l)   { specs.push_back ({ 0, id, l }); build(); }
void Panel::addToggle (const String& id, const String& l) { specs.push_back ({ 1, id, l }); build(); }
void Panel::addChoice (const String& id, const String& l) { specs.push_back ({ 2, id, l }); build(); }
void Panel::addSpacer()                                   { specs.push_back ({ 3, {}, {} }); build(); }

// (Re)creates the controls for the copy being shown.
void Panel::build()
{
    for (auto& c : items) removeChildComponent (c.get());
    items.clear();
    for (const auto& sp : specs)
    {
        const auto id = mbp::paramIdForCopy (sp.id, shownCopy);
        if (sp.kind == 0) items.push_back (std::make_unique<Knob> (state, id, sp.label));
        else if (sp.kind == 1) items.push_back (std::make_unique<Toggle> (state, id, sp.label));
        else if (sp.kind == 2) items.push_back (std::make_unique<Choice> (state, id, sp.label));
        else items.push_back (std::make_unique<Component>());
        addAndMakeVisible (*items.back());
    }
    resized();
    updateDim();
}

void Panel::setCopy (int copy)
{
    if (copy == shownCopy) return;
    shownCopy = copy;
    if (power && powerId.isNotEmpty())
    {
        powerAtt.reset();
        powerAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (state, mbp::paramIdForCopy (powerId, copy), *power);
    }
    build();
    if (headerToggleId.isNotEmpty()) setHeaderToggle (headerToggleId, headerToggleLabel, headerW);
    repaint();
}

void Panel::setHeaderComponent (std::unique_ptr<Component> c, int width)
{
    header = std::move (c);
    headerW = width;
    addAndMakeVisible (*header);
    updateDim();
}

void Panel::setHeaderToggle (const String& id, const String& label, int width)
{
    if (header) removeChildComponent (header.get());
    headerToggleId = id; headerToggleLabel = label;
    setHeaderComponent (std::make_unique<Toggle> (state, mbp::paramIdForCopy (id, shownCopy), label), width);
    resized();
}

int Panel::preferredHeight() const
{
    const int rows = ((int) items.size() + columns - 1) / columns;
    return titleH + rows * cellH + pad;
}

void Panel::paint (Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (colours::panelEdge);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    const bool on = power == nullptr || power->getToggleState();
    g.setColour (on ? colours::text : colours::dim);
    g.setFont (FontOptions (13.0f, Font::bold));
    g.drawText (title.toUpperCase() + (shownCopy == 2 ? "  (2nd)" : ""), Rectangle<int> (pad + 2, 0, getWidth(), titleH), Justification::centredLeft);
}

void Panel::paintOverChildren (Graphics& g)
{
    if (! removed) return;
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::bg.withAlpha (0.55f));
    g.fillRoundedRectangle (r.withTrimmedTop ((float) titleH), 6.0f);
    g.setColour (colours::accent2);
    g.setFont (FontOptions (13.0f, Font::bold));
    g.drawFittedText ("Not in the chain\n(+ Add, top bar)", getLocalBounds().withTrimmedTop (titleH).reduced (6, 0), Justification::centred, 2);
}

void Panel::resized()
{
    if (power) power->setBounds (getWidth() - pad - 40, 6, 40, 18);
    if (header) header->setBounds (getWidth() - pad - 48 - headerW, headerToggleId.isNotEmpty() ? 6 : 5, headerW, headerToggleId.isNotEmpty() ? 18 : 20);
    for (size_t i = 0; i < items.size(); ++i)
    {
        const int c = (int) i % columns, row = (int) i / columns;
        items[i]->setBounds (pad + c * cellW, titleH + row * cellH, cellW, cellH - 4);
    }
}

//==============================================================================
Analyzer::Analyzer (MasterBlasterProcessor& p) : proc (p)
{
    fftData.assign ((size_t) fftSize * 2, 0.0f);
    avgPower.assign ((size_t) fftSize / 2 + 1, 0.0f);
    if (proc.hasReference()) { refCurve = proc.referenceCurve; refName = proc.referenceName; } // editor reopened
    addAndMakeVisible (loadButton);
    addAndMakeVisible (clearButton);
    loadButton.setTooltip ("Load a reference track (WAV/AIFF/FLAC/MP3...). Its average spectrum is overlaid, loudness-aligned, so you can compare tonal balance.");
    clearButton.setTooltip ("Remove the reference curve.");
    loadButton.onClick = [this] { loadReference(); };
    clearButton.onClick = [this] { refCurve.clear(); refName.clear(); matchStatus.clear(); proc.clearReference(); repaint(); };
    addAndMakeVisible (hearRefButton);
    hearRefButton.setClickingTogglesState (false);
    hearRefButton.setTooltip ("Hear the reference track instead of your master, at the SAME LOUDNESS, so you compare sound, not volume. "
                              "While the song plays it follows the song position; click again to return to your master. "
                              "Monitoring only: never exported if you turn it off first, and never saved.");
    hearRefButton.onClick = [this] { proc.referenceOn = ! proc.referenceOn.load(); };

    addAndMakeVisible (matchToggle);
    addAndMakeVisible (learnButton);
    addAndMakeVisible (matchAmount);
    matchToggle.setClickingTogglesState (true);
    matchToggle.setTooltip (mbp::tooltipFor ("matchOn"));
    matchToggleAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.state, "matchOn", matchToggle);
    matchAmount.setSliderStyle (Slider::LinearHorizontal);
    matchAmount.setColour (Slider::thumbColourId, colours::accent2);
    matchAmount.setColour (Slider::trackColourId, colours::accent2.withAlpha (0.6f));
    matchAmount.setColour (Slider::backgroundColourId, colours::panelEdge);
    matchAmount.setTextBoxStyle (Slider::TextBoxRight, false, 46, 18);
    matchAmount.setTooltip (mbp::tooltipFor ("matchAmount"));
    matchAmountAtt = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.state, "matchAmount", matchAmount);
    learnButton.setTooltip ("Learns a Match EQ from the difference between your output and the reference (both long-term averages). "
                            "Play a representative part of your mix for at least 10 seconds first. Press again to refine.");
    learnButton.onClick = [this] { learnMatch(); };
    startTimerHz (25);
}

Analyzer::~Analyzer() { alive->store (false); }

void Analyzer::resized()
{
    auto r = getLocalBounds().reduced (10);
    auto top = r.removeFromTop (22);
    clearButton.setBounds (top.removeFromRight (60));
    top.removeFromRight (6);
    loadButton.setBounds (top.removeFromRight (140));
    top.removeFromRight (6);
    hearRefButton.setBounds (top.removeFromRight (80));
    top.removeFromRight (16);
    learnButton.setBounds (top.removeFromRight (100));
    top.removeFromRight (6);
    matchAmount.setBounds (top.removeFromRight (150));
    top.removeFromRight (4);
    matchToggle.setBounds (top.removeFromRight (84));
    r.removeFromTop (4);
    plot = r.toFloat().withTrimmedLeft (28.0f).withTrimmedBottom (14.0f);
}

float Analyzer::xForFreq (float f) const
{
    const float t = std::log (f / 20.0f) / std::log (20000.0f / 20.0f);
    return plot.getX() + t * plot.getWidth();
}

// Averages power into numPoints log-spaced 1/6-octave bands from 20 Hz to 20 kHz (in dB).
std::vector<float> Analyzer::toCurve (const std::vector<float>& power, double sampleRate)
{
    std::vector<float> curve ((size_t) numPoints, -150.0f);
    const int bins = (int) power.size();
    const double binHz = sampleRate / (2.0 * (bins - 1));
    for (int i = 0; i < numPoints; ++i)
    {
        const double f = 20.0 * std::pow (1000.0, (double) i / (numPoints - 1));
        const double lo = f * std::pow (2.0, -1.0 / 12.0), hi = f * std::pow (2.0, 1.0 / 12.0);
        int b0 = jlimit (1, bins - 1, (int) std::floor (lo / binHz)), b1 = jlimit (b0, bins - 1, (int) std::ceil (hi / binHz));
        double sum = 0.0;
        for (int b = b0; b <= b1; ++b) sum += power[(size_t) b];
        const double avg = sum / (b1 - b0 + 1);
        // +3 dB/octave tilt display (pink-noise flat), the usual view for mastering
        curve[(size_t) i] = (float) (10.0 * std::log10 (avg + 1e-20) + 10.0 * std::log10 (f / 1000.0)); // +3.01 dB per octave
    }
    return curve;
}

void Analyzer::timerCallback()
{
    proc.collectReferenceGarbage();
    hearRefButton.setEnabled (proc.hasReference());
    hearRefButton.setToggleState (proc.referenceOn.load(), dontSendNotification);
    const double sr = proc.getCurrentSampleRate();
    if (sr <= 0.0) return;
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    proc.readAnalyzer (fftData.data(), fftSize);
    window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (fftData.data(), true);
    // Long-term average (about 2 s) so the curve shows tonal balance, not single notes.
    const float a = 0.02f;
    const float norm = 4.0f / (float) (fftSize * fftSize);
    for (size_t b = 0; b < avgPower.size(); ++b)
    {
        const float pw = fftData[b] * fftData[b] * norm;
        avgPower[b] += (pw - avgPower[b]) * a;
    }
    outCurve = toCurve (avgPower, sr);

    // Genre range: reload when the genre changes; refresh the hint about once a second
    // (the curve is a 2 s average, so faster would only flicker).
    if (const int g = (int) proc.state.getRawParameterValue ("genre")->load(); g != tonalGenre)
    {
        tonalGenre = g;
        tonal = MasterBlasterProcessor::loadTonalRange (g);
        tonalTick = 0;
    }
    if (--tonalTick <= 0)
    {
        tonalTick = 25;
        tonalHint.clear();
        mb::tonal::Points pts {};
        if (tonal.valid() && outCurve[0] > -140.0f && mb::tonal::sample (outCurve, pts))
            tonalHint = String (mb::targets::profile (tonalGenre).name) + " range: " + mb::tonal::text (mb::tonal::evaluate (pts, tonal));
    }
    repaint();
}

bool Analyzer::measureFile (const File& file, const std::atomic<bool>& aliveFlag, std::vector<float>& power, double& sr)
{
    AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples < fftSize || reader->sampleRate <= 0.0) return false;
    sr = reader->sampleRate;
    const int64 total = std::min<int64> (reader->lengthInSamples, (int64) (sr * 600.0));
    const int hop = fftSize / 2;
    power.assign ((size_t) fftSize / 2 + 1, 0.0f);
    dsp::FFT f (fftOrder);
    dsp::WindowingFunction<float> w ((size_t) fftSize, dsp::WindowingFunction<float>::hann);
    std::vector<float> frame ((size_t) fftSize, 0.0f), data ((size_t) fftSize * 2);
    AudioBuffer<float> buf (2, fftSize);
    int frames = 0;
    // Streams the file in half-frame hops (50 % overlap), so nothing large is held in memory.
    for (int64 start = 0; start + fftSize <= total && aliveFlag.load(); start += hop)
    {
        const int fresh = start == 0 ? fftSize : hop;
        if (start > 0) std::copy (frame.begin() + hop, frame.end(), frame.begin());
        reader->read (&buf, 0, fresh, start + fftSize - fresh, true, reader->numChannels > 1);
        if (reader->numChannels < 2) buf.copyFrom (1, 0, buf, 0, 0, fresh);
        for (int i = 0; i < fresh; ++i)
            frame[(size_t) (fftSize - fresh + i)] = 0.5f * (buf.getSample (0, i) + buf.getSample (1, i));
        std::fill (data.begin(), data.end(), 0.0f);
        std::copy (frame.begin(), frame.end(), data.begin());
        w.multiplyWithWindowingTable (data.data(), (size_t) fftSize);
        f.performFrequencyOnlyForwardTransform (data.data(), true);
        const float norm = 4.0f / (float) (fftSize * fftSize);
        for (size_t b = 0; b < power.size(); ++b) power[b] += data[b] * data[b] * norm;
        ++frames;
    }
    if (frames == 0 || ! aliveFlag.load()) return false;
    for (auto& p : power) p /= (float) frames;
    return true;
}

void Analyzer::measureGenreRange (int genre)
{
    if (genre <= mb::targets::notSet || genre >= mb::targets::numGenres || tonalBusy) return;
    chooser = std::make_unique<FileChooser> ("Choose 3 or more finished songs in this genre (hold Ctrl / Cmd to pick several)",
                                             File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a");
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems,
                          [this, genre] (const FileChooser& fc)
                          {
                              if (! fc.getResults().isEmpty()) measureGenreRange (genre, fc.getResults());
                          });
}

void Analyzer::measureGenreRange (int genre, const Array<File>& songs)
{
    if (tonalBusy) return;
    if (songs.size() < mb::tonal::kMinSongs)
    {
        tonalStatus = "Pick at least " + String (mb::tonal::kMinSongs) + " songs: one or two are a reference, not a range.";
        repaint();
        return;
    }
    tonalBusy = true;
    tonalStatus = "Measuring songs: 0 of " + String (songs.size()) + "...";
    repaint();
    auto aliveFlag = alive;
    SafePointer<Analyzer> safe (this);
    Thread::launch ([songs, genre, aliveFlag, safe]
    {
        std::vector<mb::tonal::Points> measured;
        StringArray names, failed;
        for (int i = 0; i < songs.size() && aliveFlag->load(); ++i)
        {
            std::vector<float> power;
            double sr = 44100.0;
            mb::tonal::Points pts {};
            if (measureFile (songs[i], *aliveFlag, power, sr) && mb::tonal::sample (toCurve (power, sr), pts))
            {
                measured.push_back (pts);
                names.add (songs[i].getFileNameWithoutExtension());
            }
            else failed.add (songs[i].getFileName());
            MessageManager::callAsync ([safe, done = i + 1, n = songs.size()]
            {
                if (auto* a = safe.getComponent()) { a->tonalStatus = "Measuring songs: " + String (done) + " of " + String (n) + "..."; a->repaint(); }
            });
        }
        if (! aliveFlag->load()) return;
        const auto pr = mb::tonal::build (measured);
        const bool saved = pr.valid() && MasterBlasterProcessor::saveTonalRange (genre, pr, names);
        MessageManager::callAsync ([safe, pr, saved, genre, failed, count = (int) measured.size()]
        {
            auto* a = safe.getComponent();
            if (a == nullptr) return;
            a->tonalBusy = false;
            const String gname = mb::targets::profile (genre).name;
            if (saved)
                a->tonalStatus = gname + " range measured from " + String (count) + " songs."
                                 + (failed.isEmpty() ? String() : " Could not read: " + failed.joinIntoString (", ") + ".");
            else if (! pr.valid())
                a->tonalStatus = "Only " + String (count) + " of the songs could be read; at least " + String (mb::tonal::kMinSongs) + " are needed.";
            else
                a->tonalStatus = "Could not save the range (is the user data folder writable?).";
            a->reloadGenreRange();
            a->repaint();
        });
    });
}

float Analyzer::eqResponseDb (float f) const
{
    auto& s = proc.state;
    auto get = [&s] (const char* id) { return (double) s.getRawParameterValue (id)->load(); };
    if (get ("eqOn") < 0.5) return 0.0f;
    const double fs = jmax (44100.0, proc.getCurrentSampleRate());
    double db = 0.0;
    if (get ("lowCutOn") > 0.5)
    {
        const double r = get ("lowCutHz") / f;
        // 4th-order Butterworth, or 2nd-order at 12 dB/oct
        db += -10.0 * std::log10 (1.0 + std::pow (r, get ("lowCutSlope") > 0.5 ? 4.0 : 8.0));
    }
    using T = mb::MatchedBiquad::Type;
    mb::MatchedBiquad b;
    b.setup (T::lowShelf, get ("lowShelfHz"), 0.7071, get ("lowShelfDb"), fs);      db += b.magnitudeDb (f, fs);
    b.setup (T::bell, get ("lowMidHz"), get ("lowMidQ"), get ("lowMidDb"), fs);      db += b.magnitudeDb (f, fs);
    b.setup (T::bell, get ("highMidHz"), get ("highMidQ"), get ("highMidDb"), fs);   db += b.magnitudeDb (f, fs);
    b.setup (T::highShelf, get ("highShelfHz"), 0.7071, get ("highShelfDb"), fs);   db += b.magnitudeDb (f, fs);
    return (float) db;
}

void Analyzer::paint (Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (colours::panelEdge);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    g.setColour (colours::text);
    g.setFont (FontOptions (13.0f, Font::bold));
    g.drawText ("ANALYZER", 10, 10, 120, 22, Justification::centredLeft);
    g.setFont (FontOptions (11.0f));

    // Grid
    const float top = plot.getY(), bottom = plot.getBottom();
    const float specTop = -20.0f, specRange = 60.0f; // spectrum dB range shown
    g.setFont (FontOptions (10.0f));
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = xForFreq (f);
        g.setColour (colours::panelEdge);
        g.drawVerticalLine ((int) x, top, bottom);
        g.setColour (colours::dim);
        g.drawText (f >= 1000.0f ? String ((int) (f / 1000.0f)) + "k" : String ((int) f), (int) x - 15, (int) bottom, 30, 14, Justification::centred);
    }
    const float eqRange = 12.0f;
    for (float db : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
    {
        const float y = jmap (db, -eqRange, eqRange, bottom, top);
        g.setColour (db == 0.0f ? colours::dim.withAlpha (0.5f) : colours::panelEdge);
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (colours::dim);
        g.drawText ((db > 0 ? "+" : "") + String ((int) db), (int) plot.getX() - 28, (int) y - 7, 24, 14, Justification::centredRight);
    }

    auto drawCurve = [&] (const std::vector<float>& c, Colour col, float thick, bool fill)
    {
        if (c.size() != (size_t) numPoints) return;
        Path p;
        for (int i = 0; i < numPoints; ++i)
        {
            const float x = plot.getX() + plot.getWidth() * (float) i / (numPoints - 1);
            const float y = jlimit (top, bottom, jmap (c[(size_t) i], specTop - specRange, specTop, bottom, top));
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        if (fill)
        {
            Path f (p);
            f.lineTo (plot.getRight(), bottom); f.lineTo (plot.getX(), bottom); f.closeSubPath();
            g.setColour (col.withAlpha (0.12f));
            g.fillPath (f);
        }
        g.setColour (col);
        g.strokePath (p, PathStrokeType (thick));
    };

    // Genre range: a faint band in the same tilted view, aligned to the output's 200 Hz - 2 kHz level.
    double outMid = 0.0;
    mb::tonal::Points outPts {};
    const bool showBand = tonal.valid() && outCurve.size() == (size_t) numPoints && outCurve[0] > -140.0f
                          && mb::tonal::sample (outCurve, outPts, &outMid);
    if (showBand)
    {
        Path upper, lower;
        bool started = false;
        for (int i = 0; i < numPoints; ++i)
        {
            const double f = mb::tonal::curveFreq (i, numPoints);
            if (f < 25.0 || f > 18000.0) continue;
            double c = 0.0, sp = 0.0;
            mb::tonal::at (tonal, f, c, sp);
            const float x = plot.getX() + plot.getWidth() * (float) i / (numPoints - 1);
            const float yHi = jlimit (top, bottom, jmap ((float) (outMid + c + sp), specTop - specRange, specTop, bottom, top));
            const float yLo = jlimit (top, bottom, jmap ((float) (outMid + c - sp), specTop - specRange, specTop, bottom, top));
            if (! started) { upper.startNewSubPath (x, yHi); lower.startNewSubPath (x, yLo); started = true; }
            else { upper.lineTo (x, yHi); lower.lineTo (x, yLo); }
        }
        // Band = upper edge left to right, then the lower edge back.
        Path band (upper);
        std::vector<Point<float>> lowPts;
        for (Path::Iterator it (lower); it.next();) lowPts.emplace_back (it.x1, it.y1);
        for (auto p = lowPts.rbegin(); p != lowPts.rend(); ++p) band.lineTo (*p);
        band.closeSubPath();
        g.setColour (colours::text.withAlpha (0.10f));
        g.fillPath (band);
        g.setColour (colours::text.withAlpha (0.25f));
        g.strokePath (upper, PathStrokeType (0.8f));
        g.strokePath (lower, PathStrokeType (0.8f));
    }

    const auto aligned = alignedReference();
    if (! aligned.empty()) drawCurve (aligned, colours::ref, 1.6f, false);
    drawCurve (outCurve, colours::accent, 1.6f, true);

    // Learned Match EQ curve (as applied: gains x amount), on the EQ scale
    if (proc.state.getRawParameterValue ("matchOn")->load() > 0.5f)
    {
        std::array<double, mb::MatchEq::kBands> gains {};
        const double amt = proc.state.getRawParameterValue ("matchAmount")->load() * 0.01;
        for (int b = 0; b < mb::MatchEq::kBands; ++b) gains[(size_t) b] = proc.state.getRawParameterValue ("match" + String (b))->load() * amt;
        const double fs = jmax (44100.0, proc.getCurrentSampleRate());
        Path p;
        for (int i = 0; i < numPoints; ++i)
        {
            const double f = 20.0 * std::pow (1000.0, (double) i / (numPoints - 1));
            const float x = plot.getX() + plot.getWidth() * (float) i / (numPoints - 1);
            const float y = jlimit (top, bottom, jmap ((float) mb::MatchEq::responseDb (gains, f, fs), -eqRange, eqRange, bottom, top));
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (colours::accent2);
        float dashes[] { 5.0f, 4.0f };
        PathStrokeType (1.6f).createDashedStroke (p, p, dashes, 2);
        g.fillPath (p);
    }
    // Legend, inside the plot's top-left corner
    {
        int x = (int) plot.getX() + 8;
        const int ly = (int) plot.getY() + 2;
        g.setFont (FontOptions (11.0f));
        auto legend = [&] (Colour c, const String& t)
        {
            g.setColour (c); g.fillRect (x, ly + 9, 14, 3); x += 18;
            g.setColour (colours::dim); g.drawText (t, x, ly, 260, 20, Justification::centredLeft);
            x += GlyphArrangement::getStringWidthInt (g.getCurrentFont(), t) + 16;
        };
        legend (colours::accent, "Output (avg, +3 dB/oct tilt)");
        legend (colours::text.withAlpha (0.8f), "EQ curve");
        if (refCurve.size() == (size_t) numPoints) legend (colours::ref, "Ref: " + refName);
        if (proc.state.getRawParameterValue ("matchOn")->load() > 0.5f) legend (colours::accent2, "Match EQ");
        if (tonal.valid()) legend (colours::text.withAlpha (0.3f), String (mb::targets::profile (tonalGenre).name) + " range (" + String (tonal.songs) + " songs)");
    }
    // Genre range status (measuring / result) or verdict, along the bottom of the plot.
    {
        String line = tonalStatus.isNotEmpty() && (tonalBusy || tonalHint.isEmpty()) ? tonalStatus : tonalHint;
        if (line.isEmpty() && tonalGenre > 0 && ! tonal.valid())
            line = "No " + String (mb::targets::profile (tonalGenre).name) + " range yet: Targets / genre... > Measure range from my songs";
        if (line.isNotEmpty())
        {
            g.setFont (FontOptions (11.0f));
            g.setColour (tonalHint.isNotEmpty() && line == tonalHint && tonalHint.contains ("usual range (") ? colours::accent2 : colours::dim);
            g.drawText (line, plot.toNearestInt().removeFromBottom (18).withTrimmedLeft (8), Justification::centredLeft);
        }
    }
    if (matchStatus.isNotEmpty())
    {
        g.setColour (colours::accent2);
        g.setFont (FontOptions (11.0f));
        g.drawText (matchStatus, plot.toNearestInt().withTrimmedTop (22).removeFromTop (16).withTrimmedLeft (8), Justification::centredLeft);
    }

    // EQ curve (its own +/-12 dB scale)
    {
        Path p;
        for (int i = 0; i < numPoints; ++i)
        {
            const float f = 20.0f * std::pow (1000.0f, (float) i / (numPoints - 1));
            const float x = plot.getX() + plot.getWidth() * (float) i / (numPoints - 1);
            const float y = jlimit (top, bottom, jmap (eqResponseDb (f), -eqRange, eqRange, bottom, top));
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (colours::text.withAlpha (0.8f));
        g.strokePath (p, PathStrokeType (1.5f));
    }
}

// The reference curve shifted to the output's level: same average from 100 Hz to 10 kHz.
std::vector<float> Analyzer::alignedReference() const
{
    if (refCurve.size() != (size_t) numPoints || outCurve.size() != (size_t) numPoints || outCurve[0] < -140.0f) return {};
    double so = 0, sr = 0; int n = 0;
    for (int i = 0; i < numPoints; ++i)
    {
        const double f = 20.0 * std::pow (1000.0, (double) i / (numPoints - 1));
        if (f >= 100.0 && f <= 10000.0) { so += outCurve[(size_t) i]; sr += refCurve[(size_t) i]; ++n; }
    }
    const float shift = n > 0 ? (float) ((so - sr) / n) : 0.0f;
    std::vector<float> aligned (refCurve);
    for (auto& v : aligned) v += shift;
    return aligned;
}

void Analyzer::learnMatch()
{
    const auto aligned = alignedReference();
    if (aligned.empty())
    {
        matchStatus = refCurve.empty() ? "Load a reference track first." : "Play your mix for a few seconds first.";
        repaint();
        return;
    }
    // Difference curve, smoothed to about 1/3 octave so single notes don't drive the fit.
    std::vector<double> freqs, diff;
    const int half = 4; // points either side (240 points over 10 octaves ~ 1/24 octave each)
    for (int i = 0; i < numPoints; ++i)
    {
        double sum = 0; int cnt = 0;
        for (int j = jmax (0, i - half); j <= jmin (numPoints - 1, i + half); ++j) { sum += aligned[(size_t) j] - outCurve[(size_t) j]; ++cnt; }
        freqs.push_back (20.0 * std::pow (1000.0, (double) i / (numPoints - 1)));
        diff.push_back (sum / cnt);
    }
    proc.undoManager.beginNewTransaction();
    proc.applyMatchCurve (freqs, diff);
    matchStatus = "Match learned. Adjust Amount to taste; press Learn again after a few seconds to refine.";
    repaint();
}

void Analyzer::loadReference()
{
    chooser = std::make_unique<FileChooser> ("Choose a reference track", File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a");
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                          [this] (const FileChooser& fc)
                          {
                              const auto file = fc.getResult();
                              if (file.existsAsFile()) computeReference (file);
                          });
}

void Analyzer::computeReference (File file)
{
    refName = file.getFileNameWithoutExtension() + " (analysing...)";
    repaint();
    auto aliveFlag = alive;
    SafePointer<Analyzer> safe (this);
    Thread::launch ([file, aliveFlag, safe]
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (fm.createReaderFor (file));
        std::vector<float> power ((size_t) fftSize / 2 + 1, 0.0f);
        double sr = 44100.0;
        bool ok = false;
        std::shared_ptr<mb::ReferenceTrack> track;
        if (reader != nullptr && reader->lengthInSamples > 0)
        {
            // Decode the first 10 minutes once: the audio is kept for reference playback,
            // and the tonal analysis below reads the same buffer.
            sr = reader->sampleRate;
            const int64 total = std::min<int64> (reader->lengthInSamples, (int64) (sr * 600.0));
            track = std::make_shared<mb::ReferenceTrack>();
            track->sampleRate = sr;
            track->name = file.getFileNameWithoutExtension().toStdString();
            track->l.resize ((size_t) total);
            track->r.resize ((size_t) total);
            const int chunk = 1 << 16;
            AudioBuffer<float> buf (2, chunk);
            for (int64 pos = 0; pos < total && aliveFlag->load(); pos += chunk)
            {
                const int len = (int) std::min<int64> (chunk, total - pos);
                reader->read (&buf, 0, len, pos, true, reader->numChannels > 1);
                if (reader->numChannels < 2) buf.copyFrom (1, 0, buf, 0, 0, len);
                std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + len, track->l.begin() + pos);
                std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + len, track->r.begin() + pos);
            }
            if (aliveFlag->load()) track->measureLoudness();

            dsp::FFT f (fftOrder);
            dsp::WindowingFunction<float> w ((size_t) fftSize, dsp::WindowingFunction<float>::hann);
            std::vector<float> data ((size_t) fftSize * 2);
            int frames = 0;
            for (int64 pos = 0; pos + fftSize <= total && aliveFlag->load(); pos += fftSize / 2)
            {
                std::fill (data.begin(), data.end(), 0.0f);
                for (int i = 0; i < fftSize; ++i)
                    data[(size_t) i] = 0.5f * (track->l[(size_t) (pos + i)] + track->r[(size_t) (pos + i)]);
                w.multiplyWithWindowingTable (data.data(), (size_t) fftSize);
                f.performFrequencyOnlyForwardTransform (data.data(), true);
                const float norm = 4.0f / (float) (fftSize * fftSize);
                for (size_t b = 0; b < power.size(); ++b) power[b] += data[b] * data[b] * norm;
                ++frames;
            }
            if (frames > 0) { for (auto& p : power) p /= (float) frames; ok = true; }
        }
        MessageManager::callAsync ([safe, power, sr, ok, file, track]
        {
            if (auto* a = safe.getComponent())
            {
                if (ok && track != nullptr) a->proc.setReference (std::make_unique<mb::ReferenceTrack> (std::move (*track)));
                else a->proc.clearReference();
                if (ok)
                {
                    a->refCurve = a->toCurve (power, sr); a->refName = file.getFileNameWithoutExtension();
                    a->proc.referenceCurve = a->refCurve; a->proc.referenceName = a->refName;
                }
                else { a->refCurve.clear(); a->refName = "could not read " + file.getFileName(); }
                a->repaint();
            }
        });
    });
}


//==============================================================================
ChainStrip::ChainStrip (MasterBlasterProcessor& p) : proc (p)
{
    addAndMakeVisible (addButton);
    addAndMakeVisible (resetButton);
    addButton.setTooltip ("Add an effect to the chain, or a second copy of one that's already there (it goes at the end; drag it where you want).");
    resetButton.setTooltip ("Restore the standard order: every effect once, no second copies.");
    addButton.onClick = [this] { showAddMenu(); };
    resetButton.onClick = [this]
    {
        proc.undoManager.beginNewTransaction();
        proc.setChainOrder (MasterBlasterProcessor::defaultChainOrder());
    };
    setTooltip ("Processing order, left to right. Drag a block to move it. Click a block to show it in its panel. "
                "Headphones: hear only what that effect changes. x: remove it. Drive and Limiter always come last.");
    order = proc.getChainOrder();
    startTimerHz (10);
}

static String slotName (int slot)
{
    return String (mb::moduleName (mb::moduleOfSlot (slot))) + (mb::isSecondCopy (slot) ? " 2" : "");
}

void ChainStrip::timerCallback()
{
    // Pick up changes made elsewhere: undo/redo, presets, snapshots, session reload.
    if (! dragging)
    {
        const auto o = proc.getChainOrder();
        if (o != order) { order = o; layoutChips(); }
        int available = 0;
        for (int slot = 0; slot < mb::kMaxSlots; ++slot)
            if (mb::slotAllowed (slot) && std::find (order.begin(), order.end(), slot) == order.end()) ++available;
        addButton.setEnabled (available > 0 && (int) order.size() < 15);
        repaint();
    }
}

void ChainStrip::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    resetButton.setBounds (r.removeFromRight (64));
    r.removeFromRight (6);
    addButton.setBounds (r.removeFromRight (72));
    r.removeFromRight (10);
    r.removeFromLeft (58); // "CHAIN" label
    startArea = r.removeFromLeft (50).toFloat();
    endArea = r.removeFromRight (128).toFloat();
    chipArea = r.toFloat();
    layoutChips();
}

void ChainStrip::layoutChips()
{
    chips.clear();
    const int n = (int) order.size();
    if (n == 0) return;
    const float arrow = 14.0f;
    const float w = jmin (124.0f, (chipArea.getWidth() - arrow * (float) (n + 1)) / (float) n);
    float x = chipArea.getX() + arrow;
    for (int i = 0; i < n; ++i)
    {
        chips.push_back ({ x, chipArea.getY(), w, chipArea.getHeight() });
        x += w + arrow;
    }
}

int ChainStrip::chipAt (Point<float> p) const
{
    for (size_t i = 0; i < chips.size(); ++i) if (chips[i].contains (p)) return (int) i;
    return -1;
}

bool ChainStrip::onCross (int chip, Point<float> p) const
{
    return chip >= 0 && p.x > chips[(size_t) chip].getRight() - 17.0f;
}

bool ChainStrip::onListen (int chip, Point<float> p) const
{
    return chip >= 0 && p.x > chips[(size_t) chip].getRight() - 35.0f && p.x <= chips[(size_t) chip].getRight() - 17.0f;
}

int ChainStrip::insertIndexFor (float x) const
{
    int idx = 0;
    for (size_t i = 0; i < chips.size(); ++i)
        if ((int) i != dragChip && x > chips[i].getCentreX()) ++idx;
    return idx;
}

void ChainStrip::mouseMove (const MouseEvent& e)
{
    hoverChip = chipAt (e.position);
    hoverX = e.position.x;
    const bool onButton = hoverChip >= 0 && (onCross (hoverChip, e.position) || onListen (hoverChip, e.position));
    setMouseCursor (hoverChip >= 0 && ! onButton ? MouseCursor::DraggingHandCursor : MouseCursor::NormalCursor);
    repaint();
}

void ChainStrip::mouseDown (const MouseEvent& e)
{
    const int c = chipAt (e.position);
    if (c < 0) return;
    if (onCross (c, e.position))
    {
        auto o = order;
        if (proc.listenSlot.load() == o[(size_t) c]) proc.listenSlot.store (-1);
        o.erase (o.begin() + c);
        proc.undoManager.beginNewTransaction();
        proc.setChainOrder (o);
        order = o; layoutChips(); repaint();
        return;
    }
    if (onListen (c, e.position))
    {
        const int slot = order[(size_t) c];
        proc.listenSlot.store (proc.listenSlot.load() == slot ? -1 : slot);
        repaint();
        return;
    }
    dragChip = c;
    dragX = e.position.x;
}

void ChainStrip::mouseDrag (const MouseEvent& e)
{
    if (dragChip < 0) return;
    if (! dragging && e.getDistanceFromDragStart() > 3) dragging = true;
    dragX = e.position.x;
    repaint();
}

void ChainStrip::mouseUp (const MouseEvent& e)
{
    if (dragChip >= 0 && dragging)
    {
        auto o = order;
        const int moved = o[(size_t) dragChip];
        o.erase (o.begin() + dragChip);
        const int idx = jlimit (0, (int) o.size(), insertIndexFor (e.position.x));
        o.insert (o.begin() + idx, moved);
        if (o != order)
        {
            proc.undoManager.beginNewTransaction();
            proc.setChainOrder (o);
            order = o;
        }
    }
    else if (dragChip >= 0 && onShowSlot)
        onShowSlot (order[(size_t) dragChip]); // a plain click: show this copy in its panel
    dragChip = -1;
    dragging = false;
    layoutChips();
    repaint();
}

void ChainStrip::showAddMenu()
{
    PopupMenu m;
    auto has = [this] (int slot) { return std::find (order.begin(), order.end(), slot) != order.end(); };
    for (int mod = 0; mod < mb::kNumModules; ++mod)
    {
        if (! has (mod)) m.addItem (mod + 1, mb::moduleName (mod));
        else if (mb::slotAllowed (mod + mb::kNumModules) && ! has (mod + mb::kNumModules))
            m.addItem (mod + mb::kNumModules + 1, String (mb::moduleName (mod)) + " (second copy)");
    }
    if (m.getNumItems() == 0) return;
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&addButton), [safe = SafePointer<ChainStrip> (this)] (int result)
    {
        if (safe == nullptr || result <= 0) return;
        auto o = safe->proc.getChainOrder();
        o.push_back (result - 1);
        safe->proc.undoManager.beginNewTransaction();
        safe->proc.setChainOrder (o);
        safe->order = o;
        safe->layoutChips();
        if (safe->onShowSlot) safe->onShowSlot (result - 1);
        safe->repaint();
    });
}

void ChainStrip::paint (Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (colours::panelEdge);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    {
        // While soloing an effect the label turns into an orange "LISTEN" reminder.
        const bool solo = proc.listenSlot.load() >= 0;
        g.setColour (solo ? colours::accent2 : colours::text);
        g.setFont (FontOptions (13.0f, Font::bold));
        g.drawText (solo ? "LISTEN" : "CHAIN", getLocalBounds().reduced (10, 0).removeFromLeft (56), Justification::centredLeft);
    }

    auto fixedChip = [&] (Rectangle<float> b, const String& t)
    {
        g.setColour (colours::bg);
        g.fillRoundedRectangle (b, 4.0f);
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawFittedText (t, b.toNearestInt().reduced (4, 0), Justification::centred, 1);
    };
    auto arrowAt = [&] (float x, float y)
    {
        g.setColour (colours::dim);
        Path a;
        a.addTriangle (x - 3.0f, y - 4.0f, x - 3.0f, y + 4.0f, x + 4.0f, y);
        g.fillPath (a);
    };
    const float cy = chipArea.getCentreY();
    fixedChip (startArea, "Input");
    fixedChip (endArea, "Drive > Limiter > Out");
    if (chips.empty())
    {
        arrowAt (chipArea.getX() + 7.0f, cy);
        g.setColour (colours::dim);
        g.setFont (FontOptions (12.0f));
        g.drawText ("(no effects: use + Add)", chipArea.withTrimmedLeft (24.0f).toNearestInt(), Justification::centredLeft);
    }
    for (size_t i = 0; i < chips.size(); ++i)
    {
        arrowAt (chips[i].getX() - 7.0f, cy);
        if (i + 1 == chips.size()) arrowAt (chips[i].getRight() + 7.0f, cy);
    }

    // Insertion marker while dragging
    if (dragging && dragChip >= 0)
    {
        const int idx = insertIndexFor (dragX);
        float mx;
        std::vector<Rectangle<float>> others;
        for (size_t i = 0; i < chips.size(); ++i) if ((int) i != dragChip) others.push_back (chips[i]);
        if (others.empty()) mx = chipArea.getX() + 7.0f;
        else if (idx >= (int) others.size()) mx = others.back().getRight() + 7.0f;
        else mx = others[(size_t) idx].getX() - 7.0f;
        g.setColour (colours::accent2);
        g.fillRect (mx - 1.5f, chipArea.getY() - 2.0f, 3.0f, chipArea.getHeight() + 4.0f);
    }

    auto& st = proc.state;
    auto slotOn = [&st] (int slot)
    {
        const char* ids[] { "eqOn", "matchOn", "stereoOn", "mbOn", "dynOn", "compOn", "satOn", "clipOn" };
        const auto id = mbp::paramIdForCopy (ids[mb::moduleOfSlot (slot)], mb::isSecondCopy (slot) ? 2 : 1);
        return st.getRawParameterValue (id)->load() > 0.5f;
    };
    const int listening = proc.listenSlot.load();
    for (size_t i = 0; i < chips.size(); ++i)
    {
        auto b = chips[i];
        const int slot = order[i];
        if (dragging && (int) i == dragChip) b.setX (dragX - b.getWidth() * 0.5f);
        const bool on = slotOn (slot);
        const bool shown = isShown == nullptr || isShown (slot);
        g.setColour (on ? colours::accent.withAlpha (shown ? 0.22f : 0.10f) : colours::bg);
        g.fillRoundedRectangle (b, 4.0f);
        g.setColour (dragging && (int) i == dragChip ? colours::accent2 : (on ? colours::accent : colours::panelEdge));
        g.drawRoundedRectangle (b.reduced (0.5f), 4.0f, shown ? 1.6f : 1.0f);
        g.setColour (on ? colours::text : colours::dim);
        g.setFont (FontOptions (12.0f));
        // Switched-off effects are shown dimmed (no outline colour, grey text).
        g.drawFittedText (slotName (slot), b.toNearestInt().withTrimmedRight (36).reduced (6, 0), Justification::centredLeft, 1);

        // Listen (headphones): lit while soloing this effect's changes
        {
            const bool active = listening == slot;
            const bool hot = (int) i == hoverChip && onListen ((int) i, { hoverX, b.getCentreY() });
            g.setColour (active ? colours::accent2 : (hot ? colours::text : colours::dim));
            const float hx = b.getRight() - 26.0f, hy = b.getCentreY();
            Path band;
            band.addCentredArc (hx, hy + 1.0f, 5.0f, 5.0f, 0.0f, -MathConstants<float>::halfPi, MathConstants<float>::halfPi, true);
            g.strokePath (band, PathStrokeType (1.4f));
            g.fillRoundedRectangle (hx - 6.5f, hy, 3.0f, 5.0f, 1.0f);
            g.fillRoundedRectangle (hx + 3.5f, hy, 3.0f, 5.0f, 1.0f);
        }
        // remove "x"
        const bool hot = (int) i == hoverChip && hoverX > b.getRight() - 17.0f;
        g.setColour (hot ? colours::warn : colours::dim);
        const auto cx = b.getRight() - 9.0f, cyy = b.getCentreY();
        g.drawLine (cx - 3.5f, cyy - 3.5f, cx + 3.5f, cyy + 3.5f, 1.5f);
        g.drawLine (cx - 3.5f, cyy + 3.5f, cx + 3.5f, cyy - 3.5f, 1.5f);
    }

}

//==============================================================================
MeterPanel::MeterPanel (MasterBlasterProcessor& p) : proc (p), target (p.state, "targetLufs", "Target")
{
    addAndMakeVisible (target);
    addAndMakeVisible (matchButton);
    addAndMakeVisible (resetButton);
    addAndMakeVisible (reportButton);
    reportButton.setTooltip ("Save a loudness report (text file): integrated loudness, true peak, LRA, PLR, maximums, target and chain. "
                             "Press Reset, play the whole song, then save.");
    reportButton.onClick = [this] { saveReport(); };
    matchButton.setTooltip ("Play a representative (loud) section and press Auto Match. It measures, sets the limiter Drive to hit the target "
                            "(usually in 2-4 passes of 6 s), lets the Clipper share the work if it's in the chain and the limiter is busy, "
                            "then tells you how hard the limiter is working. Keeps running with the window closed; one Undo reverts it.");
    resetButton.setTooltip ("Reset the integrated loudness and true-peak max.");
    matchButton.setClickingTogglesState (false);
    matchButton.onClick = [this]
    {
        if (proc.autoMatch.isRunning()) proc.autoMatch.cancel();
        else proc.autoMatch.start();
    };
    resetButton.onClick = [this] { proc.requestLoudnessReset(); status = "Integrated reset"; };
    addAndMakeVisible (variationsButton);
    variationsButton.setTooltip ("Fills the A / B / C / D snapshots with four starting points from your current settings: "
                                 "A Balanced (as now), B Gentle (2 dB less drive, more punch), C Loud (2 dB more drive, multiband limiting), "
                                 "D Warm (light saturation, a touch more low end, a touch less top). Click the letters to compare by ear. "
                                 "Best right after Auto Match.");
    variationsButton.onClick = [this]
    {
        auto fill = [this]
        {
            proc.fillStartingPoints();
            status = "A Balanced, B Gentle, C Loud, D Warm: click the letters to compare";
        };
        Component::SafePointer<MeterPanel> safe (this);
        if (proc.snapshotUsed (1) || proc.snapshotUsed (2) || proc.snapshotUsed (3))
            AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Replace snapshots?",
                                          "This replaces what is stored in snapshots B, C and D. Your current settings stay as they are (in A).",
                                          "Replace", "Cancel", this,
                                          ModalCallbackFunction::create ([fill, safe] (int r)
                                          { if (r == 1 && safe != nullptr) fill(); }));
        else fill();
    };
    addAndMakeVisible (targetsButton);
    targetsButton.setTooltip ("Pick a loudness target for a platform, or your genre. A genre sets its typical loudness "
                              "and lets the meters and Auto Match check whether the dynamics are in the usual range.");
    targetsButton.onClick = [this] { showTargetsMenu(); };
    updateTargetsButton();
    startTimerHz (30);
}

void MeterPanel::updateTargetsButton()
{
    const int g = (int) proc.state.getRawParameterValue ("genre")->load();
    targetsButton.setButtonText (g > 0 ? String ("Genre: ") + mb::targets::profile (g).name : String ("Targets / genre..."));
}

void MeterPanel::showTargetsMenu()
{
    struct Item { const char* label; float lufs; };
    static const Item platforms[] = {
        { "Streaming (Spotify, YouTube, Tidal, Amazon): -14 LUFS", -14.0f },
        { "Apple Music: -16 LUFS", -16.0f },
        { "Broadcast (EBU R128): -23 LUFS", -23.0f },
        { "Loud CD / download: -9 LUFS", -9.0f },
        { "Club / DJ: -8 LUFS", -8.0f },
    };
    PopupMenu m;
    m.addSectionHeader ("Platform target");
    int id = 1;
    for (const auto& it : platforms) m.addItem (id++, it.label);
    m.addSectionHeader ("Genre (sets its typical loudness and checks the dynamics)");
    const int cur = (int) proc.state.getRawParameterValue ("genre")->load();
    for (int g = 1; g < mb::targets::numGenres; ++g)
    {
        const auto& p = mb::targets::profile (g);
        m.addItem (100 + g, String (p.name) + ": " + String (p.targetLufs, 0) + " LUFS", true, g == cur);
    }
    m.addSeparator();
    m.addItem (100, "No genre", true, cur == 0);
    if (cur > 0)
    {
        const String gname = mb::targets::profile (cur).name;
        const auto range = MasterBlasterProcessor::loadTonalRange (cur);
        m.addSeparator();
        m.addSectionHeader ("Tonal balance range for " + gname + " (from your own songs)");
        m.addItem (200, range.valid() ? "Measure again from my songs..." : "Measure range from my songs...");
        if (range.valid())
        {
            PopupMenu songs;
            for (const auto& s : MasterBlasterProcessor::tonalRangeSongs (cur)) songs.addItem (s, false, false, {});
            m.addSubMenu ("Measured from " + String (range.songs) + " songs", songs);
            m.addItem (201, "Remove " + gname + " range");
        }
    }
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&targetsButton),
                     [safe = SafePointer<MeterPanel> (this)] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto set = [&] (const char* pid, float plain)
        {
            auto* p = safe->proc.state.getParameter (pid);
            const auto range = safe->proc.state.getParameterRange (pid);
            p->beginChangeGesture();
            p->setValueNotifyingHost (range.convertTo0to1 (jlimit (range.start, range.end, plain)));
            p->endChangeGesture();
        };
        const int genreNow = (int) safe->proc.state.getRawParameterValue ("genre")->load();
        if (r == 200) { if (safe->onMeasureGenreRange) safe->onMeasureGenreRange (genreNow); return; }
        if (r == 201)
        {
            MasterBlasterProcessor::saveTonalRange (genreNow, {}, {});
            if (safe->onGenreRangeChanged) safe->onGenreRangeChanged();
            return;
        }
        if (r >= 1 && r <= (int) std::size (platforms)) set ("targetLufs", platforms[r - 1].lufs);
        else if (r >= 100)
        {
            const int g = r - 100;
            set ("genre", (float) g);
            if (g > 0) set ("targetLufs", (float) mb::targets::profile (g).targetLufs);
        }
        safe->updateTargetsButton();
        safe->repaint();
    });
}

void MeterPanel::saveReport()
{
    const auto text = proc.loudnessReport();
    auto defaultFile = File::getSpecialLocation (File::userDocumentsDirectory)
                           .getChildFile ("Master Blaster loudness report " + Time::getCurrentTime().formatted ("%Y-%m-%d %H%M") + ".txt");
    reportChooser = std::make_unique<FileChooser> ("Save loudness report", defaultFile, "*.txt");
    reportChooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
                                [this, text] (const FileChooser& fc)
                                {
                                    auto file = fc.getResult();
                                    if (file == File()) return;
                                    if (! file.hasFileExtension ("txt")) file = file.withFileExtension ("txt");
                                    status = file.replaceWithText (text) ? "Report saved: " + file.getFileName() : "Couldn't save the report";
                                });
}

void MeterPanel::timerCallback()
{
    auto& m = proc.meters;
    if (const int g = (int) proc.state.getRawParameterValue ("genre")->load(); g != shownGenre) { shownGenre = g; updateTargetsButton(); }
    auto fall = [] (float& v, float t, float rate) { v = t > v ? t : jmax (t, v - rate); };
    fall (d.in, m.inPeak.load(), 1.5f);
    fall (d.out, m.outPeak.load(), 1.5f);
    d.tp = m.truePeakMax.load();
    fall (d.comp, m.compGr.load(), 0.6f);
    fall (d.lim, m.limGr.load(), 0.6f);
    fall (d.clip, m.clip.load(), 0.6f);
    d.lra = m.loudnessRange.load();
    d.psr = m.psr.load(); d.psrMin = m.psrMin.load(); d.psrValid = m.psrValid.load(); d.stMax = m.shortTermMax.load();
    proc.readHistory (histS.data(), histM.data(), (int) histS.size());
    d.makeup = m.autoMakeup.load();
    d.match = m.matchGain.load();
    d.m = m.momentary.load(); d.s = m.shortTerm.load(); d.i = m.integrated.load();
    d.corr = m.correlation.load();
    matchButton.setToggleState (proc.autoMatch.isRunning(), dontSendNotification);
    matchButton.setButtonText (proc.autoMatch.isRunning() ? "Stop Auto Match" : "Auto Match");
    variationsButton.setEnabled (! proc.autoMatch.isRunning());
    if (proc.autoMatch.getStatusSerial() != lastMatchSerial)
    {
        lastMatchSerial = proc.autoMatch.getStatusSerial();
        if (proc.autoMatch.getStatus().isNotEmpty()) status = proc.autoMatch.getStatus();
    }
    updateScope (256);
    repaint();
}

void MeterPanel::updateScope (int size)
{
    if (! scope.isValid() || scope.getWidth() != size)
    {
        scope = Image (Image::ARGB, size, size, true);
        scopeL.assign (2048, 0.0f);
        scopeR.assign (2048, 0.0f);
    }
    // Fade what is there, then draw the latest ~2048 frames as faint dots.
    scope.multiplyAllAlphas (0.72f);
    proc.readScope (scopeL.data(), scopeR.data(), (int) scopeL.size());
    const float ceiling = Decibels::decibelsToGain (proc.state.getRawParameterValue ("limCeiling")->load());
    const float scale = (float) size * 0.5f / jmax (0.05f, ceiling);
    const float cx = (float) size * 0.5f, cy = (float) size * 0.5f;
    Image::BitmapData px (scope, Image::BitmapData::readWrite);
    const auto col = colours::accent;
    for (size_t i = 0; i < scopeL.size(); ++i)
    {
        const float m = (scopeL[i] + scopeR[i]) * 0.70710678f, sd = (scopeR[i] - scopeL[i]) * 0.70710678f;
        const int x = (int) (cx + sd * scale), y = (int) (cy - m * scale);
        if (x < 0 || y < 0 || x >= size || y >= size) continue;
        auto p = px.getPixelColour (x, y);
        px.setPixelColour (x, y, col.withAlpha (jmin (1.0f, p.getFloatAlpha() + 0.25f)));
    }
}

static String fmtLufs (float v) { return v < -69.0f ? String ("--") : String (v, 1); }

void MeterPanel::paint (Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (colours::panelEdge);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);

    auto area = getLocalBounds().reduced (10);
    g.setColour (colours::text);
    g.setFont (FontOptions (13.0f, Font::bold));
    g.drawText ("LOUDNESS", area.removeFromTop (20), Justification::centredLeft);

    auto row = area.removeFromTop (54);
    const float goal = proc.state.getRawParameterValue ("targetLufs")->load();
    auto readout = [&] (Rectangle<int> b, const String& name, const String& value, Colour c)
    {
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawText (name, b.removeFromTop (14), Justification::centred);
        g.setColour (c);
        g.setFont (FontOptions (22.0f, Font::bold));
        g.drawText (value, b, Justification::centred);
    };
    const int w4 = row.getWidth() / 4;
    readout (row.removeFromLeft (w4), "MOMENTARY", fmtLufs (d.m), colours::text);
    readout (row.removeFromLeft (w4), "SHORT", fmtLufs (d.s), colours::text);
    const bool near = d.i > -69.0f && std::abs (d.i - goal) < 1.0f;
    readout (row.removeFromLeft (w4), "INTEGRATED", fmtLufs (d.i), near ? colours::accent : colours::accent2);
    readout (row, "TRUE PEAK", d.tp < -100.0f ? String ("--") : String (d.tp, 1),
             d.tp > proc.state.getRawParameterValue ("limCeiling")->load() + 0.05f ? colours::warn : colours::text);

    area.removeFromTop (100); // target knob and buttons (positioned in resized)
    {
        auto st = area.removeFromTop (58);
        const int pf = proc.preview.load();
        if (proc.referenceOn.load())
        {
            // Hearing the reference track instead of the master: hard to miss, like the preview.
            auto banner = st.removeFromTop (34).toFloat();
            g.setColour (colours::accent2);
            g.fillRoundedRectangle (banner, 4.0f);
            g.setColour (colours::bg);
            g.setFont (FontOptions (12.0f, Font::bold));
            g.drawText ("REFERENCE ON - turn off before export", banner.removeFromTop (18.0f), Justification::centred);
            g.setFont (FontOptions (11.0f));
            g.drawText (String ("Hearing the reference at your master's loudness") + (pf != mb::streaming::off ? " (with preview)" : ""),
                        banner, Justification::centred);
        }
        else if (pf != mb::streaming::off)
        {
            // Hard to miss: the preview changes the plugin's output, so it must not be left on for an export.
            auto banner = st.removeFromTop (34).toFloat();
            g.setColour (colours::accent2);
            g.fillRoundedRectangle (banner, 4.0f);
            g.setColour (colours::bg);
            g.setFont (FontOptions (12.0f, Font::bold));
            g.drawText ("PREVIEW ON - turn off before export", banner.removeFromTop (18.0f), Justification::centred);
            const float pg = proc.previewGainDb.load();
            g.setFont (FontOptions (11.0f));
            g.drawText (String (mb::streaming::rule (pf).name) + " playback gain " + (pg > 0.05f ? "+" : "") + String (std::abs (pg) < 0.05f ? 0.0f : pg, 1)
                            + " dB (monitoring only)" + (d.i <= -69.0f ? ", measuring..." : ""),
                        banner, Justification::centred);
        }
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawFittedText (status, st, Justification::topLeft, pf != mb::streaming::off || proc.referenceOn.load() ? 2 : 4);
    }

    auto bar = [&] (const String& name, float value, float minV, float maxV, bool fromRight, Colour c)
    {
        auto b = area.removeFromTop (22);
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawText (name, b.removeFromLeft (70), Justification::centredLeft);
        auto txt = b.removeFromRight (50);
        auto track = b.reduced (0, 6).toFloat();
        g.setColour (colours::bg);
        g.fillRoundedRectangle (track, 3.0f);
        const float frac = jlimit (0.0f, 1.0f, (value - minV) / (maxV - minV));
        auto fill = fromRight ? track.withLeft (track.getRight() - track.getWidth() * frac) : track.withWidth (track.getWidth() * frac);
        g.setColour (c);
        g.fillRoundedRectangle (fill, 3.0f);
        g.setColour (colours::text);
        g.drawText (fromRight ? (value < 0.05f ? String ("0.0") : String (-value, 1)) : (value < -100.0f ? String ("-inf") : String (value, 1)),
                    txt, Justification::centredRight);
    };
    bar ("Input", d.in, -48.0f, 0.0f, false, colours::accent.withAlpha (0.8f));
    bar ("Output", d.out, -48.0f, 0.0f, false, colours::accent);
    area.removeFromTop (8);
    g.setColour (colours::text);
    g.setFont (FontOptions (13.0f, Font::bold));
    g.drawText ("GAIN REDUCTION", area.removeFromTop (20), Justification::centredLeft);
    bar ("Glue", d.comp, 0.0f, 12.0f, true, colours::accent2);
    bar ("Clipper", d.clip, 0.0f, 12.0f, true, colours::accent2);
    bar ("Limiter", d.lim, 0.0f, 12.0f, true, colours::warn);
    area.removeFromTop (6);

    auto line = [&] (const String& name, const String& value)
    {
        auto b = area.removeFromTop (20);
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawText (name, b, Justification::centredLeft);
        g.setColour (colours::text);
        g.drawText (value, b, Justification::centredRight);
    };
    line ("Loudness range (LRA)", d.i > -69.0f ? String (d.lra, 1) + " LU" : String ("--"));
    line ("Peak to loudness (PLR)", d.i > -69.0f && d.tp > -100.0f ? String (d.tp - d.i, 1) + " dB" : String ("--"));
    {
        // PSR: how much the peaks stand above the short-term loudness. Below about 6 dB the
        // loudest part is squashed; 8-10 dB keeps punch.
        auto b = area.removeFromTop (20);
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawText ("Peak to short-term (PSR)", b, Justification::centredLeft);
        g.setColour (d.psrValid && d.psrMin < 6.0f ? colours::accent2 : colours::text);
        g.drawText (d.psrValid ? String (d.psr, 1) + " dB (min " + String (d.psrMin, 1) + ")" : String ("--"), b, Justification::centredRight);
    }
    {
        // Low-end balance over the last ~3 s (sub 20-60 Hz and upper bass 60-200 Hz vs the rest).
        auto b = area.removeFromTop (20);
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawText ("Low end (sub / bass)", b, Justification::centredLeft);
        String value ("--");
        bool off = false;
        if (proc.meters.lowValid.load())
        {
            const double sub = proc.meters.lowSubDb.load(), up = proc.meters.lowUpperDb.load();
            const auto v = mb::lowend::evaluate (sub, up, (int) proc.state.getRawParameterValue ("genre")->load());
            off = v != mb::lowend::balanced;
            value = String (mb::lowend::word (v)) + " (" + String (roundToInt (sub)) + " / " + String (roundToInt (up)) + " dB)";
        }
        g.setColour (off ? colours::accent2 : colours::text);
        g.drawText (value, b, Justification::centredRight);
    }
    if (const int genre = (int) proc.state.getRawParameterValue ("genre")->load(); genre > 0)
    {
        // Genre safe zone: PLR once there is a reading, LRA after 30 s of music.
        const float secs = proc.meters.measuredSeconds.load();
        const auto z = mb::targets::evaluate (genre, d.i > -69.0f && d.tp > -100.0f ? d.tp - d.i : -100.0,
                                              d.i > -69.0f && secs >= 30.0f ? d.lra : -100.0);
        using Z = mb::targets::SafeZone;
        auto word = [] (Z::Status s) { return s == Z::inside ? "in range" : s == Z::tooDense ? "dense" : s == Z::tooOpen ? "open" : "--"; };
        auto b = area.removeFromTop (20);
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawText ("Genre check (PLR / LRA)", b, Justification::centredLeft);
        const bool warn = z.plr == Z::tooDense || z.lra == Z::tooDense;
        g.setColour (warn ? colours::accent2 : colours::text);
        g.drawText (String (word (z.plr)) + " / " + word (z.lra), b, Justification::centredRight);
    }
    if (d.i > -14.0f && proc.state.getRawParameterValue ("limCeiling")->load() > -1.95f)
    {
        auto b = area.removeFromTop (20);
        g.setColour (colours::accent2);
        g.setFont (FontOptions (11.0f));
        g.drawFittedText ("Loud for streaming: set Ceiling to -2 dBTP", b, Justification::centredLeft, 1);
    }
    line ("Glue auto makeup", d.makeup > 0.05f ? "+" + String (d.makeup, 1) + " dB" : String ("off / 0.0 dB"));
    line ("Bypass level match", (d.match >= 0 ? "+" : "") + String (d.match, 1) + " dB");
    area.removeFromTop (6);

    // Correlation (+1 mono, 0 wide, below 0 out of phase)
    {
        auto b = area.removeFromTop (22);
        g.setColour (colours::dim);
        g.setFont (FontOptions (11.0f));
        g.drawText ("Correlation", b.removeFromLeft (70), Justification::centredLeft);
        auto txt = b.removeFromRight (50);
        auto track = b.reduced (0, 6).toFloat();
        g.setColour (colours::bg);
        g.fillRoundedRectangle (track, 3.0f);
        const float x = track.getX() + track.getWidth() * (jlimit (-1.0f, 1.0f, d.corr) * 0.5f + 0.5f);
        g.setColour (d.corr < 0.0f ? colours::warn : colours::accent);
        g.fillRect (Rectangle<float> (x - 2.0f, track.getY() - 2.0f, 4.0f, track.getHeight() + 4.0f));
        g.setColour (colours::text);
        g.drawText (String (d.corr, 2), txt, Justification::centredRight);
    }

    // Streaming normalisation: how much each service would turn this master down (or up).
    {
        area.removeFromTop (8);
        auto head = area.removeFromTop (18);
        g.setColour (colours::text);
        g.setFont (FontOptions (13.0f, Font::bold));
        g.drawText ("STREAMING", head, Justification::centredLeft);
        g.setColour (colours::dim);
        g.setFont (FontOptions (10.0f));
        g.drawText ("playback gain (estimate)", head, Justification::centredRight);
        const int pfOn = proc.preview.load();
        const int rows = 3, colW = area.getWidth() / 2;
        auto grid = area.removeFromTop (rows * 16);
        for (int pf = mb::streaming::spotify; pf < mb::streaming::numPlatforms; ++pf)
        {
            const int i = pf - mb::streaming::spotify;
            auto b = Rectangle<int> (grid.getX() + (i / rows) * colW, grid.getY() + (i % rows) * 16, colW - (i / rows == 0 ? 12 : 0), 16);
            const double gdb = mb::streaming::normalisationGainDb (pf, d.i, d.tp);
            g.setFont (FontOptions (11.0f, pf == pfOn ? Font::bold : Font::plain));
            g.setColour (pf == pfOn ? colours::accent2 : colours::dim);
            g.drawText (mb::streaming::rule (pf).name, b, Justification::centredLeft);
            g.setColour (pf == pfOn ? colours::accent2 : colours::text);
            g.drawText (d.i <= -69.0f ? String ("--") : (gdb > 0.05 ? "+" : "") + String (std::abs (gdb) < 0.05 ? 0.0 : gdb, 1) + " dB",
                        b, Justification::centredRight);
        }
    }

    // Loudness history: last 60 s of short-term (line) and momentary (faint) loudness, with the target.
    {
        area.removeFromTop (10);
        auto gArea = area.removeFromTop (150);
        g.setColour (colours::text);
        g.setFont (FontOptions (13.0f, Font::bold));
        g.drawText ("HISTORY (60 s)", gArea.removeFromTop (20), Justification::centredLeft);
        auto plotR = gArea.toFloat().withTrimmedLeft (26.0f);
        g.setColour (colours::bg);
        g.fillRoundedRectangle (plotR, 3.0f);
        const float hi = goal + 6.0f, lo = goal - 24.0f;
        g.setFont (FontOptions (10.0f));
        for (float db : { goal + 6.0f, goal, goal - 12.0f, goal - 24.0f })
        {
            const float y = jmap (db, lo, hi, plotR.getBottom(), plotR.getY());
            g.setColour (db == goal ? colours::accent.withAlpha (0.5f) : colours::panelEdge);
            g.drawHorizontalLine ((int) y, plotR.getX(), plotR.getRight());
            g.setColour (colours::dim);
            g.drawText (String ((int) db), (int) gArea.getX() - 2, (int) y - 7, 26, 14, Justification::centredLeft);
        }
        auto drawHist = [&] (const std::array<float, MasterBlasterProcessor::historySize>& h, Colour col, float thick)
        {
            Path p;
            bool started = false;
            const int n = (int) h.size();
            for (int i = 0; i < n; ++i)
            {
                if (h[(size_t) i] < -69.0f) { started = false; continue; }
                const float x = plotR.getX() + plotR.getWidth() * (float) i / (float) (n - 1);
                const float y = jlimit (plotR.getY(), plotR.getBottom(), jmap (h[(size_t) i], lo, hi, plotR.getBottom(), plotR.getY()));
                if (! started) { p.startNewSubPath (x, y); started = true; } else p.lineTo (x, y);
            }
            g.setColour (col);
            g.strokePath (p, PathStrokeType (thick));
        };
        drawHist (histM, colours::dim.withAlpha (0.5f), 1.0f);
        drawHist (histS, colours::accent, 1.6f);
        if (d.stMax > -69.0f && d.stMax >= lo && d.stMax <= hi)
        {
            // Loudest short-term moment since the last reset.
            const float y = jmap (d.stMax, lo, hi, plotR.getBottom(), plotR.getY());
            g.setColour (colours::accent2.withAlpha (0.8f));
            const float dashes[] = { 4.0f, 3.0f };
            g.drawDashedLine ({ plotR.getX(), y, plotR.getRight(), y }, dashes, 2, 1.0f);
            g.setFont (FontOptions (10.0f));
            g.drawText ("max " + String (d.stMax, 1), plotR.withHeight (12.0f).withY (y - 13.0f).reduced (4.0f, 0.0f), Justification::centredRight);
        }
        historyArea = gArea;
    }

    // Vectorscope: mid (L+R) points up, side (L-R) left/right. A mono signal is a
    // vertical line, a wide mix a fuzzy ball, and an out-of-phase signal spreads sideways.
    {
        area.removeFromTop (10);
        g.setColour (colours::text);
        g.setFont (FontOptions (13.0f, Font::bold));
        g.drawText ("VECTORSCOPE", area.removeFromTop (20), Justification::centredLeft);
        auto sq = area.withTrimmedBottom (24);
        const int size = jmin (sq.getWidth(), sq.getHeight());
        auto box = sq.withSizeKeepingCentre (size, size);
        g.setColour (colours::bg);
        g.fillRoundedRectangle (box.toFloat(), 3.0f);
        g.setColour (colours::panelEdge);
        const auto c = box.getCentre().toFloat();
        const float rad = (float) size * 0.5f;
        g.drawLine (c.x - rad, c.y - rad, c.x + rad, c.y + rad, 1.0f);      // pure left / pure right diagonals
        g.drawLine (c.x - rad, c.y + rad, c.x + rad, c.y - rad, 1.0f);
        g.drawVerticalLine ((int) c.x, c.y - rad, c.y + rad);
        g.setFont (FontOptions (10.0f));
        g.setColour (colours::dim);
        g.drawText ("M", (int) c.x + 3, box.getY() + 2, 12, 12, Justification::centredLeft);
        g.drawText ("L", box.getX() + 4, box.getY() + 2, 12, 12, Justification::centredLeft);
        g.drawText ("R", box.getRight() - 14, box.getY() + 2, 12, 12, Justification::centredLeft);
        if (scope.isValid()) g.drawImage (scope, box.toFloat());
    }

    g.setColour (colours::dim);
    g.setFont (FontOptions (11.0f));
    g.drawText ("Latency " + String (proc.getLatencyMs(), 2) + " ms (" + String (proc.getLatencySamples()) + " samples)",
                getLocalBounds().reduced (10).removeFromBottom (16), Justification::centredLeft);
}

void MeterPanel::resized()
{
    auto area = getLocalBounds().reduced (10);
    area.removeFromTop (20 + 54);
    auto row = area.removeFromTop (100);
    target.setBounds (row.removeFromLeft (Panel::cellW).withHeight (Panel::cellH));
    row.removeFromLeft (10);
    auto buttons = row.withSizeKeepingCentre (row.getWidth(), 90);
    {
        auto m = buttons.removeFromTop (26);
        variationsButton.setBounds (m.removeFromRight (m.getWidth() * 2 / 5));
        m.removeFromRight (6);
        matchButton.setBounds (m);
    }
    buttons.removeFromTop (6);
    auto two = buttons.removeFromTop (26);
    resetButton.setBounds (two.removeFromLeft (two.getWidth() / 2 - 3));
    two.removeFromLeft (6);
    reportButton.setBounds (two);
    buttons.removeFromTop (6);
    targetsButton.setBounds (buttons.removeFromTop (26));
}
} // namespace mbgui

namespace mbgui
{
static bool knobAudition (Component& knob, const String& paramId, double value, bool active)
{
    auto* ed = knob.findParentComponentOfClass<MasterBlasterEditor>();
    if (ed == nullptr) return false;
    auto& proc = ed->getProcessor();
    const bool second = paramId.endsWith ("_2");
    const auto base = second ? paramId.dropLastCharacters (2) : paramId;
    struct Band { const char* hz; const char* q; int kind; };
    static const Band bands[] = {
        { "lowShelfHz", nullptr, 1 }, { "lowMidHz", "lowMidQ", 0 }, { "highMidHz", "highMidQ", 0 },
        { "highShelfHz", nullptr, 2 }, { "dyn0Hz", "dyn0Q", 0 }, { "dyn1Hz", "dyn1Q", 0 },
    };
    for (const auto& b : bands)
    {
        if (base != b.hz) continue;
        if (! active) { proc.auditionHz.store (0.0f); return true; }
        float q = 0.7071f;
        if (b.q != nullptr)
            if (auto* v = proc.state.getRawParameterValue (String (b.q) + (second ? "_2" : ""))) q = v->load();
        int kind = b.kind;
        if (base.startsWith ("dyn")) // a Dynamic EQ band auditions with its shape: shelves hear below / above
            if (auto* v = proc.state.getRawParameterValue (base.dropLastCharacters (2) + "Shape" + (second ? "_2" : "")))
                kind = juce::jlimit (0, 2, (int) v->load());
        proc.auditionQ.store (q);
        proc.auditionKind.store (kind);
        proc.auditionHz.store ((float) value);
        return true;
    }
    return false;
}
} // namespace mbgui

//==============================================================================
MasterBlasterEditor::MasterBlasterEditor (MasterBlasterProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      eq (p.state, "Input / EQ", "eqOn", 8),
      stereo (p.state, "Stereo", "stereoOn", 3),
      sat (p.state, "Saturate", "satOn", 2),
      mb (p.state, "Multiband", "mbOn", 7),
      dyn (p.state, "Dynamic EQ", "dynOn", 9),
      glue (p.state, "Glue Comp", "compOn", 6),
      clip (p.state, "Clipper", "clipOn", 2),
      lim (p.state, "Limiter", "limOn", 6),
      analyzer (p),
      meters (p),
      chainStrip (p)
{
    // Row 1: frequencies and Qs; row 2: the matching gains underneath.
    eq.addKnob ("inGain", "Input");
    eq.addKnob ("lowCutHz", "Low Cut");
    eq.addKnob ("lowShelfHz", "Low Freq");
    eq.addKnob ("lowMidHz", "LM Freq");
    eq.addKnob ("lowMidQ", "LM Q");
    eq.addKnob ("highMidHz", "HM Freq");
    eq.addKnob ("highMidQ", "HM Q");
    eq.addKnob ("highShelfHz", "Air Freq");
    eq.addChoice ("eqMode", "Mode");
    eq.addToggle ("lowCutOn", "Low Cut");
    eq.addKnob ("lowShelfDb", "Low");
    eq.addKnob ("lowMidDb", "Low Mid");
    eq.addToggle ("dcFilter", "DC Filter");
    eq.addKnob ("highMidDb", "High Mid");
    eq.addChoice ("lowCutSlope", "LC Slope");
    eq.addKnob ("highShelfDb", "Air");

    stereo.addKnob ("lowWidth", "Low Width");
    stereo.addKnob ("midWidth", "Mid Width");
    stereo.addKnob ("highWidth", "High Width");
    stereo.addKnob ("width", "Width");
    stereo.addToggle ("monoBassOn", "Mono Bass");
    stereo.addKnob ("monoBassHz", "Mono Below");
    stereo.setHeaderToggle ("safeWidth", "Safe Width", 76);

    sat.addKnob ("satDrive", "Drive");
    sat.addKnob ("satWarmth", "Warmth");
    sat.addKnob ("satMix", "Mix");

    clip.addKnob ("clipLevel", "Level");
    clip.addKnob ("clipSoft", "Softness");
    clip.addKnob ("clipAsym", "Asymmetry");
    clip.addChoice ("clipCurve", "Curve");

    mb.addKnob ("xoverLow", "X-Low");
    mb.addKnob ("band0Thresh", "Low Thr");
    mb.addKnob ("band0Ratio", "Low Ratio");
    mb.addKnob ("band0Gain", "Low Gain");
    mb.addKnob ("band1Thresh", "Mid Thr");
    mb.addKnob ("band1Ratio", "Mid Ratio");
    mb.addKnob ("band1Gain", "Mid Gain");
    mb.addKnob ("xoverHigh", "X-High");
    mb.addKnob ("band2Thresh", "High Thr");
    mb.addKnob ("band2Ratio", "High Ratio");
    mb.addKnob ("band2Gain", "High Gain");
    mb.addKnob ("mbAttack", "Attack");
    mb.addKnob ("mbRelease", "Release");
    mb.addChoice ("mbMode", "Mode");
    auto& m = p.meters;
    mb.setHeaderComponent (std::make_unique<mbgui::GrStrip> (std::vector<mbgui::GrStrip::Item> {
                               { "Lo", [&m] { return m.bandGr[0].load(); } },
                               { "Mid", [&m] { return m.bandGr[1].load(); } },
                               { "Hi", [&m] { return m.bandGr[2].load(); } } }),
                           330);

    dyn.addKnob ("dyn0Hz", "1 Freq");
    dyn.addKnob ("dyn0Q", "1 Q");
    dyn.addKnob ("dyn0Thresh", "1 Thr");
    dyn.addKnob ("dyn0Range", "1 Range");
    dyn.addChoice ("dyn0Mode", "1 Mode");
    dyn.addChoice ("dyn0Dir", "1 Action");
    dyn.addChoice ("dyn0Shape", "1 Shape");
    dyn.addKnob ("dyn0Detect", "1 Detect");
    dyn.addKnob ("dynAttack", "Attack");
    dyn.addKnob ("dyn1Hz", "2 Freq");
    dyn.addKnob ("dyn1Q", "2 Q");
    dyn.addKnob ("dyn1Thresh", "2 Thr");
    dyn.addKnob ("dyn1Range", "2 Range");
    dyn.addChoice ("dyn1Mode", "2 Mode");
    dyn.addChoice ("dyn1Dir", "2 Action");
    dyn.addChoice ("dyn1Shape", "2 Shape");
    dyn.addKnob ("dyn1Detect", "2 Detect");
    dyn.addKnob ("dynRelease", "Release");
    dyn.setHeaderComponent (std::make_unique<mbgui::GrStrip> (std::vector<mbgui::GrStrip::Item> {
                                { "1", [&m] { return m.dynGr[0].load(); } },
                                { "2", [&m] { return m.dynGr[1].load(); } } }),
                            190);

    glue.addKnob ("compThresh", "Threshold");
    glue.addKnob ("compRatio", "Ratio");
    glue.addKnob ("compAttack", "Attack");
    glue.addKnob ("compRelease", "Release");
    glue.addKnob ("compKnee", "Knee");
    glue.addChoice ("compStyle", "Style");
    glue.addKnob ("compScHpf", "SC HPF");
    glue.addKnob ("compMakeup", "Makeup");
    glue.addKnob ("compMix", "Mix");
    glue.addToggle ("compAutoRel", "Auto Rel");
    glue.addToggle ("compAutoMakeup", "Auto Gain");
    glue.setHeaderComponent (std::make_unique<mbgui::GrStrip> (std::vector<mbgui::GrStrip::Item> {
                                 { "GR", [&m] { return m.compGr.load(); } } }),
                             120);

    lim.addKnob ("limGain", "Drive");
    lim.addKnob ("limCeiling", "Ceiling");
    lim.addKnob ("limRelease", "Release");
    lim.addKnob ("limLink", "Link");
    lim.addKnob ("limTransients", "Transients");
    lim.addChoice ("limStyle", "Style");
    lim.addChoice ("lookahead", "Lookahead");
    lim.addToggle ("autoRelease", "Auto Rel");
    lim.addToggle ("truePeak", "True Peak");
    lim.addChoice ("dither", "Dither");
    lim.addToggle ("liveMode", "Live");
    lim.addChoice ("limMb", "Multiband");
    clip.setHeaderComponent (std::make_unique<mbgui::GrStrip> (std::vector<mbgui::GrStrip::Item> {
                                 { "", [&m] { return m.clip.load(); } } }),
                             70);
    {
        // With Multiband on, the reduction of each band before the final limiter shows next to its GR.
        auto mbOn = [this] { return proc.state.getRawParameterValue ("limMb")->load() > 0.5f && proc.state.getRawParameterValue ("limOn")->load() > 0.5f; };
        lim.setHeaderComponent (std::make_unique<mbgui::GrStrip> (std::vector<mbgui::GrStrip::Item> {
                                    { "Lo", [&m] { return m.limBandGr[0].load(); }, mbOn },
                                    { "Mid", [&m] { return m.limBandGr[1].load(); }, mbOn },
                                    { "Hi", [&m] { return m.limBandGr[2].load(); }, mbOn },
                                    { "GR", [&m] { return m.limGr.load(); } } }),
                                320);
    }

    meters.onMeasureGenreRange = [this] (int g) { analyzer.measureGenreRange (g); };
    meters.onGenreRangeChanged = [this] { analyzer.reloadGenreRange(); };

    // Clicking a block in the Chain bar shows that copy of the effect in its panel.
    chainStrip.onShowSlot = [this] (int slot)
    {
        if (auto* pnl = panelForModule (mb::moduleOfSlot (slot))) pnl->setCopy (mb::isSecondCopy (slot) ? 2 : 1);
    };
    chainStrip.isShown = [this] (int slot)
    {
        auto* pnl = panelForModule (mb::moduleOfSlot (slot));
        return pnl == nullptr || pnl->getCopy() == (mb::isSecondCopy (slot) ? 2 : 1);
    };

    // Header bar
    presetBox.setTextWhenNothingSelected ("Presets");
    presetBox.setTooltip ("Factory and user presets. Starting points, not finished masters.");
    presetBox.onChange = [this] { presetChosen(); };
    saveButton.setTooltip ("Save the current settings as a user preset.");
    saveButton.onClick = [this] { savePreset(); };
    undoButton.setTooltip ("Undo the last change.");
    redoButton.setTooltip ("Redo.");
    undoButton.onClick = [this] { proc.undoManager.undo(); };
    redoButton.onClick = [this] { proc.undoManager.redo(); };
    const char* names[] { "A", "B", "C", "D" };
    for (int i = 0; i < 4; ++i)
    {
        auto& b = snapButtons[(size_t) i];
        b.setButtonText (names[i]);
        b.setClickingTogglesState (false);
        b.setTooltip ("Snapshot " + String (names[i]) + ": stores the current settings in the active slot and recalls this one. "
                      "An empty slot starts as a copy of the current settings.");
        b.onClick = [this, i] { proc.selectSnapshot (i); };
        content.addAndMakeVisible (b);
    }
    bypassButton.setTooltip ("Level-matched bypass: hear the unprocessed input at the same loudness as the processed output, "
                             "so you judge the processing, not the volume change.");
    monoButton.setTooltip ("Listen in mono (L+R)/2 to check mono compatibility. Monitoring only: the meters still read the stereo output.");
    sideButton.setTooltip ("Listen to the side channel (L-R)/2 only: reveals stereo-only problems such as phasey reverb or harsh wide elements.");
    monoButton.onClick = [this] { setMonitor (proc.monitor.load() == MasterBlasterProcessor::monitorMono ? 0 : MasterBlasterProcessor::monitorMono); };
    sideButton.onClick = [this] { setMonitor (proc.monitor.load() == MasterBlasterProcessor::monitorSide ? 0 : MasterBlasterProcessor::monitorSide); };
    deltaButton.setTooltip ("Hear only what the processing adds or removes (processed minus level-matched input).");
    bypassButton.onClick = [this] { setCompare (proc.compare.load() == MasterBlasterProcessor::compareBypass ? 0 : MasterBlasterProcessor::compareBypass); };
    deltaButton.onClick = [this] { setCompare (proc.compare.load() == MasterBlasterProcessor::compareDelta ? 0 : MasterBlasterProcessor::compareDelta); };
    previewBox.addItem ("Preview: off", 1);
    for (int pf = mb::streaming::spotify; pf < mb::streaming::numPlatforms; ++pf)
        previewBox.addItem (String ("Preview: ") + mb::streaming::rule (pf).name, pf + 1);
    previewBox.setTooltip ("Streaming preview (MONITORING ONLY): hear your master at the level a streaming service will play it, "
                           "using the measured integrated loudness (and true peak). Use it to compare with references at the same level. "
                           "It changes the plugin's output, so TURN IT OFF BEFORE EXPORTING. Never saved with the session or presets.");
    previewBox.onChange = [this] { proc.preview.store (jmax (0, previewBox.getSelectedId() - 1)); timerCallback(); };
    for (auto* c : std::initializer_list<Component*> { &presetBox, &saveButton, &undoButton, &redoButton, &bypassButton, &deltaButton, &monoButton, &sideButton, &previewBox })
        content.addAndMakeVisible (c);

    for (auto* c : std::initializer_list<Component*> { &eq, &stereo, &sat, &mb, &dyn, &glue, &clip, &lim, &analyzer, &meters, &chainStrip })
        content.addAndMakeVisible (c);
    addAndMakeVisible (content);
    setLookAndFeel (&lnf); // after the children exist, so they all pick it up
    addMouseListener (this, true); // every click starts a new undo step

    // Rows: [EQ | Limiter] [Multiband | Glue] [Dynamic EQ | Stereo | Saturate] [Analyzer], meters on the right.
    leftW = std::max ({ eq.preferredWidth() + gap + lim.preferredWidth(), mb.preferredWidth() + gap + glue.preferredWidth() + gap + sat.preferredWidth(),
                       dyn.preferredWidth() + stereo.preferredWidth() + clip.preferredWidth() + 2 * gap });
    rowH = std::max ({ eq.preferredHeight(), lim.preferredHeight(), mb.preferredHeight(), glue.preferredHeight(), dyn.preferredHeight() });
    baseW = gap + leftW + gap + metersW + gap;
    baseH = headerH + chainH + gap + 3 * (rowH + gap) + analyzerH + gap;

    refreshPresetMenu();
    setResizable (true, true);
    setResizeLimits (baseW / 2, baseH / 2, baseW * 2, baseH * 2);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) baseW / baseH);
    setSize ((int) (baseW * 0.85), (int) (baseH * 0.85));
    startTimerHz (10);
}

MasterBlasterEditor::~MasterBlasterEditor()
{
    removeMouseListener (this);
    proc.auditionHz.store (0.0f); // a band audition must not outlive the window
    setLookAndFeel (nullptr);
}

void MasterBlasterEditor::mouseDown (const MouseEvent& e)
{
    if (e.originalComponent != &undoButton && e.originalComponent != &redoButton)
        proc.undoManager.beginNewTransaction();
}

void MasterBlasterEditor::timerCallback()
{
    {
        // Each panel shows copy 1 or 2 of its effect. If the copy shown has been removed
        // but the other is in the chain, switch to that one; if neither is, show the overlay.
        const auto order = proc.getChainOrder();
        auto inChain = [&order] (int slot) { return std::find (order.begin(), order.end(), slot) != order.end(); };
        for (int m = 0; m < mb::kNumModules; ++m)
            if (auto* pnl = panelForModule (m))
            {
                const bool c1 = inChain (m), c2 = inChain (m + mb::kNumModules);
                if (pnl->getCopy() == 2 && ! c2 && c1) pnl->setCopy (1);
                if (pnl->getCopy() == 1 && ! c1 && c2) pnl->setCopy (2);
                pnl->setRemoved (! c1 && ! c2);
            }
        // A Listen on an effect that has been removed would only play silence: turn it off.
        const int ls = proc.listenSlot.load();
        if (ls >= 0 && ! inChain (ls)) proc.listenSlot.store (-1);
    }
    undoButton.setEnabled (proc.undoManager.canUndo());
    redoButton.setEnabled (proc.undoManager.canRedo());
    for (int i = 0; i < 4; ++i)
    {
        auto& b = snapButtons[(size_t) i];
        const bool active = proc.getActiveSnapshot() == i;
        b.setToggleState (active, dontSendNotification);
        b.setAlpha (active || proc.snapshotUsed (i) ? 1.0f : 0.55f);
        const auto label = proc.snapshotLabel (i);
        const String tip = "Snapshot " + b.getButtonText() + (label.isNotEmpty() ? " (" + label + " starting point)" : String())
                           + ": stores the current settings in the active slot and recalls this one. An empty slot starts as a copy of the current settings.";
        if (b.getTooltip() != tip) b.setTooltip (tip);
    }
    bypassButton.setToggleState (proc.compare.load() == MasterBlasterProcessor::compareBypass, dontSendNotification);
    deltaButton.setToggleState (proc.compare.load() == MasterBlasterProcessor::compareDelta, dontSendNotification);
    monoButton.setToggleState (proc.monitor.load() == MasterBlasterProcessor::monitorMono, dontSendNotification);
    sideButton.setToggleState (proc.monitor.load() == MasterBlasterProcessor::monitorSide, dontSendNotification);
    {
        const int pf = proc.preview.load();
        if (previewBox.getSelectedId() != pf + 1 && ! previewBox.isPopupActive()) previewBox.setSelectedId (pf + 1, dontSendNotification);
        previewBox.setColour (ComboBox::backgroundColourId, pf != 0 ? mbgui::colours::accent2 : mbgui::colours::bg);
        previewBox.setColour (ComboBox::textColourId, pf != 0 ? mbgui::colours::bg : mbgui::colours::dim);
        previewBox.setColour (ComboBox::arrowColourId, pf != 0 ? mbgui::colours::bg : mbgui::colours::dim);
    }
    if (presetBox.getText() != proc.currentPresetName && ! presetBox.isPopupActive())
        presetBox.setText (proc.currentPresetName, dontSendNotification);
}

mbgui::Panel* MasterBlasterEditor::panelForModule (int m)
{
    switch (m)
    {
        case mb::modEq: return &eq;
        case mb::modStereo: return &stereo;
        case mb::modMulti: return &mb;
        case mb::modDynEq: return &dyn;
        case mb::modGlue: return &glue;
        case mb::modSat: return &sat;
        case mb::modClip: return &clip;
        default: return nullptr; // Match EQ lives in the analyzer
    }
}

void MasterBlasterEditor::setCompare (int mode) { proc.compare.store (mode); timerCallback(); }
void MasterBlasterEditor::setMonitor (int mode) { proc.monitor.store (mode); timerCallback(); }

void MasterBlasterEditor::refreshPresetMenu()
{
    presetBox.clear (dontSendNotification);
    const auto& factory = mbp::factoryPresets();
    presetBox.addSectionHeading ("Factory");
    for (size_t i = 0; i < factory.size(); ++i) presetBox.addItem (factory[i].name, (int) i + 1);
    userPresetFiles = proc.getUserPresets();
    if (! userPresetFiles.isEmpty())
    {
        presetBox.addSeparator();
        presetBox.addSectionHeading ("User");
        for (int i = 0; i < userPresetFiles.size(); ++i)
            presetBox.addItem (userPresetFiles[i].getFileNameWithoutExtension(), 1000 + i);
    }
    presetBox.setText (proc.currentPresetName, dontSendNotification);
}

void MasterBlasterEditor::presetChosen()
{
    const int id = presetBox.getSelectedId();
    if (id <= 0) return;
    if (id >= 1000) proc.loadUserPreset (userPresetFiles[id - 1000]);
    else proc.setCurrentProgram (id - 1);
    presetBox.setText (proc.currentPresetName, dontSendNotification);
}

void MasterBlasterEditor::savePreset()
{
    saveDialog = std::make_unique<AlertWindow> ("Save preset", "Name for this preset:", MessageBoxIconType::NoIcon, this);
    saveDialog->addTextEditor ("name", proc.currentPresetName);
    saveDialog->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
    saveDialog->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
    saveDialog->enterModalState (true, ModalCallbackFunction::create ([this] (int result)
    {
        if (result == 1 && saveDialog != nullptr)
        {
            const auto name = saveDialog->getTextEditorContents ("name");
            if (proc.saveUserPreset (name)) refreshPresetMenu();
        }
        saveDialog.reset();
    }), false);
}

void MasterBlasterEditor::paint (Graphics& g)
{
    g.fillAll (mbgui::colours::bg);
    const float scale = (float) getWidth() / (float) baseW;
    g.addTransform (AffineTransform::scale (scale));
    g.setColour (mbgui::colours::text);
    g.setFont (FontOptions (22.0f, Font::bold));
    g.drawText ("MASTER BLASTER", 12, 0, 220, headerH, Justification::centredLeft);
}

void MasterBlasterEditor::resized()
{
    const float scale = (float) getWidth() / (float) baseW;
    content.setBounds (0, 0, baseW, baseH);
    content.setTransform (AffineTransform::scale (scale));

    // Header: presets | snapshots | undo/redo | compare
    {
        auto h = Rectangle<int> (230, 0, gap + leftW - 230, headerH).withSizeKeepingCentre (gap + leftW - 230, 28);
        presetBox.setBounds (h.removeFromLeft (230));
        h.removeFromLeft (6);
        saveButton.setBounds (h.removeFromLeft (56));
        h.removeFromLeft (24);
        for (auto& b : snapButtons) { b.setBounds (h.removeFromLeft (30)); h.removeFromLeft (3); }
        h.removeFromLeft (21);
        undoButton.setBounds (h.removeFromLeft (52));
        h.removeFromLeft (4);
        redoButton.setBounds (h.removeFromLeft (52));
    }
    {
        // Compare and monitor buttons sit above the meter column
        auto c = Rectangle<int> (gap + leftW + gap, 0, metersW, headerH).withSizeKeepingCentre (metersW, 28);
        const int w = (metersW - 3 * 5) / 4;
        for (auto* b : { &bypassButton, &deltaButton, &monoButton, &sideButton }) { b->setBounds (c.removeFromLeft (w)); c.removeFromLeft (5); }
        // Streaming preview sits just left of them, in the free space after Redo.
        previewBox.setBounds (Rectangle<int> (gap + leftW + gap - 9 - 122, 0, 122, headerH).withSizeKeepingCentre (122, 28));
    }

    auto placeRow = [&] (std::initializer_list<mbgui::Panel*> panels, int y)
    {
        int x = gap;
        const int fixed = [&] { int w = 0; for (auto* p : panels) w += p->preferredWidth(); return w; }();
        const int extra = leftW - fixed - gap * ((int) panels.size() - 1);
        const int last = (int) panels.size() - 1;
        int i = 0;
        for (auto* p : panels)
        {
            // Spare width goes to the last panel(s); here it is shared between all but the first.
            int w = p->preferredWidth();
            if (i > 0) w += extra / last + (i == last ? extra % jmax (1, last) : 0);
            p->setBounds (x, y, w, rowH);
            x += w + gap;
            ++i;
        }
    };
    chainStrip.setBounds (gap, headerH, baseW - 2 * gap, chainH);
    int y = headerH + chainH + gap;
    placeRow ({ &eq, &lim }, y);            y += rowH + gap;
    placeRow ({ &mb, &glue, &sat }, y);     y += rowH + gap;
    placeRow ({ &dyn, &stereo, &clip }, y); y += rowH + gap;
    analyzer.setBounds (gap, y, leftW, analyzerH);
    meters.setBounds (gap + leftW + gap, headerH + chainH + gap, metersW, baseH - headerH - chainH - 2 * gap);
}
