#include "PluginEditor.h"

#include <array>
#include <cmath>

//==============================================================================
// Palette, fonts and small custom widgets (all internal to the editor)
//==============================================================================
namespace
{
    using namespace juce;

    namespace col
    {
        const Colour bg        { 0xff0b0e13 };
        const Colour panel     { 0xff131820 };
        const Colour panelHi   { 0xff1b222c };
        const Colour stroke    { 0xff28323f };
        const Colour track     { 0xff232c38 };
        const Colour text      { 0xffe9eef4 };
        const Colour dim       { 0xff7c8999 };
        const Colour accent    { 0xff38e0b3 };
        const Colour amber     { 0xffffb454 };
    }

    const char* const kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    bool isBlackKey (int midi)
    {
        switch (((midi % 12) + 12) % 12)
        {
            case 1: case 3: case 6: case 8: case 10: return true;
            default: return false;
        }
    }

    String noteName (int midi)
    {
        const int pc = ((midi % 12) + 12) % 12;
        const int oct = (int) std::floor ((double) midi / 12.0) - 1;
        return String (kNoteNames[pc]) + String (oct);
    }

    Font uiFont (float size, bool bold = false)
    {
        return Font (FontOptions (size, bold ? Font::bold : Font::plain));
    }

    //==========================================================================
    class VoxLookAndFeel : public LookAndFeel_V4
    {
    public:
        VoxLookAndFeel()
        {
            setColour (PopupMenu::backgroundColourId,            col::panelHi);
            setColour (PopupMenu::textColourId,                  col::text);
            setColour (PopupMenu::highlightedBackgroundColourId, col::accent);
            setColour (PopupMenu::highlightedTextColourId,       col::bg);
            setColour (PopupMenu::headerTextColourId,            col::dim);

            setColour (ComboBox::backgroundColourId,     col::panelHi);
            setColour (ComboBox::textColourId,           col::text);
            setColour (ComboBox::outlineColourId,        col::stroke);
            setColour (ComboBox::arrowColourId,          col::dim);
            setColour (ComboBox::focusedOutlineColourId, col::accent);

            setColour (Label::textColourId, col::text);
            setColour (Slider::rotarySliderFillColourId,    col::accent);
            setColour (Slider::rotarySliderOutlineColourId, col::track);
            setColour (TextButton::buttonColourId,   col::panelHi);
            setColour (TextButton::buttonOnColourId, col::accent);
            setColour (TextButton::textColourOffId,  col::text);
            setColour (TextButton::textColourOnId,   col::bg);
        }

        Font getComboBoxFont (ComboBox&) override { return uiFont (12.0f); }
        Font getPopupMenuFont() override          { return uiFont (12.5f); }
        Font getTextButtonFont (TextButton&, int) override { return uiFont (10.5f, true); }

        void drawRotarySlider (Graphics& g, int x, int y, int width, int height, float pos,
                               float startAngle, float endAngle, Slider&) override
        {
            const auto area = Rectangle<int> (x, y, width, height).toFloat();
            const float radius = jmin (area.getWidth(), area.getHeight()) * 0.5f;
            const Point<float> centre (area.getCentreX(), area.getCentreY());

            const float arcR  = radius - 3.0f;
            const float angle = startAngle + pos * (endAngle - startAngle);
            const PathStrokeType thick (5.0f, PathStrokeType::curved, PathStrokeType::rounded);

            Path bgArc;
            bgArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
            g.setColour (col::track);
            g.strokePath (bgArc, thick);

            if (angle - startAngle > 0.002f)
            {
                Path val;
                val.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, angle, true);
                g.setColour (col::accent);
                g.strokePath (val, thick);
            }

            const float bodyR = jmax (4.0f, arcR - 10.0f);
            g.setColour (col::panelHi);
            g.fillEllipse (centre.x - bodyR, centre.y - bodyR, bodyR * 2.0f, bodyR * 2.0f);
            g.setColour (col::stroke);
            g.drawEllipse (centre.x - bodyR, centre.y - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.2f);

            Path pointer;
            pointer.addRoundedRectangle (-1.5f, -bodyR + 3.0f, 3.0f, bodyR * 0.55f, 1.5f);
            pointer.applyTransform (AffineTransform::rotation (angle).translated (centre.x, centre.y));
            g.setColour (col::text);
            g.fillPath (pointer);
        }

        void drawToggleButton (Graphics& g, ToggleButton& b, bool highlighted, bool down) override
        {
            const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
            const bool on = b.getToggleState();

            g.setColour (on ? col::accent
                            : (highlighted || down ? col::panelHi.brighter (0.18f) : col::panelHi));
            g.fillRoundedRectangle (r, 7.0f);
            g.setColour (on ? col::accent : col::stroke);
            g.drawRoundedRectangle (r, 7.0f, 1.0f);

            g.setColour (on ? col::bg : col::text);
            g.setFont (uiFont (10.5f, true));
            g.drawText (b.getButtonText(), b.getLocalBounds(), Justification::centred, false);
        }
    };

    //==========================================================================
    /** Rotary knob with a caption above and a value readout below. */
    class Knob : public Component
    {
    public:
        explicit Knob (const String& caption) : title (caption)
        {
            addAndMakeVisible (slider);
            slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
            slider.setRotaryParameters (MathConstants<float>::pi * 1.25f,
                                        MathConstants<float>::pi * 2.75f, true);
            slider.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
            slider.setWantsKeyboardFocus (false);
        }

        void setValueText (const String& t)
        {
            if (valueText != t) { valueText = t; repaint(); }
        }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (col::dim);
            g.setFont (uiFont (9.0f, true));
            g.drawText (title, r.removeFromTop (15), Justification::centred, false);
            g.setColour (col::text);
            g.setFont (uiFont (11.0f));
            g.drawText (valueText, r.removeFromBottom (16), Justification::centred, false);
        }

        void resized() override
        {
            slider.setBounds (getLocalBounds().withTrimmedTop (14).withTrimmedBottom (16).reduced (4, 0));
        }

        Slider slider;

    private:
        String title, valueText;
    };

    //==========================================================================
    /** Tuner arc: input deviation (amber ring) and corrected pitch (mint dot). */
    class PitchArc : public Component
    {
    public:
        void setState (bool v, float hzIn, float inCentsIn, float outCentsIn, float outMidiIn, bool extIn)
        {
            if (v == voiced && extIn == external
                 && std::abs (inCentsIn - inCents) < 0.2f
                 && std::abs (outCentsIn - outCents) < 0.2f
                 && std::abs (outMidiIn - outMidi) < 0.005f
                 && std::abs (hzIn - hz) < 0.05f)
                return;

            voiced = v; external = extIn; hz = hzIn; inCents = inCentsIn; outCents = outCentsIn; outMidi = outMidiIn;
            repaint();
        }

        void paint (Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float cx = b.getCentreX();
            const float cy = b.getHeight() - 26.0f;
            const float R  = jmin (b.getWidth() * 0.5f - 10.0f, cy - 16.0f);

            const float a0 = MathConstants<float>::pi;
            const float a1 = MathConstants<float>::twoPi;
            const float aMid = MathConstants<float>::pi * 1.5f;

            const auto angleFor = [a0, a1] (float cents)
            {
                return a0 + (jlimit (-50.0f, 50.0f, cents) + 50.0f) / 100.0f * (a1 - a0);
            };

            const PathStrokeType thick (8.0f, PathStrokeType::curved, PathStrokeType::rounded);

            Path trackPath;
            trackPath.addCentredArc (cx, cy, R, R, 0.0f, a0, a1, true);
            g.setColour (col::track);
            g.strokePath (trackPath, thick);

            for (float c : { -50.0f, -25.0f, 0.0f, 25.0f, 50.0f })
            {
                const float a = angleFor (c);
                const bool isMid = std::abs (c) < 0.01f;
                const float inner = isMid ? R - 12.0f : R - 9.0f;
                const float outer = isMid ? R + 6.0f  : R + 3.0f;
                const Point<float> p1 (cx + inner * std::sin (a), cy - inner * std::cos (a));
                const Point<float> p2 (cx + outer * std::sin (a), cy - outer * std::cos (a));
                g.setColour (std::abs (c) < 0.01f ? col::dim.withAlpha (0.9f) : col::track.brighter (0.35f));
                g.drawLine ({ p1, p2 }, std::abs (c) < 0.01f ? 1.6f : 1.1f);
            }

            if (voiced)
            {
                const float ao = angleFor (outCents);

                Path val;
                val.addCentredArc (cx, cy, R, R, 0.0f, jmin (aMid, ao), jmax (aMid, ao), true);
                g.setColour (col::accent);
                g.strokePath (val, thick);

                drawMarker (g, cx, cy, R, angleFor (inCents), col::amber, false);
                drawMarker (g, cx, cy, R, ao, col::accent, true);
            }

            g.setFont (uiFont (34.0f, true));
            g.setColour (voiced ? col::text : col::dim.withAlpha (0.6f));
            g.drawText (voiced ? noteName ((int) std::lround (outMidi)) : String ("--"),
                        (int) (cx - 80.0f), (int) (cy - 68.0f), 160, 42,
                        Justification::centred, false);

            g.setFont (uiFont (10.5f));
            g.setColour (col::dim);
            g.drawText (voiced ? String::formatted ("%.1f Hz", hz) : String ("no pitch"),
                        (int) (cx - 80.0f), (int) (cy - 26.0f), 160, 16,
                        Justification::centred, false);

            g.setFont (uiFont (11.5f, true));
            g.setColour (voiced ? col::accent : col::dim);
            g.drawText (voiced ? String::formatted ("%+.0f ct", outCents) : String ("--"),
                        (int) (cx - 60.0f), (int) (b.getHeight() - 20.0f), 120, 16,
                        Justification::centred, false);

            if (external)
            {
                const auto pill = Rectangle<float> (b.getX() + 6.0f, b.getY() + 4.0f, 52.0f, 16.0f);
                g.setColour (col::amber.withAlpha (0.18f));
                g.fillRoundedRectangle (pill, 8.0f);
                g.setColour (col::amber);
                g.setFont (uiFont (8.5f, true));
                g.drawText ("MIDI", pill, Justification::centred, false);
            }
        }

    private:
        static void drawMarker (Graphics& g, float cx, float cy, float R, float a, Colour c, bool filled)
        {
            const float x = cx + R * std::sin (a);
            const float y = cy - R * std::cos (a);
            const float r = 6.0f;

            g.setColour (col::bg);
            g.fillEllipse (x - r - 1.0f, y - r - 1.0f, (r + 1.0f) * 2.0f, (r + 1.0f) * 2.0f);

            if (filled)
            {
                g.setColour (c);
                g.fillEllipse (x - r, y - r, r * 2.0f, r * 2.0f);
            }
            else
            {
                g.setColour (c);
                g.drawEllipse (x - r + 1.0f, y - r + 1.0f, (r - 1.0f) * 2.0f, (r - 1.0f) * 2.0f, 2.0f);
            }
        }

        bool  voiced = false, external = false;
        float hz = 0.0f, inCents = 0.0f, outCents = 0.0f, outMidi = 0.0f;
    };

    //==========================================================================
    /** Two-and-a-bit octave piano strip (C2..B5). */
    class Keyboard : public Component
    {
    public:
        static constexpr int kLow = 36, kHigh = 83, kNumWhite = 28;

        void setState (bool voicedIn, int detected, int target, int key, int scale)
        {
            if (voicedIn == voiced && detected == detNote && target == tgtNote
                 && key == curKey && scale == curScale)
                return;

            voiced = voicedIn; detNote = detected; tgtNote = target; curKey = key; curScale = scale;
            repaint();
        }

        void paint (Graphics& g) override
        {
            std::array<Rectangle<float>, kHigh - kLow + 1> whiteRects, blackRects;

            const float ww = (float) getWidth() / (float) kNumWhite;
            const float H  = (float) getHeight();
            const float bw = ww * 0.62f;
            const float bh = H * 0.62f;

            int wIdx = 0;
            for (int m = kLow; m <= kHigh; ++m)
            {
                if (! isBlackKey (m))
                {
                    whiteRects[(size_t) (m - kLow)] = { wIdx * ww + 0.5f, 0.0f, ww - 1.0f, H - 1.0f };
                    ++wIdx;
                }
                else
                {
                    blackRects[(size_t) (m - kLow)] = { wIdx * ww - bw * 0.5f, 0.0f, bw, bh };
                }
            }

            const auto rectFor = [&] (int m) -> Rectangle<float>
            {
                return isBlackKey (m) ? blackRects[(size_t) (m - kLow)] : whiteRects[(size_t) (m - kLow)];
            };

            for (int m = kLow; m <= kHigh; ++m)
            {
                const bool black = isBlackKey (m);
                const auto r = rectFor (m);

                g.setColour (black ? col::bg.brighter (0.22f) : col::panelHi);
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (col::stroke);
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);

                if (voxtune::scaleContainsPitchClass (curKey, curScale, ((m % 12) + 12) % 12))
                {
                    g.setColour (col::accent);
                    g.fillRoundedRectangle (r.withTop (r.getBottom() - 5.0f).reduced (2.5f, 1.0f), 2.0f);
                }
            }

            const auto highlight = [&] (int m, Colour fill, Colour line)
            {
                if (m < kLow || m > kHigh)
                    return;

                const auto r = rectFor (m);
                g.setColour (fill);
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (line);
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.5f);
            };

            if (voiced && detNote != tgtNote)
                highlight (detNote, col::amber.withAlpha (0.22f), col::amber);

            if (voiced)
                highlight (tgtNote, col::accent.withAlpha (0.32f), col::accent);

            g.setFont (uiFont (9.0f));
            g.setColour (col::dim);
            for (int m = kLow; m <= kHigh; ++m)
                if (m % 12 == 0)
                    g.drawText (noteName (m),
                                whiteRects[(size_t) (m - kLow)].withTop (H - 22.0f).withHeight (13.0f).toNearestInt(),
                                Justification::centred, false);
        }

    private:
        bool voiced = false;
        int  detNote = -1, tgtNote = -1, curKey = 0, curScale = 1;
    };

    //==========================================================================
    /** Small horizontal meter with a caption. */
    class BarMeter : public Component
    {
    public:
        explicit BarMeter (const String& cap) : caption (cap) {}

        void setValue (float v)
        {
            v = jlimit (0.0f, 1.0f, v);
            if (std::abs (v - value) > 0.01f)
            {
                value = v;
                repaint();
            }
        }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (col::dim);
            g.setFont (uiFont (8.5f, true));
            g.drawText (caption, r.removeFromTop (12), Justification::centredLeft, false);

            auto bar = r.withSizeKeepingCentre (r.getWidth(), 6).toFloat();
            g.setColour (col::track);
            g.fillRoundedRectangle (bar, 3.0f);

            if (value > 0.001f)
            {
                g.setColour (value > 0.85f ? col::amber : col::accent);
                g.fillRoundedRectangle (bar.withWidth (jmax (3.0f, bar.getWidth() * value)), 3.0f);
            }
        }

    private:
        String caption;
        float value = 0.0f;
    };

    //==========================================================================
    struct KnobSpec { const char* id; const char* caption; };

    class KnobBank : public Component
    {
    public:
        KnobBank (juce::AudioProcessorValueTreeState& s, std::initializer_list<KnobSpec> specs, int cols)
            : state (s), columns (cols)
        {
            for (const auto& sp : specs)
            {
                auto item = std::make_unique<Item> (state, sp);
                addAndMakeVisible (item->knob);
                items.push_back (std::move (item));
            }
        }

        void resized() override
        {
            if (items.empty())
                return;

            const int cols = columns;
            const int rows = ((int) items.size() + cols - 1) / cols;
            const int w = getWidth() / cols;
            const int h = getHeight() / rows;

            for (size_t i = 0; i < items.size(); ++i)
            {
                const int c = (int) (i % (size_t) cols);
                const int r = (int) (i / (size_t) cols);
                items[i]->knob.setBounds (c * w, r * h, w, h);
            }
        }

        void refresh()
        {
            for (auto& it : items)
            {
                auto* p = state.getParameter (it->id);
                if (p == nullptr)
                    continue;

                String t = p->getCurrentValueAsText();
                const String label = p->getLabel();
                if (label.isNotEmpty() && t != "Off")
                    t += " " + label;

                it->knob.setValueText (t);
            }
        }

    private:
        struct Item
        {
            Item (juce::AudioProcessorValueTreeState& s, const KnobSpec& sp)
                : knob (sp.caption), id (sp.id)
            {
                att = std::make_unique<juce::SliderParameterAttachment> (*s.getParameter (sp.id), knob.slider);
            }

            Knob knob;
            std::unique_ptr<juce::SliderParameterAttachment> att;
            const char* id;
        };

        juce::AudioProcessorValueTreeState& state;
        int columns;
        std::vector<std::unique_ptr<Item>> items;
    };

    //==========================================================================
    class ToggleBank : public Component
    {
    public:
        ToggleBank (juce::AudioProcessorValueTreeState& s, std::initializer_list<std::pair<const char*, const char*>> specs)
        {
            for (const auto& sp : specs)
            {
                auto b = std::make_unique<juce::ToggleButton> (sp.second);
                b->setClickingTogglesState (true);
                addAndMakeVisible (*b);
                atts.push_back (std::make_unique<juce::ButtonParameterAttachment> (*s.getParameter (sp.first), *b));
                buttons.push_back (std::move (b));
            }
        }

        void resized() override
        {
            if (buttons.empty())
                return;

            const int n = (int) buttons.size();
            const int w = getWidth() / n;
            for (int i = 0; i < n; ++i)
                buttons[(size_t) i]->setBounds (i * w, 0, w - 6, getHeight());
        }

    private:
        std::vector<std::unique_ptr<juce::ToggleButton>> buttons;
        std::vector<std::unique_ptr<juce::ButtonParameterAttachment>> atts;
    };
} // anonymous namespace

//==============================================================================
// Editor implementation
//==============================================================================
struct VoxTuneAudioProcessorEditor::Impl : public juce::Component,
                                           public juce::FileDragAndDropTarget
{
public:
    explicit Impl (VoxTuneAudioProcessor& p)
        : proc (p),
          pitchKnobs (p.apvts, { { "retune", "RETUNE SPEED" }, { "amount", "AMOUNT" }, { "tolerance", "TOLERANCE" },
                                 { "mix", "PITCH MIX" }, { "transpose", "TRANSPOSE" }, { "midiOffset", "MIDI OFFSET" },
                                 { "timStrength", "TIMING" }, { "timMax", "TIMING RANGE" }, { "timGrid", "TIMING GRID" } }, 3),
          pitchToggles (p.apvts, { { "formant", "FORMANT" }, { "octave", "OCTAVE MATCH" }, { "timOn", "TIMING" } }),
          toneKnobs (p.apvts, { { "hpf", "HIGH-PASS" }, { "gate", "GATE" }, { "deess", "DE-ESSER" },
                                { "eqLow", "EQ LOW" }, { "eqMud", "EQ MUD" }, { "eqPres", "EQ PRESENCE" }, { "eqAir", "EQ AIR" },
                                { "compThresh", "COMP THRESH" }, { "compRatio", "COMP RATIO" }, { "compAttack", "ATTACK" },
                                { "compRelease", "RELEASE" }, { "compMakeup", "MAKEUP" }, { "sat", "SATURATION" } }, 5),
          fxKnobs (p.apvts, { { "double", "DOUBLER" }, { "revMix", "REVERB MIX" }, { "revDecay", "REVERB DECAY" },
                              { "revPre", "REVERB PRE-DLY" }, { "revTone", "REVERB DAMP" },
                              { "dlyMix", "DELAY MIX" }, { "dlyTime", "DELAY TIME" }, { "dlyFb", "DELAY FEEDBACK" },
                              { "gain", "OUTPUT GAIN" } }, 5),
          grMeter ("COMP GR"), deessMeter ("DE-ESS"), outMeter ("OUTPUT")
    {
        setLookAndFeel (&lnf);

        addAndMakeVisible (arc);
        addAndMakeVisible (keyboard);
        addAndMakeVisible (pitchKnobs);
        addAndMakeVisible (toneKnobs);
        addAndMakeVisible (fxKnobs);
        addAndMakeVisible (pitchToggles);
        addAndMakeVisible (grMeter);
        addAndMakeVisible (deessMeter);
        addAndMakeVisible (outMeter);

        for (auto* c : { (juce::Component*) &targetBox, (juce::Component*) &keyBox, (juce::Component*) &scaleBox,
                         (juce::Component*) &trackBox, (juce::Component*) &presetBox, (juce::Component*) &bypassButton,
                         (juce::Component*) &tabPitch, (juce::Component*) &tabTone, (juce::Component*) &tabFx,
                         (juce::Component*) &loadMidi, (juce::Component*) &clearMidi,
                         (juce::Component*) &learnBtn, (juce::Component*) &loadMinus })
            addAndMakeVisible (c);

        // ---- combos from the parameter choices --------------------------------
        const auto addChoices = [] (juce::ComboBox& box, juce::RangedAudioParameter* prm)
        {
            if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (prm))
                box.addItemList (c->choices, 1);
        };

        addChoices (targetBox, proc.apvts.getParameter ("target"));
        addChoices (keyBox,    proc.apvts.getParameter ("key"));
        addChoices (scaleBox,  proc.apvts.getParameter ("scale"));
        addChoices (trackBox,  proc.apvts.getParameter ("midiTrack"));

        aTarget = std::make_unique<juce::ComboBoxParameterAttachment> (*proc.apvts.getParameter ("target"),    targetBox);
        aKey    = std::make_unique<juce::ComboBoxParameterAttachment> (*proc.apvts.getParameter ("key"),       keyBox);
        aScale  = std::make_unique<juce::ComboBoxParameterAttachment> (*proc.apvts.getParameter ("scale"),     scaleBox);
        aTrack  = std::make_unique<juce::ComboBoxParameterAttachment> (*proc.apvts.getParameter ("midiTrack"), trackBox);

        bypassButton.setButtonText ("BYPASS");
        bypassButton.setClickingTogglesState (true);
        aBypass = std::make_unique<juce::ButtonParameterAttachment> (*proc.apvts.getParameter ("bypass"), bypassButton);

        // ---- presets (host programs) -------------------------------------------
        for (int i = 0; i < proc.getNumPrograms(); ++i)
            presetBox.addItem (proc.getProgramName (i), i + 1);
        presetBox.setSelectedItemIndex (proc.getCurrentProgram(), juce::dontSendNotification);
        presetBox.onChange = [this]
        {
            const int idx = presetBox.getSelectedItemIndex();
            if (idx >= 0)
                proc.setCurrentProgram (idx);
        };

        // ---- tabs ---------------------------------------------------------------
        for (auto* t : { &tabPitch, &tabTone, &tabFx })
        {
            t->setClickingTogglesState (true);
            t->setRadioGroupId (1001);
        }
        tabPitch.setConnectedEdges (juce::Button::ConnectedOnRight);
        tabTone.setConnectedEdges (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);
        tabFx.setConnectedEdges (juce::Button::ConnectedOnLeft);
        tabPitch.onClick = [this] { setPage (0); };
        tabTone.onClick  = [this] { setPage (1); };
        tabFx.onClick    = [this] { setPage (2); };

        // ---- MIDI file -----------------------------------------------------------
        loadMidi.onClick  = [this] { chooseMidiFile(); };
        clearMidi.onClick = [this] { proc.clearMidiFile(); updateMidiInfo(); };
        learnBtn.onClick  = [this] { toggleLearn(); };
        loadMinus.onClick = [this] { chooseMinusFile(); };

        // ---- pages ---------------------------------------------------------------
        registerPage (0, arc);       registerPage (0, keyboard);   registerPage (0, targetBox);
        registerPage (0, keyBox);    registerPage (0, scaleBox);   registerPage (0, trackBox);
        registerPage (0, pitchKnobs); registerPage (0, pitchToggles);
        registerPage (0, loadMidi);  registerPage (0, clearMidi);  registerPage (0, learnBtn);
        registerPage (0, loadMinus);
        registerPage (1, toneKnobs);
        registerPage (2, fxKnobs);   registerPage (2, grMeter);    registerPage (2, deessMeter);
        registerPage (2, outMeter);

        setPage (0);
        updateMidiInfo();
    }

    ~Impl() override
    {
        setLookAndFeel (nullptr);
    }

    //--------------------------------------------------------------------------
    void registerPage (int page, juce::Component& c)
    {
        pageItems.emplace_back (&c, page);
        c.setVisible (page == currentPage);
    }

    void setPage (int page)
    {
        currentPage = page;

        for (auto& it : pageItems)
            it.first->setVisible (it.second == page);

        tabPitch.setToggleState (page == 0, juce::dontSendNotification);
        tabTone.setToggleState  (page == 1, juce::dontSendNotification);
        tabFx.setToggleState    (page == 2, juce::dontSendNotification);

        resized();
        repaint();
    }

    //--------------------------------------------------------------------------
    void chooseMidiFile()
    {
        chooser = std::make_unique<juce::FileChooser> ("Load MIDI file", juce::File(), "*.mid;*.midi");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (f.existsAsFile())
                                  {
                                      proc.loadMidiFile (f);
                                      updateMidiInfo();
                                  }
                              });
    }

    void chooseMinusFile()
    {
        chooser = std::make_unique<juce::FileChooser> ("Load minus (mp3 / wav / flac / aiff / ogg)", juce::File(),
                                                       "*.mp3;*.wav;*.flac;*.aiff;*.aif;*.ogg");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (f.existsAsFile())
                                  {
                                      proc.loadMinusFile (f);
                                      refreshLearnText();
                                      repaint();
                                  }
                              });
    }

    void toggleLearn()
    {
        if (proc.isLearning())
            proc.stopLearnAndAnalyze();
        else
            proc.startLearn();

        refreshLearnText();
        repaint();
    }

    void refreshLearnText()
    {
        const bool learning = proc.isLearning();
        learnBtn.setButtonText (learning ? "STOP + ANALYZE" : "LEARN FROM SIDECHAIN");

        if (learning)
            learnText = String::formatted ("Capturing sidechain: %.1f s", proc.getLearnSeconds());
        else
            learnText = proc.getLearnSummary();
    }

    void updateMidiInfo()
    {
        const auto info = proc.getMidiFileInfo();

        if (! info.loaded)
            midiText = info.missing ? String ("File missing") : String ("No MIDI file (drop a .mid here)");
        else
            midiText = info.name + "  -  " + String (info.numNotes) + " notes  -  "
                       + String (info.seconds, 1) + " s";

        repaint();
    }

    // ---- drag & drop: .mid files and audio files (mp3 / wav / ...) ----------------
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        for (const auto& f : files)
            if (f.endsWithIgnoreCase (".mid") || f.endsWithIgnoreCase (".midi")
                 || VoxTuneAudioProcessor::isSupportedMinusFile (f))
                return true;
        return false;
    }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        for (const auto& f : files)
        {
            if (f.endsWithIgnoreCase (".mid") || f.endsWithIgnoreCase (".midi"))
            {
                proc.loadMidiFile (juce::File (f));
                updateMidiInfo();
                break;
            }

            if (VoxTuneAudioProcessor::isSupportedMinusFile (f))
            {
                proc.loadMinusFile (juce::File (f));
                refreshLearnText();
                repaint();
                break;
            }
        }
    }

    //--------------------------------------------------------------------------
    void refresh()
    {
        proc.rebuildMelodyIfTrackChanged();

        const bool  v   = proc.live.voiced.load();
        const float det = proc.live.detectionMidi.load();
        const float out = proc.live.outMidi.load();
        const float tgt = proc.live.targetMidi.load();
        const float hz  = proc.live.detectedHz.load();
        const bool  ext = proc.live.externalActive.load();

        const auto raw = [this] (const char* id) { return proc.apvts.getRawParameterValue (id)->load(); };

        const int transpose  = juce::roundToInt (raw ("transpose"));
        const int key        = juce::roundToInt (raw ("key"));
        const int scale      = juce::roundToInt (raw ("scale"));
        const int targetMode = juce::roundToInt (raw ("target"));
        const int shift      = targetMode == 0 ? transpose : 0;   // transpose only applies in scale mode

        const float inCents  = (det - (tgt - (float) shift)) * 100.0f;
        const float outCents = (out - tgt) * 100.0f;

        arc.setState (v, hz, inCents, outCents, out, ext);
        keyboard.setState (v, juce::roundToInt (det) - shift, juce::roundToInt (tgt) - shift, key, scale);

        pitchKnobs.refresh();
        toneKnobs.refresh();
        fxKnobs.refresh();
        refreshLearnText();

        // meters
        grMeter.setValue (proc.live.compReduction.load() / 24.0f);
        deessMeter.setValue (proc.live.deessReduction.load() / 12.0f);
        const float peak = proc.live.outputPeak.load();
        outMeter.setValue (peak > 0.0f ? (juce::Decibels::gainToDecibels (peak, -60.0f) + 60.0f) / 60.0f : 0.0f);

        if (presetBox.getSelectedItemIndex() != proc.getCurrentProgram())
            presetBox.setSelectedItemIndex (proc.getCurrentProgram(), juce::dontSendNotification);
    }

    //--------------------------------------------------------------------------
    void paint (juce::Graphics& g) override
    {
        g.fillAll (col::bg);

        g.setGradientFill (ColourGradient (col::panel.withAlpha (0.5f), 0.0f, 0.0f,
                                           col::bg, 0.0f, (float) getHeight(), false));
        g.fillRect (getLocalBounds());

        // ---- header ------------------------------------------------------------
        g.setColour (col::accent);
        g.fillRoundedRectangle (18.0f, 20.0f, 13.0f, 13.0f, 3.0f);

        g.setFont (uiFont (19.0f, true));
        g.setColour (col::text);
        g.drawText ("VOXTUNE", 38, 12, 140, 26, Justification::centredLeft, false);

        g.setFont (uiFont (9.0f, true));
        g.setColour (col::dim);
        g.drawText ("STUDIO VOCAL  -  PITCH + TONE", 152, 19, 240, 14, Justification::centredLeft, false);

        // ---- card --------------------------------------------------------------
        g.setColour (col::panel);
        g.fillRoundedRectangle (contentR.toFloat(), 10.0f);
        g.setColour (col::stroke);
        g.drawRoundedRectangle (contentR.toFloat().reduced (0.5f), 10.0f, 1.0f);

        // ---- latency readout in the tab row (right) ------------------------------
        {
            const double sr = proc.getSampleRate() > 0.0 ? proc.getSampleRate() : 48000.0;
            g.setFont (uiFont (9.0f, true));
            g.setColour (col::dim);
            g.drawText (String::formatted ("LATENCY  %.1f ms  |  %.1f kHz",
                                           1000.0 * proc.getLatencySamples() / sr, sr * 0.001),
                        tabRowR, Justification::centredRight, false);
        }

        if (currentPage == 0)
        {
            g.setFont (uiFont (8.5f, true));
            g.setColour (col::dim);
            g.drawText ("TARGET", capTargetR, Justification::centredLeft, false);
            g.drawText ("KEY",    capKeyR,    Justification::centredLeft, false);
            g.drawText ("SCALE",  capScaleR,  Justification::centredLeft, false);
            g.drawText ("TRACK",  capTrackR,  Justification::centredLeft, false);

            g.setFont (uiFont (10.0f));
            g.setColour (midiText.startsWith ("No MIDI") || midiText == "File missing" ? col::dim : col::text);
            g.drawText (midiText, midiLabelR, Justification::centredLeft, true);

            const bool learning = proc.isLearning();
            g.setColour (learning ? col::amber : (learnText.isEmpty() ? col::dim : col::text));
            g.drawText (learnText.isEmpty() ? String ("Sidechain + LEARN, or drop an mp3 / wav minus here") : learnText,
                        learnLabelR, Justification::centredLeft, true);
        }
    }

    //--------------------------------------------------------------------------
    void resized() override
    {
        auto b = getLocalBounds();

        auto header = b.removeFromTop (56);
        bypassButton.setBounds (header.getRight() - 18 - 88, 14, 88, 28);
        presetBox.setBounds (header.getRight() - 18 - 88 - 10 - 190, 14, 190, 28);

        auto card = b.reduced (14, 0).withTrimmedBottom (14);
        contentR = card;

        auto inner = card.reduced (12, 10);

        auto tabRow = inner.removeFromTop (30);
        tabRowR = tabRow;
        tabPitch.setBounds (tabRow.removeFromLeft (84));
        tabTone.setBounds  (tabRow.removeFromLeft (84));
        tabFx.setBounds    (tabRow.removeFromLeft (84));
        inner.removeFromTop (8);

        // ---------- pitch page ----------
        {
            auto page = inner;
            auto left = page.removeFromLeft (300);
            page.removeFromLeft (10);
            auto right = page;

            auto leftCol = left;
            arc.setBounds (leftCol.removeFromTop (236));
            leftCol.removeFromTop (8);
            keyboard.setBounds (leftCol);

            auto r = right;
            auto capRow = r.removeFromTop (14);
            capTargetR = capRow.removeFromLeft (140);
            capRow.removeFromLeft (8);
            capKeyR = capRow.removeFromLeft (70);
            capRow.removeFromLeft (8);
            capScaleR = capRow.removeFromLeft (150);
            capRow.removeFromLeft (8);
            capTrackR = capRow.removeFromLeft (150);

            auto comboRow = r.removeFromTop (28);
            targetBox.setBounds (comboRow.removeFromLeft (140));
            comboRow.removeFromLeft (8);
            keyBox.setBounds (comboRow.removeFromLeft (70));
            comboRow.removeFromLeft (8);
            scaleBox.setBounds (comboRow.removeFromLeft (150));
            comboRow.removeFromLeft (8);
            trackBox.setBounds (comboRow.removeFromLeft (150));

            r.removeFromTop (10);
            pitchToggles.setBounds (r.removeFromTop (26).removeFromLeft (390));

            r.removeFromTop (8);
            auto learnRow = r.removeFromBottom (34);
            learnBtn.setBounds (learnRow.removeFromLeft (150).reduced (0, 3));
            learnRow.removeFromLeft (6);
            loadMinus.setBounds (learnRow.removeFromLeft (118).reduced (0, 3));
            learnRow.removeFromLeft (8);
            learnLabelR = learnRow;

            auto midiRow = r.removeFromBottom (34);
            loadMidi.setBounds (midiRow.removeFromLeft (110).reduced (0, 2));
            midiRow.removeFromLeft (8);
            clearMidi.setBounds (midiRow.removeFromRight (70).reduced (0, 2));
            midiRow.removeFromRight (8);
            midiLabelR = midiRow;

            pitchKnobs.setBounds (r);
        }

        // ---------- tone page ----------
        toneKnobs.setBounds (inner.reduced (4));

        // ---------- fx page ----------
        {
            auto page = inner;
            auto meters = page.removeFromBottom (42);
            const int mw = meters.getWidth() / 3;
            grMeter.setBounds    (meters.getX(),            meters.getY(), mw - 14, 40);
            deessMeter.setBounds (meters.getX() + mw,       meters.getY(), mw - 14, 40);
            outMeter.setBounds   (meters.getX() + 2 * mw,   meters.getY(), mw - 14, 40);
            page.removeFromBottom (8);
            fxKnobs.setBounds (page.reduced (4));
        }
    }

    //--------------------------------------------------------------------------
    VoxTuneAudioProcessor& proc;

    VoxLookAndFeel lnf;

    PitchArc  arc;
    Keyboard  keyboard;

    juce::ComboBox      targetBox, keyBox, scaleBox, trackBox, presetBox;
    juce::ToggleButton  bypassButton;
    juce::TextButton    tabPitch { "PITCH" }, tabTone { "TONE" }, tabFx { "FX" };
    juce::TextButton    loadMidi { "LOAD MIDI" }, clearMidi { "CLEAR" };
    juce::TextButton    learnBtn { "LEARN FROM SIDECHAIN" };
    juce::TextButton    loadMinus { "LOAD MINUS..." };

    KnobBank   pitchKnobs;
    ToggleBank pitchToggles;
    KnobBank   toneKnobs, fxKnobs;

    BarMeter grMeter, deessMeter, outMeter;

    std::unique_ptr<juce::ComboBoxParameterAttachment> aTarget, aKey, aScale, aTrack;
    std::unique_ptr<juce::ButtonParameterAttachment>   aBypass;

    int currentPage = 0;
    std::vector<std::pair<juce::Component*, int>> pageItems;

    std::unique_ptr<juce::FileChooser> chooser;
    String midiText { "No MIDI file" };
    String learnText;

    juce::Rectangle<int> contentR, tabRowR, capTargetR, capKeyR, capScaleR, capTrackR, midiLabelR, learnLabelR;
};

//==============================================================================
// Editor shell
//==============================================================================
VoxTuneAudioProcessorEditor::VoxTuneAudioProcessorEditor (VoxTuneAudioProcessor& p)
    : juce::AudioProcessorEditor (p),
      impl (std::make_unique<Impl> (p)),
      processor (p)
{
    setOpaque (true);
    addAndMakeVisible (*impl);
    setResizable (false, false);
    setSize (860, 580);
    startTimerHz (30);
}

VoxTuneAudioProcessorEditor::~VoxTuneAudioProcessorEditor()
{
    stopTimer();
}

void VoxTuneAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff0b0e13));
}

void VoxTuneAudioProcessorEditor::resized()
{
    impl->setBounds (getLocalBounds());
}

void VoxTuneAudioProcessorEditor::timerCallback()
{
    impl->refresh();
}
