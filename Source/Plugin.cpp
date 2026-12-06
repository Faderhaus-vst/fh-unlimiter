#include "PbPlugin.h"
#include "UnlimiterDsp.h"
#include "UnlimiterDisplay.h"

using namespace juce;

/** FH Unlimiter: holt Transienten und Dynamik aus zu stark limitiertem oder geclipptem Material zurück. */
class UnlimiterProcessor : public pb::Processor
{
public:
    UnlimiterProcessor() : pb::Processor (createLayout()) {}

    static pb::Layout createLayout()
    {
        pb::Layout layout;
        layout.add (pb::dbParam ("threshold", "param.threshold", -40.0f, 0.0f, -18.0f));
        layout.add (pb::percentParam ("amount", "param.amount", 0.5f));
        layout.add (pb::msParam ("release", "param.release", 10.0f, 300.0f, 60.0f));
        layout.add (pb::boolParam ("cliprepair", "param.cliprepair", true));
        layout.add (pb::dbParam ("output", "param.output", -18.0f, 6.0f, 0.0f));
        layout.add (pb::percentParam ("mix", "param.mix", 1.0f));
        return layout;
    }

    StringArray getEditorParameters() const override { return { "threshold", "amount", "release", "cliprepair", "output", "mix" }; }
    Point<int> getEditorSize() const override { return { 760, 480 }; }
    Colour getPluginColour() const override { return Colour (0xFF5B9DFF); }   // Schema 7b: Unlimiter

    std::vector<pb::Preset> getFactoryPresets() const override
    {
        return {
            { "preset.cat.master", "preset.lightTouch",     { { "threshold", -14 }, { "amount", 25 }, { "release", 80 } } },
            { "preset.cat.master", "preset.restorePunch",   { { "threshold", -18 }, { "amount", 50 }, { "release", 60 } } },
            { "preset.cat.master", "preset.loudnessWar",    { { "threshold", -24 }, { "amount", 80 }, { "release", 50 }, { "output", -3 } } },
            { "preset.cat.master", "preset.fullRecovery",   { { "threshold", -30 }, { "amount", 100 }, { "release", 40 }, { "output", -6 } } },
            { "preset.cat.drums",  "preset.drumBusSnap",    { { "threshold", -20 }, { "amount", 70 }, { "release", 30 } } },
            { "preset.cat.drums",  "preset.kickBack",       { { "threshold", -16 }, { "amount", 60 }, { "release", 90 } } },
            { "preset.cat.repair", "preset.clipsOnly",      { { "amount", 0 } } },
            { "preset.cat.repair", "preset.clippedMaster",  { { "threshold", -20 }, { "amount", 40 }, { "output", -2 } } },
            { "preset.cat.repair", "preset.parallelLift",   { { "threshold", -22 }, { "amount", 90 }, { "release", 70 }, { "mix", 50 } } },
            { "preset.cat.repair", "preset.smoothRelease",  { { "threshold", -18 }, { "amount", 45 }, { "release", 200 }, { "cliprepair", 0 } } },
        };
    }

    std::unique_ptr<Component> createDisplay() override
    {
        auto display = std::make_unique<UnlimiterDisplay> (*this, dsp);
        // Nur für Vorschaubilder: PB_DEMO=1 füllt die Wellenform mit einem limitierten Schlagzeug-Loop
        if (SystemStats::getEnvironmentVariable ("PB_DEMO", {}) == "1")
            display->fill (demoColumns());
        return display;
    }

    void prepareDsp (double newSampleRate, int maxBlockSize, int numChannels) override
    {
        dsp.prepare (newSampleRate, maxBlockSize, numChannels);
        setDspLatency (dsp.getLatency());
    }

    void resetDsp() override { dsp.reset(); }

    void processDsp (AudioBuffer<float>& buffer) override
    {
        dsp.process (buffer, settings());
    }

private:
    UnlimiterDsp::Settings settings() const
    {
        UnlimiterDsp::Settings s;
        s.thresholdDb = param ("threshold");
        s.amount = param ("amount");
        s.releaseMs = param ("release");
        s.clipRepair = param ("cliprepair") > 0.5f;
        s.outputDb = param ("output");
        s.mix = param ("mix");
        return s;
    }

    std::vector<UnlimiterDsp::Column> demoColumns() const
    {
        constexpr double sr = 48000.0;
        const int length = (int) (4.0 * sr), beat = (int) (0.5 * sr);
        AudioBuffer<float> b (2, length);
        Random rng (5);
        const float drive = Decibels::decibelsToGain (12.0f), ceiling = Decibels::decibelsToGain (-0.3f);
        const float rel = (float) std::exp (-1.0 / (0.06 * sr));
        float env = 0.0f;
        for (int i = 0; i < length; ++i)
        {
            const double t = (i % beat) / sr, time = i / sr;
            const double f = 55.0 + 90.0 * std::exp (-t / 0.02);
            double v = 0.8 * std::exp (-t / 0.15) * std::sin (MathConstants<double>::twoPi * f * t)
                     + 0.3 * std::exp (-t / 0.002) * (rng.nextFloat() * 2.0 - 1.0)
                     + ((i / beat) % 2 == 1 ? 0.5 * std::exp (-t / 0.06) * (rng.nextFloat() * 2.0 - 1.0) : 0.0)
                     + 0.12 * std::exp (-((i % (beat / 2)) / sr) / 0.015) * (rng.nextFloat() * 2.0 - 1.0)
                     + 0.15 * std::sin (MathConstants<double>::twoPi * 55.0 * time);
            const float x = (float) v * drive;
            env = std::abs (x) > env ? std::abs (x) : std::abs (x) + rel * (env - std::abs (x));
            const float y = x * (env > ceiling ? ceiling / env : 1.0f);
            b.setSample (0, i, y);
            b.setSample (1, i, y * 0.98f);
        }

        UnlimiterDsp demo;
        demo.prepare (sr, 512, 2);
        std::vector<UnlimiterDsp::Column> cols;
        UnlimiterDsp::Column buffer[256];
        for (int start = 0; start < length; start += 512)
        {
            AudioBuffer<float> view (b.getArrayOfWritePointers(), 2, start, jmin (512, length - start));
            demo.process (view, settings());
            const int got = demo.readColumns (buffer, 256);
            cols.insert (cols.end(), buffer, buffer + got);
        }
        return cols;
    }

    UnlimiterDsp dsp;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new UnlimiterProcessor(); }
