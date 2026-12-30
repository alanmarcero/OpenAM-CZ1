// SPDX-License-Identifier: MPL-2.0
#include "ui/Cz1FasciaPanel.h"

#include <cstring>

namespace cz1_ui {

namespace {

// Compact 5x7 dot-matrix ASCII bitmap font (0x20..0x5F) for authentic HD44780 16x2 LCD rendering
constexpr uint8_t kFont5x7[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x00,0x00,0x5F,0x00,0x00}, // '!'
    {0x00,0x07,0x00,0x07,0x00}, // '"'
    {0x14,0x7F,0x14,0x7F,0x14}, // '#'
    {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
    {0x23,0x13,0x08,0x64,0x62}, // '%'
    {0x36,0x49,0x55,0x22,0x50}, // '&'
    {0x00,0x05,0x03,0x00,0x00}, // '\''
    {0x00,0x1C,0x22,0x41,0x00}, // '('
    {0x00,0x41,0x22,0x1C,0x00}, // ')'
    {0x14,0x08,0x3E,0x08,0x14}, // '*'
    {0x08,0x08,0x3E,0x08,0x08}, // '+'
    {0x00,0x50,0x30,0x00,0x00}, // ','
    {0x08,0x08,0x08,0x08,0x08}, // '-'
    {0x00,0x60,0x60,0x00,0x00}, // '.'
    {0x20,0x10,0x08,0x04,0x02}, // '/'
    {0x3E,0x51,0x49,0x45,0x3E}, // '0'
    {0x00,0x42,0x7F,0x40,0x00}, // '1'
    {0x42,0x61,0x51,0x49,0x46}, // '2'
    {0x21,0x41,0x45,0x4B,0x31}, // '3'
    {0x18,0x14,0x12,0x7F,0x10}, // '4'
    {0x27,0x45,0x45,0x45,0x39}, // '5'
    {0x3C,0x4A,0x49,0x49,0x30}, // '6'
    {0x01,0x71,0x09,0x05,0x03}, // '7'
    {0x36,0x49,0x49,0x49,0x36}, // '8'
    {0x06,0x49,0x49,0x29,0x1E}, // '9'
    {0x00,0x36,0x36,0x00,0x00}, // ':'
    {0x00,0x56,0x36,0x00,0x00}, // ';'
    {0x08,0x14,0x22,0x41,0x00}, // '<'
    {0x14,0x14,0x14,0x14,0x14}, // '='
    {0x00,0x41,0x22,0x14,0x08}, // '>'
    {0x02,0x01,0x51,0x09,0x06}, // '?'
    {0x32,0x49,0x79,0x41,0x3E}, // '@'
    {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
    {0x7F,0x49,0x49,0x49,0x36}, // 'B'
    {0x3E,0x41,0x41,0x41,0x22}, // 'C'
    {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
    {0x7F,0x49,0x49,0x49,0x41}, // 'E'
    {0x7F,0x09,0x09,0x09,0x01}, // 'F'
    {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
    {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
    {0x00,0x41,0x7F,0x41,0x00}, // 'I'
    {0x20,0x40,0x41,0x3F,0x01}, // 'J'
    {0x7F,0x08,0x14,0x22,0x41}, // 'K'
    {0x7F,0x40,0x40,0x40,0x40}, // 'L'
    {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
    {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
    {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
    {0x7F,0x09,0x09,0x09,0x06}, // 'P'
    {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
    {0x7F,0x09,0x19,0x29,0x46}, // 'R'
    {0x46,0x49,0x49,0x49,0x31}, // 'S'
    {0x01,0x01,0x7F,0x01,0x01}, // 'T'
    {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
    {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
    {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
    {0x63,0x14,0x08,0x14,0x63}, // 'X'
    {0x07,0x08,0x70,0x08,0x07}, // 'Y'
    {0x61,0x51,0x49,0x45,0x43}, // 'Z'
    {0x00,0x7F,0x41,0x41,0x00}, // '['
    {0x02,0x04,0x08,0x10,0x20}, // '\\'
    {0x00,0x41,0x41,0x7F,0x00}, // ']'
    {0x04,0x02,0x01,0x02,0x04}, // '^'
    {0x40,0x40,0x40,0x40,0x40}  // '_'
};

suite::AnalogUnisonStrip::Theme makeCz1UnisonTheme() {
    suite::AnalogUnisonStrip::Theme t;
    t.layout       = suite::AnalogUnisonStrip::LayoutKind::WideStrip;
    t.controlKind  = suite::AnalogUnisonStrip::ControlKind::HorizontalFader;
    t.drawWell     = true;
    t.wellTop      = juce::Colour(0xff201c1a);
    t.wellBot      = juce::Colour(0xff151211);
    t.wellBorder   = juce::Colour(0x554c433e);
    t.ruleCol      = Palette::kTurquoise;
    t.headerInk    = Palette::kInkBright;
    t.labelInk     = Palette::kInkLabel;
    t.valueInk     = Palette::kLine1Lime;
    t.btnOnTop     = Palette::kCoral;
    t.btnOnBot     = Palette::kCoralDark;
    t.analogOnTop  = Palette::kTurquoise;
    t.analogOnBot  = Palette::kTurquoiseDark;
    t.trackFill    = Palette::kTurquoise;
    t.capAccent    = Palette::kCoral;
    return t;
}

} // namespace

Cz1LcdDisplay::Cz1LcdDisplay() {
    chars_.fill(' ');
    chars_[32] = '\0';
    setTitle("16x2 Backlit Dot-Matrix LCD");
    setDescription("1986 CZ-1 16x2 HD44780 yellow-green backlit dot-matrix display");
    setTooltip("16x2 Backlit Dot-Matrix LCD: Shows active Bank/Slot, Tone Name, Line Architecture, and Hardware firmware prompts");
    setWantsKeyboardFocus(false);
}

void Cz1LcdDisplay::updateFromSnapshot(const cz1_plugin::UiSnapshot& snap) {
    bool changed = (std::memcmp(chars_.data(), snap.lcdChars.data(), 32) != 0)
                || (cursorPos_ != snap.lcdCursorPos)
                || (lineSel_ != snap.patch.lineSelect)
                || (ring_ != snap.patch.ringMod)
                || (noise_ != snap.patch.noiseMod)
                || (chorus_ != snap.patch.chorusOn)
                || (solo_ != snap.patch.soloMode)
                || (midiAct_ != snap.midiActivity);
    if (!changed)
        return;
    chars_     = snap.lcdChars;
    cursorPos_ = snap.lcdCursorPos;
    lineSel_   = snap.patch.lineSelect;
    ring_      = snap.patch.ringMod;
    noise_     = snap.patch.noiseMod;
    chorus_    = snap.patch.chorusOn;
    solo_      = snap.patch.soloMode;
    midiAct_   = snap.midiActivity;
    repaint();
}

void Cz1LcdDisplay::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();

    // Recessed matte bezel
    g.setColour(Palette::kLcdBezel);
    g.fillRoundedRectangle(b, 4.0f);
    g.setColour(juce::Colour(0x44ffffff));
    g.drawRoundedRectangle(b.reduced(0.5f), 4.0f, 1.0f);

    // Warm yellow-green backlit glass window
    const auto screen = b.reduced(7.0f, 6.0f);
    juce::ColourGradient lcdGrad(Palette::kLcdBacklightTop, screen.getX(), screen.getY(),
                                 Palette::kLcdBacklightBot, screen.getX(), screen.getBottom(), false);
    g.setGradientFill(lcdGrad);
    g.fillRoundedRectangle(screen, 2.5f);

    // Inner glass shadow
    g.setColour(juce::Colour(0x38000000));
    g.drawRoundedRectangle(screen.reduced(0.5f), 2.5f, 1.2f);

    // Micro status silkscreen along bottom edge of LCD glass
    static constexpr const char* kLsTxt[4] = { "LINE 1", "LINE 2", "LINE 1+1'", "LINE 1+2'" };
    g.setColour(Palette::kLcdPixelOn.withAlpha(0.78f));
    g.setFont(Cz1Fonts::instance().condensedBold(8.8f));
    juce::String status = juce::String(kLsTxt[lineSel_ & 3u]);
    if ((lineSel_ & 3u) == 3u && ring_)  status << "  |  RING";
    if ((lineSel_ & 3u) == 3u && noise_) status << "  |  NOISE";
    if (chorus_) status << "  |  CHORUS";
    if (solo_)   status << "  |  SOLO";
    g.drawText(status, screen.withTop(screen.getBottom() - 12.5f).reduced(8.0f, 0.0f),
               juce::Justification::centredLeft, false);
    if (midiAct_) {
        g.drawText("MIDI *", screen.withTop(screen.getBottom() - 12.5f).reduced(8.0f, 0.0f),
                   juce::Justification::centredRight, false);
    }

    // 16 columns x 2 rows of authentic 5x7 dot-matrix cells
    const float gridX0 = screen.getX() + 10.0f;
    const float gridY0 = screen.getY() + 6.0f;
    const float cellStrideX = (screen.getWidth() - 20.0f) / 16.0f;
    const float dotPitch = std::min(cellStrideX / 6.2f, (screen.getHeight() - 21.0f) / 17.0f);
    const float dotSize = std::max(1.5f, dotPitch * 0.82f);
    const float rowStrideY = dotPitch * 8.6f;

    for (int row = 0; row < 2; ++row) {
        for (int col = 0; col < 16; ++col) {
            const int idx = row * 16 + col;
            char ch = chars_[static_cast<size_t>(idx)];
            if (ch >= 'a' && ch <= 'z')
                ch = static_cast<char>(ch - 32);
            const int glyphIdx = (ch >= 0x20 && ch <= 0x5F) ? (ch - 0x20) : 0;
            const auto* cols5 = kFont5x7[glyphIdx];

            const float cx0 = gridX0 + static_cast<float>(col) * cellStrideX;
            const float cy0 = gridY0 + static_cast<float>(row) * rowStrideY;

            for (int dx = 0; dx < 5; ++dx) {
                const uint8_t colBits = cols5[dx];
                for (int dy = 0; dy < 7; ++dy) {
                    const bool lit = ((colBits >> dy) & 1u) != 0 || (cursorPos_ == idx && dy == 6);
                    g.setColour(lit ? Palette::kLcdPixelOn : Palette::kLcdPixelGhost);
                    g.fillRect(cx0 + static_cast<float>(dx) * dotPitch,
                               cy0 + static_cast<float>(dy) * dotPitch,
                               dotSize, dotSize);
                }
            }
        }
    }
}

Cz1FasciaPanel::Cz1FasciaPanel(cz1_plugin::OpenAMCZ1Processor& proc, Callbacks cb)
    : proc_(proc),
      cb_(std::move(cb)),
      unisonStrip_(proc.apvts(), makeCz1UnisonTheme()) {
    unisonStrip_.fontProvider = [](float h, bool mono) {
        return mono ? Cz1Fonts::instance().mono(h) : Cz1Fonts::instance().condensedBold(h);
    };
    unisonStrip_.onParamContextMenu = [this](const juce::String& pid, juce::Component& anchor, const juce::MouseEvent&) {
        if (cb_.onParamContextMenu)
            cb_.onParamContextMenu(pid, anchor);
    };
    unisonStrip_.onParamGroupMenu = [this](const std::vector<juce::String>& pids) {
        if (cb_.onParamGroupMenu)
            cb_.onParamGroupMenu(pids);
    };
    unisonStrip_.onUndoCheckpoint = [this](const char* tag) {
        proc_.pushUndoSnapshot(tag);
    };
    addAndMakeVisible(unisonStrip_);
    addAndMakeVisible(lcd_);

    for (auto* b : { &modeStandaloneBtn_, &modeHwRomBtn_, &modeRc10Btn_, &modeRc30Btn_,
                     &loadRomBtn_, &loadSyxBtn_, &initBtn_, &revertBtn_, &copyLineBtn_,
                     &mutateBtn_, &prevBtn_, &nextBtn_, &exportSyxBtn_ }) {
        addAndMakeVisible(*b);
    }

    modeStandaloneBtn_.onClick = [this]() { proc_.setEngineMode(cz1_plugin::EngineMode::StandalonePd); };
    modeHwRomBtn_.onClick = [this]() {
        if (!proc_.isSystemRomLoaded()) {
            if (cb_.onBrowseRom) cb_.onBrowseRom();
            return;
        }
        proc_.setEngineMode(cz1_plugin::EngineMode::HardwareRom);
    };
    modeRc10Btn_.onClick = [this]() {
        if (!proc_.isRc10Loaded()) {
            if (cb_.onBrowseRom) cb_.onBrowseRom();
            return;
        }
        proc_.setEngineMode(cz1_plugin::EngineMode::CartRc10);
    };
    modeRc30Btn_.onClick = [this]() {
        if (!proc_.isRc30Loaded()) {
            if (cb_.onBrowseRom) cb_.onBrowseRom();
            return;
        }
        proc_.setEngineMode(cz1_plugin::EngineMode::CartRc30);
    };
    loadRomBtn_.onClick   = [this]() { if (cb_.onBrowseRom) cb_.onBrowseRom(); };
    loadSyxBtn_.onClick   = [this]() { if (cb_.onImportSysex) cb_.onImportSysex(); };
    exportSyxBtn_.onClick = [this]() { if (cb_.onExportSysex) cb_.onExportSysex(); };

    initBtn_.onClick     = [this]() { proc_.loadInitPatch(); };
    revertBtn_.onClick   = [this]() { proc_.revertCurrentPatch(); };
    copyLineBtn_.onClick = [this]() { proc_.copyLine1EnvelopesToLine2(); };
    mutateBtn_.onClick   = [this]() { proc_.loadMutatedPatch(0.22f); };
    prevBtn_.onClick     = [this]() { proc_.stepPatch(-1); };
    nextBtn_.onClick     = [this]() { proc_.stepPatch(1); };

    // 5 Turquoise Memory Source Selectors
    static constexpr const char* kMemTitles[5] = { "ALAN M A", "CLASSICS", "PRESET ROM", "CART RC-10", "CART RC-30" };
    static constexpr const char* kMemIds[5]    = { "cz1_alan_m_a", "cz1_studio_classics", "cz1_factory_rom", "cz1_cart_rc10", "cz1_cart_rc30" };
    static constexpr const char* kMemTips[5]   = {
        "Select Alan M Bank A (64 translated 1-hop Phase Distortion tones)",
        "Select CZ-1 Studio Classics Bank (64 multi-stage PD brass, strings, EP, bass & bells)",
        "Select CZ-1 Factory ROM Bank (64 hardware preset tones; prompts for ROM zip if not loaded)",
        "Select RC-10 Cartridge Bank (64 orchestral/synth ROM cartridge tones)",
        "Select RC-30 Cartridge Bank (64 contemporary ROM cartridge tones)"
    };
    for (int i = 0; i < 5; ++i) {
        memBtns_[static_cast<size_t>(i)] = std::make_unique<Cz1ChicletButton>(
            kMemTitles[i], Cz1ChicletButton::Style::Turquoise, kMemTips[i]);
        const int idx = i;
        memBtns_[static_cast<size_t>(i)]->onClick = [this, idx]() {
            if (idx == 2 && !proc_.isSystemRomLoaded()) {
                if (cb_.onBrowseRom) cb_.onBrowseRom();
                return;
            }
            if (idx == 3 && !proc_.isRc10Loaded()) {
                if (cb_.onBrowseRom) cb_.onBrowseRom();
                return;
            }
            if (idx == 4 && !proc_.isRc30Loaded()) {
                if (cb_.onBrowseRom) cb_.onBrowseRom();
                return;
            }
            proc_.selectBankPatch(kMemIds[idx], activeBankGroup_ * 8 + activeToneNum_);
        };
        addAndMakeVisible(*memBtns_[static_cast<size_t>(i)]);
    }

    // 8 Cream BANK A..H buttons + 8 Cream TONE 1..8 buttons
    for (int i = 0; i < 8; ++i) {
        const juce::String bName = "BANK " + juce::String::charToString(static_cast<juce::juce_wchar>('A' + i));
        bankBtns_[static_cast<size_t>(i)] = std::make_unique<Cz1ChicletButton>(
            juce::String::charToString(static_cast<juce::juce_wchar>('A' + i)),
            Cz1ChicletButton::Style::Cream,
            "Select " + bName + " (Tones " + juce::String(i * 8 + 1) + "-" + juce::String(i * 8 + 8) + ")");
        bankBtns_[static_cast<size_t>(i)]->onClick = [this, i]() {
            activeBankGroup_ = i;
            proc_.selectCurrentBankSlot(activeBankGroup_ * 8 + activeToneNum_);
        };
        addAndMakeVisible(*bankBtns_[static_cast<size_t>(i)]);

        const juce::String tLbl = juce::String(i + 1);
        toneBtns_[static_cast<size_t>(i)] = std::make_unique<Cz1ChicletButton>(
            tLbl, Cz1ChicletButton::Style::Cream,
            "Select Tone " + tLbl + " inside active Bank A-H");
        toneBtns_[static_cast<size_t>(i)]->onClick = [this, i]() {
            activeToneNum_ = i;
            proc_.selectCurrentBankSlot(activeBankGroup_ * 8 + activeToneNum_);
        };
        addAndMakeVisible(*toneBtns_[static_cast<size_t>(i)]);
    }
}

void Cz1FasciaPanel::syncFromProcessor(const cz1_plugin::UiSnapshot& snap) {
    unisonStrip_.syncFromProcessor(proc_.midiCc());
    lcd_.updateFromSnapshot(snap);

    const auto em = snap.engineMode;
    modeStandaloneBtn_.setLedActive(em == cz1_plugin::EngineMode::StandalonePd, false);
    modeHwRomBtn_.setLedActive(em == cz1_plugin::EngineMode::HardwareRom, false);
    modeRc10Btn_.setLedActive(em == cz1_plugin::EngineMode::CartRc10, false);
    modeRc30Btn_.setLedActive(em == cz1_plugin::EngineMode::CartRc30, false);
    modeHwRomBtn_.setAvailable(snap.systemRomsLoaded);
    modeRc10Btn_.setAvailable(snap.rc10Loaded);
    modeRc30Btn_.setAvailable(snap.rc30Loaded);

    const juce::String curBank = proc_.currentBankId();
    static constexpr const char* kMemIds[5] = {
        "cz1_alan_m_a", "cz1_studio_classics", "cz1_factory_rom", "cz1_cart_rc10", "cz1_cart_rc30"
    };
    const bool memAvail[5] = { true, true, snap.systemRomsLoaded, snap.rc10Loaded, snap.rc30Loaded };
    for (int i = 0; i < 5; ++i) {
        memBtns_[static_cast<size_t>(i)]->setAvailable(memAvail[i]);
        memBtns_[static_cast<size_t>(i)]->setLedActive(curBank == kMemIds[i], true);
    }

    const int slot = std::clamp(snap.activeBankSlot0to63, 0, 63);
    activeBankGroup_ = (slot >> 3) & 7;
    activeToneNum_   = slot & 7;
    for (int i = 0; i < 8; ++i) {
        bankBtns_[static_cast<size_t>(i)]->setLedActive(i == activeBankGroup_, true);
        toneBtns_[static_cast<size_t>(i)]->setLedActive(i == activeToneNum_, true);
    }
}

void Cz1FasciaPanel::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();

    // Brushed espresso-bronze 1986 hardware fascia chassis
    juce::ColourGradient chassis(Palette::kChassisTop, 0.0f, 0.0f,
                                 Palette::kChassisBot, 0.0f, b.getBottom(), false);
    g.setGradientFill(chassis);
    g.fillRect(b);

    // Subtle horizontal brushed-aluminum hairline texture
    g.setColour(juce::Colour(0x0cffffff));
    for (int y = 2; y < getHeight(); y += 3)
        g.fillRect(0, y, getWidth(), 1);

    // Top & bottom anodized bevels
    g.setColour(juce::Colour(0x28ffffff));
    g.fillRect(0.0f, 0.0f, b.getWidth(), 1.0f);
    g.setColour(juce::Colour(0xff0b0909));
    g.fillRect(0.0f, b.getBottom() - 2.0f, b.getWidth(), 2.0f);

    // Left Emblem Plate: OPENAM CZ-1 (ZERO third-party manufacturer brand names!)
    const juce::Rectangle<float> emblem(12.0f, 8.0f, 336.0f, 86.0f);
    g.setColour(juce::Colour(0xff161312));
    g.fillRoundedRectangle(emblem, 4.0f);
    g.setColour(Palette::kCardBorder);
    g.drawRoundedRectangle(emblem, 4.0f, 1.0f);

    // Signature 1986 CZ-1 turquoise + coral dual pinstripe
    g.setColour(Palette::kTurquoise);
    g.fillRect(emblem.getX() + 12.0f, emblem.getY() + 49.0f, emblem.getWidth() - 24.0f, 2.2f);
    g.setColour(Palette::kCoral);
    g.fillRect(emblem.getX() + 12.0f, emblem.getY() + 53.0f, (emblem.getWidth() - 24.0f) * 0.55f, 2.0f);

    g.setColour(Palette::kInkMuted);
    g.setFont(Cz1Fonts::instance().displayBold(11.5f));
    g.drawText("OPENAM", juce::Rectangle<float>(emblem.getX() + 14.0f, emblem.getY() + 7.0f, 92.0f, 16.0f),
               juce::Justification::centredLeft, false);

    g.setColour(Palette::kInkBright);
    g.setFont(Cz1Fonts::instance().displayBold(33.0f));
    g.drawText("CZ-1", juce::Rectangle<float>(emblem.getX() + 12.0f, emblem.getY() + 17.0f, 140.0f, 30.0f),
               juce::Justification::centredLeft, false);

    // PD Geometric Phase-Angle Badge on right side of emblem
    {
        const juce::Rectangle<float> badge(emblem.getRight() - 122.0f, emblem.getY() + 9.0f, 108.0f, 35.0f);
        g.setColour(juce::Colour(0xff101610));
        g.fillRoundedRectangle(badge, 3.0f);
        g.setColour(Palette::kTurquoise.withAlpha(0.55f));
        g.drawRoundedRectangle(badge, 3.0f, 0.9f);
        drawPdWaveIcon(g, badge.reduced(6.0f, 4.0f), 5, Palette::kLine1Lime);
    }

    g.setColour(Palette::kInkLabel);
    g.setFont(Cz1Fonts::instance().labelSemi(10.0f));
    g.drawText("24-VOICE / 48-OSC PHASE DISTORTION SYNTHESIZER",
               juce::Rectangle<float>(emblem.getX() + 12.0f, emblem.getY() + 58.5f, emblem.getWidth() - 24.0f, 13.5f),
               juce::Justification::centredLeft, false);
    g.setColour(Palette::kTurquoise.brighter(0.2f));
    g.setFont(Cz1Fonts::instance().condensedBold(8.8f));
    g.drawText("VELOCITY & AFTERTOUCH  |  8-STAGE ENVELOPES  |  6x uPD933 PD",
               juce::Rectangle<float>(emblem.getX() + 12.0f, emblem.getY() + 72.0f, emblem.getWidth() - 24.0f, 11.5f),
               juce::Justification::centredLeft, false);

    // Right Memory Matrix section headers
    g.setColour(Palette::kInkMuted);
    g.setFont(Cz1Fonts::instance().condensedBold(9.0f));
    g.drawText("BANK A - H", 740, 44, 90, 11, juce::Justification::centredLeft);
    g.drawText("TONE 1 - 8", 740, 108, 90, 11, juce::Justification::centredLeft);
}

void Cz1FasciaPanel::resized() {
    // Left: Analog Unison Strip below Emblem
    unisonStrip_.setBounds(12, 98, 336, 70);

    // Center: Mode Pill + 16x2 Backlit LCD + Utility Chiclets
    const int cx = 358;
    const int cw = 370;
    modeStandaloneBtn_.setBounds(cx,       8, 86, 22);
    modeHwRomBtn_.setBounds     (cx + 88,  8, 86, 22);
    modeRc10Btn_.setBounds      (cx + 176, 8, 58, 22);
    modeRc30Btn_.setBounds      (cx + 236, 8, 58, 22);
    loadRomBtn_.setBounds       (cx + 296, 8, 36, 22);
    loadSyxBtn_.setBounds       (cx + 334, 8, 36, 22);

    lcd_.setBounds(cx, 35, cw, 98);

    const int uy = 138;
    const int uw = 50;
    const int ug = 3;
    initBtn_.setBounds     (cx + 0 * (uw + ug), uy, uw, 30);
    revertBtn_.setBounds   (cx + 1 * (uw + ug), uy, uw, 30);
    copyLineBtn_.setBounds (cx + 2 * (uw + ug), uy, uw, 30);
    mutateBtn_.setBounds   (cx + 3 * (uw + ug), uy, uw, 30);
    prevBtn_.setBounds     (cx + 4 * (uw + ug), uy, uw, 30);
    nextBtn_.setBounds     (cx + 5 * (uw + ug), uy, uw, 30);
    exportSyxBtn_.setBounds(cx + 6 * (uw + ug), uy, 52, 30);

    // Right: Memory Source Row + 8 Bank A..H + 8 Tone 1..8
    const int rx = 740;
    const int rw = 448;
    const int memGap = 4;
    const int memW = (rw - memGap * 4) / 5;
    for (int i = 0; i < 5; ++i)
        memBtns_[static_cast<size_t>(i)]->setBounds(rx + i * (memW + memGap), 8, memW, 32);

    const int btnGap = 5;
    const int btnW = (rw - btnGap * 7) / 8;
    for (int i = 0; i < 8; ++i) {
        bankBtns_[static_cast<size_t>(i)]->setBounds(rx + i * (btnW + btnGap), 56,  btnW, 46);
        toneBtns_[static_cast<size_t>(i)]->setBounds(rx + i * (btnW + btnGap), 120, btnW, 48);
    }
}

} // namespace cz1_ui
