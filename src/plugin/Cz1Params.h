// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "suite/AnalogUnisonStrip.h"
#include "sysex/Cz1Patch.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <cstdio>
#include <memory>
#include <string>

namespace cz1 {

namespace ParamIds {
    // Global architecture & performance
    inline constexpr const char* kLineSelect  = "line_select";
    inline constexpr const char* kOctave      = "octave";
    inline constexpr const char* kRingMod     = "ring_mod";
    inline constexpr const char* kNoiseMod    = "noise_mod";
    inline constexpr const char* kDetuneSign  = "detune_sign";
    inline constexpr const char* kDetuneOct   = "detune_oct";
    inline constexpr const char* kDetuneNote  = "detune_note";
    inline constexpr const char* kDetuneFine  = "detune_fine";
    inline constexpr const char* kVibWave     = "vib_wave";
    inline constexpr const char* kVibDelay    = "vib_delay";
    inline constexpr const char* kVibRate     = "vib_rate";
    inline constexpr const char* kVibDepth    = "vib_depth";
    inline constexpr const char* kBendRange   = "bend_range";
    inline constexpr const char* kGlideTime   = "glide_time";
    inline constexpr const char* kSoloMode    = "solo_mode";
    inline constexpr const char* kChorusOn    = "chorus_on";
    inline constexpr const char* kChorusDepth = "chorus_depth";

    inline juce::String lineParam(int line1or2, const char* suffix) {
        return "l" + juce::String(line1or2) + "_" + suffix;
    }

    // envIdx: 0=DCO1, 1=DCW1, 2=DCA1, 3=DCO2, 4=DCW2, 5=DCA2
    inline const char* envPrefix(int envIdx) noexcept {
        static constexpr const char* kPrefixes[6] = {
            "l1_dco", "l1_dcw", "l1_dca",
            "l2_dco", "l2_dcw", "l2_dca"
        };
        return kPrefixes[std::clamp(envIdx, 0, 5)];
    }

    inline const char* envDisplayName(int envIdx) noexcept {
        static constexpr const char* kNames[6] = {
            "DCO 1", "DCW 1", "DCA 1",
            "DCO 2", "DCW 2", "DCA 2"
        };
        return kNames[std::clamp(envIdx, 0, 5)];
    }

    inline juce::String envRateId(int envIdx, int stage0to7) {
        return juce::String(envPrefix(envIdx)) + "_r" + juce::String(stage0to7 + 1);
    }

    inline juce::String envLevelId(int envIdx, int stage0to7) {
        return juce::String(envPrefix(envIdx)) + "_l" + juce::String(stage0to7 + 1);
    }

    inline juce::String envSusId(int envIdx) {
        return juce::String(envPrefix(envIdx)) + "_sus";
    }

    inline juce::String envEndId(int envIdx) {
        return juce::String(envPrefix(envIdx)) + "_end";
    }
} // namespace ParamIds

inline bool parseCz1BoolText(const juce::String& txt) noexcept {
    const auto lower = txt.trim().toLowerCase();
    return lower == "on" || lower == "true" || lower == "yes" || lower == "1" || txt.getFloatValue() >= 0.5f;
}

inline int parseCz1IntText(const juce::String& txt, int lo, int hi) noexcept {
    return std::clamp(txt.trim().trimCharactersAtStart("+").getIntValue(), lo, hi);
}

inline juce::AudioParameterBoolAttributes makeCz1BoolAttrs() {
    return juce::AudioParameterBoolAttributes()
        .withStringFromValueFunction([](bool v, int) { return v ? juce::String("ON") : juce::String("OFF"); })
        .withValueFromStringFunction([](const juce::String& txt) { return parseCz1BoolText(txt); });
}

inline juce::AudioParameterIntAttributes makeCz1IntAttrs(int lo, int hi, const char* unitSuffix = nullptr) {
    const juce::String suffix = (unitSuffix != nullptr) ? juce::String(unitSuffix) : juce::String();
    return juce::AudioParameterIntAttributes()
        .withStringFromValueFunction([suffix](int v, int) {
            return suffix.isEmpty() ? juce::String(v) : (juce::String(v) + suffix);
        })
        .withValueFromStringFunction([lo, hi](const juce::String& txt) {
            return parseCz1IntText(txt, lo, hi);
        });
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createCz1ParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const Cz1Patch init = makeInitPatch();

    // 1. Global Architecture & Vibrato
    {
        auto g = std::make_unique<juce::AudioProcessorParameterGroup>("cz1_global", "Global & Vibrato", "|");

        g->addChild(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ParamIds::kLineSelect, 1}, "Line Select",
            juce::StringArray{"1", "2", "1+1'", "1+2'"}, init.lineSelect));

        g->addChild(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ParamIds::kOctave, 1}, "Octave",
            juce::StringArray{"-1 Oct", "0 Oct", "+1 Oct"}, init.octave + 1));

        g->addChild(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{ParamIds::kRingMod, 1}, "Ring Mod", init.ringMod, makeCz1BoolAttrs()));

        g->addChild(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{ParamIds::kNoiseMod, 1}, "Noise Mod", init.noiseMod, makeCz1BoolAttrs()));

        g->addChild(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ParamIds::kDetuneSign, 1}, "Detune Polarity",
            juce::StringArray{"+ Sharp", "- Flat"}, init.detuneNeg ? 1 : 0));

        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::kDetuneOct, 1}, "Detune Octave", 0, 3, init.detuneOct,
            makeCz1IntAttrs(0, 3, " Oct")));

        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::kDetuneNote, 1}, "Detune Semitone", 0, 11, init.detuneNote,
            makeCz1IntAttrs(0, 11, " st")));

        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::kDetuneFine, 1}, "Detune Fine", 0, 60, init.detuneFine,
            makeCz1IntAttrs(0, 60)));

        g->addChild(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ParamIds::kVibWave, 1}, "Vibrato Wave",
            juce::StringArray{"Triangle", "Saw Up", "Saw Down", "Square"}, init.vibratoWave));

        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::kVibDelay, 1}, "Vibrato Delay", 0, 99, init.vibratoDelay,
            makeCz1IntAttrs(0, 99)));

        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::kVibRate, 1}, "Vibrato Rate", 0, 99, init.vibratoRate,
            makeCz1IntAttrs(0, 99)));

        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::kVibDepth, 1}, "Vibrato Depth", 0, 99, init.vibratoDepth,
            makeCz1IntAttrs(0, 99)));

        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::kBendRange, 1}, "Bend Range", 0, 12, init.bendRange,
            makeCz1IntAttrs(0, 12, " st")));

        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::kGlideTime, 1}, "Portamento Time", 0, 99, init.glideTime,
            makeCz1IntAttrs(0, 99)));

        g->addChild(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{ParamIds::kSoloMode, 1}, "Solo Mode", init.soloMode, makeCz1BoolAttrs()));

        g->addChild(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{ParamIds::kChorusOn, 1}, "Stereo Chorus", init.chorusOn, makeCz1BoolAttrs()));

        g->addChild(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ParamIds::kChorusDepth, 1}, "Chorus Depth",
            juce::NormalisableRange<float>(0.0f, 100.0f, 0.5f), init.chorusDepth * 100.0f,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction([](float v, int) {
                    return (std::abs(v - std::round(v)) < 0.05f
                                ? juce::String(juce::roundToInt(v))
                                : juce::String(v, 1))
                         + "%";
                })
                .withValueFromStringFunction([](const juce::String& txt) {
                    return std::clamp(txt.trim().trimCharactersAtEnd("% ").getFloatValue(), 0.0f, 100.0f);
                })));

        layout.add(std::move(g));
    }

    // 2. Line 1 & Line 2 Oscillators, Key Follow & CZ-1 Velocity
    const juce::StringArray wave1Choices{
        "1 Sawtooth", "2 Square", "3 Pulse", "4 Double Sine",
        "5 Saw-Pulse", "6 Reso I Saw", "7 Reso II Tri", "8 Reso III Trap"
    };
    const juce::StringArray wave2Choices{
        "Off", "1 Sawtooth", "2 Square", "3 Pulse", "4 Double Sine",
        "5 Saw-Pulse", "6 Reso I Saw", "7 Reso II Tri", "8 Reso III Trap"
    };

    for (int ln = 1; ln <= 2; ++ln) {
        const Cz1Line& il = (ln == 1) ? init.line1 : init.line2;
        const juce::String pfx = "Line " + juce::String(ln) + " ";
        auto g = std::make_unique<juce::AudioProcessorParameterGroup>(
            "cz1_line" + juce::String(ln), "Line " + juce::String(ln), "|");

        g->addChild(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ParamIds::lineParam(ln, "wave1"), 1}, pfx + "Wave 1", wave1Choices, il.wave1));
        g->addChild(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ParamIds::lineParam(ln, "wave2"), 1}, pfx + "Wave 2", wave2Choices, il.wave2));
        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::lineParam(ln, "level"), 1}, pfx + "Level", 0, 15, il.lineLevel,
            makeCz1IntAttrs(0, 15)));
        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::lineParam(ln, "dcw_kf"), 1}, pfx + "DCW Key Follow", 0, 9, il.dcwKeyFollow,
            makeCz1IntAttrs(0, 9)));
        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::lineParam(ln, "dca_kf"), 1}, pfx + "DCA Key Follow", 0, 9, il.dcaKeyFollow,
            makeCz1IntAttrs(0, 9)));
        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::lineParam(ln, "dca_vel"), 1}, pfx + "DCA Velocity", 0, 15, il.dcaVelocity,
            makeCz1IntAttrs(0, 15)));
        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::lineParam(ln, "dcw_vel"), 1}, pfx + "DCW Velocity", 0, 15, il.dcwVelocity,
            makeCz1IntAttrs(0, 15)));
        g->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ParamIds::lineParam(ln, "dco_vel"), 1}, pfx + "DCO Pitch Velocity", 0, 15, il.dcoVelocity,
            makeCz1IntAttrs(0, 15)));

        layout.add(std::move(g));
    }

    // 3. 6x 8-Stage Envelopes (DCO 1, DCW 1, DCA 1, DCO 2, DCW 2, DCA 2)
    const juce::StringArray susChoices{"Off", "Stage 1", "Stage 2", "Stage 3", "Stage 4", "Stage 5", "Stage 6", "Stage 7", "Stage 8"};
    const juce::StringArray endChoices{"Stage 1", "Stage 2", "Stage 3", "Stage 4", "Stage 5", "Stage 6", "Stage 7", "Stage 8"};

    const Cz1Env8* initEnvs[6] = {
        &init.line1.dcoEnv, &init.line1.dcwEnv, &init.line1.dcaEnv,
        &init.line2.dcoEnv, &init.line2.dcwEnv, &init.line2.dcaEnv
    };

    for (int e = 0; e < 6; ++e) {
        const Cz1Env8& ie = *initEnvs[e];
        const juce::String disp = ParamIds::envDisplayName(e);
        auto g = std::make_unique<juce::AudioProcessorParameterGroup>(
            juce::String("cz1_env_") + ParamIds::envPrefix(e), disp + " Envelope", "|");

        for (int s = 0; s < 8; ++s) {
            g->addChild(std::make_unique<juce::AudioParameterInt>(
                juce::ParameterID{ParamIds::envRateId(e, s), 1},
                disp + " Rate " + juce::String(s + 1), 0, 99, ie.rate[static_cast<size_t>(s)],
                makeCz1IntAttrs(0, 99)));
        }
        for (int s = 0; s < 8; ++s) {
            g->addChild(std::make_unique<juce::AudioParameterInt>(
                juce::ParameterID{ParamIds::envLevelId(e, s), 1},
                disp + " Level " + juce::String(s + 1), 0, 99, ie.level[static_cast<size_t>(s)],
                makeCz1IntAttrs(0, 99)));
        }
        g->addChild(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ParamIds::envSusId(e), 1},
            disp + " Sustain Point", susChoices, std::clamp<int>(ie.sustainStep + 1, 0, 8)));
        g->addChild(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ParamIds::envEndId(e), 1},
            disp + " End Step", endChoices, std::clamp<int>(ie.endStep, 0, 7)));

        layout.add(std::move(g));
    }

    // 4. Shared OpenAM Suite Analog Unison Ensemble parameters
    layout.add(suite::createAnalogUnisonParamGroup());

    return layout;
}

} // namespace cz1
