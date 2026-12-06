// Messprogramm für FH Unlimiter - läuft im Release-CI, Release nur wenn alles grün ist.
#include "UnlimiterDsp.h"
#include "PbTest.h"

namespace
{
    constexpr double sr = 48000.0;
    constexpr double twoPi = juce::MathConstants<double>::twoPi;

    /** Schlagzeug mit Bass und Fläche: Kick auf jeder Zählzeit, Snare auf 2 und 4, Hi-Hat in Achteln. */
    pbtest::Buffer drums (double seconds, int seed = 1)
    {
        juce::Random rng (seed);
        pbtest::Buffer b (2, (int) (seconds * sr));
        b.clear();
        const int beat = (int) (0.5 * sr);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const int inBeat = i % beat, beatIndex = i / beat;
            const double t = inBeat / sr;
            double v = 0.0;
            // Kick: 55 Hz mit Tonhöhen-Abfall, Klick am Anfang
            const double f = 55.0 + 90.0 * std::exp (-t / 0.02);
            v += 0.8 * std::exp (-t / 0.15) * std::sin (twoPi * f * t);
            v += 0.3 * std::exp (-t / 0.002) * (rng.nextFloat() * 2.0 - 1.0);
            // Snare auf jedem zweiten Schlag
            if (beatIndex % 2 == 1)
                v += 0.5 * std::exp (-t / 0.06) * ((rng.nextFloat() * 2.0 - 1.0) * 0.7 + 0.3 * std::sin (twoPi * 190.0 * t));
            // Hi-Hat in Achteln
            const double th = (i % (beat / 2)) / sr;
            v += 0.12 * std::exp (-th / 0.015) * (rng.nextFloat() * 2.0 - 1.0);
            // Bass und Fläche (Dauerton)
            const double time = i / sr;
            v += 0.15 * std::sin (twoPi * 55.0 * time);
            v += 0.05 * (std::sin (twoPi * 220.0 * time) + std::sin (twoPi * 277.2 * time) + std::sin (twoPi * 329.6 * time));
            b.setSample (0, i, (float) v);
            b.setSample (1, i, (float) (v * 0.97));
        }
        return b;
    }

    /** "Zu laut gemastert": +14 dB in einen Limiter ohne Lookahead (Anschlag sofort, Release 60 ms), Ceiling -0,3 dB. */
    pbtest::Buffer limit (pbtest::Buffer b)
    {
        const float drive = juce::Decibels::decibelsToGain (14.0f), ceiling = juce::Decibels::decibelsToGain (-0.3f);
        const float rel = (float) std::exp (-1.0 / (0.06 * sr));
        float env = 0.0f;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            float pk = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
                pk = juce::jmax (pk, std::abs (b.getSample (ch, i) * drive));
            env = pk > env ? pk : pk + rel * (env - pk);
            const float g = env > ceiling ? ceiling / env : 1.0f;
            for (int ch = 0; ch < 2; ++ch)
                b.setSample (ch, i, b.getSample (ch, i) * drive * g);
        }
        return b;
    }

    /** Hart geclippt: mal 'gain', bei 'level' abgeschnitten. */
    pbtest::Buffer clip (pbtest::Buffer b, float gain, float level)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (ch, i, juce::jlimit (-level, level, b.getSample (ch, i) * gain));
        return b;
    }

    pbtest::Buffer scaled (pbtest::Buffer b, float gain)
    {
        b.applyGain (gain);
        return b;
    }

    /** Crest-Faktor (Spitze zu RMS) in dB, Kanal 0, ab 'start'. */
    float crestDb (const pbtest::Buffer& b, int start = 0)
    {
        const int len = b.getNumSamples() - start;
        return pbtest::toDb (b.getMagnitude (0, start, len)) - pbtest::toDb (b.getRMSLevel (0, start, len));
    }

    void run (UnlimiterDsp& dsp, pbtest::Buffer& x, const UnlimiterDsp::Settings& s, int block = 512)
    {
        for (int start = 0; start < x.getNumSamples(); start += block)
        {
            pbtest::Buffer view (x.getArrayOfWritePointers(), x.getNumChannels(), start, juce::jmin (block, x.getNumSamples() - start));
            dsp.process (view, s);
        }
    }

    pbtest::Buffer processed (const pbtest::Buffer& in, const UnlimiterDsp::Settings& s, int channels = 2)
    {
        UnlimiterDsp dsp;
        dsp.prepare (sr, 512, channels);
        auto x = in;
        run (dsp, x, s);
        return x;
    }

    /** Größte Abweichung zwischen out und in, out um 'delay' verschoben. */
    float maxDiffDelayed (const pbtest::Buffer& out, const pbtest::Buffer& in, int delay)
    {
        float d = 0.0f;
        for (int ch = 0; ch < in.getNumChannels(); ++ch)
            for (int i = delay; i < in.getNumSamples(); ++i)
                d = juce::jmax (d, std::abs (out.getSample (ch, i) - in.getSample (ch, i - delay)));
        return d;
    }

    /** RMS-Fehler (dB unter dem Signal) zwischen a (um delay verschoben) und dem Original. */
    float errorDb (const pbtest::Buffer& a, const pbtest::Buffer& original, int delay)
    {
        double e = 0.0, p = 0.0;
        for (int i = delay; i < original.getNumSamples(); ++i)
        {
            const double d = a.getSample (0, i) - original.getSample (0, i - delay);
            e += d * d;
            p += (double) original.getSample (0, i - delay) * original.getSample (0, i - delay);
        }
        return (float) (10.0 * std::log10 (juce::jmax (1.0e-20, e) / juce::jmax (1.0e-20, p)));
    }
}

int main()
{
    pbtest::Report r ("FH Unlimiter");
    const int lat = UnlimiterDsp::latencyFor (sr);
    UnlimiterDsp::Settings def;

    //--- Latenz und Stille -------------------------------------------------------------------
    {
        UnlimiterDsp dsp;
        dsp.prepare (sr, 512, 2);
        r.check (dsp.getLatency() == lat && lat == 480, "Latenz: 10 ms Lookahead = " + juce::String (lat) + " Samples gemeldet");
        auto x = scaled (pbtest::impulse (8192, 1000), 0.5f);
        run (dsp, x, def);
        r.check (pbtest::indexOfPeak (x) == 1000 + lat, "Impuls kommt nach genau der gemeldeten Latenz (" + juce::String (pbtest::indexOfPeak (x) - 1000) + ")");
    }
    {
        auto x = processed (pbtest::silence (1.0, sr), def);
        r.check (pbtest::peak (x) < 1.0e-9f, "Stille bleibt still");
    }

    //--- Kernversprechen: Crest-Faktor eines limitierten Signals steigt ---------------------------
    const auto original = drums (8.0);
    const auto limited = limit (original);
    const float crestOrig = crestDb (original), crestLim = crestDb (limited);
    r.check (crestLim < crestOrig - 4.0f, "Testsignal limitiert: Crest " + pbtest::fmt (crestOrig, 1) + " dB -> " + pbtest::fmt (crestLim, 1) + " dB");

    float gainedFull = 0.0f;
    {
        UnlimiterDsp::Settings s;
        s.amount = 1.0f;
        s.thresholdDb = -30.0f;
        const auto out = processed (limited, s);
        const float crestOut = crestDb (out, lat);
        gainedFull = crestOut - crestLim;
        r.check (gainedFull >= 2.0f, "Amount 100 %: Crest-Faktor " + pbtest::fmt (crestLim, 1) + " dB -> " + pbtest::fmt (crestOut, 1)
                                         + " dB (+" + pbtest::fmt (gainedFull, 1) + " dB)");
        r.check (pbtest::allFinite (out), "limitiertes Signal: keine ungültigen Werte");

        // Dynamik: Anschlag (erste 5 ms jedes Schlags) gegen den Körper 250 ms später
        const auto punch = [] (const pbtest::Buffer& b, int delay)
        {
            const int beat = (int) (0.5 * sr), w = (int) (0.005 * sr);
            double sum = 0.0;
            int count = 0;
            for (int k = 1; (k + 1) * beat + delay < b.getNumSamples(); ++k)
            {
                const int at = k * beat + delay;
                sum += pbtest::toDb (b.getRMSLevel (0, at, w)) - pbtest::toDb (b.getRMSLevel (0, at + beat / 2 - 2 * w, w));
                ++count;
            }
            return (float) (sum / count);
        };
        const float before = punch (limited, 0), after = punch (out, lat);
        r.check (after > before + 0.5f, "Anschlag gegen Körper: " + pbtest::fmt (before, 1) + " dB -> " + pbtest::fmt (after, 1) + " dB");
    }
    {
        UnlimiterDsp::Settings s;
        s.amount = 0.5f;
        s.thresholdDb = -30.0f;
        const float gainedHalf = crestDb (processed (limited, s), lat) - crestLim;
        r.check (gainedHalf > 1.0f, "Amount 50 %: wirkt ebenfalls (+" + pbtest::fmt (gainedHalf, 1) + " dB)");
    }
    {
        UnlimiterDsp::Settings s;
        s.amount = 1.0f;
        s.thresholdDb = 0.0f;   // über dem Pegel des leisen Signals: kaum Wirkung
        s.clipRepair = false;
        const auto quiet = scaled (limited, juce::Decibels::decibelsToGain (-18.0f));
        const float gained = crestDb (processed (quiet, s), lat) - crestDb (quiet);
        r.check (gained < 0.5f, "Threshold über dem Signal: keine Wirkung (+" + pbtest::fmt (gained, 2) + " dB)");
    }

    //--- Clip-Reparatur --------------------------------------------------------------------------
    {
        // Tongemisch (Bass, Mitten, Obertöne), 3 dB über die Clip-Grenze gefahren
        pbtest::Buffer tones (2, (int) (4.0 * sr));
        for (int i = 0; i < tones.getNumSamples(); ++i)
        {
            const double t = i / sr;
            const float v = (float) (0.6 * std::sin (twoPi * 110.0 * t) + 0.3 * std::sin (twoPi * 330.0 * t + 1.0) + 0.1 * std::sin (twoPi * 1250.0 * t));
            tones.setSample (0, i, v);
            tones.setSample (1, i, v);
        }
        const float level = 0.9f, gain = juce::Decibels::decibelsToGain (3.0f) * level / pbtest::peak (tones);
        const auto truth = scaled (tones, gain);   // so wäre es ohne Clipping
        const auto clipped = clip (tones, gain, level);
        UnlimiterDsp::Settings s;
        s.amount = 0.0f;   // nur die Reparatur
        const auto out = processed (clipped, s);
        const float errClipped = errorDb (clipped, truth, 0), errOut = errorDb (out, truth, lat);
        r.check (errOut < errClipped - 1.0f, "Clip-Reparatur: Abweichung zum unbeschnittenen Signal " + pbtest::fmt (errClipped, 1)
                                                + " dB -> " + pbtest::fmt (errOut, 1) + " dB");
        r.check (pbtest::peak (out) > level * 1.1f, "Clip-Reparatur: Kuppen wachsen über die Clip-Grenze (Spitze "
                                                       + pbtest::fmt (pbtest::toDb (pbtest::peak (out)) - pbtest::toDb (level), 1) + " dB darüber)");

        UnlimiterDsp::Settings off = s;
        off.clipRepair = false;
        r.check (maxDiffDelayed (processed (clipped, off), clipped, lat) < 1.0e-6f, "Clip-Reparatur aus, Amount 0: Signal unverändert (nur verzögert)");
    }

    //--- Klang bleibt: Dauertöne, Mix ----------------------------------------------------------
    for (double hz : { 50.0, 1000.0 })
    {
        UnlimiterDsp dsp;
        dsp.prepare (sr, 512, 2);
        UnlimiterDsp::Settings s;
        s.amount = 1.0f;
        s.thresholdDb = -40.0f;
        auto x = pbtest::sine (hz, 2.0, sr, 0.5f);
        run (dsp, x, s);
        dsp.gainNow.store (0.0f);
        auto y = pbtest::sine (hz, 1.0, sr, 0.5f);
        run (dsp, y, s);
        const float g = dsp.gainNow.load();
        r.check (g < 0.3f && pbtest::near (pbtest::rmsDb (y), pbtest::rmsDb (pbtest::sine (hz, 1.0, sr, 0.5f)), 0.05f),
                 "Dauerton " + juce::String ((int) hz) + " Hz: keine Pumpen (größte Anhebung " + pbtest::fmt (g, 2) + " dB)");
    }
    {
        UnlimiterDsp::Settings s;
        s.amount = 1.0f;
        s.mix = 0.0f;
        r.check (maxDiffDelayed (processed (limited, s), limited, lat) < 1.0e-6f, "Mix 0 %: trockenes Signal, zeitgleich");
        s.mix = 1.0f;
        s.amount = 0.0f;
        s.outputDb = -6.0f;
        const auto out = processed (scaled (original, 0.5f), s);
        r.check (pbtest::near (crestDb (out, lat), crestDb (original), 0.05f) && pbtest::near (pbtest::peakDb (out), pbtest::peakDb (original) - 12.0f, 0.1f),
                 "Output -6 dB");
    }

    //--- Anzeige ---------------------------------------------------------------------------------
    {
        UnlimiterDsp dsp;
        dsp.prepare (sr, 512, 2);
        UnlimiterDsp::Settings s;
        s.amount = 1.0f;
        auto x = drums (1.0);
        run (dsp, x, s);
        UnlimiterDsp::Column cols[512];
        const int got = dsp.readColumns (cols, 512);
        float maxGain = 0.0f;
        for (int i = 0; i < got; ++i)
            maxGain = juce::jmax (maxGain, cols[i].gainDb);
        r.check (got >= 99 && got <= 101 && maxGain > 0.5f && dsp.gainNow.load() > 0.5f,
                 "Wellenform: " + juce::String (got) + " Spalten je Sekunde, Gain-Anzeige " + pbtest::fmt (maxGain, 1) + " dB");
    }

    //--- keine NaN ----------------------------------------------------------------------------
    {
        UnlimiterDsp::Settings s;
        s.amount = 1.0f;
        s.thresholdDb = -40.0f;
        s.releaseMs = 10.0f;
        s.outputDb = 6.0f;
        auto x = processed (pbtest::noise (2.0, sr, 1.0f), s);
        auto c = processed (clip (pbtest::noise (2.0, sr, 1.0f, 2, 3), 8.0f, 1.0f), s);   // Rauschen hart geclippt: viele Kuppen
        r.check (pbtest::allFinite (x) && pbtest::allFinite (c) && pbtest::peak (c) < 64.0f, "lautes/geclipptes Rauschen: keine ungültigen Werte");

        UnlimiterDsp mono;
        mono.prepare (sr, 512, 1);
        auto m = clip (pbtest::noise (1.0, sr, 1.0f, 1), 4.0f, 1.0f);
        for (int block : { 1, 7, 512, 3000 })
            run (mono, m, s, block);
        r.check (pbtest::allFinite (m), "Mono, ungerade Blockgrößen: keine ungültigen Werte");
    }

    return r.finish();
}
