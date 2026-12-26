// SPDX-License-Identifier: MPL-2.0
#include "ui/Cz1Keybed.h"

#include <array>

namespace cz1_ui {

// ============================================================================
// Cz1PerformanceWheel
// ============================================================================
Cz1PerformanceWheel::Cz1PerformanceWheel(cz1_plugin::OpenAMCZ1Processor& proc, Kind kind)
    : proc_(proc), kind_(kind) {
    setWantsKeyboardFocus(false);
    if (kind_ == Kind::PitchBend) {
        norm_ = 0.5f;
        setTitle("Pitch Bend Wheel");
        setDescription("Spring-loaded Pitch Bend wheel (snaps back to center on release)");
        setTooltip("Pitch Bend Wheel: Drag vertically to bend pitch; releases back to center");
    } else if (kind_ == Kind::ModWheel) {
        norm_ = 0.0f;
        setTitle("Modulation Wheel");
        setDescription("Modulation Wheel (CC 1) controlling Vibrato depth");
        setTooltip("Modulation Wheel (CC 1): Drag vertically to add expressive Vibrato modulation; double-click for 0");
    } else {
        norm_ = 0.0f;
        setTitle("Aftertouch Strip");
        setDescription("Channel Aftertouch pressure strip controlling Vibrato & DCW harmonic swell");
        setTooltip("Aftertouch Pressure: Drag vertically to audition CZ-1 Aftertouch harmonic & vibrato expression");
    }
}

void Cz1PerformanceWheel::updateValueNorm(float norm01) {
    if (dragging_)
        return;
    const float clamped = std::clamp(norm01, 0.0f, 1.0f);
    if (std::abs(clamped - norm_) > 0.004f) {
        norm_ = clamped;
        repaint();
    }
}

void Cz1PerformanceWheel::setFromMouseY(float y) {
    const auto track = getLocalBounds().toFloat().reduced(4.0f, 15.0f);
    norm_ = std::clamp(1.0f - (y - track.getY()) / std::max(16.0f, track.getHeight()), 0.0f, 1.0f);
    if (kind_ == Kind::PitchBend)
        proc_.sendUiPitchBend(static_cast<int>(std::lround(norm_ * 16383.0f)));
    else if (kind_ == Kind::ModWheel)
        proc_.sendUiModWheel(static_cast<int>(std::lround(norm_ * 127.0f)));
    else
        proc_.sendUiAftertouch(static_cast<int>(std::lround(norm_ * 127.0f)));
    repaint();
}

void Cz1PerformanceWheel::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || !e.mods.isLeftButtonDown())
        return;
    dragging_ = true;
    setFromMouseY(e.position.y);
}

void Cz1PerformanceWheel::mouseDrag(const juce::MouseEvent& e) {
    if (!dragging_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
        return;
    setFromMouseY(e.position.y);
}

void Cz1PerformanceWheel::releaseDrag() {
    if (!dragging_)
        return;
    dragging_ = false;
    if (kind_ == Kind::PitchBend) {
        norm_ = 0.5f;
        proc_.sendUiPitchBend(8192);
        repaint();
    } else if (kind_ == Kind::Aftertouch) {
        norm_ = 0.0f;
        proc_.sendUiAftertouch(0);
        repaint();
    }
}

void Cz1PerformanceWheel::mouseUp(const juce::MouseEvent& e) {
    if (!dragging_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
        return;
    releaseDrag();
}

void Cz1PerformanceWheel::mouseDoubleClick(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown())
        return;
    if (kind_ == Kind::PitchBend) {
        norm_ = 0.5f;
        proc_.sendUiPitchBend(8192);
    } else if (kind_ == Kind::ModWheel) {
        norm_ = 0.0f;
        proc_.sendUiModWheel(0);
    } else {
        norm_ = 0.0f;
        proc_.sendUiAftertouch(0);
    }
    repaint();
}

void Cz1PerformanceWheel::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();
    static constexpr const char* kTitles[3] = { "BEND", "MOD", "AT" };
    g.setColour(Palette::kInkLabel);
    g.setFont(Cz1Fonts::instance().condensedBold(8.8f));
    g.drawText(kTitles[static_cast<int>(kind_)], b.withHeight(12.0f), juce::Justification::centred, false);

    const auto well = b.withTrimmedTop(13.0f).reduced(2.0f, 1.0f);
    g.setColour(juce::Colour(0xff090808));
    g.fillRoundedRectangle(well, 3.0f);
    g.setColour(Palette::kCardBorder);
    g.drawRoundedRectangle(well, 3.0f, 0.9f);

    const auto wheel = well.reduced(3.5f, 3.0f);
    juce::ColourGradient wg(juce::Colour(0xff34302e), wheel.getX(), wheel.getY(),
                            juce::Colour(0xff191615), wheel.getX(), wheel.getBottom(), false);
    g.setGradientFill(wg);
    g.fillRoundedRectangle(wheel, 2.0f);

    // Ribbed grip lines
    g.setColour(juce::Colour(0x22ffffff));
    for (float y = wheel.getY() + 4.0f; y < wheel.getBottom() - 3.0f; y += 4.5f)
        g.drawHorizontalLine(static_cast<int>(y), wheel.getX() + 2.0f, wheel.getRight() - 2.0f);

    // Position notch
    const float thumbY = wheel.getBottom() - 4.0f - norm_ * (wheel.getHeight() - 8.0f);
    const juce::Colour acc = (kind_ == Kind::PitchBend) ? Palette::kCoral
                           : (kind_ == Kind::ModWheel ? Palette::kTurquoise : Palette::kOchre);
    g.setColour(acc);
    g.fillRoundedRectangle(wheel.getX() + 1.0f, thumbY - 2.5f, wheel.getWidth() - 2.0f, 5.0f, 1.5f);
}

// ============================================================================
// Cz1Keyboard61
// ============================================================================
Cz1Keyboard61::Cz1Keyboard61(cz1_plugin::OpenAMCZ1Processor& proc)
    : proc_(proc) {
    setTitle("61-Key Velocity Keyboard");
    setDescription("61-key velocity-sensitive CZ-1 keyboard (C2-C7; lower vertical click strikes harder)");
    setTooltip("61-Key CZ-1 Velocity Keyboard: Click or drag across keys to audition tones (vertical position sets velocity)");
    setWantsKeyboardFocus(false);
}

Cz1Keyboard61::~Cz1Keyboard61() {
    if (mouseHeldNote_ >= 0)
        proc_.sendUiNoteOff(mouseHeldNote_);
}

bool Cz1Keyboard61::isBlackKey(int note) noexcept {
    switch (note % 12) {
        case 1: case 3: case 6: case 8: case 10: return true;
        default: return false;
    }
}

bool Cz1Keyboard61::isNoteHeld(int note) const noexcept {
    if (note == mouseHeldNote_)
        return true;
    if (note < 0 || note > 127)
        return false;
    if (note < 64)
        return ((heldLo_ >> note) & 1ULL) != 0;
    return ((heldHi_ >> (note - 64)) & 1ULL) != 0;
}

void Cz1Keyboard61::updateHeldMask(uint64_t lo, uint64_t hi) {
    if (lo != heldLo_ || hi != heldHi_) {
        heldLo_ = lo;
        heldHi_ = hi;
        repaint();
    }
}

juce::Rectangle<float> Cz1Keyboard61::keyBounds(int note) const noexcept {
    // 61 keys (36..96) = 36 white keys
    constexpr int kNumWhites = 36;
    const auto b = getLocalBounds().toFloat().reduced(2.0f, 2.0f);
    const float whiteW = b.getWidth() / static_cast<float>(kNumWhites);

    int whiteIdx = 0;
    for (int n = kFirstNote; n < note; ++n) {
        if (!isBlackKey(n))
            ++whiteIdx;
    }

    if (!isBlackKey(note))
        return { b.getX() + static_cast<float>(whiteIdx) * whiteW, b.getY(), whiteW, b.getHeight() };

    const float bw = whiteW * 0.62f;
    const float cx = b.getX() + static_cast<float>(whiteIdx) * whiteW;
    return { cx - bw * 0.5f, b.getY(), bw, b.getHeight() * 0.61f };
}

int Cz1Keyboard61::noteAtPoint(juce::Point<float> pt, int& outVelocity) const noexcept {
    // Hit-test black keys first
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (!isBlackKey(n))
            continue;
        const auto r = keyBounds(n);
        if (r.contains(pt)) {
            const float vNorm = std::clamp((pt.y - r.getY()) / std::max(10.0f, r.getHeight()), 0.0f, 1.0f);
            outVelocity = std::clamp(static_cast<int>(std::lround(36.0f + vNorm * 91.0f)), 1, 127);
            return n;
        }
    }
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (isBlackKey(n))
            continue;
        const auto r = keyBounds(n);
        if (r.contains(pt)) {
            const float vNorm = std::clamp((pt.y - r.getY()) / std::max(10.0f, r.getHeight()), 0.0f, 1.0f);
            outVelocity = std::clamp(static_cast<int>(std::lround(32.0f + vNorm * 95.0f)), 1, 127);
            return n;
        }
    }
    return -1;
}

void Cz1Keyboard61::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || !e.mods.isLeftButtonDown())
        return;
    leftDragging_ = true;
    int vel = 100;
    const int n = noteAtPoint(e.position, vel);
    if (n >= 0) {
        mouseHeldNote_ = n;
        proc_.sendUiNoteOn(n, vel);
        repaint();
    }
}

void Cz1Keyboard61::mouseDrag(const juce::MouseEvent& e) {
    if (!leftDragging_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
        return;
    int vel = 100;
    const int n = noteAtPoint(e.position, vel);
    if (n != mouseHeldNote_) {
        if (mouseHeldNote_ >= 0)
            proc_.sendUiNoteOff(mouseHeldNote_);
        mouseHeldNote_ = n;
        if (mouseHeldNote_ >= 0)
            proc_.sendUiNoteOn(mouseHeldNote_, vel);
        repaint();
    }
}

void Cz1Keyboard61::releaseMouseNote() {
    leftDragging_ = false;
    if (mouseHeldNote_ >= 0) {
        proc_.sendUiNoteOff(mouseHeldNote_);
        mouseHeldNote_ = -1;
        repaint();
    }
}

void Cz1Keyboard61::mouseUp(const juce::MouseEvent& e) {
    if (!leftDragging_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
        return;
    releaseMouseNote();
}

void Cz1Keyboard61::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff0b0909));
    g.fillRoundedRectangle(b, 3.0f);

    // Red felt strip along top of keybed
    g.setColour(juce::Colour(0xff781b1b));
    g.fillRect(b.getX() + 2.0f, b.getY() + 1.0f, b.getWidth() - 4.0f, 3.0f);

    // White keys
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (isBlackKey(n))
            continue;
        const auto r = keyBounds(n).withTrimmedTop(2.0f).reduced(0.6f, 0.0f);
        const bool held = isNoteHeld(n);
        juce::Colour topC = held ? Palette::kLine1Lime.brighter(0.25f) : juce::Colour(0xfff4efe6);
        juce::Colour botC = held ? Palette::kTurquoise : juce::Colour(0xffdcd3c4);
        juce::ColourGradient wg(topC, r.getX(), r.getY(), botC, r.getX(), r.getBottom(), false);
        g.setGradientFill(wg);
        g.fillRoundedRectangle(r, 2.0f);

        if (n % 12 == 0) {
            g.setColour(juce::Colour(0x88332e2a));
            g.setFont(Cz1Fonts::instance().mono(8.0f));
            g.drawText("C" + juce::String((n / 12) - 1),
                       juce::Rectangle<float>(r.getX(), r.getBottom() - 13.0f, r.getWidth(), 11.0f),
                       juce::Justification::centred, false);
        }
    }

    // Black keys
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (!isBlackKey(n))
            continue;
        const auto r = keyBounds(n).withTrimmedTop(2.0f);
        const bool held = isNoteHeld(n);
        g.setColour(juce::Colour(0x99000000));
        g.fillRoundedRectangle(r.translated(0.6f, 1.4f), 2.0f);

        juce::Colour topC = held ? Palette::kCoral.brighter(0.15f) : juce::Colour(0xff2c2928);
        juce::Colour botC = held ? Palette::kCoralDark : juce::Colour(0xff121010);
        juce::ColourGradient bg(topC, r.getX(), r.getY(), botC, r.getX(), r.getBottom(), false);
        g.setGradientFill(bg);
        g.fillRoundedRectangle(r, 1.8f);
        g.setColour(juce::Colour(0x2affffff));
        g.drawRoundedRectangle(r.reduced(0.4f), 1.6f, 0.7f);
    }
}

// ============================================================================
// Cz1BottomDeck
// ============================================================================
Cz1BottomDeck::Cz1BottomDeck(cz1_plugin::OpenAMCZ1Processor& proc)
    : pitchWheel_(proc, Cz1PerformanceWheel::Kind::PitchBend),
      modWheel_(proc, Cz1PerformanceWheel::Kind::ModWheel),
      atStrip_(proc, Cz1PerformanceWheel::Kind::Aftertouch),
      keyboard_(proc) {
    addAndMakeVisible(pitchWheel_);
    addAndMakeVisible(modWheel_);
    addAndMakeVisible(atStrip_);
    addAndMakeVisible(keyboard_);
}

void Cz1BottomDeck::syncFromProcessor(const cz1_plugin::UiSnapshot& snap) {
    pitchWheel_.updateValueNorm(static_cast<float>(snap.pitchBend14) / 16383.0f);
    modWheel_.updateValueNorm(static_cast<float>(snap.modWheel7) / 127.0f);
    atStrip_.updateValueNorm(static_cast<float>(snap.aftertouch7) / 127.0f);
    keyboard_.updateHeldMask(snap.heldNotesLo, snap.heldNotesHi);
}

void Cz1BottomDeck::releaseActiveInputs() {
    pitchWheel_.releaseDrag();
    modWheel_.releaseDrag();
    atStrip_.releaseDrag();
    keyboard_.releaseMouseNote();
}

void Cz1BottomDeck::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();
    juce::ColourGradient bg(Palette::kChassisMid, 0.0f, 0.0f,
                            Palette::kChassisBot, 0.0f, b.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRect(b);
    g.setColour(juce::Colour(0xff0b0909));
    g.fillRect(0.0f, 0.0f, b.getWidth(), 1.5f);
}

void Cz1BottomDeck::resized() {
    pitchWheel_.setBounds(10, 6, 40, getHeight() - 12);
    modWheel_.setBounds  (54, 6, 40, getHeight() - 12);
    atStrip_.setBounds   (98, 6, 36, getHeight() - 12);
    keyboard_.setBounds (142, 6, getWidth() - 152, getHeight() - 12);
}

} // namespace cz1_ui
