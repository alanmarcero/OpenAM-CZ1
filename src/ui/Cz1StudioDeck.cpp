// SPDX-License-Identifier: MPL-2.0
#include "ui/Cz1StudioDeck.h"

namespace cz1_ui {

Cz1StudioDeck::Cz1StudioDeck(cz1_plugin::OpenAMCZ1Processor& proc, Callbacks cb)
    : proc_(proc),
      cb_(cb),
      envEditor_(proc, Cz1EnvelopeEditor::Callbacks{
                           cb.onHover, cb.onHoverExit, cb.onContextMenu, cb.onGroupContextMenu, cb.onUndo }) {
    auto& apvts = proc_.apvts();

    auto wireChoice = [&](std::unique_ptr<Cz1ParamChoice>& ptr, const juce::String& id,
                          const juce::String& lbl, const juce::String& desc,
                          bool waveIcon, bool wave2Off, juce::Colour acc) {
        ptr = std::make_unique<Cz1ParamChoice>(apvts, id, lbl, desc, waveIcon, wave2Off, acc);
        ptr->onHover = cb_.onHover;
        ptr->onHoverExit = cb_.onHoverExit;
        ptr->onContextMenu = cb_.onContextMenu;
        ptr->onUndo = cb_.onUndo;
        addAndMakeVisible(*ptr);
    };

    auto addKnob = [&](std::vector<std::unique_ptr<Cz1RotaryKnob>>& vec,
                       const juce::String& id, const juce::String& lbl,
                       const juce::String& desc, juce::Colour col) {
        auto k = std::make_unique<Cz1RotaryKnob>(apvts, id, lbl, desc, col);
        k->onHover = cb_.onHover;
        k->onHoverExit = cb_.onHoverExit;
        k->onContextMenu = cb_.onContextMenu;
        k->onUndo = cb_.onUndo;
        addAndMakeVisible(*k);
        vec.push_back(std::move(k));
    };

    auto wireToggle = [&](std::unique_ptr<Cz1ParamToggle>& ptr, const juce::String& id,
                          const juce::String& lbl, const juce::String& desc, juce::Colour col) {
        ptr = std::make_unique<Cz1ParamToggle>(apvts, id, lbl, desc, col);
        ptr->onHover = cb_.onHover;
        ptr->onHoverExit = cb_.onHoverExit;
        ptr->onContextMenu = cb_.onContextMenu;
        ptr->onUndo = cb_.onUndo;
        addAndMakeVisible(*ptr);
    };

    // Line 1 Controls
    wireChoice(l1Wave1_, "l1_wave1", "WAVE 1 (FIRST HALF-CYCLE)", "Line 1 primary Phase Distortion waveform (1-8)", true, false, Palette::kLine1Lime);
    wireChoice(l1Wave2_, "l1_wave2", "WAVE 2 (SECOND HALF-CYCLE)", "Line 1 paired half-cycle Phase Distortion waveform (Off or 1-8)", true, true, Palette::kLine1Lime);
    addKnob(l1Knobs_, "l1_level",   "LEVEL",   "Line 1 CZ-1 Output Level (0-15)", Palette::kLine1Lime);
    addKnob(l1Knobs_, "l1_dcw_kf",  "DCW KF",  "Line 1 DCW Phase Distortion Key Follow (0-9)", Palette::kLine1Lime);
    addKnob(l1Knobs_, "l1_dca_kf",  "DCA KF",  "Line 1 DCA Amplitude Key Follow (0-9)", Palette::kLine1Lime);
    addKnob(l1Knobs_, "l1_dca_vel", "DCA VEL", "Line 1 CZ-1 DCA Amplitude Velocity Sensitivity (0-15)", Palette::kOchre);
    addKnob(l1Knobs_, "l1_dcw_vel", "DCW VEL", "Line 1 CZ-1 DCW Harmonic Brightness Velocity Sensitivity (0-15)", Palette::kOchre);
    addKnob(l1Knobs_, "l1_dco_vel", "DCO VEL", "Line 1 CZ-1 DCO Pitch Envelope Velocity Sensitivity (0-15)", Palette::kOchre);

    // Line 2 Controls
    wireChoice(l2Wave1_, "l2_wave1", "WAVE 1 (FIRST HALF-CYCLE)", "Line 2 primary Phase Distortion waveform (1-8)", true, false, Palette::kLine2Cyan);
    wireChoice(l2Wave2_, "l2_wave2", "WAVE 2 (SECOND HALF-CYCLE)", "Line 2 paired half-cycle Phase Distortion waveform (Off or 1-8)", true, true, Palette::kLine2Cyan);
    addKnob(l2Knobs_, "l2_level",   "LEVEL",   "Line 2 CZ-1 Output Level (0-15)", Palette::kLine2Cyan);
    addKnob(l2Knobs_, "l2_dcw_kf",  "DCW KF",  "Line 2 DCW Phase Distortion Key Follow (0-9)", Palette::kLine2Cyan);
    addKnob(l2Knobs_, "l2_dca_kf",  "DCA KF",  "Line 2 DCA Amplitude Key Follow (0-9)", Palette::kLine2Cyan);
    addKnob(l2Knobs_, "l2_dca_vel", "DCA VEL", "Line 2 CZ-1 DCA Amplitude Velocity Sensitivity (0-15)", Palette::kOchre);
    addKnob(l2Knobs_, "l2_dcw_vel", "DCW VEL", "Line 2 CZ-1 DCW Harmonic Brightness Velocity Sensitivity (0-15)", Palette::kOchre);
    addKnob(l2Knobs_, "l2_dco_vel", "DCO VEL", "Line 2 CZ-1 DCO Pitch Envelope Velocity Sensitivity (0-15)", Palette::kOchre);

    // Global Architecture, Detune, Vibrato & Stereo Chorus
    using namespace cz1::ParamIds;
    wireChoice(lineSelect_, kLineSelect, "LINE SELECT", "Dual-oscillator line routing (1, 2, 1+1', 1+2')", false, false, Palette::kTurquoise);
    wireChoice(octave_,     kOctave,     "OCTAVE",      "Global octave transpose (-1, 0, +1)", false, false, Palette::kTurquoise);
    wireChoice(detSign_,    kDetuneSign, "DET SIGN",    "Line 2 detune polarity (+ Sharp / - Flat)", false, false, Palette::kTurquoise);
    wireChoice(vibWave_,    kVibWave,    "VIB WAVE",    "Vibrato LFO waveform (Triangle, Saw Up, Saw Down, Square)", false, false, Palette::kOchre);

    wireToggle(ringToggle_,   kRingMod,  "RING",   "Hardware uPD933 Ring Modulation between Line 1 and Line 2 (active in 1+2')", Palette::kCoral);
    wireToggle(noiseToggle_,  kNoiseMod, "NOISE",  "Hardware uPD933 LFSR Noise Pitch Modulation (active in 1+2')", Palette::kCoral);
    wireToggle(soloToggle_,   kSoloMode, "SOLO",   "Monophonic Solo / Legato mode", Palette::kOchre);
    wireToggle(chorusToggle_, kChorusOn, "CHORUS", "1986 3-Phase Dual-Rate Stereo BBD Chorus circuit", Palette::kTurquoise);

    addKnob(globalKnobs_, kDetuneOct,   "DET OCT",  "Line 2 coarse octave offset (0-3 octaves)", Palette::kTurquoise);
    addKnob(globalKnobs_, kDetuneNote,  "DET NOTE", "Line 2 semitone interval offset (0-11 semitones)", Palette::kTurquoise);
    addKnob(globalKnobs_, kDetuneFine,  "DET FINE", "Line 2 fine detune (0-60 = 0-100 cents)", Palette::kTurquoise);
    addKnob(globalKnobs_, kVibDelay,    "VIB DLY",  "Vibrato LFO fade-in delay (0-99)", Palette::kOchre);
    addKnob(globalKnobs_, kVibRate,     "VIB RATE", "Vibrato LFO rate (0-99)", Palette::kOchre);
    addKnob(globalKnobs_, kVibDepth,    "VIB DPTH", "Vibrato LFO pitch depth (0-99)", Palette::kOchre);
    addKnob(globalKnobs_, kGlideTime,   "GLIDE",    "Portamento pitch glide time (0-99)", Palette::kCoral);
    addKnob(globalKnobs_, kBendRange,   "BEND",     "Pitch Bend wheel range in semitones (0-12)", Palette::kCoral);
    addKnob(globalKnobs_, kChorusDepth, "CHORUS %", "3-Phase Stereo BBD Chorus depth (0-100%)", Palette::kTurquoise);

    addAndMakeVisible(pdScope_);
    addAndMakeVisible(envEditor_);
}

void Cz1StudioDeck::setScrollWheelEnabled(bool en) {
    for (auto* c : { l1Wave1_.get(), l1Wave2_.get(), l2Wave1_.get(), l2Wave2_.get(),
                     lineSelect_.get(), octave_.get(), detSign_.get(), vibWave_.get() }) {
        if (c != nullptr)
            c->setScrollWheelEnabled(en);
    }
    for (auto& k : l1Knobs_)     k->setScrollWheelEnabled(en);
    for (auto& k : l2Knobs_)     k->setScrollWheelEnabled(en);
    for (auto& k : globalKnobs_) k->setScrollWheelEnabled(en);
    envEditor_.setScrollWheelEnabled(en);
}

void Cz1StudioDeck::syncFromProcessor(const cz1_plugin::UiSnapshot& snap) {
    const auto& cc = proc_.midiCc();
    for (auto* c : { l1Wave1_.get(), l1Wave2_.get(), l2Wave1_.get(), l2Wave2_.get(),
                     lineSelect_.get(), octave_.get(), detSign_.get(), vibWave_.get() }) {
        c->syncFromApvts(cc);
    }
    for (auto* t : { ringToggle_.get(), noiseToggle_.get(), soloToggle_.get(), chorusToggle_.get() })
        t->syncFromApvts(cc);

    for (auto& k : l1Knobs_)     k->syncFromApvts(cc);
    for (auto& k : l2Knobs_)     k->syncFromApvts(cc);
    for (auto& k : globalKnobs_) k->syncFromApvts(cc);

    pdScope_.updateFromSnapshot(snap);
    envEditor_.syncFromProcessor(snap);
}

void Cz1StudioDeck::paint(juce::Graphics& g) {
    g.fillAll(Palette::kChassisBot);

    auto drawCard = [&](juce::Rectangle<float> r, const char* title, juce::Colour accent) {
        juce::ColourGradient bg(Palette::kCardTop, r.getX(), r.getY(),
                                Palette::kCardBot, r.getX(), r.getBottom(), false);
        g.setGradientFill(bg);
        g.fillRoundedRectangle(r, 4.0f);
        g.setColour(Palette::kCardBorder);
        g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, 1.0f);

        // Top colored accent bar + section title
        g.setColour(accent);
        g.fillRect(r.getX() + 10.0f, r.getY() + 6.0f, 4.0f, 11.0f);
        g.setColour(Palette::kInkBright);
        g.setFont(Cz1Fonts::instance().displayBold(11.0f));
        g.drawText(title, juce::Rectangle<float>(r.getX() + 18.0f, r.getY() + 4.0f, r.getWidth() - 26.0f, 15.0f),
                   juce::Justification::centredLeft, false);
    };

    drawCard({ 10.0f,   6.0f, 504.0f, 158.0f }, "LINE 1  |  PHASE DISTORTION OSCILLATOR & VELOCITY", Palette::kLine1Lime);
    drawCard({ 10.0f, 170.0f, 504.0f, 158.0f }, "LINE 2  |  PHASE DISTORTION OSCILLATOR & VELOCITY", Palette::kLine2Cyan);
    drawCard({ 10.0f, 334.0f, 504.0f, 168.0f }, "DUAL-LINE ARCHITECTURE, DETUNE, VIBRATO & STEREO CHORUS", Palette::kTurquoise);
}

void Cz1StudioDeck::resized() {
    // Card 1: Line 1 (x=10..514, y=6..164)
    l1Wave1_->setBounds(20, 25, 236, 35);
    l1Wave2_->setBounds(268, 25, 236, 35);
    for (int i = 0; i < 6; ++i)
        l1Knobs_[static_cast<size_t>(i)]->setBounds(20 + i * 81, 66, 77, 92);

    // Card 2: Line 2 (x=10..514, y=170..328)
    l2Wave1_->setBounds(20, 189, 236, 35);
    l2Wave2_->setBounds(268, 189, 236, 35);
    for (int i = 0; i < 6; ++i)
        l2Knobs_[static_cast<size_t>(i)]->setBounds(20 + i * 81, 230, 77, 92);

    // Card 3: Global Architecture, Detune, Vibrato & Chorus (x=10..514, y=334..502)
    lineSelect_->setBounds(18,  354, 88, 35);
    octave_->setBounds    (110, 354, 80, 35);
    detSign_->setBounds   (194, 354, 82, 35);
    vibWave_->setBounds   (280, 354, 96, 35);

    ringToggle_->setBounds  (382, 354, 60, 16);
    noiseToggle_->setBounds (446, 354, 60, 16);
    soloToggle_->setBounds  (382, 373, 60, 16);
    chorusToggle_->setBounds(446, 373, 60, 16);

    for (int i = 0; i < 9; ++i)
        globalKnobs_[static_cast<size_t>(i)]->setBounds(18 + i * 54, 396, 51, 100);

    // Right Column: Live Phase Distortion Scope + 8-Stage Envelope Studio
    pdScope_.setBounds  (522,   6, 668, 168);
    envEditor_.setBounds(522, 180, 668, 322);
}

} // namespace cz1_ui
