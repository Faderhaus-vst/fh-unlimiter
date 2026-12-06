#pragma once

// Anzeige von FH Unlimiter:
//   links  Wellenform der letzten 4 Sekunden, vorher (Fläche, gedämpft) und nachher (pc), Threshold-Linien,
//          darunter die Anhebung als Verlauf
//   rechts Gain-Anzeige: größte Anhebung (groß), Balken, Crest-Faktor vorher/nachher

#include "PbPlugin.h"
#include "UnlimiterDsp.h"
#include <vector>

class UnlimiterDisplay : public pb::Display,
                         private juce::Timer
{
public:
    using Column = UnlimiterDsp::Column;

    UnlimiterDisplay (pb::Processor& p, UnlimiterDsp& d) : processor (p), dsp (d)
    {
        columns.resize (historySize);
        startTimerHz (30);
    }

    ~UnlimiterDisplay() override { stopTimer(); }

    /** Vorbelegen (Vorschaubild): Spalten aus einem echten DSP-Lauf. */
    void fill (const std::vector<Column>& cols)
    {
        for (auto& c : cols)
            push (c);
        updateHeld();
        repaint();
    }

    void paintContent (juce::Graphics& g, juce::Rectangle<float> area, const ds::AluTheme& t, juce::Colour pc) override
    {
        auto r = area.reduced (14.0f, 12.0f);
        auto meter = r.removeFromRight (150.0f);
        r.removeFromRight (16.0f);
        paintWave (g, r, t, pc);
        paintGain (g, meter, t, pc);
    }

private:
    static constexpr int historySize = 400;      // 4 s bei 100 Spalten/s
    static constexpr float topGain = 2.0f;       // Wellenform: halbe Höhe = +6 dBFS
    static constexpr float gainRange = 12.0f;    // Verlauf der Anhebung: 0..12 dB

    const Column& at (int k) const { return columns[(size_t) ((write + k) % historySize)]; }

    void push (const Column& c)
    {
        columns[(size_t) write] = c;
        write = (write + 1) % historySize;
    }

    void paintWave (juce::Graphics& g, juce::Rectangle<float> r, const ds::AluTheme& t, juce::Colour pc)
    {
        auto gainStrip = r.removeFromBottom (44.0f);
        r.removeFromBottom (8.0f);
        r.removeFromBottom (14.0f);   // Legende
        const auto legendArea = juce::Rectangle<float> (r.getX(), r.getBottom() + 2.0f, r.getWidth(), 14.0f);
        const float mid = r.getCentreY(), half = r.getHeight() * 0.5f;
        const auto yUp = [&] (float v) { return mid - juce::jlimit (0.0f, 1.0f, v / topGain) * half; };
        const auto yDown = [&] (float v) { return mid + juce::jlimit (0.0f, 1.0f, v / topGain) * half; };

        // Raster: 0 dBFS (stark), -6, -12, Mitte
        g.setFont (ds::alu::scaleFont());
        for (float db : { 0.0f, -6.0f, -12.0f })
        {
            const float v = juce::Decibels::decibelsToGain (db);
            g.setColour (db == 0.0f ? t.gridStrong : t.grid);
            g.fillRect (juce::Rectangle<float> (r.getX(), std::round (yUp (v)), r.getWidth(), 1.0f));
            g.fillRect (juce::Rectangle<float> (r.getX(), std::round (yDown (v)), r.getWidth(), 1.0f));
            if (db > -12.0f)   // -12 liegt zu nah an -6 für eine Beschriftung
            {
                g.setColour (t.scale);
                g.drawText (ds::alu::withRealMinus (db == 0.0f ? "0 dBFS" : juce::String ((int) db)),
                            juce::Rectangle<float> (r.getX() + 2.0f, yUp (v) - 13.0f, 60.0f, 12.0f), juce::Justification::centredLeft);
            }
        }
        g.setColour (t.grid);
        g.fillRect (juce::Rectangle<float> (r.getX(), std::round (mid), r.getWidth(), 1.0f));

        const int visible = juce::jlimit (2, historySize, (int) r.getWidth());
        const int first = historySize - visible;
        const float dx = r.getWidth() / (float) (visible - 1);
        const auto xAt = [&] (int k) { return r.getX() + (float) k * dx; };

        const auto wave = [&] (auto value, juce::Colour fill, juce::Colour line, bool glow)
        {
            juce::Path top, shape;
            for (int k = 0; k < visible; ++k)
            {
                const float y = yUp (value (at (first + k)));
                if (k == 0) top.startNewSubPath (xAt (k), y);
                else        top.lineTo (xAt (k), y);
            }
            shape = top;
            for (int k = visible - 1; k >= 0; --k)
                shape.lineTo (xAt (k), yDown (value (at (first + k))));
            shape.closeSubPath();
            g.setColour (fill);
            g.fillPath (shape);
            if (glow)
            {
                ds::alu::strokeGlow (g, top, line, 1.25f, 2.0f);
                juce::Path bottom;
                for (int k = 0; k < visible; ++k)
                {
                    const float y = yDown (value (at (first + k)));
                    if (k == 0) bottom.startNewSubPath (xAt (k), y);
                    else        bottom.lineTo (xAt (k), y);
                }
                ds::alu::strokeGlow (g, bottom, line, 1.25f, 2.0f);
            }
        };
        g.saveState();
        g.reduceClipRegion (r.toNearestInt());
        wave ([] (const Column& c) { return c.outPeak; }, pc.withAlpha (0.2f), pc, true);
        wave ([] (const Column& c) { return c.inPeak; }, t.readout.withAlpha (0.28f), {}, false);
        g.restoreState();

        // Threshold
        const float thr = juce::Decibels::decibelsToGain (processor.param ("threshold"));
        juce::Path line, dashed;
        line.startNewSubPath (r.getX(), yUp (thr));
        line.lineTo (r.getRight(), yUp (thr));
        line.startNewSubPath (r.getX(), yDown (thr));
        line.lineTo (r.getRight(), yDown (thr));
        const float dash[] = { 6.0f, 4.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, line, dash, 2);
        g.setColour (t.readout.withAlpha (0.55f));
        g.fillPath (dashed);
        g.setFont (ds::alu::scaleFont());
        g.drawText (ds::alu::withRealMinus (pb::tr ("label.thresholdAt", juce::String (processor.param ("threshold"), 1))),
                    juce::Rectangle<float> (r.getRight() - 150.0f, yUp (thr) - 14.0f, 148.0f, 12.0f), juce::Justification::centredRight);

        // Legende
        {
            auto legend = legendArea;
            const auto item = [&] (juce::Colour c, const juce::String& text)
            {
                const float w = (float) juce::GlyphArrangement::getStringWidthInt (juce::Font (ds::alu::scaleFont()), ds::alu::upper (text)) + 24.0f;
                auto a = legend.removeFromLeft (w);
                legend.removeFromLeft (8.0f);
                g.setColour (c);
                g.fillRoundedRectangle (a.removeFromLeft (10.0f).withSizeKeepingCentre (10.0f, 10.0f), 2.0f);
                g.setColour (t.scale);
                g.drawText (ds::alu::upper (text), a.withTrimmedLeft (5.0f), juce::Justification::centredLeft);
            };
            item (t.readout.withAlpha (0.45f), pb::tr ("label.before"));
            item (pc, pb::tr ("label.after"));
        }

        // Verlauf der Anhebung (unten, von unten nach oben)
        g.setColour (t.grid);
        g.fillRect (juce::Rectangle<float> (gainStrip.getX(), std::round (gainStrip.getBottom()), gainStrip.getWidth(), 1.0f));
        g.setColour (t.scale);
        g.drawText (pb::tr ("label.gainTrace"), gainStrip.withHeight (12.0f).withTrimmedLeft (2.0f), juce::Justification::centredLeft);
        juce::Path gp;
        gp.startNewSubPath (gainStrip.getX(), gainStrip.getBottom());
        for (int k = 0; k < visible; ++k)
            gp.lineTo (xAt (k), gainStrip.getBottom() - juce::jlimit (0.0f, 1.0f, at (first + k).gainDb / gainRange) * gainStrip.getHeight());
        gp.lineTo (gainStrip.getRight(), gainStrip.getBottom());
        gp.closeSubPath();
        g.setColour (pc.withAlpha (0.22f));
        g.fillPath (gp);
        ds::alu::strokeGlow (g, gp, pc, 1.25f, 2.0f);
    }

    void paintGain (juce::Graphics& g, juce::Rectangle<float> r, const ds::AluTheme& t, juce::Colour pc)
    {
        // große Zahl: größte Anhebung der letzten Sekunde
        g.setColour (t.scale);
        g.setFont (ds::alu::font (11.0f, ds::Weight::medium));
        g.drawText (ds::alu::upper (pb::tr ("label.gain")), r.removeFromTop (14.0f), juce::Justification::centredLeft);
        g.setColour (heldGain > 0.05f ? pc : t.readout);
        g.setFont (ds::alu::font (30.0f, ds::Weight::extraBold, true));
        g.drawText ((heldGain >= 0.05f ? "+" : "") + juce::String (heldGain, 1) + " dB", r.removeFromTop (38.0f), juce::Justification::centredLeft);
        r.removeFromTop (8.0f);

        // Crest-Faktor vorher/nachher über den sichtbaren Verlauf
        float inPk = 0.0f, outPk = 0.0f;
        double inP = 0.0, outP = 0.0;
        int n = 0;
        for (int k = 0; k < historySize; ++k)
        {
            const auto& c = at (k);
            if (c.inPower <= 0.0f)
                continue;
            inPk = juce::jmax (inPk, c.inPeak);
            outPk = juce::jmax (outPk, c.outPeak);
            inP += c.inPower;
            outP += c.outPower;
            ++n;
        }
        const juce::String none (juce::CharPointer_UTF8 ("\xe2\x80\x93"));   // Gedankenstrich: noch kein Wert
        const auto crest = [&] (float pk, double p)
        {
            return n == 0 || p <= 1.0e-12 ? none : juce::String (juce::Decibels::gainToDecibels (pk) - 10.0 * std::log10 (p / n), 1) + " dB";
        };
        const auto row = [&] (const juce::String& label, const juce::String& value, juce::Colour c)
        {
            auto a = r.removeFromTop (20.0f);
            g.setColour (t.scale);
            g.setFont (ds::alu::font (11.0f, ds::Weight::medium));
            g.drawText (ds::alu::upper (label), a, juce::Justification::centredLeft);
            g.setColour (c);
            g.setFont (ds::alu::font (13.0f, ds::Weight::medium, true));
            g.drawText (value, a, juce::Justification::centredRight);
        };
        row (pb::tr ("label.crestIn"), crest (inPk, inP), t.readout);
        row (pb::tr ("label.crestOut"), crest (outPk, outP), t.readout);
        row (pb::tr ("label.peakOut"), n == 0 ? none : ds::alu::withRealMinus (juce::String (juce::Decibels::gainToDecibels (outPk, -100.0f), 1) + " dBFS"),
             outPk > 1.0f ? t.negative : t.readout);
        r.removeFromTop (10.0f);

        // Balken: aktuelle Anhebung
        auto bar = r.withSizeKeepingCentre (18.0f, r.getHeight()).withX (r.getX() + 4.0f);
        g.setColour (t.ledOff);
        g.fillRoundedRectangle (bar, 2.0f);
        const float h = juce::jlimit (0.0f, 1.0f, gainNow / gainRange) * bar.getHeight();
        if (h > 0.5f)
        {
            juce::Path fillPath;
            fillPath.addRoundedRectangle (bar.withTrimmedTop (bar.getHeight() - h), 2.0f);
            ds::alu::fillGlow (g, fillPath, pc, 3.0f);
        }
        g.setFont (ds::alu::scaleFont());
        g.setColour (t.scale);
        for (float db : { 0.0f, 3.0f, 6.0f, 9.0f, 12.0f })
        {
            const float y = bar.getBottom() - db / gainRange * bar.getHeight();
            g.drawText ("+" + juce::String ((int) db), juce::Rectangle<float> (bar.getRight() + 8.0f, y - 7.0f, 40.0f, 14.0f), juce::Justification::centredLeft);
        }
    }

    void timerCallback() override
    {
        Column buffer[128];
        int got;
        while ((got = dsp.readColumns (buffer, 128)) > 0)
            for (int i = 0; i < got; ++i)
                push (buffer[i]);
        gainNow = dsp.gainNow.exchange (0.0f);
        updateHeld();
        repaint();
    }

    /** Große Zahl: größte Anhebung der letzten Sekunde im Verlauf. */
    void updateHeld()
    {
        heldGain = 0.0f;
        for (int k = historySize - 100; k < historySize; ++k)
            heldGain = juce::jmax (heldGain, at (k).gainDb);
    }

    pb::Processor& processor;
    UnlimiterDsp& dsp;
    std::vector<Column> columns;
    int write = 0;
    float gainNow = 0.0f, heldGain = 0.0f;
};
