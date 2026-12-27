// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "dsp/Cz1StandaloneEngine.h"
#include "hw/Cz1Board.h"
#include "hw/Cz1Rom.h"
#include "plugin/Cz1Params.h"
#include "suite/AbSlots.h"
#include "suite/AnalogUnisonEnsemble.h"
#include "suite/AnalogUnisonStrip.h"
#include "suite/ExtendedSettings.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/LastSessionState.h"
#include "suite/LockFreeQueue.h"
#include "suite/MidiCcMapping.h"
#include "suite/MidiOutFramer.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/PostFxRack.h"
#include "suite/SafetyLimiter.h"
#include "suite/StandaloneAudioBridge.h"
#include "sysex/Cz1Patch.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace cz1_plugin {

enum class EngineMode : uint8_t {
    StandalonePd = 0,
    HardwareRom  = 1,
    CartRc10     = 2,
    CartRc30     = 3
};

struct ProcessorOptions {
    bool disableLastSession = false;
    juce::File isolatedDataDir;
};

struct UiSnapshot {
    std::array<char, 33> lcdChars{}; // 16x2 = 32 chars + NUL
    int lcdCursorPos = -1;
    bool lcdCursorBlink = false;

    EngineMode engineMode = EngineMode::StandalonePd;
    bool systemRomsLoaded = false;
    bool rc10Loaded = false;
    bool rc30Loaded = false;
    bool midiActivity = false;

    int activeVoices = 0;
    float cpuPercent = 0.0f;
    float peakL = 0.0f;
    float peakR = 0.0f;
    float limiterGrDb = 0.0f;
    bool limiterClipped = false;

    std::array<float, cz1::Cz1StandaloneEngine::kMaxVoices> voiceLevels{};
    std::array<int8_t, 6> activeEnvStage{-1, -1, -1, -1, -1, -1};
    float liveDcwNorm1 = 0.5f;
    float liveDcwNorm2 = 0.5f;
    std::array<float, 256> scopeL{};
    std::array<float, 256> scopeR{};

    uint64_t heldNotesLo = 0u;
    uint64_t heldNotesHi = 0u;
    int pitchBend14 = 8192;
    int modWheel7 = 0;
    int aftertouch7 = 0;

    int activeBankSlot0to63 = 0;
    cz1::Cz1Patch patch = cz1::makeInitPatch();
};

class OpenAMCZ1Processor final : public juce::AudioProcessor,
                                 private juce::AudioProcessorValueTreeState::Listener {
public:
    static ProcessorOptions& globalDefaultOptions() noexcept;

    OpenAMCZ1Processor();
    explicit OpenAMCZ1Processor(const ProcessorOptions& opts);
    ~OpenAMCZ1Processor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 32.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Engine & ROM / Cartridge management
    void setEngineMode(EngineMode mode);
    EngineMode engineMode() const noexcept { return static_cast<EngineMode>(engineMode_.load(std::memory_order_acquire)); }
    bool loadRomOrCartridgeFile(const juce::File& file, juce::String& outMessage);
    bool isSystemRomLoaded() const noexcept { return systemRomLoaded_.load(std::memory_order_acquire); }
    bool isRc10Loaded() const noexcept { return rc10Loaded_.load(std::memory_order_acquire); }
    bool isRc30Loaded() const noexcept { return rc30Loaded_.load(std::memory_order_acquire); }
    bool backupNvram(const juce::File& file) const;
    bool restoreNvram(const juce::File& file);

    // Patch / Bank / SysEx operations (message thread)
    bool importSysexOrCartFile(const juce::File& file, juce::String& outMessage);
    bool exportCurrentPatchSysex(const juce::File& file, bool cz1Extended = true) const;
    bool exportCurrentBankSysex(const juce::File& file, bool cz1Extended = true) const;
    bool exportBankByIdSysex(const juce::String& bankId, const juce::File& file, bool cz1Extended = true) const;
    bool exportUserBanksZip(const juce::File& zipFile) const;
    void selectBankPatch(const juce::String& bankId, int slotIdx);
    void selectCurrentBankSlot(int slot0to63);
    void stepPatch(int delta);
    void loadInitPatch();
    void loadMutatedPatch(float amount01);
    void revertCurrentPatch();
    void copyLine1EnvelopesToLine2();
    void resetEnvelope(int envIdx);

    // User Bank & Patch CRUD for PatchBrowserComponent
    void createUserBank(const juce::String& bankName);
    void renameUserBank(const juce::String& bankId, const juce::String& newName);
    void duplicateUserBank(const juce::String& bankId);
    void deleteUserBank(const juce::String& bankId);
    void savePatchToUserBank(const juce::String& name,
                             const juce::String& category,
                             bool saveAsNew,
                             const juce::String& preferredBankId = {});
    void renameUserPatch(const juce::String& bankId, int slotIndex, const juce::String& newName);
    void duplicateUserPatch(const juce::String& bankId, int slotIndex);
    void deleteUserPatch(const juce::String& bankId, int slotIndex);
    void copyPatchToClipboard();
    void pastePatchFromClipboard();
    void rescanUserBanks();

    // Real-time UI -> Audio controls
    void sendUiButton(cz1::Cz1Button btn, bool pressed) noexcept;
    void sendUiNoteOn(int midiNote, int velocity) noexcept;
    void sendUiNoteOff(int midiNote) noexcept;
    void sendUiPitchBend(int value14) noexcept;
    void sendUiModWheel(int value7) noexcept;
    void sendUiAftertouch(int value7) noexcept;
    void sendUiSustain(bool down) noexcept;
    void triggerPanic() noexcept;

    // Toolbar, Undo/Redo, A/B, Settings, WAV Drag
    void selectAbSlot(int slot);
    void copyAbSlot();
    int activeAbSlot() const noexcept { return abSlots_.activeSlot(); }
    void undoEdit();
    void redoEdit();
    bool canUndo() const noexcept { return undo_.canUndo(); }
    bool canRedo() const noexcept { return undo_.canRedo(); }
    void pushUndoSnapshot(const juce::String& tag = {});
    void applyExtendedSettings(const suite::ExtendedSettings& s);
    void saveDefaultSettings();
    void setKeybedVisible(bool visible);
    bool isKeybedVisible() const noexcept { return keybedVisible_.load(std::memory_order_acquire); }
    juce::File renderWavPreviewClip();

    // UI Telemetry & Accessors
    const UiSnapshot& readUiSnapshot() noexcept { return snapshotBuf_.read(); }
    void syncPendingMidiProgramMessageThread();
    cz1::Cz1Patch readCurrentPatchFromApvts() const noexcept;
    void applyPatchToApvts(const cz1::Cz1Patch& p, bool respectLocks = true);
    void setShowcaseState(const cz1::Cz1Patch& p, uint64_t heldLo, uint64_t heldHi,
                          int bend14, int mod7, int at7);

    juce::String currentPatchName() const;
    bool isPatchDirty() const noexcept { return patchDirty_.load(std::memory_order_acquire); }
    juce::String currentBankId() const;
    int currentPatchIndex() const noexcept { return currentPatchIdx_; }

    juce::AudioProcessorValueTreeState& apvts() noexcept { return apvts_; }
    MidiCcMapping& midiCc() noexcept { return midiCc_; }
    suite::ExtendedSettings& extendedSettings() noexcept { return settings_; }
    const suite::ExtendedSettings& extendedSettings() const noexcept { return settings_; }
    suite::PatchBankManager& patchManager() noexcept { return patchManager_; }
    const suite::MtsEspClient& mtsClient() const noexcept { return mtsClient_; }
    suite::HardwareRomInfo buildHardwareRomInfo(std::function<void()> onBrowse,
                                                std::function<void()> onBackup,
                                                std::function<void()> onRestore) const;

    bool loadScalaFile(const juce::File& f);
    bool loadKbmFile(const juce::File& f);
    bool loadTunFile(const juce::File& f);
    void resetMicrotuning();

    std::unique_lock<std::mutex> lockBoardForTest() { return std::unique_lock<std::mutex>(boardMutex_); }

private:
    struct ParamRefs {
        const MidiCcMapping::Entry* lineSelect = nullptr;
        const MidiCcMapping::Entry* octave = nullptr;
        const MidiCcMapping::Entry* ringMod = nullptr;
        const MidiCcMapping::Entry* noiseMod = nullptr;
        const MidiCcMapping::Entry* detuneSign = nullptr;
        const MidiCcMapping::Entry* detuneOct = nullptr;
        const MidiCcMapping::Entry* detuneNote = nullptr;
        const MidiCcMapping::Entry* detuneFine = nullptr;
        const MidiCcMapping::Entry* vibWave = nullptr;
        const MidiCcMapping::Entry* vibDelay = nullptr;
        const MidiCcMapping::Entry* vibRate = nullptr;
        const MidiCcMapping::Entry* vibDepth = nullptr;
        const MidiCcMapping::Entry* bendRange = nullptr;
        const MidiCcMapping::Entry* glideTime = nullptr;
        const MidiCcMapping::Entry* soloMode = nullptr;
        const MidiCcMapping::Entry* chorusOn = nullptr;
        const MidiCcMapping::Entry* chorusDepth = nullptr;

        struct LineRefs {
            const MidiCcMapping::Entry* wave1 = nullptr;
            const MidiCcMapping::Entry* wave2 = nullptr;
            const MidiCcMapping::Entry* level = nullptr;
            const MidiCcMapping::Entry* dcwKf = nullptr;
            const MidiCcMapping::Entry* dcaKf = nullptr;
            const MidiCcMapping::Entry* dcaVel = nullptr;
            const MidiCcMapping::Entry* dcwVel = nullptr;
            const MidiCcMapping::Entry* dcoVel = nullptr;
        } line[2]{};

        struct EnvRefs {
            std::array<const MidiCcMapping::Entry*, 8> rate{};
            std::array<const MidiCcMapping::Entry*, 8> level{};
            const MidiCcMapping::Entry* sus = nullptr;
            const MidiCcMapping::Entry* end = nullptr;
        } env[6]{};
    };

    struct UiCmd {
        enum class Type : uint8_t {
            Button = 0,
            NoteOn,
            NoteOff,
            PitchBend,
            ModWheel,
            Aftertouch,
            Sustain,
            Panic,
            ApplyToneHw
        };
        Type type = Type::Panic;
        uint8_t a = 0u;
        uint8_t b = 0u;
        int16_t v16 = 0;
        cz1::RawCz1Tone rawTone{};
    };

    struct StoredBank {
        juce::String id;
        juce::String name;
        suite::BankKind kind = suite::BankKind::Factory;
        bool readOnly = true;
        juce::File backingFile;
        std::vector<cz1::RawCz1Tone> tones;
    };

    void bindParamRefs();
    void initBanksAndColdBoot();
    void rebuildPatchManager();
    void scanUserBanksFromDisk();
    juce::File dataRootDir() const;
    juce::File userBanksDir() const;
    void saveUserBankToDisk(const StoredBank& bank) const;

    void parameterChanged(const juce::String& paramID, float newValue) override;
    void drainUiCommandsRt(bool useHwBoard) noexcept;
    void processMidiSliceRt(const juce::MidiMessage& msg, bool useHwBoard, const suite::RtSettings& rtSet) noexcept;
    void updateHeldMaskRt(int note, bool down) noexcept;
    void publishSnapshotRt(bool useHwBoard, const cz1::Cz1Patch& livePatch, float cpuPct) noexcept;
    void formatStandaloneLcd(const cz1::Cz1Patch& p, std::array<char, 33>& outChars) const noexcept;
    double computeTunedNoteHzRt(int midiNote, const suite::RtSettings& rtSet) const noexcept;

    juce::MemoryBlock capturePatchBlock() const;
    void applyPatchBlock(const juce::MemoryBlock& mb);
    void pushRtSettings() noexcept;
    void rebuildCustomTuningTable();
    void clearActiveNoteMapRt() noexcept;
    void updateReportedLatency();

    StoredBank* findBankMut(const juce::String& id) noexcept;
    const StoredBank* findBank(const juce::String& id) const noexcept;

    ProcessorOptions opts_;
    juce::AudioProcessorValueTreeState apvts_;
    MidiCcMapping midiCc_;
    ParamRefs refs_{};

    suite::ExtendedSettings settings_;
    suite::TuningTable tuningTable_;
    suite::MtsEspClient mtsClient_;
    suite::PatchBankManager patchManager_;
    suite::AbCompareSlots abSlots_;
    suite::StateUndoManager undo_;
    std::unique_ptr<suite::LastSessionState> lastSession_;

    mutable std::mutex boardMutex_;
    cz1::Cz1RomSet romSet_{};
    std::unique_ptr<cz1::Cz1BoardRack> board_;
    cz1::Cz1StandaloneEngine standalone_;
    suite::AnalogUnisonEnsemble analogUnison_;
    suite::AnalogUnisonParamRefs unisonRefs_;
    suite::PostFxRack postFx_;
    suite::SafetyLimiter limiter_;
    suite::MidiOutFramer<16384> midiOutFramer_;
    juce::MidiBuffer deferredMidi_;
    std::vector<uint8_t> hwMidiOutScratch_;

    static constexpr int kScratchFrames = 512;

    suite::SpscRing<UiCmd, 256> uiQueue_;
    suite::TripleBuffer<UiSnapshot> snapshotBuf_;
    suite::TripleBuffer<suite::RtSettings> rtSettingsBuf_;
    suite::TripleBuffer<std::array<double, 128>> rtTuningHzBuf_;
    std::atomic<bool> hasCustomTuning_{false};

    std::array<float, kScratchFrames> scratchL_{};
    std::array<float, kScratchFrames> scratchR_{};
    std::array<double, 128> rtMtsHz_{};
    std::array<std::array<int8_t, 128>, 16> rtActiveNoteMap_{};
    std::array<float, 256> scopeRingL_{};
    std::array<float, 256> scopeRingR_{};
    size_t scopeWritePos_ = 0;

    mutable std::mutex metaMutex_;
    std::vector<StoredBank> banks_;
    juce::String currentBankId_{"cz1_alan_m_a"};
    int currentPatchIdx_ = 0;
    juce::String currentPatchName_{"LD 01A 3-01 Uni"};
    cz1::RawCz1Tone currentCleanTone_{};
    cz1::RawCz1Tone clipboardTone_{};
    bool hasClipboardTone_ = false;
    juce::String loadedRomPath_;

    std::atomic<uint8_t> engineMode_{static_cast<uint8_t>(EngineMode::StandalonePd)};
    std::atomic<bool> systemRomLoaded_{false};
    std::atomic<bool> rc10Loaded_{false};
    std::atomic<bool> rc30Loaded_{false};
    std::atomic<bool> keybedVisible_{true};
    std::atomic<bool> patchDirty_{false};
    std::atomic<bool> apvtsDirty_{true};
    std::atomic<bool> suppressParamListener_{false};
    std::atomic<bool> hwToneSyncPending_{false};
    std::atomic<int> pendingMidiPcSlot_{-1};
    int pendingMidiBankMsb_ = -1;
    int pendingMidiBankLsb_ = -1;

    // Audio-thread live performance state
    cz1::Cz1Patch lastLivePatch_ = cz1::makeInitPatch();
    bool hasLivePatch_ = false;
    uint64_t rtHeldLo_ = 0u;
    uint64_t rtHeldHi_ = 0u;
    int rtPitchBend14_ = 8192;
    int rtModWheel7_ = 0;
    int rtAftertouch7_ = 0;
    int rtMidiActivityHold_ = 0;
    int rtHwSyncCooldownBlocks_ = 0;
    std::uint32_t rtLastCcRev_ = 0u;
    bool bypassReleased_ = false;
    bool showcaseFreezeScope_ = false;
    double sampleRate_ = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAMCZ1Processor)
};

} // namespace cz1_plugin
