// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "hw/CpuUpd7810.h"
#include "hw/Cz1Chorus.h"
#include "hw/Cz1Rom.h"
#include "hw/Hd44780Lcd.h"
#include "hw/Upd933.h"
#include "sysex/Cz1Patch.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace cz1 {

// Front-panel tactile buttons matching the 1986 CZ-1 matrix (KC0..KC11, bits 0..5).
enum class Cz1Button : uint8_t {
    // KC0
    Normal = 0, ToneMix, KeySplit, OperationMemory, Solo, MidiMenu,
    // KC1
    PortamentoSw, GlideSw, KeyTranspose, MasterTune, Exchange, CartridgeSelect,
    // KC2
    BankA, BankB, BankC, BankD, BankE, BankF,
    // KC3
    Tone5, Tone6, Tone7, Tone8, BankG, BankH,
    // KC4
    CursorLeft, CursorRight, Tone1, Tone2, Tone3, Tone4,
    // KC5
    PageDown, PageUp, EnvSustain, EnvEnd, ValueDown, ValueUp,
    // KC6
    WheelAftertouch, BendRange, GlideEdit, PortamentoEdit, NameEdit, CartMidiSaveLoad,
    // KC7
    Initialize, Octave, Vibrato, LineSelect, Ring, Noise,
    // KC8
    Dco1Wave, Dco1Env, Dcw1KeyFollow, Dcw1Env, Dca1KeyFollow, Dca1Env,
    // KC9
    Dco2Wave, Dco2Env, Dcw2KeyFollow, Dcw2Env, Dca2KeyFollow, Dca2Env,
    // KC10
    Dca1Velocity, Dca2Velocity, Dca1Level, Dca2Level, ParameterCopy, Detune,
    // KC11
    MidiOnOff, CompareRecall, Write, ModulationOnOff,

    // Virtual composite helper actions
    PresetSelect,
    InternalSelect,
    Count
};

enum class CartridgeSlot : uint8_t {
    None = 0,
    Rc10 = 1,
    Rc30 = 2,
    CustomRam = 3
};

// Complete hardware-level 1986 CZ-1 Synthesizer Board:
// - Main CPU: NEC uPD7810 @ 15 MHz (32 KB MainROM + 8 KB MainRAM + HD44780 16x2 LCD + MIDI UART + Cartridge)
// - Sub CPU:  NEC uPD7810 @ 15 MHz (16 KB SubROM + 16 KB SubRAM + 2x NEC uPD933 Phase Distortion ASICs)
// - HLE 8049 Velocity Keybed Scanner (0xC00D + INTF2) + Pitch Wheel (AN0) + Mod Wheel (AN1) + Aftertouch (AN2)
// - 3-Phase Dual-Rate Stereo BBD Chorus + Master/Aftertouch VCA + Arbitrary Host Sample-Rate Resampler.
class Cz1Board {
public:
    static constexpr uint32_t kCpuClockHz     = 15000000u;
    static constexpr uint32_t kStatesPerSec   = kCpuClockHz / 3u;           // 5,000,000 machine states/sec
    static constexpr int      kStatesPer40kHz = int(kStatesPerSec / 40000u); // 125 states per 40 kHz ASIC frame

    Cz1Board();

    void prepare(double hostSampleRate) noexcept;
    bool loadRoms(const Cz1RomSet& roms, bool coldBootInitialize = true,
                  const uint8_t* preformattedNvram = nullptr, size_t preformattedNvramLen = 0);
    bool isReady() const noexcept { return romsLoaded_; }

    void reset(bool runSystemInitialize = true);
    void selectCartridge(CartridgeSlot slot, const uint8_t* custom16k = nullptr);
    CartridgeSlot activeCartridge() const noexcept { return cartSlot_; }

    // Advance hardware by `numFrames` at host sample rate and write stereo float output.
    void renderFrames(float* outL, float* outR, int numFrames) noexcept;

    // Advance hardware by `numNativeSamples` at 40 kHz without host resampling (for fast boot/SysEx).
    void stepNativeSamples(int numNativeSamples) noexcept;

    // Physical Keybed, Wheels, Aftertouch, Sustain Pedal & Front-Panel Switches
    void setButton(Cz1Button btn, bool pressed) noexcept;
    void tapButton(Cz1Button btn, int hold40kSamples = 1200, int post40kSamples = 2000) noexcept;
    void keyOn(uint8_t midiNote, uint8_t velocity) noexcept;
    void keyOff(uint8_t midiNote) noexcept;
    void setPitchBend14(int value14) noexcept;   // 0..16383, center = 8192
    void setModWheel7(int value7) noexcept;      // 0..127
    void setAftertouch7(int value7) noexcept;    // 0..127
    void setSustainPedal(bool down) noexcept;
    void setMemoryProtect(bool protectOn) noexcept;
    void allNotesOff() noexcept;
    void allSoundOff() noexcept;

    // External MIDI DIN input (31,250 baud UART stream, supports Note, CC, PC, AT, PB, and SysEx!)
    void pushMidiBytes(const uint8_t* bytes, size_t len) noexcept;
    void popMidiOutBytes(std::vector<uint8_t>& out) noexcept;
    void discardMidiOutBytes() noexcept { midiTxBuf_.clear(); }

    // Direct NVRAM / Edit-Buffer Tone synchronization
    RawCz1Tone readActiveEditTone() const noexcept;
    void writeInternalRamTone(int slot0to63, const RawCz1Tone& tone) noexcept;
    RawCz1Tone readInternalRamTone(int slot0to63) const noexcept;
    void applyToneViaSysex(const RawCz1Tone& tone) noexcept;

    // Backup & restore 24 KB combined NVRAM (8 KB MainRAM + 16 KB SubRAM)
    std::vector<uint8_t> saveNvram() const;
    bool loadNvram(const uint8_t* data, size_t len) noexcept;

    // Hardware inspection
    const Hd44780Lcd& lcd() const noexcept { return lcd_; }
    const CpuUpd7810& mainCpu() const noexcept { return mainCpu_; }
    const CpuUpd7810& subCpu() const noexcept { return subCpu_; }
    const Upd933& asic(int idx) const noexcept { return asic_[static_cast<size_t>(idx & 1)]; }
    int activeBankLed() const noexcept { return activeBankLed_; }
    int activeToneLed() const noexcept { return activeToneLed_; }
    bool isChorusActive() const noexcept { return (stereoReg_ & 0x04u) == 0; }
    bool hasPendingInput() const noexcept { return (midiRxTail_ != midiRxHead_) || (keyTail_ != keyHead_) || (keyPhase_ != 0); }
    bool hasActiveAudio() const noexcept;
    int activeVoiceCount() const noexcept;
    std::array<float, 8> voiceLevels() const noexcept;

private:
    void wireBuses();
    void tickOne40kFrame(float& outL, float& outR) noexcept;
    void pumpMidiRx() noexcept;
    void pumpKeyScanner() noexcept;
    void refreshSubAsicIrq() noexcept;

    uint8_t mainMemRead(uint16_t addr) const noexcept;
    void mainMemWrite(uint16_t addr, uint8_t data) noexcept;
    uint8_t subMemRead(uint16_t addr) noexcept;
    void subMemWrite(uint16_t addr, uint8_t data) noexcept;

    bool romsLoaded_ = false;
    bool hasFormattedSnapshot_ = false;
    double hostSampleRate_ = 48000.0;

    CpuUpd7810 mainCpu_;
    CpuUpd7810 subCpu_;
    std::array<Upd933, 2> asic_;
    Hd44780Lcd lcd_;
    Cz1Chorus chorus_;

    std::array<uint8_t, 0x8000> mainRom_{};
    std::array<uint8_t, 0x2000> mainRam_{};
    std::array<uint8_t, 0x4000> subRom_{};
    std::array<uint8_t, 0x4000> subRam_{};

    std::array<uint8_t, 0x2000> formattedMainRam_{};
    std::array<uint8_t, 0x4000> formattedSubRam_{};

    std::array<uint8_t, 0x4000> cartRc10_{};
    std::array<uint8_t, 0x4000> cartRc30_{};
    std::array<uint8_t, 0x4000> cartRam_{};
    bool hasRc10_ = false;
    bool hasRc30_ = false;
    CartridgeSlot cartSlot_ = CartridgeSlot::None;
    uint16_t cartAddr_ = 0;

    // Inter-CPU MB64H173 latches & sync
    uint8_t mainToSub_[2]{0, 0};
    uint8_t subToMain_ = 0;
    uint8_t syncFlag_ = 0;
    int subCycleDebt_ = 0;

    // Main CPU ports & panel matrix
    uint8_t mainPaOut_ = 0xFF;
    uint8_t mainPbOut_ = 0xFF;
    uint8_t mainPcOut_ = 0xFF;
    uint8_t subPbOut_  = 0xFF;
    std::array<uint8_t, 16> keyMatrix_{};
    std::array<uint8_t, 5> ledLatches_{};
    int activeBankLed_ = 0;
    int activeToneLed_ = 0;

    // Analog controls & VCA/Stereo routing
    uint8_t anPitchWheel_ = 0x80; // AN0: 0x80 center
    uint8_t anModWheel_   = 0x00; // AN1: 0x00 min
    uint8_t anAftertouch_ = 0xFF; // AN2: reversed (0xFF = 0 pressure, 0x00 = max pressure)
    uint8_t volumeReg_    = 0x00; // 0xB000
    uint8_t stereoReg_    = 0x00; // 0xC00C
    std::array<float, 64> volumeLut_{};
    bool asicMute_ = false;

    // HLE 8049 Keybed Scanner FIFO (2-byte packets via 0xC00D, cont49=PC.4, sync49=PC.5, INTF2)
    static constexpr size_t kKeyFifoSize = 256;
    std::array<uint8_t, kKeyFifoSize> keyFifo_{};
    size_t keyHead_ = 0;
    size_t keyTail_ = 0;
    uint8_t keyCurByte_ = 0;
    uint8_t keyPhase_ = 0; // 0 = idle, 1 = byte1 ready, 2 = waiting PB.1 low / byte2 ready
    uint8_t cont49_ = 1;
    uint8_t sync49_ = 1;
    std::array<bool, 128> keyHeld_{};

    // MIDI UART RX/TX queues
    static constexpr size_t kMidiRxCap = 32768;
    std::array<uint8_t, kMidiRxCap> midiRxBuf_{};
    size_t midiRxHead_ = 0;
    size_t midiRxTail_ = 0;
    int midiRxCooldownStates_ = 0;
    std::vector<uint8_t> midiTxBuf_;

    // 40 kHz -> Host sample-rate linear/cubic resampler state
    double resampPhase_ = 0.0;
    float prev40kL_ = 0.0f, prev40kR_ = 0.0f;
    float curr40kL_ = 0.0f, curr40kR_ = 0.0f;
    float dcInL_ = 0.0f, dcOutL_ = 0.0f;
    float dcInR_ = 0.0f, dcOutR_ = 0.0f;
};

// Refcounted work-stealing pool for rendering active secondary hardware boards concurrently with Board 0.
// Threads are explicitly joined when the last board/processor releases its reference, never in ~MultiBoardPool().
class MultiBoardPool {
public:
    static MultiBoardPool& instance() noexcept;

    void acquire();
    void release() noexcept;

    void renderParallel(Cz1Board* primary, float* primL, float* primR,
                        Cz1Board* const* secBoards, float* const* secL, float* const* secR,
                        int numSec, int sliceFrames) noexcept;

private:
    static constexpr size_t kMaxSecBoards = 2;
    static constexpr size_t kMaxSlots = 8;

    struct Slot {
        std::atomic<bool> inUse{false};
        std::atomic<bool> active{false};
        std::atomic<int> workersInSlot{0};
        std::array<Cz1Board*, kMaxSecBoards> boards{};
        std::array<float*, kMaxSecBoards> outL{};
        std::array<float*, kMaxSecBoards> outR{};
        int slice = 0;
        int count = 0;
        std::atomic<int> next{0};
        std::atomic<int> done{0};
    };

    MultiBoardPool() = default;
    ~MultiBoardPool();
    void workerLoop() noexcept;

    std::mutex lifecycleMtx_;
    int refCount_ = 0;
    std::vector<std::thread> workers_;

    std::mutex workMtx_;
    std::condition_variable cv_;
    uint64_t workEpoch_ = 0;
    std::atomic<bool> stop_{false};
    std::array<Slot, kMaxSlots> slots_{};
};

// 3x stacked CZ-1 hardware boards (3 x 8 = 24 dual-line voices / 48 oscillators).
// Board 0 owns the primary LCD, front-panel buttons, NVRAM backup, and MIDI out;
// Boards 1..2 mirror ROMs/cartridge/patches/controllers and step only on demand.
class Cz1BoardRack {
public:
    static constexpr int kNumBoards      = 3;
    static constexpr int kVoicesPerBoard = 8;
    static constexpr int kMaxVoices      = kNumBoards * kVoicesPerBoard;

    Cz1BoardRack();
    ~Cz1BoardRack();
    Cz1BoardRack(const Cz1BoardRack&) = delete;
    Cz1BoardRack& operator=(const Cz1BoardRack&) = delete;

    void prepare(double hostSampleRate) noexcept;
    bool loadRoms(const Cz1RomSet& roms, bool coldBootInitialize = true);
    bool isReady() const noexcept { return boards_[0]->isReady(); }

    void selectCartridge(CartridgeSlot slot, const uint8_t* custom16k = nullptr);
    void setSoloMode(bool solo) noexcept;
    void setPolyLimit(int maxVoices) noexcept;

    void renderFrames(float* outL, float* outR, int numFrames) noexcept;
    void stepNativeSamples(int numNativeSamples) noexcept;

    void setButton(Cz1Button btn, bool pressed) noexcept { boards_[0]->setButton(btn, pressed); }
    void keyOn(uint8_t midiNote, uint8_t velocity) noexcept;
    void keyOff(uint8_t midiNote) noexcept;
    void setPitchBend14(int value14) noexcept;
    void setModWheel7(int value7) noexcept;
    void setAftertouch7(int value7) noexcept;
    void setSustainPedal(bool down) noexcept;
    void allNotesOff() noexcept;
    void allSoundOff() noexcept;

    void pushMidiBytes(const uint8_t* bytes, size_t len) noexcept;
    void popMidiOutBytes(std::vector<uint8_t>& out) noexcept;

    void writeInternalRamTone(int slot0to63, const RawCz1Tone& tone) noexcept;
    void applyToneViaSysex(const RawCz1Tone& tone) noexcept;
    std::vector<uint8_t> saveNvram() const { return boards_[0]->saveNvram(); }
    bool loadNvram(const uint8_t* data, size_t len) noexcept;

    const Hd44780Lcd& lcd() const noexcept { return boards_[0]->lcd(); }
    bool isSecondaryBoardAwake(int idx) const noexcept;
    std::array<float, kMaxVoices> voiceLevels() const noexcept;

private:
    static constexpr int kMixChunkFrames = 512;

    void wakeSecondaryBoards(int graceFrames) noexcept;
    void decayPendingKeyOns(int boardIdx, int numFrames) noexcept;
    void updateSecondaryBoardSleep(int boardIdx, int numFrames) noexcept;

    std::array<std::unique_ptr<Cz1Board>, kNumBoards> boards_;
    double hostSampleRate_ = 48000.0;
    int syncGraceFrames_    = 3840;
    int releaseGraceFrames_ = 12000;
    int chorusTailFrames_   = 2400;
    int pendingKeyOnFrames_ = 960;
    bool soloMode_ = false;
    int polyLimit_ = kMaxVoices;
    bool sustainDown_ = false;
    int rrCursor_ = 0;

    std::array<int8_t, 128> noteOwner_{};
    std::array<uint64_t, 128> noteAge_{};
    uint64_t noteSeq_ = 0;

    std::array<int, kNumBoards> heldCount_{};
    std::array<int, kNumBoards> pendingKeyOns_{};
    std::array<int, kNumBoards> pendingDecayFrames_{};
    std::array<int, kNumBoards> tailFrames_{};
    std::array<bool, kNumBoards> sustainedBoard_{};

    std::array<std::array<float, kMixChunkFrames>, kNumBoards - 1> mixL_{};
    std::array<std::array<float, kMixChunkFrames>, kNumBoards - 1> mixR_{};
};

} // namespace cz1
