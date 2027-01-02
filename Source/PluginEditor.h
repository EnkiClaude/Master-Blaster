#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "PluginProcessor.h"

namespace mbgui
{
namespace colours
{
const juce::Colour bg { 0xff101317 }, panel { 0xff181c22 }, panelEdge { 0xff262c35 };
const juce::Colour text { 0xffdfe5ec }, dim { 0xff7d8794 }, accent { 0xff35d0ba }, accent2 { 0xffffb547 }, warn { 0xffff5a5f };
const juce::Colour ref { 0xffb48cff };
} // namespace colours

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;
    juce::Font getLabelFont (juce::Label&) override { return juce::Font (juce::FontOptions (12.0f)); }
};

// A labelled rotary knob attached to a parameter. Double-click resets it; click the value to type one.
class Knob : public juce::Component
{
public:
    Knob (mbp::APVTS& s, const juce::String& paramId, const juce::String& label);
    void resized() override;

private:
    juce::String id;
    bool auditioning = false;
    juce::Slider slider;
    juce::Label label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
};

class Toggle : public juce::Component
{
public:
    Toggle (mbp::APVTS& s, const juce::String& paramId, const juce::String& label);
    void resized() override { button.setBounds (getLocalBounds().withSizeKeepingCentre (getWidth() - 4, juce::jmin (24, getHeight()))); }

private:
    juce::ToggleButton button;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> att;
};

class Choice : public juce::Component
{
public:
    Choice (mbp::APVTS& s, const juce::String& paramId, const juce::String& label);
    void resized() override;

private:
    juce::ComboBox box;
    juce::Label label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> att;
};

// Small horizontal gain-reduction bars, used in a panel's title bar.
class GrStrip : public juce::Component, private juce::Timer
{
public:
    struct Item { juce::String name; std::function<float()> value; std::function<bool()> active = {}; }; // inactive items are hidden
    explicit GrStrip (std::vector<Item> items, float maxDb = 12.0f);
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    std::vector<Item> items;
    std::vector<float> shown;
    float maxDb;
};

// A module panel: a title bar with a power switch, then a grid of controls.
// When the module is switched off its controls are dimmed but stay editable.
class Panel : public juce::Component
{
public:
    static constexpr int cellW = 74, cellH = 90, titleH = 30, pad = 8;

    Panel (mbp::APVTS& s, const juce::String& title, const juce::String& powerParam, int columns);
    void addKnob (const juce::String& id, const juce::String& label);
    void addToggle (const juce::String& id, const juce::String& label);
    void addChoice (const juce::String& id, const juce::String& label);
    void addSpacer();
    void setHeaderComponent (std::unique_ptr<juce::Component> c, int width);
    // A parameter toggle in the title bar (follows the copy being shown).
    void setHeaderToggle (const juce::String& id, const juce::String& label, int width);
    void setRemoved (bool r) { if (r != removed) { removed = r; setAlpha (r ? 0.55f : 1.0f); repaint(); } }
    // Show the effect's first or second copy (rebuilds the controls with that copy's parameters).
    void setCopy (int copy);
    int getCopy() const { return shownCopy; }
    void paintOverChildren (juce::Graphics&) override;
    int preferredWidth() const { return columns * cellW + 2 * pad; }
    int preferredHeight() const;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void updateDim();
    void build();
    struct Spec { int kind; juce::String id, label; }; // kind: 0 knob, 1 toggle, 2 choice, 3 spacer
    std::vector<Spec> specs;
    juce::String powerId;
    int shownCopy = 1;
    mbp::APVTS& state;
    juce::String title;
    int columns;
    std::unique_ptr<juce::ToggleButton> power;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> powerAtt;
    std::vector<std::unique_ptr<juce::Component>> items;
    std::unique_ptr<juce::Component> header;
    int headerW = 0;
    juce::String headerToggleId, headerToggleLabel;
    bool removed = false;
};

// Long-term average spectrum of the output, an optional reference track's
// spectrum (loudness-aligned) and the EQ curve.
class Analyzer : public juce::Component, private juce::Timer
{
public:
    explicit Analyzer (MasterBlasterProcessor&);
    ~Analyzer() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void computeReference (juce::File);           // analyses a file in the background
    bool hasReference() const { return ! refCurve.empty(); }
    // Genre tonal range: measure songs the user picks (in the background) and save the range.
    void measureGenreRange (int genre);
    void measureGenreRange (int genre, const juce::Array<juce::File>& songs);
    void reloadGenreRange() { tonalGenre = -1; }
    // Average power spectrum of a whole file (first 10 minutes), mono; false if unreadable.
    static bool measureFile (const juce::File&, const std::atomic<bool>& alive, std::vector<float>& power, double& sampleRate);

private:
    static constexpr int fftOrder = 13, fftSize = 1 << fftOrder, numPoints = 240;
    void timerCallback() override;
    void loadReference();
    static std::vector<float> toCurve (const std::vector<float>& power, double sampleRate);
    float xForFreq (float f) const;
    float eqResponseDb (float f) const;

    MasterBlasterProcessor& proc;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> fftData, avgPower;
    std::vector<float> outCurve, refCurve;
    juce::String refName;
    juce::TextButton loadButton { "Load reference..." }, clearButton { "Clear" }, learnButton { "Learn match" }, hearRefButton { "Hear ref" };
    juce::ToggleButton matchToggle { "Match EQ" };
    juce::Slider matchAmount;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> matchToggleAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> matchAmountAtt;
    juce::String matchStatus;
    std::vector<float> alignedReference() const;
    mb::tonal::Profile tonal;        // the range for the chosen genre (empty if none measured)
    int tonalGenre = -1, tonalTick = 0;
    juce::String tonalHint, tonalStatus;
    bool tonalBusy = false;
public:
    void learnMatch(); // also used by the snapshot tool's checks
private:
    std::unique_ptr<juce::FileChooser> chooser;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    juce::Rectangle<float> plot;
};

// The processing order: drag a block to move it, x to remove it, "+ Add" to put a
// removed module back, "Reset" for the standard order. The fixed stages (input,
// drive, limiter, output) are shown greyed out at either end.
class ChainStrip : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit ChainStrip (MasterBlasterProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverX = -1; hoverChip = -1; repaint(); }

private:
    void timerCallback() override;
    void layoutChips();
    int chipAt (juce::Point<float> p) const;
    bool onCross (int chip, juce::Point<float> p) const;
    bool onListen (int chip, juce::Point<float> p) const;
public:
    std::function<void (int slot)> onShowSlot;          // a block was clicked: show that copy in its panel
    std::function<bool (int slot)> isShown;             // is this copy the one its panel shows?
private:
    int insertIndexFor (float x) const;
    void showAddMenu();

    MasterBlasterProcessor& proc;
    std::vector<int> order;
    std::vector<juce::Rectangle<float>> chips;
    juce::Rectangle<float> chipArea, startArea, endArea;
    juce::TextButton addButton { "+ Add" }, resetButton { "Reset" };
    int dragChip = -1, hoverChip = -1;
    float dragX = 0.0f, hoverX = -1.0f;
    bool dragging = false;
};

// Loudness, peak, correlation and gain-reduction readouts, with Auto Match.
class MeterPanel : public juce::Component, private juce::Timer
{
public:
    explicit MeterPanel (MasterBlasterProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    std::function<void (int genre)> onMeasureGenreRange; // set by the editor (the Analyzer does the measuring)
    std::function<void()> onGenreRangeChanged;

private:
    void timerCallback() override;

    MasterBlasterProcessor& proc;
    Knob target;
    juce::TextButton matchButton { "Auto Match" }, variationsButton { "A-D ideas" }, resetButton { "Reset" }, reportButton { "Save report" }, targetsButton;
    void showTargetsMenu();
    void updateTargetsButton();
    int shownGenre = -1;
    std::unique_ptr<juce::FileChooser> reportChooser;
    void saveReport();
    struct Disp { float in = -150, out = -150, tp = -150, comp = 0, lim = 0, clip = 0, makeup = 0, match = 0, m = -150, s = -150, i = -150, lra = 0, corr = 1, psr = 0, psrMin = 0, stMax = -150; bool psrValid = false; } d;
    std::array<float, MasterBlasterProcessor::historySize> histS {}, histM {};
    juce::Rectangle<int> historyArea;
    // Vectorscope: an image with persistence; new dots are drawn over a slowly fading copy.
    juce::Image scope;
    std::vector<float> scopeL, scopeR;
    void updateScope (int size);
    juce::String status;

    int lastMatchSerial = -1; // shows Auto Match's status when it changes
};
} // namespace mbgui

class MasterBlasterEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MasterBlasterEditor (MasterBlasterProcessor&);
    ~MasterBlasterEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    mbgui::Analyzer& getAnalyzer() { return analyzer; }
    MasterBlasterProcessor& getProcessor() { return proc; }

private:
    void timerCallback() override;
    void refreshPresetMenu();
    void presetChosen();
    void savePreset();
    void setCompare (int mode);
    void setMonitor (int mode);
    mbgui::Panel* panelForModule (int m);

    MasterBlasterProcessor& proc;
    mbgui::LookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 600 };
    juce::Component content;
    mbgui::Panel eq, stereo, sat, mb, dyn, glue, clip, lim;
    mbgui::Analyzer analyzer;
    mbgui::MeterPanel meters;
    mbgui::ChainStrip chainStrip;

    juce::ComboBox presetBox;
    juce::TextButton saveButton { "Save" }, undoButton { "Undo" }, redoButton { "Redo" };
    std::array<juce::TextButton, 4> snapButtons;
    juce::TextButton bypassButton { "Bypass" }, deltaButton { "Delta" }, monoButton { "Mono" }, sideButton { "Side" };
    juce::ComboBox previewBox; // streaming preview (monitoring only)
    juce::Array<juce::File> userPresetFiles;
    std::unique_ptr<juce::AlertWindow> saveDialog;

    int baseW = 0, baseH = 0, leftW = 0, rowH = 0;
    static constexpr int headerH = 50, chainH = 40, gap = 8, analyzerH = 230, metersW = 300;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterBlasterEditor)
};
