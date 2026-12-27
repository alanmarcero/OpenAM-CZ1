// SPDX-License-Identifier: MPL-2.0
#include "hw/CpuUpd7810.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <iostream>

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; \
        return 1; \
    } \
} while (0)

int main() {
    using cz1::CpuUpd7810;

    std::array<uint8_t, 65536> mem{};
    CpuUpd7810 cpu;
    cpu.onMemRead  = [&](uint16_t addr) { return mem[addr]; };
    cpu.onMemWrite = [&](uint16_t addr, uint8_t val) { mem[addr] = val; };

    auto loadAt = [&](uint16_t addr, std::initializer_list<uint8_t> bytes) {
        size_t i = 0;
        for (uint8_t b : bytes)
            mem[static_cast<uint16_t>(addr + i++)] = b;
    };

    // 1. ALU, Flags, L1 Coalesced MVI A Overlay, and SK Skip Chains (1/3/4-byte skips + SOFTI non-skip)
    {
        mem.fill(0x00);
        loadAt(0x0000, {
            0x04, 0x00, 0xFE,       // LXI SP, 0xFE00
            0x69, 0x10,             // MVI A, 0x10 (sets L1)
            0x69, 0x99,             // MVI A, 0x99 (suppressed by L1! A remains 0x10)
            0x46, 0xF0,             // ADI A, 0xF0 -> A=0x00, CY=1, Z=1 (clears L1)
            0x6A, 0xFF,             // MVI B, 0xFF
            0x42,                   // INR B -> 0x00, sets SK=1, preserves CY=1!
            0x14, 0xAD, 0xDE,       // LXI B, 0xDEAD (3-byte op skipped!)
            0x77, 0x00,             // EQI A, 0x00 -> SK=1
            0x70, 0x6E, 0x34, 0x12, // MOV (0x1234), A (4-byte 0x70 op skipped!)
            0x77, 0x00,             // EQI A, 0x00 -> SK=1
            0x72                    // SOFTI -> vector 0x0060 (never skipped!)
        });
        loadAt(0x0060, {
            0x6B, 0x42,             // MVI C, 0x42
            0x00                    // NOP
        });

        cpu.reset();
        for (int i = 0; i < 7; ++i)
            cpu.step();

        // Right after INR B (0xFF -> 0x00) + skipped LXI B, 0xDEAD: CY=1 preserved, B=0x00!
        CHECK(cpu.state().a == 0x00);
        CHECK((cpu.state().psw & CpuUpd7810::kFlagCY) != 0);
        CHECK(cpu.state().b == 0x00);

        for (int i = 0; i < 5; ++i)
            cpu.step();

        CHECK(cpu.state().c == 0x42); // SOFTI executed to 0x0060!
    }

    // 2. Working-register [V:offset] addressing (STAW/INRW), MUL, DIV, JRE (+ & -), CALF, CALT, RETS
    {
        mem.fill(0x00);
        // CALT table entry 0 at 0x0080 -> subroutine at 0x0500
        mem[0x0080] = 0x00;
        mem[0x0081] = 0x05;

        loadAt(0x0000, {
            0x04, 0x00, 0xFE, // LXI SP, 0xFE00 (3B)
            0x68, 0x20,       // MVI V, 0x20 (2B -> 5)
            0x69, 0x37,       // MVI A, 0x37 (2B -> 7)
            0x63, 0x10,       // STAW 10h -> mem[0x2010] = 0x37 (2B -> 9)
            0x20, 0x10,       // INRW 10h -> mem[0x2010] = 0x38 (2B -> 11)
            0x6A, 0x0C,       // MVI B, 12 (2B -> 13)
            0x69, 0x0B,       // MVI A, 11 (2B -> 15)
            0x48, 0x2E,       // MUL B -> EA = 11 * 12 = 132 (2B -> 17)
            0x6B, 0x06,       // MVI C, 6 (2B -> 19)
            0x48, 0x3F,       // DIV C -> EA = 132 / 6 = 22, C = 0 (2B -> 21)
            0x80,             // CALT 0 -> 0x0500 (1B -> 22)
            0x6D, 0xEE,       // MVI E, 0xEE (skipped by RETS! 2B -> 24)
            0x79, 0x00,       // CALF 0x0900 (2B -> 26)
            0x4E, 0x20,       // JRE +0x20 -> 28 + 0x20 = 0x003C (2B -> 28 = 0x1C)
        });

        loadAt(0x0500, {
            0x6C, 0x77,       // MVI D, 0x77
            0xB9              // RETS
        });

        loadAt(0x0900, {
            0x6D, 0x55,       // MVI E, 0x55
            0xB8              // RET
        });

        loadAt(0x003C, {
            0x4F, 0xFE        // JRE -2 (spin at 0x003C)
        });

        cpu.reset();
        for (int i = 0; i < 22; ++i)
            cpu.step();

        CHECK(mem[0x2010] == 0x38);
        CHECK(cpu.state().ea == 22);
        CHECK(cpu.state().c == 0);
        CHECK(cpu.state().d == 0x77);
        CHECK(cpu.state().e == 0x55); // MVI E, 0xEE was skipped by RETS!
        CHECK(cpu.state().pc == 0x003C);
    }

    // 3. Timer 0 Interrupt (INTFT0 -> 0x0008), EI 1-insn delay, RETI, and UART RX/TX (INTFSR -> 0x0028)
    {
        mem.fill(0x00);
        uint8_t txCaptured = 0;
        cpu.onSerialTxByte = [&](uint8_t b) { txCaptured = b; };

        loadAt(0x0000, { 0x54, 0x00, 0x01 }); // JMP 0x0100

        // INTFT0 at 0x0008 -> increment (V:0x00), EI, RETI
        loadAt(0x0008, {
            0x20, 0x00, // INRW 00h
            0xAA,       // EI
            0x62        // RETI
        });

        // INTFSR at 0x0028 -> read RXB (4C D9) into (V:0x01), echo to TXB (4D D8), EI, RETI
        loadAt(0x0028, {
            0x4C, 0xD9, // MOV A, RXB
            0x63, 0x01, // STAW 01h
            0x4D, 0xD8, // MOV TXB, A
            0xAA,       // EI
            0x62        // RETI
        });

        loadAt(0x0100, {
            0x04, 0xFE, 0xFF, // LXI SP, 0xFFFE (internal RAM!)
            0x68, 0xFF,       // MVI V, 0xFF (internal RAM working page)
            0x71, 0x00, 0x00, // MVIW 00h, 0x00
            0x71, 0x01, 0x00, // MVIW 01h, 0x00
            0x69, 0x28,
            0x4D, 0xDA,       // MOV TM0, 40 (fires every 480 states)
            0x64, 0x85, 0x00, // MVI TMM, 0x00 (sr2=0xD -> op2=0x85; Timer 0 running at f/12)
            0x64, 0x07, 0xFD, // MVI MKL, 0xFD (unmask INTFT0 bit 1)
            0x64, 0x06, 0xFD, // MVI MKH, 0xFD (unmask INTFSR bit 1)
            0x69, 0x0C,
            0x4D, 0xC9,       // MOV SMH, 0x0C (enable TXE + RXE)
            0xAA,             // EI
            0x4F, 0xFE        // JRE -2 (spin in place)
        });

        cpu.reset();
        cpu.execute(1600);
        CHECK(cpu.readMem(0xFF00) >= 1); // Timer 0 IRQ fired!

        cpu.injectSerialRxByte(0xA5);
        cpu.execute(300);
        CHECK(cpu.readMem(0xFF01) == 0xA5); // UART RX IRQ delivered 0xA5!
        CHECK(txCaptured == 0xA5);         // Echoed out via TXB!
    }

    // 4. Direct fast-memory pointer path respects iram (MM bit 3) and MMIO callback fallback
    {
        std::array<uint8_t, 0x4000> rom{};
        std::array<uint8_t, 0x2000> ram{};
        int mmioReads = 0;
        int mmioWrites = 0;
        uint8_t mmioLatch = 0x5Au;

        CpuUpd7810 fastCpu;
        fastCpu.setFastMemory(rom.data(), static_cast<uint32_t>(rom.size()),
                              ram.data(), 0x8000u, static_cast<uint32_t>(ram.size()));
        fastCpu.onMemRead = [&](uint16_t a) -> uint8_t {
            if (a == 0xC002u) {
                ++mmioReads;
                return mmioLatch;
            }
            return 0xEEu;
        };
        fastCpu.onMemWrite = [&](uint16_t a, uint8_t v) {
            if (a == 0xC000u) {
                ++mmioWrites;
                mmioLatch = v;
            }
        };

        rom[0] = 0x70; rom[1] = 0x69; rom[2] = 0x02; rom[3] = 0xC0; // MOV A, (0xC002)
        rom[4] = 0x70; rom[5] = 0x79; rom[6] = 0x10; rom[7] = 0x80; // MOV (0x8010), A
        rom[8] = 0x70; rom[9] = 0x79; rom[10] = 0x20; rom[11] = 0xFF; // MOV (0xFF20), A -> iram
        rom[12] = 0x70; rom[13] = 0x79; rom[14] = 0x00; rom[15] = 0xC0; // MOV (0xC000), A -> MMIO
        fastCpu.reset();
        fastCpu.step();
        fastCpu.step();
        fastCpu.step();
        fastCpu.step();
        CHECK(mmioReads == 1 && mmioWrites == 1);
        CHECK(ram[0x0010] == 0x5Au);
        CHECK(fastCpu.state().iram[0x20] == 0x5Au);
    }

    std::cout << "[PASS] test_upd7810 passed all ISA, skip-chain, L0/L1, MUL/DIV, timer, UART, and IRQ checks!\n";
    return 0;
}
