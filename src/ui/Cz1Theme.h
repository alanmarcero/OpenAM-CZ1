// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "BinaryData.h"
#include "suite/MidiCcMapping.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>

namespace cz1_ui {

namespace Palette {
    inline const juce::Colour kChassisTop      { 0xff282320 };
    inline const juce::Colour kChassisMid      { 0xff1e1a18 };
    inline const juce::Colour kChassisBot      { 0xff151211 };
    inline const juce::Colour kCardTop         { 0xff211e1d };
    inline const juce::Colour kCardBot         { 0xff181515 };
    inline const juce::Colour kCardBorder      { 0xff38322f };
    inline const juce::Colour kWellBg          { 0xff0f0d0d };

    // Iconic 1986 CZ-1 hardware silkscreen & chiclet accents
    inline const juce::Colour kTurquoise       { 0xff2da8a4 };
    inline const juce::Colour kTurquoiseDark   { 0xff1d7472 };
    inline const juce::Colour kCoral           { 0xffdf6442 };
    inline const juce::Colour kCoralDark       { 0xffa64328 };
    inline const juce::Colour kOchre           { 0xffd6a23e };
    inline const juce::Colour kOchreDark       { 0xff9b7123 };
    inline const juce::Colour kCreamTop        { 0xffe6dcc6 };
    inline const juce::Colour kCreamBot        { 0xffc7bca4 };

    // Warm yellow-green backlit 16x2 dot-matrix LCD
    inline const juce::Colour kLcdBezel        { 0xff0d0e0c };
    inline const juce::Colour kLcdBacklightTop { 0xffa5cf49 };
    inline const juce::Colour kLcdBacklightBot { 0xff8bb837 };
    inline const juce::Colour kLcdPixelOn      { 0xff1d2b0d };
    inline const juce::Colour kLcdPixelGhost   { 0x1e1d2b0d };

    // Glowing studio scope & envelope traces
    inline const juce::Colour kLine1Lime       { 0xff96ec58 };
    inline const juce::Colour kLine2Cyan       { 0xff45d2e6 };
    inline const juce::Colour kResoAmber       { 0xfff3b644 };
    inline const juce::Colour kLedRedOn        { 0xffff3b30 };
    inline const juce::Colour kLedRedOff       { 0xff3c1414 };

    inline const juce::Colour kInkBright       { 0xfff3efe8 };
    inline const juce::Colour kInkLabel        { 0xffc9c2b8 };
    inline const juce::Colour kInkMuted        { 0xff8c847b };
} // namespace Palette

struct Cz1Fonts {
    juce::Typeface::Ptr jostBold;
    juce::Typeface::Ptr jostSemi;
    juce::Typeface::Ptr archivoCond;
    juce::Typeface::Ptr monoMed;

    static const Cz1Fonts& instance() {
        static const Cz1Fonts kInst;
        return kInst;
    }

    juce::Font displayBold(float px) const {
        return juce::Font(juce::FontOptions(jostBold).withHeight(px));
    }
    juce::Font labelSemi(float px) const {
        return juce::Font(juce::FontOptions(jostSemi).withHeight(px));
    }
    juce::Font condensedBold(float px) const {
        return juce::Font(juce::FontOptions(archivoCond).withHeight(px));
    }
    juce::Font mono(float px) const {
        return juce::Font(juce::FontOptions(monoMed).withHeight(px));
    }

private:
    Cz1Fonts() {
        jostBold    = juce::Typeface::createSystemTypefaceFor(cz1_assets::JostBold_ttf, cz1_assets::JostBold_ttfSize);
        jostSemi    = juce::Typeface::createSystemTypefaceFor(cz1_assets::JostSemiBold_ttf, cz1_assets::JostSemiBold_ttfSize);
        archivoCond = juce::Typeface::createSystemTypefaceFor(cz1_assets::ArchivoCondensedBold_ttf, cz1_assets::ArchivoCondensedBold_ttfSize);
        monoMed     = juce::Typeface::createSystemTypefaceFor(cz1_assets::JetBrainsMonoMedium_ttf, cz1_assets::JetBrainsMonoMedium_ttfSize);
    }
};

using HoverCallback = std::function<void(const juce::String& paramId, const juce::String& desc)>;
using ContextMenuCallback = std::function<void(const juce::String& paramId, juce::Component& anchor)>;
using UndoCallback = std::function<void(const juce::String& tag)>;

// Non-parameter hardware/utility chiclet button ignoring right-click and Alt-click [SUITE-039].
class Cz1ChicletButton final : public juce::Button {
public:
    enum class Style : uint8_t {
        Turquoise = 0,
        Cream,
        Coral,
        Ochre,
        DarkPill
    };

    Cz1ChicletButton(const juce::String& text, Style style, const juce::String& tooltipText)
        : juce::Button(text), style_(style) {
        setTitle(text);
        setDescription(tooltipText);
        setTooltip(tooltipText);
        setWantsKeyboardFocus(false);
    }

    void setLedActive(bool lit, bool hasLedBar = true) {
        if (ledActive_ == lit && showLed_ == hasLedBar)
            return;
        ledActive_ = lit;
        showLed_   = hasLedBar;
        repaint();
    }

    void setAvailable(bool avail) {
        if (available_ == avail)
            return;
        available_ = avail;
        repaint();
    }

    void mouseDown(const juce::MouseEvent& e) override {
        menuGesture_ = e.mods.isPopupMenu() || e.mods.isAltDown();
        if (!menuGesture_)
            juce::Button::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (!menuGesture_)
            juce::Button::mouseDrag(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (!menuGesture_)
            juce::Button::mouseUp(e);
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override {
        auto b = getLocalBounds().toFloat();

        if (showLed_) {
            const float ledW = std::min(16.0f, b.getWidth() * 0.36f);
            const juce::Rectangle<float> led(b.getCentreX() - ledW * 0.5f, b.getY() + 1.5f, ledW, 3.8f);
            g.setColour(juce::Colour(0xff09090a));
            g.fillRoundedRectangle(led.expanded(0.8f), 1.0f);
            if (ledActive_) {
                g.setColour(Palette::kLedRedOn.withAlpha(0.32f));
                g.fillRoundedRectangle(led.expanded(2.0f, 1.5f), 2.0f);
                g.setColour(Palette::kLedRedOn);
                g.fillRect(led);
            } else {
                g.setColour(Palette::kLedRedOff);
                g.fillRect(led);
            }
            b.removeFromTop(7.5f);
        }

        const auto body = down ? b.reduced(0.8f).translated(0.0f, 0.7f) : b.reduced(0.8f);
        g.setColour(juce::Colour(0x90000000));
        g.fillRoundedRectangle(b.reduced(0.3f).translated(0.0f, 1.0f), 2.6f);

        juce::Colour topC, botC, inkC;
        juce::Colour rimC(0x42ffffff);
        float rimW = 0.8f;
        switch (style_) {
            case Style::Turquoise:
                if (showLed_ && !ledActive_) {
                    topC = available_ ? juce::Colour(0xff233737) : juce::Colour(0xff1b2323);
                    botC = available_ ? juce::Colour(0xff162525) : juce::Colour(0xff131818);
                    inkC = available_ ? juce::Colour(0xffbfe6e4) : juce::Colour(0xff778e8c);
                    rimC = available_ ? Palette::kTurquoise.withAlpha(0.42f) : juce::Colour(0x28ffffff);
                } else {
                    topC = ledActive_ ? Palette::kTurquoise.brighter(0.20f) : Palette::kTurquoise;
                    botC = Palette::kTurquoiseDark;
                    inkC = juce::Colour(0xff0a1414);
                    if (showLed_ && ledActive_) {
                        rimC = juce::Colour(0xa8ffffff);
                        rimW = 1.15f;
                    }
                }
                break;
            case Style::Cream:
                if (showLed_ && ledActive_) {
                    topC = juce::Colour(0xfff5edd9);
                    botC = juce::Colour(0xffd7ccb3);
                    inkC = juce::Colour(0xff14110f);
                    rimC = Palette::kCoral.withAlpha(0.88f);
                    rimW = 1.35f;
                } else if (showLed_) {
                    topC = juce::Colour(0xffd2c8b2);
                    botC = juce::Colour(0xffb4aa93);
                    inkC = juce::Colour(0xff221e1b);
                } else {
                    topC = Palette::kCreamTop;
                    botC = Palette::kCreamBot;
                    inkC = juce::Colour(0xff191614);
                }
                break;
            case Style::Coral:
                topC = Palette::kCoral;
                botC = Palette::kCoralDark;
                inkC = Palette::kInkBright;
                break;
            case Style::Ochre:
                topC = Palette::kOchre;
                botC = Palette::kOchreDark;
                inkC = juce::Colour(0xff17130c);
                break;
            case Style::DarkPill:
            default:
                topC = ledActive_ ? Palette::kTurquoise : (available_ ? juce::Colour(0xff2c2826) : juce::Colour(0xff211e1d));
                botC = ledActive_ ? Palette::kTurquoiseDark : (available_ ? juce::Colour(0xff1c1918) : juce::Colour(0xff161413));
                inkC = ledActive_ ? juce::Colour(0xff091313) : (available_ ? Palette::kInkBright : Palette::kInkMuted);
                break;
        }
        if (over) {
            topC = topC.brighter(0.09f);
            botC = botC.brighter(0.06f);
        }

        juce::ColourGradient grad(topC, body.getX(), body.getY(), botC, body.getX(), body.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(body, 2.4f);

        g.setColour(rimC);
        g.drawRoundedRectangle(body.reduced(0.4f), 2.2f, rimW);

        g.setColour(inkC);
        g.setFont(Cz1Fonts::instance().condensedBold(std::clamp(body.getHeight() * 0.50f, 9.0f, 11.8f)));
        g.drawText(getButtonText(), body.reduced(2.0f, 0.0f), juce::Justification::centred, false);
    }

private:
    Style style_ = Style::DarkPill;
    bool ledActive_ = false;
    bool showLed_ = false;
    bool available_ = true;
    bool menuGesture_ = false;
};

// Draw iconic CZ Phase Distortion wave glyph (waveIdx 0..7: Saw, Sqr, Pls, DblSin, SawPls, Res1, Res2, Res3)
inline void drawPdWaveIcon(juce::Graphics& g, juce::Rectangle<float> r, int waveIdx, juce::Colour col) {
    juce::Path p;
    const float x0 = r.getX() + 1.5f;
    const float w  = std::max(6.0f, r.getWidth() - 3.0f);
    const float ym = r.getCentreY();
    const float a  = r.getHeight() * 0.36f;

    switch (waveIdx) {
        case 0: // Sawtooth
            p.startNewSubPath(x0, ym + a);
            p.lineTo(x0 + w * 0.88f, ym - a);
            p.lineTo(x0 + w, ym + a);
            break;
        case 1: // Square
            p.startNewSubPath(x0, ym + a);
            p.lineTo(x0, ym - a);
            p.lineTo(x0 + w * 0.5f, ym - a);
            p.lineTo(x0 + w * 0.5f, ym + a);
            p.lineTo(x0 + w, ym + a);
            break;
        case 2: // Pulse
            p.startNewSubPath(x0, ym + a);
            p.lineTo(x0 + w * 0.14f, ym - a);
            p.lineTo(x0 + w * 0.28f, ym + a);
            p.lineTo(x0 + w, ym + a);
            break;
        case 3: // Double Sine
            for (int i = 0; i <= 16; ++i) {
                const float u = static_cast<float>(i) / 16.0f;
                const float y = ym - a * std::sin(u * 12.56637f);
                if (i == 0) p.startNewSubPath(x0, y); else p.lineTo(x0 + u * w, y);
            }
            break;
        case 4: // Saw-Pulse
            p.startNewSubPath(x0, ym);
            p.lineTo(x0 + w * 0.5f, ym - a);
            p.lineTo(x0 + w * 0.65f, ym + a);
            p.lineTo(x0 + w, ym + a);
            break;
        default: { // 5, 6, 7: Resonance I/II/III
            for (int i = 0; i <= 20; ++i) {
                const float u = static_cast<float>(i) / 20.0f;
                float env = 1.0f - u;
                if (waveIdx == 6) env = (u < 0.5f) ? (u * 2.0f) : (2.0f - u * 2.0f);
                else if (waveIdx == 7) env = (u < 0.5f) ? 1.0f : (2.0f - u * 2.0f);
                const float y = ym - a * env * std::sin(u * 21.991f);
                if (i == 0) p.startNewSubPath(x0, y); else p.lineTo(x0 + u * w, y);
            }
            break;
        }
    }
    g.setColour(col);
    g.strokePath(p, juce::PathStrokeType(1.35f));
}

// Precision APVTS-bound hardware rotary dial with glowing arc, live readout, scroll-wheel,
// double-click default reset, and right-click/Alt-click 3-item Lock/CC/Value menu.
class Cz1RotaryKnob final : public juce::Component,
                            public juce::SettableTooltipClient {
public:
    Cz1RotaryKnob(juce::AudioProcessorValueTreeState& apvts,
                  const juce::String& paramId,
                  const juce::String& shortLabel,
                  const juce::String& helpDescription,
                  juce::Colour arcColour = Palette::kLine1Lime)
        : apvts_(apvts),
          paramId_(paramId),
          label_(shortLabel),
          desc_(helpDescription),
          arcCol_(arcColour) {
        setTitle(shortLabel);
        setDescription(helpDescription);
        setTooltip(shortLabel + ": " + helpDescription + " (Double-click reset; Right/Alt-click Lock/CC/Value)");
        setWantsKeyboardFocus(false);
    }

    ~Cz1RotaryKnob() override { endDragGesture(); }

    HoverCallback onHover;
    std::function<void()> onHoverExit;
    ContextMenuCallback onContextMenu;
    UndoCallback onUndo;

    void setScrollWheelEnabled(bool en) noexcept { scrollEnabled_ = en; }
    const juce::String& paramId() const noexcept { return paramId_; }

    void syncFromApvts(const MidiCcMapping& cc) {
        auto* p = apvts_.getParameter(paramId_);
        if (p == nullptr)
            return;
        const float effPlain = cc.valueFor(paramId_);
        const float norm = std::clamp(p->convertTo0to1(effPlain), 0.0f, 1.0f);
        const juce::String txt = p->getText(norm, 16);
        const bool lck = cc.isLocked(paramId_);
        const int ccNum = cc.assignment(paramId_);
        if (std::abs(norm - norm_) > 0.001f || txt != valText_ || lck != locked_ || ccNum != ccNum_) {
            norm_ = norm;
            valText_ = txt;
            locked_ = lck;
            ccNum_ = ccNum;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override {
        const auto b = getLocalBounds().toFloat();
        g.setColour(Palette::kInkLabel);
        g.setFont(Cz1Fonts::instance().condensedBold(9.5f));
        g.drawText(label_, juce::Rectangle<float>(b.getX(), b.getY(), b.getWidth(), 11.5f),
                   juce::Justification::centred, false);

        const float valH = 11.5f;
        const float topH = 11.5f;
        const float avail = std::max(16.0f, b.getHeight() - topH - valH);
        const float rad = std::min(b.getWidth() * 0.36f, avail * 0.43f);
        const float cx = b.getCentreX();
        const float cy = b.getY() + topH + avail * 0.5f;

        constexpr float kA0 = -2.35619449f;
        constexpr float kA1 =  2.35619449f;
        const float ang = kA0 + norm_ * (kA1 - kA0);

        juce::Path track, arc;
        track.addCentredArc(cx, cy, rad + 2.8f, rad + 2.8f, 0.0f, kA0, kA1, true);
        g.setColour(Palette::kWellBg);
        g.strokePath(track, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (norm_ > 0.003f) {
            arc.addCentredArc(cx, cy, rad + 2.8f, rad + 2.8f, 0.0f, kA0, ang, true);
            g.setColour(locked_ ? Palette::kResoAmber : arcCol_);
            g.strokePath(arc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        const juce::Rectangle<float> knob(cx - rad, cy - rad, rad * 2.0f, rad * 2.0f);
        g.setColour(juce::Colour(0x88000000));
        g.fillEllipse(knob.translated(0.8f, 1.5f));

        juce::ColourGradient kg(juce::Colour(hovered_ ? 0xff46413e : 0xff3a3533), knob.getX(), knob.getY(),
                                juce::Colour(0xff1b1817), knob.getRight(), knob.getBottom(), false);
        g.setGradientFill(kg);
        g.fillEllipse(knob);
        g.setColour(juce::Colour(0x38ffffff));
        g.drawEllipse(knob.reduced(0.4f), 0.8f);

        // Pointer tick
        const float px1 = cx + std::sin(ang) * (rad * 0.28f);
        const float py1 = cy - std::cos(ang) * (rad * 0.28f);
        const float px2 = cx + std::sin(ang) * (rad * 0.84f);
        const float py2 = cy - std::cos(ang) * (rad * 0.84f);
        g.setColour(Palette::kInkBright);
        g.drawLine(px1, py1, px2, py2, 1.7f);

        // Digital value readout
        g.setColour(hovered_ ? arcCol_ : Palette::kInkBright.withAlpha(0.88f));
        g.setFont(Cz1Fonts::instance().mono(9.2f));
        g.drawText(valText_, juce::Rectangle<float>(b.getX(), b.getBottom() - valH, b.getWidth(), valH),
                   juce::Justification::centred, false);
    }

    void mouseEnter(const juce::MouseEvent&) override {
        hovered_ = true;
        if (onHover) onHover(paramId_, desc_);
        repaint();
    }
    void mouseExit(const juce::MouseEvent&) override {
        hovered_ = false;
        if (onHoverExit) onHoverExit();
        repaint();
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
            if (onContextMenu)
                onContextMenu(paramId_, *this);
            return;
        }
        if (!e.mods.isLeftButtonDown() || locked_)
            return;
        auto* p = apvts_.getParameter(paramId_);
        if (p == nullptr)
            return;
        if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getDefaultValue());
            p->endChangeGesture();
            if (onUndo) onUndo(paramId_);
            return;
        }
        dragging_ = true;
        lastDragPt_ = e.position;
        accumNorm_ = p->getValue();
        p->beginChangeGesture();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (!dragging_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
            return;
        auto* p = apvts_.getParameter(paramId_);
        if (p == nullptr)
            return;
        const float fine = e.mods.isShiftDown() ? 0.20f : 1.0f;
        const float dy = (lastDragPt_.y - e.position.y) + (e.position.x - lastDragPt_.x) * 0.35f;
        lastDragPt_ = e.position;
        accumNorm_ = std::clamp(accumNorm_ + (dy / 125.0f) * fine, 0.0f, 1.0f);
        p->setValueNotifyingHost(accumNorm_);
        if (onHover) onHover(paramId_, desc_);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (!dragging_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
            return;
        const bool was = dragging_;
        endDragGesture();
        if (was && onUndo)
            onUndo(paramId_);
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.mods.isAltDown() || locked_)
            return;
        if (auto* p = apvts_.getParameter(paramId_)) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getDefaultValue());
            p->endChangeGesture();
            if (onUndo) onUndo(paramId_);
        }
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override {
        if (!scrollEnabled_ || locked_ || w.deltaY == 0.0f)
            return;
        auto* p = apvts_.getParameter(paramId_);
        if (p == nullptr)
            return;
        const float step = e.mods.isShiftDown() ? 0.01f : 0.04f;
        const float next = std::clamp(p->getValue() + (w.deltaY > 0.0f ? step : -step), 0.0f, 1.0f);
        p->beginChangeGesture();
        p->setValueNotifyingHost(next);
        p->endChangeGesture();
        if (onUndo) onUndo(paramId_);
    }

private:
    void endDragGesture() {
        if (!dragging_)
            return;
        dragging_ = false;
        if (auto* p = apvts_.getParameter(paramId_))
            p->endChangeGesture();
    }

    juce::AudioProcessorValueTreeState& apvts_;
    juce::String paramId_;
    juce::String label_;
    juce::String desc_;
    juce::Colour arcCol_;
    float norm_ = 0.0f;
    float accumNorm_ = 0.0f;
    juce::String valText_{"0"};
    bool hovered_ = false;
    bool dragging_ = false;
    bool locked_ = false;
    int ccNum_ = -1;
    bool scrollEnabled_ = true;
    juce::Point<float> lastDragPt_{};
};

// APVTS-bound toggle switch with LED bar & right-click/Alt-click Lock/CC/Value menu.
class Cz1ParamToggle final : public juce::Component,
                             public juce::SettableTooltipClient {
public:
    Cz1ParamToggle(juce::AudioProcessorValueTreeState& apvts,
                   const juce::String& paramId,
                   const juce::String& label,
                   const juce::String& desc,
                   juce::Colour onColour = Palette::kCoral)
        : apvts_(apvts), paramId_(paramId), label_(label), desc_(desc), onCol_(onColour) {
        setTitle(label);
        setDescription(desc);
        setTooltip(label + ": " + desc + " (Right/Alt-click Lock/CC/Value)");
        setWantsKeyboardFocus(false);
    }

    HoverCallback onHover;
    std::function<void()> onHoverExit;
    ContextMenuCallback onContextMenu;
    UndoCallback onUndo;

    void syncFromApvts(const MidiCcMapping& cc) {
        const bool next = cc.valueFor(paramId_) >= 0.5f;
        const bool lck  = cc.isLocked(paramId_);
        if (next != active_ || lck != locked_) {
            active_ = next;
            locked_ = lck;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override {
        const auto b = getLocalBounds().toFloat().reduced(0.8f);
        const juce::Colour topC = active_ ? onCol_ : juce::Colour(0xff2c2826);
        const juce::Colour botC = active_ ? onCol_.darker(0.35f) : juce::Colour(0xff1b1817);
        juce::ColourGradient bg(hovered_ ? topC.brighter(0.08f) : topC, b.getX(), b.getY(),
                                botC, b.getX(), b.getBottom(), false);
        g.setGradientFill(bg);
        g.fillRoundedRectangle(b, 2.5f);
        g.setColour(locked_ ? Palette::kResoAmber : juce::Colour(0x3affffff));
        g.drawRoundedRectangle(b.reduced(0.4f), 2.5f, 0.9f);

        // LED dot on left
        const juce::Rectangle<float> led(b.getX() + 5.0f, b.getCentreY() - 2.5f, 5.0f, 5.0f);
        g.setColour(active_ ? Palette::kInkBright : Palette::kLedRedOff);
        g.fillEllipse(led);

        g.setColour(Palette::kInkBright);
        g.setFont(Cz1Fonts::instance().condensedBold(10.0f));
        g.drawText(label_, b.withTrimmedLeft(12.0f).reduced(2.0f, 0.0f), juce::Justification::centred, false);
    }

    void mouseEnter(const juce::MouseEvent&) override {
        hovered_ = true;
        if (onHover) onHover(paramId_, desc_);
        repaint();
    }
    void mouseExit(const juce::MouseEvent&) override {
        hovered_ = false;
        if (onHoverExit) onHoverExit();
        repaint();
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
            if (onContextMenu)
                onContextMenu(paramId_, *this);
            return;
        }
        if (!e.mods.isLeftButtonDown() || locked_)
            return;
        if (auto* p = apvts_.getParameter(paramId_)) {
            const float next = (p->getValue() >= 0.5f) ? 0.0f : 1.0f;
            p->beginChangeGesture();
            p->setValueNotifyingHost(next);
            p->endChangeGesture();
            if (onUndo) onUndo(paramId_);
        }
    }

private:
    juce::AudioProcessorValueTreeState& apvts_;
    juce::String paramId_;
    juce::String label_;
    juce::String desc_;
    juce::Colour onCol_;
    bool active_ = false;
    bool locked_ = false;
    bool hovered_ = false;
};

// APVTS-bound segmented / dropdown choice pill (supports Wave icons or discrete choices + right-click Lock/CC/Value).
class Cz1ParamChoice final : public juce::Component,
                             public juce::SettableTooltipClient {
public:
    Cz1ParamChoice(juce::AudioProcessorValueTreeState& apvts,
                   const juce::String& paramId,
                   const juce::String& label,
                   const juce::String& desc,
                   bool showWaveIcon = false,
                   bool wave2HasOff = false,
                   juce::Colour accent = Palette::kTurquoise)
        : apvts_(apvts),
          paramId_(paramId),
          label_(label),
          desc_(desc),
          showWaveIcon_(showWaveIcon),
          wave2HasOff_(wave2HasOff),
          accent_(accent) {
        setTitle(label);
        setDescription(desc);
        setTooltip(label + ": " + desc + " (Click to select; Scroll to step; Right/Alt-click Lock/CC/Value)");
        setWantsKeyboardFocus(false);
    }

    HoverCallback onHover;
    std::function<void()> onHoverExit;
    ContextMenuCallback onContextMenu;
    UndoCallback onUndo;

    void setParamId(const juce::String& newId) {
        if (paramId_ != newId) {
            paramId_ = newId;
            repaint();
        }
    }
    void setScrollWheelEnabled(bool en) noexcept { scrollEnabled_ = en; }

    void syncFromApvts(const MidiCcMapping& cc) {
        auto* choice = dynamic_cast<juce::AudioParameterChoice*>(apvts_.getParameter(paramId_));
        if (choice == nullptr)
            return;
        const int idx = std::clamp(static_cast<int>(std::lround(cc.valueFor(paramId_))),
                                   0, std::max(0, choice->choices.size() - 1));
        const juce::String txt = choice->choices[idx];
        const bool lck = cc.isLocked(paramId_);
        if (idx != index_ || txt != text_ || lck != locked_) {
            index_ = idx;
            text_ = txt;
            locked_ = lck;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override {
        auto b = getLocalBounds().toFloat();
        if (label_.isNotEmpty()) {
            g.setColour(Palette::kInkLabel);
            g.setFont(Cz1Fonts::instance().condensedBold(9.2f));
            g.drawText(label_, juce::Rectangle<float>(b.getX(), b.getY(), b.getWidth(), 11.0f),
                       juce::Justification::centredLeft, false);
            b.removeFromTop(11.5f);
        }

        const auto box = b.reduced(0.5f);
        g.setColour(Palette::kWellBg);
        g.fillRoundedRectangle(box, 2.5f);
        g.setColour(locked_ ? Palette::kResoAmber : (hovered_ ? accent_ : Palette::kCardBorder));
        g.drawRoundedRectangle(box, 2.5f, 1.0f);

        auto inner = box.reduced(5.0f, 1.5f);
        if (showWaveIcon_) {
            const int waveIdx = wave2HasOff_ ? (index_ - 1) : index_;
            if (waveIdx >= 0) {
                const auto iconRect = inner.removeFromLeft(22.0f);
                drawPdWaveIcon(g, iconRect, waveIdx, accent_);
                inner.removeFromLeft(3.0f);
            }
        }

        // Chevron on right
        const auto chev = inner.removeFromRight(10.0f);
        g.setColour(Palette::kInkMuted);
        juce::Path tri;
        tri.addTriangle(chev.getX() + 1.5f, chev.getCentreY() - 2.0f,
                        chev.getRight() - 1.5f, chev.getCentreY() - 2.0f,
                        chev.getCentreX(), chev.getCentreY() + 2.5f);
        g.fillPath(tri);

        g.setColour(Palette::kInkBright);
        g.setFont(Cz1Fonts::instance().labelSemi(10.2f));
        g.drawText(text_, inner, juce::Justification::centredLeft, true);
    }

    void mouseEnter(const juce::MouseEvent&) override {
        hovered_ = true;
        if (onHover) onHover(paramId_, desc_);
        repaint();
    }
    void mouseExit(const juce::MouseEvent&) override {
        hovered_ = false;
        if (onHoverExit) onHoverExit();
        repaint();
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
            if (onContextMenu)
                onContextMenu(paramId_, *this);
            return;
        }
        if (!e.mods.isLeftButtonDown() || locked_)
            return;
        auto* choice = dynamic_cast<juce::AudioParameterChoice*>(apvts_.getParameter(paramId_));
        if (choice == nullptr)
            return;

        juce::PopupMenu m;
        for (int i = 0; i < choice->choices.size(); ++i)
            m.addItem(i + 1, choice->choices[i], true, i == index_);

        juce::Component::SafePointer<Cz1ParamChoice> safe(this);
        const juce::String pid = paramId_;
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
            [safe, pid](int res) {
                if (safe == nullptr || res <= 0)
                    return;
                if (auto* p = safe->apvts_.getParameter(pid)) {
                    const float norm = p->convertTo0to1(static_cast<float>(res - 1));
                    p->beginChangeGesture();
                    p->setValueNotifyingHost(std::clamp(norm, 0.0f, 1.0f));
                    p->endChangeGesture();
                    if (safe->onUndo) safe->onUndo(pid);
                }
            });
    }

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override {
        if (!scrollEnabled_ || locked_ || w.deltaY == 0.0f)
            return;
        auto* choice = dynamic_cast<juce::AudioParameterChoice*>(apvts_.getParameter(paramId_));
        if (choice == nullptr || choice->choices.isEmpty())
            return;
        const int next = std::clamp(index_ + (w.deltaY > 0.0f ? -1 : 1), 0, choice->choices.size() - 1);
        if (next == index_)
            return;
        const float norm = choice->convertTo0to1(static_cast<float>(next));
        choice->beginChangeGesture();
        choice->setValueNotifyingHost(std::clamp(norm, 0.0f, 1.0f));
        choice->endChangeGesture();
        if (onUndo) onUndo(paramId_);
    }

private:
    juce::AudioProcessorValueTreeState& apvts_;
    juce::String paramId_;
    juce::String label_;
    juce::String desc_;
    bool showWaveIcon_ = false;
    bool wave2HasOff_ = false;
    juce::Colour accent_;
    int index_ = 0;
    juce::String text_{"-"};
    bool locked_ = false;
    bool hovered_ = false;
    bool scrollEnabled_ = true;
};

} // namespace cz1_ui
