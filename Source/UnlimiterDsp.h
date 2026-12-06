#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <vector>

/** DSP von FH Unlimiter - ohne JUCE-Processor, damit der Test ihn direkt messen kann.

    Holt Transienten und Dynamik aus zu stark limitiertem oder geclipptem Material zurück, in zwei Stufen:

    1. Clip-Reparatur (Schalter): flache Spitzen (mindestens 3 Samples gleichen Vorzeichens an der laufend
       ermittelten Obergrenze) werden durch eine Hermite-Kurve aus den Steigungen davor und danach ersetzt -
       die abgeschnittene Kuppe wächst wieder heraus (höchstens +3 dB). Der Rest des Signals bleibt Sample für
       Sample unverändert.
    2. Transienten-Rückgewinnung: ein Detektor vergleicht den kurzzeitigen Pegel (gleitendes 20-ms-Fenster, mittig
       über dem Ausgangs-Sample - Bass schwingt darin nicht) mit dem längerfristigen (300 ms). Liegt der kurze über
       dem langen - ein Anschlag, den der Limiter platt gedrückt hat - wird dieser Abschnitt angehoben (Expansion des Überschusses,
       Amount = Stärke, bis +12 dB). Nur oberhalb des Thresholds (dBFS, weiches Knie 6 dB). Release = wie lange
       die Anhebung nachklingt. Dauertöne bleiben unberührt, die Klangfarbe auch (eine breitbandige Verstärkung).

    Lookahead 10 ms (= Latenz): so lang darf eine Kuppe für die Reparatur sein (tiefe Töne clippen lang), und so
    weit reicht das Messfenster in die Zukunft.
    Ausgang danach mit Output (dB) und Mix (parallel, zeitgleich zum trockenen Signal). */
class UnlimiterDsp
{
public:
    struct Settings
    {
        float thresholdDb = -18.0f;   // -40..0 dBFS
        float amount = 0.5f;          // 0..1
        float releaseMs = 60.0f;      // 10..300
        bool clipRepair = true;
        float outputDb = 0.0f;        // -18..+6
        float mix = 1.0f;             // 0..1
    };

    static constexpr double lookaheadSeconds = 0.010, windowSeconds = 0.020;
    static int latencyFor (double sampleRate) { return juce::jmax (8, juce::roundToInt (lookaheadSeconds * sampleRate)); }

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    /** Verarbeitet den Block an Ort und Stelle. Einstellungen werden pro Block übernommen und geglättet. */
    void process (juce::AudioBuffer<float>&, const Settings&);

    int getLatency() const noexcept { return lookahead; }

    //--- Anzeige ---------------------------------------------------------------------------
    /** Eine Spalte der Wellenform (100 je Sekunde): Spitze vorher/nachher, Leistung vorher/nachher, größte Anhebung. */
    struct Column
    {
        float inPeak = 0.0f, outPeak = 0.0f;
        float inPower = 0.0f, outPower = 0.0f;   // mittlere Leistung der Spalte
        float gainDb = 0.0f;
    };

    /** GUI-Thread: neue Spalten abholen (gibt die Anzahl zurück). */
    int readColumns (Column* dest, int maxCount);

    /** Größte Anhebung seit dem letzten Abholen (dB, GUI). */
    std::atomic<float> gainNow { 0.0f };
    /** Reparierte Clip-Stellen seit dem letzten Abholen. */
    std::atomic<int> repairsNow { 0 };

private:
    struct Channel
    {
        std::vector<float> ring, dryRing;   // Lookahead (wird repariert) und trockenes Signal
        int runLength = 0, runSign = 0;
        juce::int64 runStart = 0;
        bool pending = false;               // eine fertige Kuppe wartet auf das zweite Sample danach
        juce::int64 pendingA = 0, pendingB = 0;
        int pendingSign = 0;
        float hpX1 = 0, hpX2 = 0, hpY1 = 0, hpY2 = 0;
    };

    void repair (Channel&, juce::int64 a, juce::int64 b, int sign);
    float& at (std::vector<float>& r, juce::int64 index) noexcept { return r[(size_t) (index & ringMask)]; }

    double sampleRate = 48000.0;
    int numChannels = 2, lookahead = 480, maxRun = 476, gainDelay = 336;
    bool fresh = true;                      // erster Block nach reset: Glättung auf Zielwerte setzen
    std::vector<float> gainRing, powRing;
    int window = 960;
    double powSum = 0.0;
    juce::int64 ringMask = 255, counter = 0;
    std::array<Channel, 2> channels;

    // Detektor (verbunden für alle Kanäle)
    float hpB0 = 1, hpB1 = 0, hpB2 = 0, hpA1 = 0, hpA2 = 0;
    float slowCoeff = 0, attackCoeff = 0;
    float fastPow = 0, slowPow = 0, gainDbState = 0;
    float ceiling = 0;
    int ceilingHold = 0;
    float ceilingDecay = 1.0f;

    juce::SmoothedValue<float> mix { 1.0f }, output { 1.0f }, amount { 0.5f }, threshold { -18.0f };
    float releaseCoeff = 0.0f;

    // Spalten für die Anzeige
    juce::AbstractFifo fifo { 512 };
    std::array<Column, 512> queue {};
    Column current;
    int columnLength = 480, columnFill = 0;
    double inSum = 0.0, outSum = 0.0;
};
