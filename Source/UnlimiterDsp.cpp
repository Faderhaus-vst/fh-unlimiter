#include "UnlimiterDsp.h"

using namespace juce;

namespace
{
    float onePole (double seconds, double sr) { return (float) std::exp (-1.0 / (jmax (1.0e-6, seconds) * sr)); }
}

void UnlimiterDsp::prepare (double sr, int, int channelsToUse)
{
    sampleRate = sr;
    numChannels = jlimit (1, 2, channelsToUse);
    lookahead = latencyFor (sr);
    maxRun = lookahead - 36;   // Kuppe + Steigungsfenster danach müssen in den Lookahead passen
    window = jmax (16, roundToInt (windowSeconds * sr));
    gainDelay = jmax (0, lookahead - window / 2);   // Fenster mittig über dem Ausgangs-Sample

    int size = 64;
    while (size < jmax (lookahead + maxRun, window) + 16)
        size *= 2;
    ringMask = size - 1;
    for (auto& c : channels)
    {
        c.ring.assign ((size_t) size, 0.0f);
        c.dryRing.assign ((size_t) size, 0.0f);
    }
    gainRing.assign ((size_t) size, 0.0f);
    powRing.assign ((size_t) size, 0.0f);

    // Detektor-Hochpass 40 Hz (Rumpeln und Gleichanteil zählen nicht) (Butterworth, 2. Ordnung)
    {
        const double w = std::tan (MathConstants<double>::pi * 40.0 / sr);
        const double q = 1.0 / std::sqrt (2.0);
        const double norm = 1.0 / (1.0 + w / q + w * w);
        hpB0 = (float) norm;
        hpB1 = (float) (-2.0 * norm);
        hpB2 = (float) norm;
        hpA1 = (float) (2.0 * (w * w - 1.0) * norm);
        hpA2 = (float) ((1.0 - w / q + w * w) * norm);
    }

    slowCoeff = onePole (0.300, sr);
    attackCoeff = onePole (0.003, sr);
    ceilingDecay = (float) std::pow (10.0, -6.0 / 20.0 / sr);   // -6 dB/s nach 1 s Halten

    mix.reset (sr, 0.02);
    output.reset (sr, 0.02);
    amount.reset (sr, 0.05);
    threshold.reset (sr, 0.05);

    columnLength = jmax (1, roundToInt (sr / 100.0));
    reset();
}

void UnlimiterDsp::reset()
{
    for (auto& c : channels)
    {
        std::fill (c.ring.begin(), c.ring.end(), 0.0f);
        std::fill (c.dryRing.begin(), c.dryRing.end(), 0.0f);
        c.runLength = 0;
        c.runSign = 0;
        c.pending = false;
        c.hpX1 = c.hpX2 = c.hpY1 = c.hpY2 = 0.0f;
    }
    std::fill (gainRing.begin(), gainRing.end(), 0.0f);
    std::fill (powRing.begin(), powRing.end(), 0.0f);
    powSum = 0.0;
    std::fill (powRing.begin(), powRing.end(), 0.0f);
    powSum = 0.0;
    fresh = true;
    counter = 0;
    fastPow = slowPow = gainDbState = 0.0f;
    ceiling = 0.0f;
    ceilingHold = 0;
    current = {};
    columnFill = 0;
    inSum = outSum = 0.0;
    mix.setCurrentAndTargetValue (mix.getTargetValue());
    output.setCurrentAndTargetValue (output.getTargetValue());
    amount.setCurrentAndTargetValue (amount.getTargetValue());
    threshold.setCurrentAndTargetValue (threshold.getTargetValue());
}

void UnlimiterDsp::repair (Channel& c, int64 a, int64 b, int sign)
{
    // Hermite zwischen t0 = a-1 und t1 = b+1, Steigungen von außen (zeigen über die Kuppe hinaus)
    const float y0 = at (c.ring, a - 1), y1 = at (c.ring, b + 1);
    // Steigung über mehrere Samples gemittelt (bis zur halben Kuppenbreite, höchstens 32): Obertöne am Rand
    // der Kuppe sollen die Kurve nicht übers Ziel schießen lassen
    const int k = jlimit (1, 32, (int) (b - a + 1) / 2);
    const float m0 = (y0 - at (c.ring, a - 1 - k)) / (float) k;
    const float m1 = (at (c.ring, b + 1 + k) - y1) / (float) k;
    const float h = (float) (b - a + 2);
    const float limit = 1.41f * jmax (std::abs (y0), std::abs (y1), std::abs (at (c.ring, a)));   // höchstens +3 dB

    for (int64 t = a; t <= b; ++t)
    {
        const float u = (float) (t - (a - 1)) / h, u2 = u * u, u3 = u2 * u;
        const float y = (2.0f * u3 - 3.0f * u2 + 1.0f) * y0 + (u3 - 2.0f * u2 + u) * h * m0
                      + (-2.0f * u3 + 3.0f * u2) * y1 + (u3 - u2) * h * m1;
        auto& x = at (c.ring, t);
        const float mag = jlimit (std::abs (x), limit, y * (float) sign);   // nie unter die Kuppe, nie über +3 dB
        x = (float) sign * mag;
    }
}

int UnlimiterDsp::readColumns (Column* dest, int maxCount)
{
    const int n = jmin (maxCount, fifo.getNumReady());
    int start1, size1, start2, size2;
    fifo.prepareToRead (n, start1, size1, start2, size2);
    for (int i = 0; i < size1; ++i) dest[i] = queue[(size_t) (start1 + i)];
    for (int i = 0; i < size2; ++i) dest[size1 + i] = queue[(size_t) (start2 + i)];
    fifo.finishedRead (size1 + size2);
    return size1 + size2;
}

void UnlimiterDsp::process (AudioBuffer<float>& buffer, const Settings& s)
{
    const int n = buffer.getNumSamples();
    const int chs = jmin (numChannels, buffer.getNumChannels());
    if (n == 0 || chs == 0)
        return;

    mix.setTargetValue (jlimit (0.0f, 1.0f, s.mix));
    output.setTargetValue (Decibels::decibelsToGain (s.outputDb));
    amount.setTargetValue (jlimit (0.0f, 1.0f, s.amount));
    threshold.setTargetValue (s.thresholdDb);
    if (fresh)
    {
        for (auto* v : { &mix, &output, &amount, &threshold })
            v->setCurrentAndTargetValue (v->getTargetValue());
        fresh = false;
    }
    releaseCoeff = onePole (jlimit (10.0f, 300.0f, s.releaseMs) * 0.001, sampleRate);

    const float plateau = 0.985f;      // ab hier gilt ein Sample als "an der Obergrenze"
    const int holdSamples = (int) sampleRate;
    float maxGainDb = 0.0f;
    int repairs = 0;

    for (int i = 0; i < n; ++i)
    {
        //--- Eingang: Ringe füllen, Obergrenze, Detektor --------------------------------------
        float inMax = 0.0f, hpPow = 0.0f;
        for (int ch = 0; ch < chs; ++ch)
        {
            auto& c = channels[(size_t) ch];
            const float x = buffer.getSample (ch, i);
            at (c.ring, counter) = x;
            at (c.dryRing, counter) = x;
            inMax = jmax (inMax, std::abs (x));

            const float y = hpB0 * x + hpB1 * c.hpX1 + hpB2 * c.hpX2 - hpA1 * c.hpY1 - hpA2 * c.hpY2;
            c.hpX2 = c.hpX1; c.hpX1 = x;
            c.hpY2 = c.hpY1; c.hpY1 = y;
            hpPow += y * y;
        }
        hpPow /= (float) chs;

        if (inMax >= ceiling)
        {
            ceiling = inMax;
            ceilingHold = holdSamples;
        }
        else if (ceilingHold > 0)
        {
            --ceilingHold;
        }
        else
        {
            ceiling *= ceilingDecay;
        }

        //--- Clip-Reparatur ------------------------------------------------------------------
        if (s.clipRepair)
        {
            const float level = ceiling * plateau;
            for (int ch = 0; ch < chs; ++ch)
            {
                auto& c = channels[(size_t) ch];
                if (c.pending && counter == c.pendingB + 1 + jlimit ((juce::int64) 1, (juce::int64) 32, (c.pendingB - c.pendingA + 1) / 2))
                {
                    repair (c, c.pendingA, c.pendingB, c.pendingSign);
                    c.pending = false;
                    ++repairs;
                }

                const float x = at (c.ring, counter);
                const int sign = x > 0.0f ? 1 : (x < 0.0f ? -1 : 0);
                const bool onTop = ceiling > 0.1f && std::abs (x) >= level && sign != 0;
                if (onTop && sign == c.runSign && c.runLength > 0)
                {
                    ++c.runLength;
                }
                else
                {
                    if (c.runLength >= 3 && c.runLength <= maxRun && ! c.pending)
                    {
                        c.pending = true;
                        c.pendingA = c.runStart;
                        c.pendingB = c.runStart + c.runLength - 1;
                        c.pendingSign = c.runSign;
                    }
                    c.runLength = onTop ? 1 : 0;
                    c.runSign = onTop ? sign : 0;
                    c.runStart = counter;
                }
            }
        }
        else
        {
            for (int ch = 0; ch < chs; ++ch)
            {
                channels[(size_t) ch].runLength = 0;
                channels[(size_t) ch].pending = false;
            }
        }

        //--- Transienten: kurzer gegen langen Pegel ------------------------------------------------
        // kurz: gleitendes 20-ms-Fenster (Bass bis 50 Hz ohne Welligkeit), lang: 300 ms
        powSum += hpPow - at (powRing, counter - window);
        at (powRing, counter) = hpPow;
        fastPow = (float) jmax (0.0, powSum / window);
        slowPow = hpPow + slowCoeff * (slowPow - hpPow);
        const float amt = amount.getNextValue();
        const float thr = threshold.getNextValue();

        float target = 0.0f;
        if (amt > 0.0f && fastPow > 1.0e-9f)
        {
            const float fastDb = 10.0f * std::log10 (fastPow);
            const float excess = fastDb - 10.0f * std::log10 (jmax (1.0e-10f, slowPow)) - 0.5f;   // 0,5 dB Totzone
            if (excess > 0.0f)
            {
                // Threshold: am Detektor (ohne Bass) gemessen; weiches Knie über 6 dB
                const float w = jlimit (0.0f, 1.0f, (fastDb - thr) / 6.0f + 0.5f);
                target = jmin (4.0f + 8.0f * amt, 2.0f * amt * excess) * w;
            }
        }
        gainDbState = target > gainDbState ? target + attackCoeff * (gainDbState - target)
                                            : target + releaseCoeff * (gainDbState - target);
        // Anhebung zeitgleich mit der Mitte des Messfensters am Ausgang
        at (gainRing, counter) = gainDbState;
        const float gDb = at (gainRing, counter - gainDelay);
        maxGainDb = jmax (maxGainDb, gDb);
        const float g = Decibels::decibelsToGain (gDb);

        //--- Ausgang (um den Lookahead verzögert) -----------------------------------------------------
        const int64 out = counter - lookahead;
        const float m = mix.getNextValue(), o = output.getNextValue();
        float inPk = 0.0f, outPk = 0.0f, inP = 0.0f, outP = 0.0f;
        for (int ch = 0; ch < chs; ++ch)
        {
            auto& c = channels[(size_t) ch];
            const float dry = at (c.dryRing, out);
            const float wet = at (c.ring, out) * g;
            const float y = (dry + m * (wet - dry)) * o;
            buffer.setSample (ch, i, y);
            inPk = jmax (inPk, std::abs (dry));
            outPk = jmax (outPk, std::abs (y));
            inP += dry * dry;
            outP += y * y;
        }

        //--- Anzeige ----------------------------------------------------------------------------
        current.inPeak = jmax (current.inPeak, inPk);
        current.outPeak = jmax (current.outPeak, outPk);
        current.gainDb = jmax (current.gainDb, gDb);
        inSum += inP / chs;
        outSum += outP / chs;
        if (++columnFill >= columnLength)
        {
            current.inPower = (float) (inSum / columnFill);
            current.outPower = (float) (outSum / columnFill);
            if (fifo.getFreeSpace() > 0)
            {
                int start1, size1, start2, size2;
                fifo.prepareToWrite (1, start1, size1, start2, size2);
                queue[(size_t) (size1 > 0 ? start1 : start2)] = current;
                fifo.finishedWrite (1);
            }
            current = {};
            columnFill = 0;
            inSum = outSum = 0.0;
        }

        ++counter;
    }

    if (maxGainDb > gainNow.load())
        gainNow.store (maxGainDb);
    if (repairs > 0)
        repairsNow.fetch_add (repairs);
}
