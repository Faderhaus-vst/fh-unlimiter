// FH Unlimiter: Wörterbuch Englisch/Deutsch (Schlüssel, Englisch, Deutsch). Anleitung: FH Kit\I18N.md.
#include "PbI18n.h"

const pb::i18n::Table& pb::i18n::pluginStrings()
{
    static const Table table {
        // Parameter (Host und Editor)
        { "param.threshold",  "Threshold",   "Threshold" },
        { "param.amount",     "Amount",      "Stärke" },
        { "param.release",    "Release",     "Release" },
        { "param.cliprepair", "Clip Repair", "Clips reparieren" },
        { "param.output",     "Output",      "Output" },
        { "param.mix",        "Mix",         "Mix" },

        // Anzeige
        { "label.before",      "Before",           "Vorher" },
        { "label.after",       "After",            "Nachher" },
        { "label.gain",        "Gain",             "Gain" },
        { "label.gainTrace",   "GAIN +0..12 DB",   "GAIN +0..12 DB" },
        { "label.crestIn",     "Crest before",     "Crest vorher" },
        { "label.crestOut",    "Crest after",      "Crest nachher" },
        { "label.peakOut",     "Peak after",       "Spitze nachher" },
        { "label.thresholdAt", "Threshold {0} dB", "Threshold {0} dB" },

        // Presets
        { "preset.cat.master",    "Master",           "Master" },
        { "preset.cat.drums",     "Drums",            "Drums" },
        { "preset.cat.repair",    "Repair",           "Reparatur" },
        { "preset.lightTouch",    "Light Touch",      "Leicht auffrischen" },
        { "preset.restorePunch",  "Restore Punch",    "Punch zurückholen" },
        { "preset.loudnessWar",   "Over-Loud Master", "Zu lauter Master" },
        { "preset.fullRecovery",  "Full Recovery",    "Volle Rückgewinnung" },
        { "preset.drumBusSnap",   "Drum Bus Snap",    "Drumbus knackig" },
        { "preset.kickBack",      "Kick Comes Back",  "Kick kommt zurück" },
        { "preset.clipsOnly",     "Clips Only",       "Nur Clips" },
        { "preset.clippedMaster", "Clipped Master",   "Geclippter Master" },
        { "preset.parallelLift",  "Parallel Lift",    "Parallel anheben" },
        { "preset.smoothRelease", "Smooth Release",   "Weiches Release" },
    };
    return table;
}
