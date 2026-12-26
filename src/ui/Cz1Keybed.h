// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "plugin/PluginProcessor.h"
#include "ui/Cz1Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace cz1_ui {

// Interactive Pitch Bend, Modulation, or Aftertouch vertical hardware performance wheel.
class Cz1PerformanceWheel final : public juce::Component,
                                  public juce::SettableTooltipClient {
public:
    enum class Kind : uint8_t { PitchBend = 0, ModWheel = 1, Aftertouch = 2 };

    Cz1PerformanceWheel(cz1_plugin::OpenAMCZ1Processor& proc, Kind kind);

    void updateValueNorm(float norm01);
    void releaseDrag();
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;

private:
    void setFromMouseY(float y);

    cz1_plugin::OpenAMCZ1Processor& proc_;
    Kind kind_;
    float norm_ = 0.0f;
    bool dragging_ = false;
};

// 61-key (C1..C6, MIDI 36..96) velocity-sensitive CZ-1 keyboard with live MIDI & mouse glissando.
class Cz1Keyboard61 final : public juce::Component,
                            public juce::SettableTooltipClient {
public:
    static constexpr int kFirstNote = 36; // C2 (standard 61-key synth C2..C7 = 36..96)
    static constexpr int kLastNote  = 96;

    explicit Cz1Keyboard61(cz1_plugin::OpenAMCZ1Processor& proc);
    ~Cz1Keyboard61() override;

    void updateHeldMask(uint64_t lo, uint64_t hi);
    void releaseMouseNote();
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    static bool isBlackKey(int note) noexcept;
    int noteAtPoint(juce::Point<float> pt, int& outVelocity) const noexcept;
    juce::Rectangle<float> keyBounds(int note) const noexcept;
    bool isNoteHeld(int note) const noexcept;

    cz1_plugin::OpenAMCZ1Processor& proc_;
    uint64_t heldLo_ = 0u;
    uint64_t heldHi_ = 0u;
    int mouseHeldNote_ = -1;
    bool leftDragging_ = false;
};

class Cz1BottomDeck final : public juce::Component {
public:
    explicit Cz1BottomDeck(cz1_plugin::OpenAMCZ1Processor& proc);

    void syncFromProcessor(const cz1_plugin::UiSnapshot& snap);
    void releaseActiveInputs();
    juce::Component& keyboardComponent() noexcept { return keyboard_; }
    juce::Component& pitchWheelComponent() noexcept { return pitchWheel_; }
    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    Cz1PerformanceWheel pitchWheel_;
    Cz1PerformanceWheel modWheel_;
    Cz1PerformanceWheel atStrip_;
    Cz1Keyboard61 keyboard_;
};

} // namespace cz1_ui
