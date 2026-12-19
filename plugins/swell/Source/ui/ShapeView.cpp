// SPDX-License-Identifier: GPL-3.0-or-later
#include "ShapeView.h"

#include <tide_analysis/tide_analysis.h>

namespace tide::swell
{
namespace
{
    constexpr float kGrab = 8.0f;
    constexpr int kCurvePoints = 240;
    constexpr int kGridDivisions = 16; // the snap grid: sixteenths of the cycle
    constexpr float kSmoothOctaves = 1.0f / 6.0f; // the spectrogram's rows each average this much

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    const char* const kTabNames[2] = { "Volume", "Filter" };
} // namespace

ShapeView::ShapeView (juce::AudioProcessorValueTreeState& s, juce::Value lane)
    : editLane (lane),
      spectra ((size_t) (kSpectrogramColumns * SpectrumAnalyser::kNumPoints), -120.0f),
      spectrogram (juce::Image::ARGB, kSpectrogramColumns, kSpectrogramRows, true)
{
    auto bind = [&] (Bound& b, const char* id) {
        b.param = &param (s, id);
        b.attachment = std::make_unique<juce::ParameterAttachment> (*b.param, [] (float) {});
    };
    for (int l = 0; l < 2; ++l)
    {
        auto& c = controls[(size_t) l];
        bind (c.count, ids::points[l]);
        for (int i = 0; i < dsp::kMaxPoints; ++i)
        {
            bind (c.time[(size_t) i], ids::time[l][i]);
            bind (c.value[(size_t) i], ids::value[l][i]);
            bind (c.curve[(size_t) i], ids::curve[l][i]);
        }
    }
    bind (depth, ids::depth);

    setOpaque (true);
    setTitle ("Shapes");
    setTooltip ("Drag a point (it snaps to sixteenths of the cycle; Cmd-drag moves freely), drag near a line to bend it, "
                "click elsewhere to add a point and double-click a point to remove it. Drag the dotted line to set "
                "the depth. Option-click resets.");
}

LaneId ShapeView::editing() const { return (int) editLane.getValue() == 1 ? LaneId::filter : LaneId::volume; }

const dsp::Lane& ShapeView::lane (LaneId l) const noexcept { return l == LaneId::volume ? params.volume : params.filter; }

void ShapeView::setFrame (const dsp::EngineParams& p, float ph, float g, float fv)
{
    params = p;
    phase = ph;
    gain = g;
    filterValue = fv;
    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void ShapeView::pushSpectrum (const std::vector<float>& levels)
{
    if ((int) levels.size() != SpectrumAnalyser::kNumPoints)
        return;

    // A new Low..High range maps the rows to other frequencies: redraw the whole image.
    const auto range = juce::String (params.lowHz, 1) + "|" + juce::String (params.highHz, 1);
    if (range != spectrogramRange)
    {
        spectrogramRange = range;
        for (int c = 0; c < kSpectrogramColumns; ++c)
            writeSpectrogramColumn (c);
    }

    // Every column the playhead has passed since the last frame gets this spectrum, so a short
    // cycle leaves no gaps; a jump (the song was moved) writes only where the playhead is now.
    const int column = juce::jlimit (0, kSpectrogramColumns - 1, (int) (phase * (float) kSpectrogramColumns));
    int steps = lastColumn < 0 ? 1 : (column - lastColumn + kSpectrogramColumns) % kSpectrogramColumns;
    if (steps > kSpectrogramColumns * 3 / 4)
        steps = 1;
    for (int n = steps - 1; n >= 0; --n)
    {
        const int c = (column - n + kSpectrogramColumns) % kSpectrogramColumns;
        std::copy (levels.begin(), levels.end(), spectra.begin() + (std::ptrdiff_t) c * SpectrumAnalyser::kNumPoints);
        writeSpectrogramColumn (c);
    }
    lastColumn = column;
}

void ShapeView::writeSpectrogramColumn (int column)
{
    const float* levels = spectra.data() + (std::ptrdiff_t) column * SpectrumAnalyser::kNumPoints;
    const float lo = std::log2 (juce::jlimit (20.0f, 20000.0f, params.lowHz));
    const float hi = std::log2 (juce::jlimit (20.0f, 20000.0f, params.highHz));
    const float pointsPerOctave = (float) (SpectrumAnalyser::kNumPoints - 1) / std::log2 (SpectrumAnalyser::kMaxHz / SpectrumAnalyser::kMinHz);

    juce::Image::BitmapData pixels (spectrogram, column, 0, 1, kSpectrogramRows, juce::Image::BitmapData::writeOnly);
    // Each row shows the energy within a sixth of an octave around its frequency, so a sound reads
    // as an area: sampled at single frequencies, the gaps between a note's harmonics ruled the
    // lane with stripes.
    const float halfWidth = juce::jmax (1.0f, kSmoothOctaves * 0.5f * pointsPerOctave);
    const int last = SpectrumAnalyser::kNumPoints - 1;
    for (int row = 0; row < kSpectrogramRows; ++row)
    {
        // Row 0 is the top of the lane: High.
        const float octave = hi + (lo - hi) * (float) row / (float) (kSpectrogramRows - 1);
        const float pos = (octave - std::log2 (SpectrumAnalyser::kMinHz)) * pointsPerOctave;
        const int from = juce::jlimit (0, last, (int) std::floor (pos - halfWidth));
        const int to = juce::jlimit (from, last, (int) std::ceil (pos + halfWidth));
        double power = 0.0;
        for (int i = from; i <= to; ++i)
            power += std::pow (10.0, 0.1 * (double) levels[i]);
        const float db = (float) (10.0 * std::log10 (power / (double) (to - from + 1) + 1.0e-12));
        const float level = std::pow (juce::jlimit (0.0f, 1.0f, (db + 72.0f) / 60.0f), 1.2f);
        pixels.setPixelColour (0, row, colours::accent.withAlpha (0.75f * level));
    }
}

void ShapeView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

void ShapeView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plot = clear.withTrimmedLeft (64.0f).withTrimmedRight (28.0f).withTrimmedTop (40.0f).withTrimmedBottom (26.0f);
}

float ShapeView::xForTime (float t) const noexcept { return plot.getX() + plot.getWidth() * juce::jlimit (0.0f, 1.0f, t); }
float ShapeView::timeForX (float x) const noexcept { return juce::jlimit (0.0f, 1.0f, (x - plot.getX()) / plot.getWidth()); }
float ShapeView::yForValue (float v) const noexcept { return plot.getBottom() - plot.getHeight() * juce::jlimit (0.0f, 1.0f, v); }
float ShapeView::valueForY (float y) const noexcept { return juce::jlimit (0.0f, 1.0f, (plot.getBottom() - y) / plot.getHeight()); }

juce::Point<float> ShapeView::pointPosition (int slot) const noexcept
{
    const auto& p = lane (editing()).points[(size_t) slot];
    return { xForTime (p.time), yForValue (p.value) };
}

juce::Rectangle<float> ShapeView::tabBounds (int tab) const
{
    return { plot.getX() + 84.0f * (float) tab, clear.getY() + 10.0f, 78.0f, 22.0f };
}

float ShapeView::depthY() const noexcept
{
    // Where the shape's lowest value turns the volume: the floor of the amber fill.
    return yForValue (dsp::Engine::gainFor (0.0f, params.depth));
}

juce::String ShapeView::staticKey() const
{
    // The scale labels change with the lane being edited and, for the filter, its range.
    juce::String key = juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString() + "|"
                     + juce::String ((int) editing()) + "|" + juce::String (params.length);
    if (editing() == LaneId::filter)
        key << "|" << juce::String (params.lowHz, 0) << "|" << juce::String (params.highHz, 0);
    return key;
}

//==============================================================================
void ShapeView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    const auto active = editing();
    paintLane (g, active == LaneId::volume ? LaneId::filter : LaneId::volume, false);
    paintLane (g, active, true);
    paintPlayhead (g);
    paintTabs (g);
}

void ShapeView::drawStaticLayer (juce::Graphics& g)
{
    // The background and grid change only with the size, the lane and its scale, but the gradients
    // are the most expensive things on screen. Cache them, once per render scale: the screen and
    // the quarter-size backdrop capture both paint this view.
    const float scale = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto staticId = staticKey();

    auto* layer = std::find_if (std::begin (staticLayers), std::end (staticLayers),
                                [&] (const StaticLayer& l) { return juce::approximatelyEqual (l.scale, scale); });
    if (layer == std::end (staticLayers))
    {
        layer = &staticLayers[nextStaticLayer];
        nextStaticLayer = (nextStaticLayer + 1) % (int) std::size (staticLayers);
        layer->key.clear();
    }

    if (layer->key != staticId || ! layer->image.isValid())
    {
        layer->image = juce::Image (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                                    juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), false);
        juce::Graphics lg (layer->image);
        lg.addTransform (juce::AffineTransform::scale (scale));
        paintBackground (lg);
        paintGrid (lg);
        layer->key = staticId;
        layer->scale = scale;
    }
    g.drawImage (layer->image, getLocalBounds().toFloat());
}

void ShapeView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090b), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light on black for the glass to pick up: amber from the top, where the volume dips,
    // and moonlight from below, where the filter rises.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getWidth() * 0.3f, 0.0f }, b.getWidth() * 0.45f, colours::reduction.withAlpha (0.045f));
    glow ({ b.getWidth() * 0.7f, b.getBottom() }, b.getWidth() * 0.5f, colours::accent.withAlpha (0.05f));
}

void ShapeView::paintGrid (juce::Graphics& g)
{
    for (int i = 0; i <= kGridDivisions; ++i)
    {
        const bool strong = i % 4 == 0;
        g.setColour (strong ? colours::gridStrong : colours::grid);
        g.fillRect (juce::Rectangle<float> (std::round (xForTime ((float) i / kGridDivisions)), plot.getY(), 1.0f, plot.getHeight()));
    }
    for (float v : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
    {
        g.setColour (v == 0.0f || v == 1.0f ? colours::gridStrong : colours::grid);
        g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (yForValue (v)), plot.getWidth(), 1.0f));
    }

    // The cycle in quarters along the bottom, and its length.
    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    for (int q = 0; q < 4; ++q)
        g.drawText (juce::String (q + 1), juce::Rectangle<float> (xForTime ((float) q / 4.0f) + 4.0f, plot.getBottom() + 5.0f, 30.0f, 14.0f),
                    juce::Justification::centredLeft, false);
    g.drawText ("One cycle: " + lengthNames()[juce::jlimit (0, lengthNames().size() - 1, params.length)],
                juce::Rectangle<float> (plot.getRight() - 200.0f, plot.getBottom() + 5.0f, 200.0f, 14.0f), juce::Justification::centredRight, false);

    // The scale on the left: the volume in %, or the filter's cutoff from Low to High.
    const bool filter = editing() == LaneId::filter;
    for (float v : { 0.0f, 0.5f, 1.0f })
    {
        const auto text = filter ? formatFrequency (dsp::Engine::cutoffFor (params, v)) : formatPercent (v * 100.0f);
        g.drawText (text, juce::Rectangle<float> (clear.getX() + 2.0f, yForValue (v) - 7.0f, plot.getX() - clear.getX() - 10.0f, 14.0f),
                    juce::Justification::centredRight, false);
    }
}

void ShapeView::paintTabs (juce::Graphics& g)
{
    for (int t = 0; t < 2; ++t)
    {
        const auto r = tabBounds (t);
        const bool on = (int) editing() == t;
        const bool hot = hover.kind == Kind::tab && hover.index == t;
        const auto colour = t == 0 ? colours::reduction : colours::accent;
        g.setColour (on ? colour.withAlpha (0.16f) : (hot ? colours::text.withAlpha (0.06f) : juce::Colours::transparentBlack));
        g.fillRoundedRectangle (r, 11.0f);
        g.setColour (on ? colour : (hot ? colours::text : colours::textDim));
        g.setFont (Fonts::get (11.5f, on ? Fonts::Weight::medium : Fonts::Weight::regular));
        g.drawText (kTabNames[t], r, juce::Justification::centred, false);
    }
    if (editing() == LaneId::filter && ! params.filterOn)
    {
        g.setColour (colours::textFaint);
        g.setFont (Fonts::get (10.5f));
        g.drawText ("The filter is off: switch it on in the Filter panel", tabBounds (1).translated (90.0f, 0.0f).withWidth (320.0f),
                    juce::Justification::centredLeft, false);
    }
}

void ShapeView::paintLane (juce::Graphics& g, LaneId which, bool active)
{
    const auto sorted = dsp::SortedLane::from (lane (which));
    const bool volume = which == LaneId::volume;
    const bool live = volume || params.filterOn;
    const auto colour = volume ? colours::text : colours::accent;

    juce::Path line, fill, reduction;
    for (int i = 0; i < kCurvePoints; ++i)
    {
        const float t = (float) i / (float) (kCurvePoints - 1);
        // The last sample reads just before the cycle's end, so a vertical edge there stays at the end.
        const float v = sorted.valueAt (std::min (t, 0.99999f));
        const float x = xForTime (t), y = yForValue (v);
        if (i == 0) line.startNewSubPath (x, y);
        else        line.lineTo (x, y);
        if (volume)
        {
            const float gy = yForValue (dsp::Engine::gainFor (v, params.depth));
            if (i == 0) reduction.startNewSubPath (x, gy);
            else        reduction.lineTo (x, gy);
        }
    }

    if (volume)
    {
        // What the volume shape takes away, hanging from the top, in the colour of gain reduction.
        auto area = reduction;
        area.lineTo (plot.getRight(), plot.getY());
        area.lineTo (plot.getX(), plot.getY());
        area.closeSubPath();
        g.setColour (colours::reduction.withAlpha (active ? 0.32f : 0.10f));
        g.fillPath (area);

        if (active)
        {
            // The depth: a dotted floor the volume never goes under, to drag.
            const bool hot = hover.kind == Kind::depth || dragging.kind == Kind::depth;
            const float y = depthY();
            const float dots[] = { 2.0f, 3.0f };
            g.setColour (colours::reduction.withAlpha (hot ? 1.0f : 0.7f));
            g.drawDashedLine (juce::Line<float> (plot.getX(), y, plot.getRight(), y), dots, 2, hot ? 1.6f : 1.1f);
            const bool below = y < plot.getBottom() - 18.0f;
            g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
            g.drawText ("Depth " + formatPercent (params.depth * 100.0f),
                        juce::Rectangle<float> (plot.getRight() - 128.0f, below ? y + 3.0f : y - 16.0f, 124.0f, 13.0f),
                        juce::Justification::centredRight, false);
        }
    }
    else
    {
        if (active)
            paintSpectrogram (g, line);

        // The side of the line the filter lets through: below it for a low-pass, above for a high-pass.
        const float edge = params.filterType == dsp::FilterType::highpass ? plot.getY() : plot.getBottom();
        fill = line;
        fill.lineTo (plot.getRight(), edge);
        fill.lineTo (plot.getX(), edge);
        fill.closeSubPath();
        g.setColour (colours::accent.withAlpha (! live ? 0.04f : (active ? 0.10f : 0.07f)));
        g.fillPath (fill);
    }

    if (active)
    {
        g.setColour (colour.withAlpha (0.22f));
        g.strokePath (line, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour (colour.withAlpha (active ? (live ? 1.0f : 0.5f) : 0.3f));
    g.strokePath (line, juce::PathStrokeType (active ? 1.8f : 1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (! active)
        return;

    // The points, in their slots' order (the parameters' order, which need not be time order).
    const auto& points = lane (which);
    for (int i = 0; i < juce::jlimit (1, dsp::kMaxPoints, points.count); ++i)
    {
        const auto c = pointPosition (i);
        const bool hot = (hover.kind == Kind::point && hover.index == i) || (dragging.kind == Kind::point && dragging.index == i);
        const float r = hot ? 6.0f : 4.5f;
        g.setColour (juce::Colours::black);
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 3.0f, r * 2.0f + 3.0f).withCentre (c));
        g.setColour (volume ? colours::text : colours::accent);
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c));
        if (hot)
        {
            const auto& p = points.points[(size_t) i];
            const auto text = volume ? formatPercent (p.value * 100.0f) : formatFrequency (dsp::Engine::cutoffFor (params, p.value));
            g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
            g.drawText (text, juce::Rectangle<float> (c.x - 50.0f, c.y - 22.0f, 100.0f, 13.0f), juce::Justification::centred, false);
        }
    }
}

void ShapeView::paintSpectrogram (juce::Graphics& g, const juce::Path& line)
{
    {
        juce::Graphics::ScopedSaveState s (g);
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        g.setOpacity (1.0f);
        g.drawImage (spectrogram, plot);
    }
    if (! params.filterOn)
        return;

    // What the filter takes away: above the line for a low-pass, below it for a high-pass.
    const float edge = params.filterType == dsp::FilterType::highpass ? plot.getBottom() : plot.getY();
    auto removed = line;
    removed.lineTo (plot.getRight(), edge);
    removed.lineTo (plot.getX(), edge);
    removed.closeSubPath();
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.fillPath (removed);
}

void ShapeView::paintPlayhead (juce::Graphics& g)
{
    const float x = xForTime (phase);
    g.setColour (colours::text.withAlpha (0.35f));
    g.fillRect (juce::Rectangle<float> (x - 0.5f, plot.getY(), 1.0f, plot.getHeight()));
    // Where each shape is now: the volume's gain and, when the filter is on, its value.
    g.setColour (colours::reduction);
    g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, yForValue (gain) }));
    if (params.filterOn)
    {
        g.setColour (colours::accent);
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, yForValue (filterValue) }));
    }
}

//==============================================================================
ShapeView::Target ShapeView::targetAt (juce::Point<float> p) const
{
    for (int t = 0; t < 2; ++t)
        if (tabBounds (t).contains (p))
            return { Kind::tab, t };
    if (! plot.expanded (kGrab).contains (p))
        return {};

    const auto& points = lane (editing());
    const int count = juce::jlimit (1, dsp::kMaxPoints, points.count);
    int nearest = -1;
    float best = kGrab;
    for (int i = 0; i < count; ++i)
        if (const float d = pointPosition (i).getDistanceFrom (p); d < best)
        {
            best = d;
            nearest = i;
        }
    if (nearest >= 0)
        return { Kind::point, nearest };

    // Near the line: bend the segment under the mouse. Which slot it leaves comes from time order.
    // Near the depth line too (volume only): the nearer of the two wins.
    const auto sorted = dsp::SortedLane::from (points);
    const float t = timeForX (p.x);
    const float toLine = std::abs (p.y - yForValue (sorted.valueAt (std::min (t, 0.99999f))));
    const float toDepth = editing() == LaneId::volume ? std::abs (p.y - depthY()) : kGrab;
    if (toDepth < kGrab && (toDepth < toLine || count <= 1))
        return { Kind::depth, 0 };
    if (toLine < kGrab && count > 1)
    {
        int from = count - 1;
        for (int k = 0; k < count; ++k)
            if (sorted.points[(size_t) k].time <= t)
                from = k;
        return { Kind::segment, sorted.slot[(size_t) from] };
    }
    return { Kind::empty, 0 };
}

float ShapeView::snappedTime (const juce::MouseEvent& e) const
{
    const float t = timeForX (e.position.x);
    if (e.mods.isCommandDown())
        return t;
    return std::round (t * kGridDivisions) / kGridDivisions;
}

void ShapeView::mouseMove (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    if (t == hover)
        return;
    hover = t;
    setMouseCursor (t.kind == Kind::point     ? juce::MouseCursor::DraggingHandCursor
                    : t.kind == Kind::segment || t.kind == Kind::depth ? juce::MouseCursor::UpDownResizeCursor
                    : t.kind == Kind::tab     ? juce::MouseCursor::PointingHandCursor
                    : t.kind == Kind::empty   ? juce::MouseCursor::CrosshairCursor
                                              : juce::MouseCursor::NormalCursor);
    repaint (clear.getSmallestIntegerContainer());
}

void ShapeView::mouseExit (const juce::MouseEvent&)
{
    hover = {};
    repaint (clear.getSmallestIntegerContainer());
}

void ShapeView::mouseDown (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    auto& c = controls[(size_t) editing()];
    const auto& points = lane (editing());
    switch (t.kind)
    {
        case Kind::tab:
            editLane = t.index;
            repaint();
            return;
        case Kind::point:
            if (e.mods.isAltDown())
            {
                const auto& v = c.value[(size_t) t.index];
                v.set (v.param->convertFrom0to1 (v.param->getDefaultValue()));
                return;
            }
            dragging = t;
            c.time[(size_t) t.index].attachment->beginGesture();
            c.value[(size_t) t.index].attachment->beginGesture();
            return;
        case Kind::segment:
            if (e.mods.isAltDown())
            {
                c.curve[(size_t) t.index].set (0.0f);
                return;
            }
            dragging = t;
            dragStartCurve = points.points[(size_t) t.index].curve * 100.0f;
            dragStartY = e.position.y;
            c.curve[(size_t) t.index].attachment->beginGesture();
            return;
        case Kind::depth:
            if (e.mods.isAltDown())
            {
                depth.set (depth.param->convertFrom0to1 (depth.param->getDefaultValue()));
                return;
            }
            dragging = t;
            depth.attachment->beginGesture();
            return;
        case Kind::empty:
        {
            // A new point in the next free slot, then drag it as it is.
            const int slot = juce::jlimit (1, dsp::kMaxPoints, points.count);
            if (slot >= dsp::kMaxPoints)
                return;
            c.time[(size_t) slot].set (snappedTime (e) * 100.0f);
            c.value[(size_t) slot].set (valueForY (e.position.y) * 100.0f);
            c.curve[(size_t) slot].set (0.0f);
            c.count.set ((float) (slot + 1));
            params.volume.count = editing() == LaneId::volume ? slot + 1 : params.volume.count; // until the next frame
            params.filter.count = editing() == LaneId::filter ? slot + 1 : params.filter.count;
            dragging = { Kind::point, slot };
            c.time[(size_t) slot].attachment->beginGesture();
            c.value[(size_t) slot].attachment->beginGesture();
            return;
        }
        case Kind::none:
            return;
    }
}

void ShapeView::mouseDrag (const juce::MouseEvent& e)
{
    auto& c = controls[(size_t) editing()];
    if (dragging.kind == Kind::point)
    {
        c.time[(size_t) dragging.index].attachment->setValueAsPartOfGesture (snappedTime (e) * 100.0f);
        c.value[(size_t) dragging.index].attachment->setValueAsPartOfGesture (valueForY (e.position.y) * 100.0f);
    }
    else if (dragging.kind == Kind::segment)
    {
        // Up bends the segment so it starts fast; down so it starts slowly.
        const float curve = juce::jlimit (-100.0f, 100.0f, dragStartCurve + (e.position.y - dragStartY) * 0.8f);
        c.curve[(size_t) dragging.index].attachment->setValueAsPartOfGesture (curve);
    }
    else if (dragging.kind == Kind::depth)
    {
        depth.attachment->setValueAsPartOfGesture ((1.0f - valueForY (e.position.y)) * 100.0f);
    }
}

void ShapeView::mouseUp (const juce::MouseEvent&)
{
    auto& c = controls[(size_t) editing()];
    if (dragging.kind == Kind::point)
    {
        c.time[(size_t) dragging.index].attachment->endGesture();
        c.value[(size_t) dragging.index].attachment->endGesture();
    }
    else if (dragging.kind == Kind::segment)
    {
        c.curve[(size_t) dragging.index].attachment->endGesture();
    }
    else if (dragging.kind == Kind::depth)
    {
        depth.attachment->endGesture();
    }
    dragging = {};
    repaint (clear.getSmallestIntegerContainer());
}

void ShapeView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    const auto& points = lane (editing());
    const int count = juce::jlimit (1, dsp::kMaxPoints, points.count);
    if (t.kind != Kind::point || count <= 1)
        return;
    // Remove a point: the last slot in use moves into its place, then the count drops by one.
    auto& c = controls[(size_t) editing()];
    const int last = count - 1;
    if (t.index != last)
    {
        const auto& p = points.points[(size_t) last];
        c.time[(size_t) t.index].set (p.time * 100.0f);
        c.value[(size_t) t.index].set (p.value * 100.0f);
        c.curve[(size_t) t.index].set (p.curve * 100.0f);
    }
    c.count.set ((float) last);
    hover = {};
}
} // namespace tide::swell
