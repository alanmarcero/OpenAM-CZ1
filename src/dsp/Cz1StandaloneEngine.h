// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "hw/Cz1Chorus.h"
#include "hw/Upd933.h"
#include "sysex/Cz1Patch.h"

#include <array>
#include <cstdint>
#include <functional>

namespace cz1 {

// Complete zero-ROM 48-Oscillator (24 Dual-Line Voice) Phase Distortion Synthesizer Engine.
// Drives six cycle/sample-accurate Upd933 ASIC instances directly at 40 kHz with all 6x 8-stage
// Rate/Level/Sustain/End envelopes, Key Follow, CZ-1 Velocity sensitivity, Ring & Noise Mod,
// Bipolar Detune, 4-wave Vibrato + Delay, Pitch Bend, Mod Wheel, Aftertouch, Solo/Glide, and
// 3-Phase Dual-Rate Stereo BBD Chorus.
class Cz1StandaloneEngine {
public:
    static constexpr int kNumAsics      = 6;
    static constexpr int kVoicesPerAsic = 4;
    static constexpr int kMaxVoices     = kNumAsics * kVoicesPerAsic;

    struct LiveTelemetry {
        int activeVoices = 0;
        std::array<float, kMaxVoices> voiceLevels{};
        std::array<int8_t, 6> activeEnvStage{-1, -1, -1, -1, -1, -1}; // DCO1, DCW1, DCA1, DCO2, DCW2, DCA2
        float latestDcwNorm1 = 0.5f;
        float latestDcwNorm2 = 0.5f;
    };

    Cz1StandaloneEngine();

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void setPatch(const Cz1Patch& patch) noexcept;
    const Cz1Patch& patch() const noexcept { return patch_; }

    // Tuning & voice modifiers from ExtendedSettings
    void setTuningCallback(std::function<double(int midiNote)> noteToHzFn);
    void setNoteFrequencyTable(const std::array<double, 128>* customHz, bool applyA4Ratio = true) noexcept {
        customNoteHz_ = customHz;
        customHzApplyA4_ = applyA4Ratio;
    }
    void setA4Hz(float a4Hz) noexcept { a4Hz_ = a4Hz; }
    void setMasterTuneCents(float cents) noexcept { masterTuneCents_ = cents; }
    void setPolyLimit(int maxVoices) noexcept;
    void setVoiceSpread(float spread01) noexcept { voiceSpread_ = spread01; }
    void setVintageDrift(float drift01) noexcept { vintageDrift_ = drift01; }
    void setBendRangeOverride(int semitones) noexcept { bendRangeOverride_ = semitones; }

    // Real-time MIDI events
    void noteOn(int midiNote, int velocity) noexcept;
    void noteOff(int midiNote) noexcept;
    void setSustainPedal(bool down) noexcept;
    void setPitchBend14(int value14) noexcept; // 0..16383, center = 8192
    void setModWheel7(int value7) noexcept;    // 0..127
    void setAftertouch7(int value7) noexcept;  // 0..127 (channel or max poly)
    void allNotesOff() noexcept;               // CC 123: release all voices
    void allSoundOff() noexcept;               // CC 120: instant silence

    // Render `numFrames` stereo float samples at prepared host sample rate (zero allocations).
    void renderFrames(float* outL, float* outR, int numFrames) noexcept;

    LiveTelemetry telemetry() const noexcept { return telemetry_; }

private:
    struct EnvRuntime {
        uint8_t stage = 0;
        bool released = false;
        bool finished = true;
        uint8_t velScale7 = 127; // 0..127
        uint8_t kfAtten7  = 0;   // 0..127
    };

    struct PolyVoice {
        bool active = false;
        bool keyDown = false;
        bool sustained = false;
        int midiNote = 60;
        int velocity = 100;
        uint64_t age = 0;

        double currentNote = 60.0;
        double targetNote  = 60.0;
        float driftCents   = 0.0f;

        double vibPhase = 0.0;
        float vibDelayEnv = 0.0f;

        // 0 = DCA, 1 = DCW, 2 = DCO for Line 1 [0] and Line 2 [1]
        EnvRuntime env[2][3]{};
    };

    void tickOne40kFrame(float& outL, float& outR) noexcept;
    void updateControlTick() noexcept;
    void triggerVoice(int vIdx, int midiNote, int velocity, bool legato) noexcept;
    void releaseVoice(int vIdx) noexcept;
    void programEnvStage(int vIdx, int lineIdx, int envKind, uint8_t stage, bool forceReleaseZero = false) noexcept;
    void refreshWaveformsForChip(int chip) noexcept;
    void updateVoicePitches(int vIdx, float vibSemis) noexcept;
    int allocateVoice(int midiNote) noexcept;

    static int line1HwVoice(int pair0to3) noexcept;
    static int line2HwVoice(int pair0to3) noexcept;
    double noteToHz(double fractionalMidiNote) const noexcept;

    double hostSampleRate_ = 48000.0;
    float a4Hz_ = 440.0f;
    float masterTuneCents_ = 0.0f;
    int polyLimit_ = kMaxVoices;
    float voiceSpread_ = 0.18f;
    float vintageDrift_ = 0.15f;
    int bendRangeOverride_ = -1; // -1 = use patch_.bendRange
    const std::array<double, 128>* customNoteHz_ = nullptr;
    bool customHzApplyA4_ = true;
    std::function<double(int)> customNoteToHz_;

    Cz1Patch patch_;
    std::array<Upd933, kNumAsics> asic_;
    uint8_t activeChipMask_ = 0u;
    Cz1Chorus chorus_;

    std::array<PolyVoice, kMaxVoices> voices_{};
    uint64_t voiceCounter_ = 0;
    int lastTriggeredVoice_ = 0;
    double lastMonoNote_ = 60.0;
    bool hasLastMonoNote_ = false;

    // Mono note stack for Solo mode last-note priority
    std::array<uint8_t, 16> monoStack_{};
    std::array<uint8_t, 16> monoVel_{};
    int monoStackSize_ = 0;

    bool sustainDown_ = false;
    float pitchBendNorm_ = 0.0f; // -1..+1
    float modWheelNorm_  = 0.0f; // 0..1
    float aftertouchNorm_ = 0.0f; // 0..1

    uint32_t controlCounter_ = 0;

    // 40 kHz -> Host resampler & DC blocker
    double resampPhase_ = 0.0;
    float prev40kL_ = 0.0f, prev40kR_ = 0.0f;
    float curr40kL_ = 0.0f, curr40kR_ = 0.0f;
    float dcInL_ = 0.0f, dcOutL_ = 0.0f;
    float dcInR_ = 0.0f, dcOutR_ = 0.0f;

    LiveTelemetry telemetry_{};
};

} // namespace cz1
