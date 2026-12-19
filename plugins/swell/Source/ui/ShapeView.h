// The shapes Swell plays: one cycle, left to right, with the playhead. The lane being edited is
// drawn with its points over the other one, faint. Volume: the amber fill hanging from the top is
// how far the volume is turned down (the shape scaled by the depth), down to the dotted depth line
// (drag it to set the depth). Filter: the input's spectrum over the cycle lies behind the shape,
// on the lane's frequency scale, with what the filter takes away dimmed.
//
// Drag a point (it snaps to sixteenths of the cycle; Cmd-drag moves freely), drag near a segment to
// bend it, click elsewhere to add a point, double-click a point to remove it. Option-click resets a
// point's value or a segment's curve.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>

namespace tide::swell
{
class ShapeView : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    /** editLane: which lane the mouse edits (0 volume, 1 filter). A view setting saved with the
        state, not a parameter: it does not change the sound. */
    ShapeView (juce::AudioProcessorValueTreeState&, juce::Value editLane);

    /** Once per frame: the settings and where the shapes are now. */
    void setFrame (const dsp::EngineParams&, float phase, float gain, float filterValue);

    /** Once per frame, after setFrame: the input's spectrum now (dB at SpectrumAnalyser points),
        written into the filter lane's spectrogram at the playhead. */
    void pushSpectrum (const std::vector<float>& inputLevels);

    /** The part of the view not covered by glass, in local coordinates. Live drawing stays inside it. */
    void setClearArea (juce::Rectangle<float> area);

    /** Changes whenever what lies under the glass changes. */
    juce::String staticKey() const;

    float xForTime (float t) const noexcept;
    LaneId editing() const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    enum class Kind { none, tab, point, segment, depth, empty };
    struct Target
    {
        Kind kind = Kind::none;
        int index = 0; // the point's slot (for a segment: the slot of the point it leaves), or the tab
        bool operator== (const Target& o) const noexcept { return kind == o.kind && index == o.index; }
    };

    struct Bound
    {
        juce::RangedAudioParameter* param = nullptr;
        std::unique_ptr<juce::ParameterAttachment> attachment;
        void set (float plainValue) const { attachment->setValueAsCompleteGesture (plainValue); }
    };
    struct LaneControls
    {
        Bound count;
        std::array<Bound, dsp::kMaxPoints> time, value, curve;
    };

    const dsp::Lane& lane (LaneId) const noexcept;
    float timeForX (float x) const noexcept;
    float yForValue (float v) const noexcept;
    float valueForY (float y) const noexcept;
    juce::Point<float> pointPosition (int slot) const noexcept;
    Target targetAt (juce::Point<float>) const;
    float snappedTime (const juce::MouseEvent&) const;
    juce::Rectangle<float> tabBounds (int tab) const;
    float depthY() const noexcept;

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintTabs (juce::Graphics&);
    void paintLane (juce::Graphics&, LaneId, bool active);
    void paintPlayhead (juce::Graphics&);
    void paintSpectrogram (juce::Graphics&, const juce::Path& line);
    void writeSpectrogramColumn (int column);

    std::array<LaneControls, 2> controls;
    Bound depth;
    juce::Value editLane;

    dsp::EngineParams params;
    float phase = 0.0f, gain = 1.0f, filterValue = 1.0f;

    juce::Rectangle<float> clear, plot;

    // The filter lane's spectrogram: one cycle across, the lane's Low..High range up the side. The
    // raw spectra are kept so the image can be redrawn when the range changes.
    static constexpr int kSpectrogramColumns = 256, kSpectrogramRows = 160;
    std::vector<float> spectra;
    juce::Image spectrogram;
    juce::String spectrogramRange;
    int lastColumn = -1;
    Target hover, dragging;
    float dragStartCurve = 0.0f, dragStartY = 0.0f;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::swell
