// SPDX-License-Identifier: MPL-2.0
#include "plugin/PluginEditor.h"

namespace cz1_plugin {

namespace {

struct QwertyNoteEntry {
    int keyCode;
    int midiNote;
};

constexpr std::array<QwertyNoteEntry, 25> kQwertyMap{{
    {'Z', 48}, {'S', 49}, {'X', 50}, {'D', 51}, {'C', 52}, {'V', 53},
    {'G', 54}, {'B', 55}, {'H', 56}, {'N', 57}, {'J', 58}, {'M', 59},
    {'Q', 60}, {'2', 61}, {'W', 62}, {'3', 63}, {'E', 64}, {'R', 65},
    {'5', 66}, {'T', 67}, {'6', 68}, {'Y', 69}, {'7', 70}, {'U', 71}, {'I', 72}
}};

suite::SuiteToolbar::Callbacks makeToolbarCallbacks(OpenAMCZ1Editor& ed,
                                                    OpenAMCZ1Processor& proc,
                                                    std::function<void()> onBrowser,
                                                    std::function<void()> onSettings,
                                                    std::function<void(float)> onZoom,
                                                    std::function<void()> onToggleKb,
                                                    std::function<void()> onPanicExtra) {
    suite::SuiteToolbar::Callbacks cb;
    cb.onOpenBrowser = std::move(onBrowser);
    cb.onPrevPatch   = [&ed, &proc]() { proc.stepPatch(-1); ed.syncUiNow(); };
    cb.onNextPatch   = [&ed, &proc]() { proc.stepPatch(1); ed.syncUiNow(); };
    cb.onUndo        = [&ed, &proc]() { proc.undoEdit(); ed.syncUiNow(); };
    cb.onRedo        = [&ed, &proc]() { proc.redoEdit(); ed.syncUiNow(); };
    cb.onSelectAb    = [&ed, &proc](int slot) { proc.selectAbSlot(slot); ed.syncUiNow(); };
    cb.onCopyAb      = [&ed, &proc]() { proc.copyAbSlot(); ed.syncUiNow(); };
    cb.onPanic       = [&proc, fn = std::move(onPanicExtra)]() {
        proc.triggerPanic();
        if (fn)
            fn();
    };
    cb.onMasterVolumeChanged = [&proc](float db) {
        auto s = proc.extendedSettings();
        s.rt.masterVolumeDb = db;
        proc.applyExtendedSettings(s);
    };
    cb.onLimiterModeChanged = [&proc](int mode) {
        auto s = proc.extendedSettings();
        s.rt.limiterMode = mode;
        proc.applyExtendedSettings(s);
    };
    cb.onMasterLockToggled = [&proc](bool locked) {
        auto s = proc.extendedSettings();
        s.rt.lockMasterSection = locked;
        proc.applyExtendedSettings(s);
    };
    cb.onTogglePostFx = [&ed, &proc]() {
        auto s = proc.extendedSettings();
        s.rt.postFx.enabled = !s.rt.postFx.enabled;
        proc.applyExtendedSettings(s);
        ed.syncUiNow();
    };
    cb.onZoomSelected   = std::move(onZoom);
    cb.onToggleKeyboard = std::move(onToggleKb);
    cb.onOpenSettings   = std::move(onSettings);
    cb.onRenderWav      = [&proc]() { return proc.renderWavPreviewClip(); };
    return cb;
}

} // namespace

OpenAMCZ1Editor::OpenAMCZ1Editor(OpenAMCZ1Processor& processor)
    : juce::AudioProcessorEditor(&processor),
      proc_(processor),
      toolbar_(makeToolbarCallbacks(
                   *this,
                   processor,
                   [this]() { openPatchBrowser(); },
                   [this]() { openSettingsDialog(); },
                   [this](float scale) { setZoomScale(scale); },
                   [this]() { setKeybedVisible(!proc_.isKeybedVisible()); },
                   [this]() { releaseAllQwertyNotes(); bottomDeck_.releaseActiveInputs(); }),
               false, // showMidiDrag (CZ-1 has no arp/seq MIDI clip export)
               true,  // showPostFx
               true), // showKeyboardToggle
      fascia_(processor, cz1_ui::Cz1FasciaPanel::Callbacks{
                             [this]() { browseForRomOrCart(); },
                             [this]() { browseImportSysex(); },
                             [this]() { browseExportSysex(); },
                             [this](const juce::String& pid, juce::Component& anchor) {
                                 proc_.midiCc().showMenu(pid, anchor);
                             },
                             [this](const std::vector<juce::String>& pids) {
                                 proc_.midiCc().showMenu(pids, fascia_);
                             } }),
      studioDeck_(processor, cz1_ui::Cz1StudioDeck::Callbacks{
                                 [this](const juce::String& pid, const juce::String& desc) {
                                     handleParamHover(pid, desc);
                                 },
                                 [this]() {
                                     hoveredParamId_.clear();
                                     hoverBar_.clearInfo();
                                 },
                                 [this](const juce::String& pid, juce::Component& anchor) {
                                     proc_.midiCc().showMenu(pid, anchor);
                                 },
                                 [this](const std::vector<juce::String>& pids, juce::Component& anchor) {
                                     proc_.midiCc().showMenu(pids, anchor);
                                 },
                                 [this](const juce::String& tag) {
                                     proc_.pushUndoSnapshot(tag);
                                 } }),
      bottomDeck_(processor) {
    setTitle("OpenAM-CZ1 Synthesizer");
    setDescription("OpenAM-CZ1 24-Voice Phase Distortion Synthesizer");
    setWantsKeyboardFocus(true);
    rootCanvas_.setTitle("OpenAM-CZ1 Main Surface");
    rootCanvas_.setDescription("OpenAM-CZ1 24-Voice Phase Distortion Synthesizer");
    addAndMakeVisible(rootCanvas_);

    rootCanvas_.addAndMakeVisible(toolbar_);
    rootCanvas_.addAndMakeVisible(fascia_);
    rootCanvas_.addAndMakeVisible(studioDeck_);
    rootCanvas_.addAndMakeVisible(bottomDeck_);
    rootCanvas_.addAndMakeVisible(hoverBar_);
    hoverBar_.setTitle("Parameter Hover Info Bar");
    hoverBar_.setDescription("Displays active parameter name, live value, MIDI CC assignment, and help description");
    hoverBar_.clearInfo();

    // Ensure default UI scale opens crisply at 100% when freshly created in headless / standalone hosts
    if (std::abs(proc_.extendedSettings().uiScale - 0.85f) < 0.001f)
        proc_.extendedSettings().uiScale = 1.0f;

    setConstrainer(&constrainer_);
    setResizable(true, true);
    applyThemeAndPrefs();
    updateWindowDimensions();
    syncUiNow(); // Immediate cold-open program name & envelope display [SUITE-035]
    startTimerHz(30);
}

OpenAMCZ1Editor::~OpenAMCZ1Editor() {
    stopTimer();
    releaseAllQwertyNotes();
    if (auditionHeldNote_ >= 0) {
        proc_.sendUiNoteOff(auditionHeldNote_);
        auditionHeldNote_ = -1;
    }
    bottomDeck_.releaseActiveInputs();
    juce::PopupMenu::dismissAllActiveMenus();
    fileChooser_.reset();
    settingsDrawer_.reset();
    browserDrawer_.reset();
    tooltipWindow_.reset();
    setConstrainer(nullptr);
}

int OpenAMCZ1Editor::currentLogicalHeight() const noexcept {
    const bool kbVis = proc_.isKeybedVisible();
    const bool hoverVis = proc_.extendedSettings().hoverBarEnabled;
    return (kbVis ? kExpandedHeight : kCollapsedHeight)
         - (hoverVis ? 0 : suite::HoverInfoBar::kBarHeight);
}

void OpenAMCZ1Editor::setZoomScale(float scale) {
    auto s = proc_.extendedSettings();
    if (scale <= 0.0f) {
        if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
            const auto area = disp->userArea;
            const int baseH = currentLogicalHeight();
            s.uiScale = std::clamp(std::min(static_cast<float>(area.getWidth() - 40) / static_cast<float>(kBaseWidth),
                                            static_cast<float>(area.getHeight() - 60) / static_cast<float>(baseH)),
                                   0.5f, 2.0f);
        } else {
            s.uiScale = 1.0f;
        }
    } else {
        s.uiScale = std::clamp(scale, 0.5f, 2.0f);
    }
    proc_.applyExtendedSettings(s);
    updateWindowDimensions();
}

void OpenAMCZ1Editor::setKeybedVisible(bool visible) {
    if (!visible)
        bottomDeck_.releaseActiveInputs();
    proc_.setKeybedVisible(visible);
    updateWindowDimensions();
    syncUiNow();
}

void OpenAMCZ1Editor::selectEnvelopeTab(int envIdx) {
    studioDeck_.selectEnvelopeTab(envIdx);
    syncUiNow();
}

void OpenAMCZ1Editor::applyThemeAndPrefs() {
    const auto& s = proc_.extendedSettings();
    const auto theme = suite::ToolbarTheme::forTheme(s.theme, cz1_ui::Palette::kTurquoise);
    toolbar_.setTheme(theme);
    hoverBar_.setTheme(theme);
    if (browserDrawer_)
        browserDrawer_->setTheme(theme);
    if (settingsDrawer_)
        settingsDrawer_->setTheme(theme);

    fascia_.setScrollWheelEnabled(s.scrollWheelEnabled);
    studioDeck_.setScrollWheelEnabled(s.scrollWheelEnabled);

    if (s.tooltipsEnabled) {
        if (!tooltipWindow_)
            tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 350);
    } else {
        tooltipWindow_.reset();
    }

    toolbar_.setZoomPercent(juce::roundToInt(s.uiScale * 100.0f));
}

void OpenAMCZ1Editor::layoutRootCanvas() {
    const bool kbVis = proc_.isKeybedVisible();
    const bool hoverVis = proc_.extendedSettings().hoverBarEnabled;
    bottomDeck_.setVisible(kbVis);
    hoverBar_.setVisible(hoverVis);

    const int baseH = currentLogicalHeight();
    rootCanvas_.setBounds(0, 0, kBaseWidth, baseH);

    // Lay out children inside rootCanvas_
    int y = 0;
    toolbar_.setBounds(0, y, kBaseWidth, suite::SuiteToolbar::kBarHeight);
    y += suite::SuiteToolbar::kBarHeight;

    fascia_.setBounds(0, y, kBaseWidth, 178);
    y += 178;

    studioDeck_.setBounds(0, y, kBaseWidth, 508);
    y += 508;

    if (kbVis) {
        bottomDeck_.setBounds(0, y, kBaseWidth, 124);
        y += 124;
    }
    if (hoverVis)
        hoverBar_.setBounds(0, y, kBaseWidth, suite::HoverInfoBar::kBarHeight);

    const auto modalArea = juce::Rectangle<int>(0, suite::SuiteToolbar::kBarHeight,
                                                kBaseWidth, baseH - suite::SuiteToolbar::kBarHeight);
    if (browserDrawer_)
        browserDrawer_->setBounds(modalArea);
    if (settingsDrawer_)
        settingsDrawer_->setBounds(modalArea.reduced(40, 20));
}

void OpenAMCZ1Editor::updateWindowDimensions() {
    inResizeGuard_ = true;
    const int baseH = currentLogicalHeight();
    const float scale = std::clamp(proc_.extendedSettings().uiScale, 0.5f, 2.0f);

    constrainer_.setFixedAspectRatio(static_cast<double>(kBaseWidth) / static_cast<double>(baseH));
    constrainer_.setSizeLimits(
        juce::roundToInt(static_cast<float>(kBaseWidth) * 0.5f),
        juce::roundToInt(static_cast<float>(baseH) * 0.5f),
        kBaseWidth * 2,
        baseH * 2);

    toolbar_.setZoomPercent(juce::roundToInt(scale * 100.0f));

    const int scaledW = juce::roundToInt(static_cast<float>(kBaseWidth) * scale);
    const int scaledH = juce::roundToInt(static_cast<float>(baseH) * scale);
    setSize(scaledW, scaledH);
    inResizeGuard_ = false;

    layoutRootCanvas();
    const float sx = (getWidth() > 0) ? (static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth)) : scale;
    const float sy = (getHeight() > 0) ? (static_cast<float>(getHeight()) / static_cast<float>(baseH)) : scale;
    rootCanvas_.setTransform(juce::AffineTransform::scale(std::min(sx, sy)));
}

void OpenAMCZ1Editor::paint(juce::Graphics& g) {
    g.fillAll(cz1_ui::Palette::kChassisBot);
}

void OpenAMCZ1Editor::paintOverChildren(juce::Graphics& g) {
    if (dragOver_) {
        g.setColour(cz1_ui::Palette::kTurquoise.withAlpha(0.18f));
        g.fillRect(getLocalBounds());
        g.setColour(cz1_ui::Palette::kTurquoise);
        g.drawRect(getLocalBounds().reduced(2), 2);
    }
}

void OpenAMCZ1Editor::resized() {
    layoutRootCanvas();
    const int baseH = currentLogicalHeight();
    const float sx = (getWidth() > 0) ? (static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth)) : 1.0f;
    const float sy = (getHeight() > 0) ? (static_cast<float>(getHeight()) / static_cast<float>(baseH)) : 1.0f;
    const float s = std::min(sx, sy);
    if (!inResizeGuard_ && getWidth() > 0) {
        const float clamped = std::clamp(s, 0.5f, 2.0f);
        proc_.extendedSettings().uiScale = clamped;
        toolbar_.setZoomPercent(juce::roundToInt(clamped * 100.0f));
    }
    rootCanvas_.setTransform(juce::AffineTransform::scale(s));
}

void OpenAMCZ1Editor::focusLost(FocusChangeType) {
    releaseAllQwertyNotes();
}

void OpenAMCZ1Editor::releaseAllQwertyNotes() {
    for (size_t i = 0; i < kQwertyMap.size(); ++i) {
        if (qwertyDown_[i]) {
            qwertyDown_[i] = false;
            proc_.sendUiNoteOff(kQwertyMap[i].midiNote);
        }
    }
}

void OpenAMCZ1Editor::syncQwertyKeys() {
    const bool enabled = (proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
                      || proc_.extendedSettings().qwertyCaptureEnabled;
    const auto* focused = juce::Component::getCurrentlyFocusedComponent();
    const bool textFocused = (dynamic_cast<const juce::TextEditor*>(focused) != nullptr);
    const bool modalActive = (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0);
    const bool overlayOpen = (browserDrawer_ && browserDrawer_->isVisible())
                          || (settingsDrawer_ && settingsDrawer_->isVisible());

    if (!enabled || textFocused || modalActive || overlayOpen || !hasKeyboardFocus(true)) {
        releaseAllQwertyNotes();
        return;
    }

    for (size_t i = 0; i < kQwertyMap.size(); ++i) {
        const bool down = juce::KeyPress::isKeyCurrentlyDown(kQwertyMap[i].keyCode);
        if (down && !qwertyDown_[i]) {
            qwertyDown_[i] = true;
            proc_.sendUiNoteOn(kQwertyMap[i].midiNote, 100);
        } else if (!down && qwertyDown_[i]) {
            qwertyDown_[i] = false;
            proc_.sendUiNoteOff(kQwertyMap[i].midiNote);
        }
    }
}

bool OpenAMCZ1Editor::keyPressed(const juce::KeyPress& key) {
    const auto* focused = juce::Component::getCurrentlyFocusedComponent();
    const bool textFocused = (dynamic_cast<const juce::TextEditor*>(focused) != nullptr);
    const bool modalActive = (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0);
    const bool overlayOpen = (browserDrawer_ && browserDrawer_->isVisible())
                          || (settingsDrawer_ && settingsDrawer_->isVisible());

    if (key == juce::KeyPress::escapeKey) {
        if (modalActive || textFocused)
            return false;
        if (proc_.midiCc().isLearning()) {
            proc_.midiCc().cancelLearn();
            syncUiNow();
            return true;
        }
        if (browserDrawer_ && browserDrawer_->isVisible()) {
            closePatchBrowser();
            return true;
        }
        if (settingsDrawer_ && settingsDrawer_->isVisible()) {
            closeSettingsDialog();
            return true;
        }
        releaseAllQwertyNotes();
        proc_.triggerPanic();
        return true;
    }
    const bool cmd = key.getModifiers().isCommandDown();
    if (cmd && (key.getKeyCode() == 'z' || key.getKeyCode() == 'Z')) {
        if (textFocused || modalActive || overlayOpen)
            return false;
        if (key.getModifiers().isShiftDown())
            proc_.redoEdit();
        else
            proc_.undoEdit();
        syncUiNow();
        return true;
    }
    return false;
}

void OpenAMCZ1Editor::handleParamHover(const juce::String& paramId, const juce::String& desc) {
    hoveredParamId_ = paramId;
    hoveredDesc_    = desc;
    auto* p = proc_.apvts().getParameter(paramId);
    if (p == nullptr)
        return;
    const float plain = proc_.midiCc().valueFor(paramId);
    const float norm  = std::clamp(p->convertTo0to1(plain), 0.0f, 1.0f);
    hoverBar_.setInfo(p->getName(48),
                      p->getText(norm, 32),
                      proc_.midiCc().assignment(paramId),
                      proc_.midiCc().isLocked(paramId),
                      proc_.midiCc().isLearning(paramId),
                      desc);
}

void OpenAMCZ1Editor::syncUiNow() {
    proc_.syncPendingMidiProgramMessageThread();
    const UiSnapshot snap = proc_.readUiSnapshot();
    const auto& s = proc_.extendedSettings();

    toolbar_.setPatchDisplay(proc_.currentPatchName(), proc_.isPatchDirty());
    toolbar_.setUndoState(proc_.canUndo(), proc_.canRedo());
    toolbar_.setAbState(proc_.activeAbSlot());
    toolbar_.setMasterState(s.rt.masterVolumeDb, s.rt.limiterMode, s.rt.lockMasterSection);
    toolbar_.setPostFxActive(s.rt.postFx.enabled);
    toolbar_.setKeyboardVisibleState(proc_.isKeybedVisible());
    toolbar_.updateTelemetry(snap.peakL, snap.peakR, snap.limiterGrDb, snap.limiterClipped,
                             snap.activeVoices, snap.cpuPercent);

    fascia_.syncFromProcessor(snap);
    studioDeck_.syncFromProcessor(snap);
    if (bottomDeck_.isVisible())
        bottomDeck_.syncFromProcessor(snap);

    if (browserDrawer_ && browserDrawer_->isVisible()) {
        browserDrawer_->setCurrentPatchUri(proc_.currentBankId() + "::" + juce::String(proc_.currentPatchIndex()),
                                           proc_.isPatchDirty());
    }

    if (proc_.midiCc().isLearning()) {
        hoverBar_.setInfo(proc_.midiCc().learningDisplayName(), "", -1, false, true,
                          "Listening for incoming MIDI CC (Esc or click banner to cancel)");
        return;
    }
    if (hoveredParamId_.isNotEmpty()) {
        handleParamHover(hoveredParamId_, hoveredDesc_);
        return;
    }
    hoverBar_.clearInfo();
}

void OpenAMCZ1Editor::timerCallback() {
    syncQwertyKeys();
    syncUiNow();
}

void OpenAMCZ1Editor::setSettingsTabIndex(int idx) {
    if (settingsDrawer_)
        settingsDrawer_->setActiveTabIndex(idx);
}

void OpenAMCZ1Editor::openPatchBrowser() {
    releaseAllQwertyNotes();
    closeSettingsDialog();
    if (!browserDrawer_) {
        suite::PatchBrowserComponent::Callbacks cb;
        cb.onLoadPatch = [this](const suite::PatchRecord& rec) {
            proc_.selectBankPatch(rec.bankId, rec.slotIndex);
            syncUiNow();
        };
        cb.onAutoAudition = [this]() {
            if (auditionHeldNote_ >= 0)
                proc_.sendUiNoteOff(auditionHeldNote_);
            auditionHeldNote_ = 60;
            proc_.sendUiNoteOn(60, 104);
        };
        cb.onStopAudition = [this]() {
            if (auditionHeldNote_ >= 0) {
                proc_.sendUiNoteOff(auditionHeldNote_);
                auditionHeldNote_ = -1;
            }
        };
        cb.onSavePatch = [this](const juce::String& nm, const juce::String& cat) {
            const auto prefBank = browserDrawer_ ? browserDrawer_->selectedUserBankId() : juce::String{};
            proc_.savePatchToUserBank(nm, cat, false, prefBank);
            if (browserDrawer_) browserDrawer_->reload();
            syncUiNow();
        };
        cb.onSavePatchAs = [this](const juce::String& nm, const juce::String& cat) {
            const auto prefBank = browserDrawer_ ? browserDrawer_->selectedUserBankId() : juce::String{};
            proc_.savePatchToUserBank(nm, cat, true, prefBank);
            if (browserDrawer_) browserDrawer_->reload();
            syncUiNow();
        };
        cb.onRevertPatch = [this]() { proc_.revertCurrentPatch(); syncUiNow(); };
        cb.onInitPatch   = [this]() { proc_.loadInitPatch(); syncUiNow(); };
        cb.onMutatePatch = [this](float amt) { proc_.loadMutatedPatch(amt); syncUiNow(); };
        cb.onCopyPatch   = [this]() { proc_.copyPatchToClipboard(); };
        cb.onPastePatch  = [this]() { proc_.pastePatchFromClipboard(); syncUiNow(); };
        cb.onImportFiles = [this]() { browseImportSysex(); };
        cb.onExportSyx   = [this]() { browseExportSysex(); };
        cb.onExportZip   = [this]() { browseExportZipPack(); };
        cb.onExportBank  = [this](const juce::String& bankId) { browseExportBankById(bankId); };
        cb.onCreateUserBank = [this](const juce::String& nm) {
            proc_.createUserBank(nm);
            syncUiNow();
        };
        cb.onRenameUserBank = [this](const juce::String& id, const juce::String& nm) {
            proc_.renameUserBank(id, nm);
            syncUiNow();
        };
        cb.onDuplicateUserBank = [this](const juce::String& id) { proc_.duplicateUserBank(id); };
        cb.onDeleteUserBank = [this](const juce::String& id) {
            proc_.deleteUserBank(id);
            syncUiNow();
        };
        cb.onRenameUserPatch = [this](const suite::PatchRecord& rec, const juce::String& newName) {
            proc_.renameUserPatch(rec.bankId, rec.slotIndex, newName);
            syncUiNow();
        };
        cb.onDuplicateUserPatch = [this](const suite::PatchRecord& rec) {
            proc_.duplicateUserPatch(rec.bankId, rec.slotIndex);
        };
        cb.onDeleteUserPatch = [this](const suite::PatchRecord& rec) {
            proc_.deleteUserPatch(rec.bankId, rec.slotIndex);
            syncUiNow();
        };
        cb.onLoadCartridge     = [this](const juce::String&) { browseForRomOrCart(); };
        cb.onRescan            = [this]() { proc_.rescanUserBanks(); };
        cb.onAddExternalFolder = [this](const juce::File& f) {
            proc_.patchManager().addExternalSource(f);
            proc_.rescanUserBanks();
        };
        cb.onAddExternalFile = [this](const juce::File& f) {
            proc_.patchManager().addExternalSource(f);
            proc_.rescanUserBanks();
        };
        cb.onRemoveExternalSource = [this](const juce::String& id) {
            proc_.patchManager().removeExternalSource(id);
            proc_.rescanUserBanks();
        };
        cb.onClose = [this]() { closePatchBrowser(); };

        browserDrawer_ = std::make_unique<suite::PatchBrowserComponent>(proc_.patchManager(), std::move(cb));
        browserDrawer_->setTheme(suite::ToolbarTheme::forTheme(proc_.extendedSettings().theme, cz1_ui::Palette::kTurquoise));
        browserDrawer_->setExportButtonLabels("Exp .syx",
                                              "Export CZ-1 Single Tone (296B), Legacy CZ-101 Tone (264B), or 64-Tone Bank (.syx)",
                                              "Exp .zip",
                                              "Export portable .zip soundbank pack of User Banks & metadata");
        browserDrawer_->setImportBankCtaText("Import CZ .SYX / .BIN / .ZIP...",
                                             "Import one or more CZ-1 / CZ-101 .syx/.bin files or .zip soundbank archives");
        rootCanvas_.addAndMakeVisible(*browserDrawer_);
    } else {
        proc_.rescanUserBanks();
    }
    browserDrawer_->setCurrentPatchUri(proc_.currentBankId() + "::" + juce::String(proc_.currentPatchIndex()),
                                       proc_.isPatchDirty());
    browserDrawer_->reload();
    browserDrawer_->setVisible(true);
    browserDrawer_->toFront(true);
    updateWindowDimensions();
}

void OpenAMCZ1Editor::closePatchBrowser() {
    if (auditionHeldNote_ >= 0) {
        proc_.sendUiNoteOff(auditionHeldNote_);
        auditionHeldNote_ = -1;
    }
    if (browserDrawer_)
        browserDrawer_->setVisible(false);
}

void OpenAMCZ1Editor::openSettingsDialog() {
    releaseAllQwertyNotes();
    closePatchBrowser();
    settingsDrawer_.reset();

    suite::ExtendedSettingsDialog::Callbacks cb;
    cb.onSettingsChanged = [this](const suite::ExtendedSettings& s) {
        const bool kbChanged = (s.keyboardVisible != proc_.isKeybedVisible());
        const bool hoverChanged = (s.hoverBarEnabled != hoverBar_.isVisible());
        const bool scaleChanged = (std::abs(s.uiScale - proc_.extendedSettings().uiScale) > 0.005f);
        if (!s.keyboardVisible)
            bottomDeck_.releaseActiveInputs();
        proc_.applyExtendedSettings(s);
        applyThemeAndPrefs();
        if (kbChanged || hoverChanged || scaleChanged)
            updateWindowDimensions();
        syncUiNow();
    };
    cb.onSaveDefaults  = [this]() { proc_.saveDefaultSettings(); };
    cb.onLoadScala     = [this](const juce::File& f) { proc_.loadScalaFile(f); };
    cb.onLoadKbm       = [this](const juce::File& f) { proc_.loadKbmFile(f); };
    cb.onLoadTun       = [this](const juce::File& f) { proc_.loadTunFile(f); };
    cb.onResetTuning   = [this]() { proc_.resetMicrotuning(); };
    cb.onSaveCcProfile = [this](const juce::File& f) { proc_.midiCc().saveProfile(f); };
    cb.onLoadCcProfile = [this](const juce::File& f) { proc_.midiCc().loadProfile(f); };
    cb.onClose         = [this]() { closeSettingsDialog(); };

    const auto hwInfo = proc_.buildHardwareRomInfo(
        [this]() { browseForRomOrCart(); },
        [this]() { browseBackupNvram(); },
        [this]() { browseRestoreNvram(); });

    suite::ExtendedSettingsCapabilities caps;
    caps.showQuality = false;
    caps.showSafetyBuffer = false;
    caps.showTurboMidi = false;
    caps.showMulticore = false;
    caps.showOpenGl = false;
    caps.showMpe = false;
    caps.showMacros = false;
    caps.showVoicePriority = false;
    caps.showAuthenticDac = false;
    caps.showLimiterCeiling = true;
    caps.maxPolyphony = cz1::Cz1StandaloneEngine::kMaxVoices;

    settingsDrawer_ = std::make_unique<suite::ExtendedSettingsDialog>(
        proc_.extendedSettings(), &proc_.midiCc(), &proc_.mtsClient(), hwInfo, std::move(cb), "OpenAM-CZ1", caps);
    settingsDrawer_->setTheme(suite::ToolbarTheme::forTheme(proc_.extendedSettings().theme, cz1_ui::Palette::kTurquoise));
    rootCanvas_.addAndMakeVisible(*settingsDrawer_);
    settingsDrawer_->toFront(true);
    updateWindowDimensions();
}

void OpenAMCZ1Editor::closeSettingsDialog() {
    if (settingsDrawer_)
        settingsDrawer_->setVisible(false);
}

void OpenAMCZ1Editor::browseForRomOrCart() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select CZ-1 Firmware ROMs or RC-10 / RC-30 Cartridge (.zip or .bin)",
        juce::File{}, "*.zip;*.bin;*.rom");
    juce::Component::SafePointer<OpenAMCZ1Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto res = fc.getResult();
            if (res == juce::File{})
                return;
            juce::String msg;
            safe->proc_.loadRomOrCartridgeFile(res, msg);
            if (safe->browserDrawer_ && safe->browserDrawer_->isVisible()) {
                safe->closePatchBrowser();
                safe->openPatchBrowser();
            }
            if (safe->settingsDrawer_ && safe->settingsDrawer_->isVisible())
                safe->openSettingsDialog();
            safe->syncUiNow();
        });
}

void OpenAMCZ1Editor::browseImportSysex() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Import CZ-1 / CZ-101 SysEx, Cartridge Image, or Soundbank Pack (.syx / .bin / .zip)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
        "*.syx;*.bin;*.zip;*.SYX;*.BIN;*.ZIP");
    juce::Component::SafePointer<OpenAMCZ1Editor> safe(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
            | juce::FileBrowserComponent::canSelectMultipleItems,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto results = fc.getResults();
            if (results.isEmpty())
                return;
            for (const auto& f : results) {
                if (f.existsAsFile()) {
                    juce::String msg;
                    safe->proc_.importSysexOrCartFile(f, msg);
                }
            }
            if (safe->browserDrawer_ && safe->browserDrawer_->isVisible())
                safe->browserDrawer_->reload();
            safe->syncUiNow();
        });
}

void OpenAMCZ1Editor::browseExportSysex() {
    juce::PopupMenu m;
    m.addItem(1, "Export Active Single Tone (.syx, 296-byte CZ-1)");
    m.addItem(2, "Export Single Tone Legacy (.syx, 264-byte CZ-101)");
    m.addItem(3, "Export Active 64-Tone Bank (.syx)");
    juce::Component* anchor = (browserDrawer_ && browserDrawer_->isVisible())
        ? static_cast<juce::Component*>(browserDrawer_.get())
        : static_cast<juce::Component*>(&fascia_);
    juce::Component::SafePointer<OpenAMCZ1Editor> safe(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(anchor),
        [safe](int sel) {
            if (safe == nullptr || sel <= 0)
                return;
            if (sel == 3) {
                safe->browseExportBankById(safe->proc_.currentBankId());
                return;
            }
            const bool cz1Ext = (sel == 1);
            const auto defName = juce::File::createLegalFileName(safe->proc_.currentPatchName()) + ".syx";
            safe->fileChooser_ = std::make_unique<juce::FileChooser>(
                cz1Ext ? "Export Active CZ-1 Tone as 296-Byte Hardware SysEx (.syx)"
                       : "Export Active Tone as 264-Byte Legacy CZ-101 SysEx (.syx)",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile(defName),
                "*.syx");
            safe->fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe, cz1Ext](const juce::FileChooser& fc) {
                    if (safe != nullptr && fc.getResult() != juce::File{})
                        safe->proc_.exportCurrentPatchSysex(fc.getResult().withFileExtension(".syx"), cz1Ext);
                });
        });
}

void OpenAMCZ1Editor::browseExportBankById(const juce::String& bankId) {
    const auto baseTitle = bankId.isNotEmpty()
        ? proc_.patchManager().bankNameForId(bankId)
        : proc_.patchManager().bankNameForId(proc_.currentBankId());
    const auto defName = juce::File::createLegalFileName(baseTitle.isEmpty() ? "OpenAM_CZ1_Bank" : baseTitle) + ".syx";
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Export CZ-1 64-Tone Bank SysEx (.syx)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile(defName),
        "*.syx");
    juce::Component::SafePointer<OpenAMCZ1Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe, bankId](const juce::FileChooser& fc) {
            if (safe != nullptr && fc.getResult() != juce::File{})
                safe->proc_.exportBankByIdSysex(bankId, fc.getResult().withFileExtension(".syx"), true);
        });
}

void OpenAMCZ1Editor::browseExportZipPack() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Export OpenAM-CZ1 Soundbank Pack (.zip)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAM-CZ1_UserBanks.zip"),
        "*.zip");
    juce::Component::SafePointer<OpenAMCZ1Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe != nullptr && fc.getResult() != juce::File{})
                safe->proc_.exportUserBanksZip(fc.getResult().withFileExtension(".zip"));
        });
}

void OpenAMCZ1Editor::browseBackupNvram() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Backup CZ-1 Hardware NVRAM (24 KB)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAM-CZ1_NVRAM.bin"),
        "*.bin");
    juce::Component::SafePointer<OpenAMCZ1Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe != nullptr && fc.getResult() != juce::File{})
                safe->proc_.backupNvram(fc.getResult());
        });
}

void OpenAMCZ1Editor::browseRestoreNvram() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Restore CZ-1 Hardware NVRAM (24 KB)", juce::File{}, "*.bin");
    juce::Component::SafePointer<OpenAMCZ1Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe != nullptr && fc.getResult() != juce::File{})
                safe->proc_.restoreNvram(fc.getResult());
        });
}

bool OpenAMCZ1Editor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& path : files) {
        const juce::File f(path);
        if (f.isDirectory() || f.hasFileExtension(".syx;.bin;.rom;.zip"))
            return true;
    }
    return false;
}

void OpenAMCZ1Editor::fileDragEnter(const juce::StringArray&, int, int) {
    dragOver_ = true;
    repaint();
}

void OpenAMCZ1Editor::fileDragExit(const juce::StringArray&) {
    dragOver_ = false;
    repaint();
}

void OpenAMCZ1Editor::filesDropped(const juce::StringArray& files, int, int) {
    dragOver_ = false;
    for (const auto& path : files) {
        const juce::File f(path);
        juce::String msg;
        if (f.isDirectory())
            proc_.loadRomOrCartridgeFile(f, msg);
        else if (f.existsAsFile())
            proc_.importSysexOrCartFile(f, msg);
    }
    if (browserDrawer_ && browserDrawer_->isVisible())
        browserDrawer_->reload();
    syncUiNow();
    repaint();
}

} // namespace cz1_plugin
