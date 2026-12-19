// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/FilterSpectrum.h"
#include "ui/ShapeView.h"

namespace tide::swell
{
namespace
{
    const juce::Identifier uiWidthProperty { "uiWidth" };
    const juce::Identifier editLaneProperty { "editLane" }; // which shape the mouse edits: a view setting

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    glass::SurfaceStyle style (float cornerRadius)
    {
        glass::SurfaceStyle s;
        s.cornerRadius = cornerRadius;
        return s;
    }
} // namespace

//==============================================================================
class TideSwellEditor::Content final : public juce::Component
{
public:
    explicit Content (TideSwellProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (p.state, p.state.state.getPropertyAsValue (editLaneProperty, nullptr)),
          headerGlass (backdrop, {}, style (18.0f)),
          rhythmGlass (backdrop, "Rhythm", style (18.0f)),
          volumeGlass (backdrop, "Volume", style (18.0f)),
          filterGlass (backdrop, "Filter", style (18.0f)),
          outputGlass (backdrop, "Output", style (18.0f)),
          length (param (state, ids::length), lengthNames()),
          filterType (param (state, ids::filterType), { "Low-pass", "High-pass" }),
          offset (param (state, ids::offset), "Offset"),
          depth (param (state, ids::depth), "Depth", colours::reduction),
          low (param (state, ids::filterLow), "Low"),
          high (param (state, ids::filterHigh), "High"),
          resonance (param (state, ids::resonance), "Resonance"),
          output (param (state, ids::output), "Output"),
          filterOn (param (state, ids::filterOn), "On")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &rhythmGlass, &volumeGlass, &filterGlass, &outputGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &length, &filterType, &offset, &depth, &low, &high, &resonance, &output, &filterOn, &spectrum };
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered. The spectrum changes every frame anyway.
            c->setBufferedToImage (c != &spectrum);
        }
        output.setArcOrigin (0.0f);
        output.setCaptionVisible (false);

        length.setTooltip ("How long one cycle of the shapes is. It repeats in time with the song.");
        offset.getSlider().setTooltip ("Moves both shapes later in the cycle.");
        depth.getSlider().setTooltip ("How far the volume shape's lowest point turns the volume down.");
        low.getSlider().setTooltip ("The filter's cutoff at the bottom of the filter shape.");
        high.getSlider().setTooltip ("The filter's cutoff at the top of the filter shape.");
        resonance.getSlider().setTooltip ("A peak at the cutoff, stronger as you turn it up.");
        filterOn.setTooltip ("Plays the filter shape: a low- or high-pass whose cutoff follows it.");

        const auto& factory = getFactoryPresets();
        for (int i = 0; i < (int) factory.size(); ++i)
            presets.addItem (factory[(size_t) i].name, i + 1);
        presets.setTitle ("Factory presets");
        presets.setTooltip ("Factory presets. Save your own with the host's preset menu.");
        presets.onChange = [this] {
            const int index = presets.getSelectedId() - 1;
            if (index >= 0 && index != processor.getCurrentProgram())
                processor.setCurrentProgram (index);
        };
        syncPresetMenu();
    }

    void syncPresetMenu() { presets.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification); }

    void frame (float inputDb, const std::vector<float>& inputLevels, const std::vector<float>& outputLevels, float dt)
    {
        const auto params = reader.read();
        auto& ui = processor.ui;
        const float phase = ui.phase.load(), gain = ui.gain.load(), filterValue = ui.filterValue.load();
        view.setFrame (params, phase, gain, filterValue);
        view.pushSpectrum (inputLevels);
        spectrum.setFrame (inputLevels, outputLevels, params, filterValue);

        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = view.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (view);
            repaint();
        }
        updateLights (params, phase, gain, filterValue, inputDb, dt);

        const bool playing = ui.playing.load();
        const int bpm = juce::roundToInt (ui.bpm.load());
        if (playing != shownPlaying || bpm != shownBpm)
        {
            shownPlaying = playing;
            shownBpm = bpm;
            repaint (statusArea.toNearestInt());
        }
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // Header text sits directly on the header glass.
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Swell");

        const auto led = statusArea.withSizeKeepingCentre (7.0f, 7.0f).withX (statusArea.getX());
        const auto colour = shownPlaying ? colours::accent : colours::accentSoft;
        g.setColour (colour.withAlpha (0.35f));
        g.fillEllipse (led.expanded (2.5f));
        g.setColour (colour);
        g.fillEllipse (led);
        g.setColour (colours::textDim);
        g.setFont (Fonts::get (11.0f));
        const auto text = shownPlaying ? "Locked to the song at " + juce::String (shownBpm) + " bpm"
                                       : "Runs at " + juce::String (shownBpm) + " bpm until the song plays";
        g.drawText (text, statusArea.withTrimmedLeft (13.0f), juce::Justification::centredLeft, false);
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        view.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
            statusArea = juce::Rectangle<float> ((float) presets.getRight() + 24.0f, (float) h.getY(),
                                                 (float) (h.getRight() - presets.getRight() - 24), (float) h.getHeight());
        }

        // What is left between the header and the lower glass is the clear view of the shapes.
        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 362.0f });

        rhythmGlass.setGlassBounds ({ 10, 424, 330, 206 });
        volumeGlass.setGlassBounds ({ 348, 424, 150, 206 });
        filterGlass.setGlassBounds ({ 506, 424, 340, 206 });
        outputGlass.setGlassBounds ({ 854, 424, 136, 206 });

        auto rhythm = rhythmGlass.getContentBounds();
        length.setBounds (rhythm.removeFromTop (26).reduced (4, 0));
        offset.setBounds (rhythm.withSizeKeepingCentre (110, rhythm.getHeight() - 8).withY (rhythm.getY() + 8));
        depth.setBounds (volumeGlass.getContentBounds().reduced (10, 4));

        filterOn.setBounds (filterGlass.getCaptionBounds().removeFromRight (56).withSizeKeepingCentre (56, 20));
        // The type sits in the caption row, so the spectrum gets the top of the panel, as the
        // display panels in the other plug-ins do.
        filterType.setBounds (filterGlass.getCaptionBounds().withTrimmedLeft (70).withTrimmedRight (66).withSizeKeepingCentre (180, 22));
        auto filter = filterGlass.getContentBounds();
        spectrum.setBounds (filter.removeFromTop (54).reduced (4, 0));
        filter.removeFromTop (6);
        const int w = filter.getWidth() / 3;
        for (auto* k : { &low, &high, &resonance })
            k->setBounds (filter.removeFromLeft (w).reduced (4, 0));
        output.setBounds (outputGlass.getContentBounds().reduced (12, 4));
    }

private:
    //==============================================================================
    // Light behind the glass follows the shapes as they play: at the playhead's place in the
    // window, amber along the top of the panels as the volume dips and moonlight as the filter
    // opens, both scaled by how loud the input is; the Volume and Filter panels glow the same way.
    // Drawn into the small blurred backdrop, so it costs a few gradients, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt)
        {
            const float tau = target > value ? 0.015f : 0.12f; // quick to light, slower to fade
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    void updateLights (const dsp::EngineParams& params, float phase, float gain, float filterValue, float inputDb, float dt)
    {
        const float level = juce::jlimit (0.0f, 1.0f, (inputDb + 48.0f) / 42.0f); // -48 dBFS dark .. -6 full
        dipLight.follow (level * (1.0f - gain), dt);
        openLight.follow (params.filterOn ? level * filterValue : 0.0f, dt);

        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float x = view.xForTime (phase);
        const float top = (float) rhythmGlass.getGlassBoundsInParent().getY() + 16.0f;
        const float bottom = (float) rhythmGlass.getGlassBoundsInParent().getBottom() - 18.0f;
        const auto vol = volumeGlass.getGlassBoundsInParent().toFloat(), flt = filterGlass.getGlassBoundsInParent().toFloat();
        backdrop.relight ([&] (juce::Graphics& g)
        {
            auto light = [&] (juce::Point<float> c, float radius, juce::Colour colour, float amount)
            {
                if (amount < 0.004f)
                    return;
                juce::ColourGradient grad (colour.withAlpha (amount), c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true);
                grad.addColour (0.45, colour.withAlpha (amount * 0.45f)); // soft shoulder, no hard core
                g.setGradientFill (grad);
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c));
            };
            light ({ x, top }, 110.0f, colours::reduction, 0.60f * dipLight.value);
            light ({ x, bottom }, 100.0f, colours::accent, 0.45f * openLight.value);
            light (vol.getCentre(), 120.0f, colours::reduction, 0.40f * dipLight.value);
            light (flt.getCentre().translated (0.0f, 20.0f), 170.0f, colours::accent, 0.30f * openLight.value);
        });

        for (auto* glass : { &rhythmGlass, &volumeGlass, &filterGlass, &outputGlass })
            glass->repaint();
    }

    TideSwellProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    ShapeView view;
    tide::GlassPanel headerGlass, rhythmGlass, volumeGlass, filterGlass, outputGlass;

    juce::ComboBox presets;
    tide::Segmented length, filterType;
    tide::Knob offset, depth, low, high, resonance, output;
    tide::PowerButton filterOn;
    FilterSpectrum spectrum;

    Light dipLight, openLight;
    juce::Rectangle<float> statusArea;
    bool shownPlaying = false;
    int shownBpm = 0;
};

//==============================================================================
TideSwellEditor::TideSwellEditor (TideSwellProcessor& p)
    : juce::AudioProcessorEditor (p),
      swellProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) swellProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

    setLookAndFeel (&lookAndFeel);
    content = std::make_unique<Content> (p);
    addAndMakeVisible (*content);

    constexpr double aspect = (double) kBaseWidth / (double) kBaseHeight;
    setResizable (true, true);
    setResizeLimits (kBaseWidth * 3 / 4, kBaseHeight * 3 / 4, kBaseWidth * 2, kBaseHeight * 2);
    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio (aspect);

    const int width = juce::jlimit (kBaseWidth * 3 / 4, kBaseWidth * 2, savedWidth);
    setSize (width, juce::roundToInt (width / aspect));

    lastFrameTime = juce::Time::getMillisecondCounterHiRes() * 0.001;
}

TideSwellEditor::~TideSwellEditor() { setLookAndFeel (nullptr); }

void TideSwellEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideSwellEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    swellProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideSwellEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // The input's peak since the last frame. If no block has been processed since then it is just
    // the reset value, not real silence, so keep the previous frame's for a moment.
    auto& ui = swellProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const float peak = ui.inputDb.exchange (-120.0f);
    if (blocks != lastBlockCount)
    {
        lastBlockCount = blocks;
        heldInputDb = peak;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
    {
        heldInputDb = -120.0f; // the host has stopped calling us
    }
    inputAnalyser.update (ui.input, swellProcessor.getSampleRate(), dt);
    outputAnalyser.update (ui.output, swellProcessor.getSampleRate(), dt);
    content->frame (heldInputDb, inputAnalyser.getLevels(), outputAnalyser.getLevels(), dt);
}
} // namespace tide::swell
