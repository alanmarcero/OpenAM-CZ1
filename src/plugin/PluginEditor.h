// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "plugin/PluginProcessor.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "suite/SuiteToolbar.h"
#include "ui/Cz1FasciaPanel.h"
#include "ui/Cz1Keybed.h"
#include "ui/Cz1StudioDeck.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <memory>

namespace cz1_plugin {

class OpenAMCZ1Editor final : public juce::AudioProcessorEditor,
                              public juce::FileDragAndDropTarget,
                              private juce::Timer {
public:
    static constexpr int kBaseWidth       = 1200;
    static constexpr int kExpandedHeight  = 860;
    static constexpr int kCollapsedHeight = 736;

    explicit OpenAMCZ1Editor(OpenAMCZ1Processor& processor);
    ~OpenAMCZ1Editor() override;

    void selectEnvelopeTab(int envIdx);
    void setZoomScale(float scale);
    void setKeybedVisible(bool visible);
    int currentLogicalHeight() const noexcept;
    void syncUiNow();
    void openPatchBrowser();
    void closePatchBrowser();
    void openSettingsDialog();
    void closeSettingsDialog();
    void setSettingsTabIndex(int idx);
    cz1_ui::Cz1BottomDeck& bottomDeck() noexcept { return bottomDeck_; }
    suite::PatchBrowserComponent* patchBrowser() noexcept { return browserDrawer_.get(); }
    bool isPatchBrowserOpen() const noexcept { return browserDrawer_ != nullptr && browserDrawer_->isVisible(); }

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    void focusLost(FocusChangeType cause) override;
    bool keyPressed(const juce::KeyPress& key) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    void timerCallback() override;
    void layoutRootCanvas();
    void updateWindowDimensions();
    void applyThemeAndPrefs();
    void syncQwertyKeys();
    void releaseAllQwertyNotes();

    void browseForRomOrCart();
    void browseImportSysex();
    void browseExportSysex();
    void browseExportBankById(const juce::String& bankId);
    void browseExportZipPack();
    void browseBackupNvram();
    void browseRestoreNvram();

    void handleParamHover(const juce::String& paramId, const juce::String& desc);

    OpenAMCZ1Processor& proc_;
    juce::Component rootCanvas_;

    suite::SuiteToolbar toolbar_;
    cz1_ui::Cz1FasciaPanel fascia_;
    cz1_ui::Cz1StudioDeck studioDeck_;
    cz1_ui::Cz1BottomDeck bottomDeck_;
    suite::HoverInfoBar hoverBar_;

    std::unique_ptr<suite::PatchBrowserComponent> browserDrawer_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDrawer_;
    std::unique_ptr<juce::TooltipWindow> tooltipWindow_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::ComponentBoundsConstrainer constrainer_;

    juce::String hoveredParamId_;
    juce::String hoveredDesc_;
    std::array<bool, 25> qwertyDown_{};
    int auditionHeldNote_ = -1;
    bool inResizeGuard_ = false;
    bool dragOver_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAMCZ1Editor)
};

} // namespace cz1_plugin
