// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "plugin/PluginProcessor.h"
#include "suite/AnalogUnisonStrip.h"
#include "ui/Cz1Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <memory>

namespace cz1_ui {

// Warm yellow-green backlit 16x2 HD44780 dot-matrix LCD with 5x7 pixel glyphs & live status badges.
class Cz1LcdDisplay final : public juce::Component,
                            public juce::SettableTooltipClient {
public:
    Cz1LcdDisplay();

    void updateFromSnapshot(const cz1_plugin::UiSnapshot& snap);
    void paint(juce::Graphics& g) override;

private:
    std::array<char, 33> chars_{};
    int cursorPos_ = -1;
    uint8_t lineSel_ = 2;
    bool ring_ = false;
    bool noise_ = false;
    bool chorus_ = true;
    bool solo_ = false;
    bool midiAct_ = false;
};

class Cz1FasciaPanel final : public juce::Component {
public:
    struct Callbacks {
        std::function<void()> onBrowseRom;
        std::function<void()> onImportSysex;
        std::function<void()> onExportSysex;
        std::function<void(const juce::String& paramId, juce::Component& anchor)> onParamContextMenu;
        std::function<void(const std::vector<juce::String>& paramIds)> onParamGroupMenu;
    };

    Cz1FasciaPanel(cz1_plugin::OpenAMCZ1Processor& proc, Callbacks cb);

    void syncFromProcessor(const cz1_plugin::UiSnapshot& snap);
    void setScrollWheelEnabled(bool en) { unisonStrip_.setScrollWheelEnabled(en); }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    cz1_plugin::OpenAMCZ1Processor& proc_;
    Callbacks cb_;

    suite::AnalogUnisonStrip unisonStrip_;
    Cz1LcdDisplay lcd_;

    // Engine / Cartridge Mode Pill
    Cz1ChicletButton modeStandaloneBtn_{"STANDALONE PD", Cz1ChicletButton::Style::DarkPill,
                                        "Zero-ROM 24-Voice (48-Oscillator) Phase Distortion Engine (works out of the box)"};
    Cz1ChicletButton modeHwRomBtn_{"HW uPD7810 ROM", Cz1ChicletButton::Style::DarkPill,
                                   "Cycle-accurate 3x stacked dual-uPD7810 + dual-uPD933 hardware ROM mode (24 voices)"};
    Cz1ChicletButton modeRc10Btn_{"CART RC-10", Cz1ChicletButton::Style::DarkPill,
                                  "Activate RC-10 64-tone hardware ROM cartridge"};
    Cz1ChicletButton modeRc30Btn_{"CART RC-30", Cz1ChicletButton::Style::DarkPill,
                                  "Activate RC-30 64-tone hardware ROM cartridge"};
    Cz1ChicletButton loadRomBtn_{"ROM...", Cz1ChicletButton::Style::Ochre,
                                 "Load CZ-1 MainROM/SubROM or RC-10/RC-30 cartridge (.zip or .bin)"};
    Cz1ChicletButton loadSyxBtn_{".SYX...", Cz1ChicletButton::Style::Ochre,
                                 "Import CZ-1 / CZ-101 Single Tone or 64-Tone Bank (.syx / .bin)"};

    // Center lower tactile utility chiclets
    Cz1ChicletButton initBtn_{"INIT", Cz1ChicletButton::Style::Coral,
                              "Initialize patch to clean Phase Distortion starting tone"};
    Cz1ChicletButton revertBtn_{"COMPARE", Cz1ChicletButton::Style::Coral,
                                "Revert live edits back to stored patch"};
    Cz1ChicletButton copyLineBtn_{"L1->L2", Cz1ChicletButton::Style::Ochre,
                                  "Copy Line 1 oscillator, velocity, and 8-stage envelopes into Line 2"};
    Cz1ChicletButton mutateBtn_{"MUTATE", Cz1ChicletButton::Style::Ochre,
                                "Musically mutate Phase Distortion waves and envelope contours"};
    Cz1ChicletButton prevBtn_{"< TONE", Cz1ChicletButton::Style::Cream,
                              "Step to previous tone in active bank"};
    Cz1ChicletButton nextBtn_{"TONE >", Cz1ChicletButton::Style::Cream,
                              "Step to next tone in active bank"};
    Cz1ChicletButton exportSyxBtn_{"SAVE .SYX", Cz1ChicletButton::Style::Turquoise,
                                   "Export active CZ-1 patch as 296-byte hardware SysEx (.syx)"};

    // Right tactile bank selectors + 8 Bank (A..H) + 8 Tone (1..8) chiclets
    std::array<std::unique_ptr<Cz1ChicletButton>, 5> memBtns_;
    std::array<std::unique_ptr<Cz1ChicletButton>, 8> bankBtns_;
    std::array<std::unique_ptr<Cz1ChicletButton>, 8> toneBtns_;

    int activeBankGroup_ = 0; // 0..7 (A..H)
    int activeToneNum_   = 0; // 0..7 (1..8)
};

} // namespace cz1_ui
