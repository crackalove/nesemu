#include "test_framework.hpp"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include "nes/cpu.hpp"

namespace {

using nes::Cpu;

class MockBus final : public nes::CpuBus {
public:
    std::array<uint8_t, 65536> mem{};
    uint64_t ticks = 0;
    bool irq = false;
    bool nmi = false;

    // Bus trace for dummy-read tests.
    std::vector<uint16_t> reads;
    std::vector<uint16_t> writes;

    // Optional single-shot triggers used to assert IRQ/NMI during an instruction.
    bool trigger_irq_read_enabled = false;
    uint16_t trigger_irq_read = 0;
    bool trigger_nmi_read_enabled = false;
    uint16_t trigger_nmi_read = 0;
    bool trigger_nmi_write_enabled = false;
    uint16_t trigger_nmi_write = 0;

    uint8_t read(uint16_t address) override {
        ++ticks;
        reads.push_back(address);
        if (trigger_irq_read_enabled && address == trigger_irq_read) {
            trigger_irq_read_enabled = false;
            irq = true;
        }
        if (trigger_nmi_read_enabled && address == trigger_nmi_read) {
            trigger_nmi_read_enabled = false;
            nmi = true;
        }
        return mem[address];
    }

    void write(uint16_t address, uint8_t value) override {
        ++ticks;
        writes.push_back(address);
        if (trigger_nmi_write_enabled && address == trigger_nmi_write) {
            trigger_nmi_write_enabled = false;
            nmi = true;
        }
        mem[address] = value;
    }

    void idle() override {
        ++ticks;
    }

    bool irq_line() const override { return irq; }
    bool nmi_pending() const override { return nmi; }
    void clear_nmi() override { nmi = false; }
};

struct CpuFixture {
    MockBus bus;
    Cpu cpu;

    CpuFixture() : cpu(bus) {}

    void reset(uint16_t start = 0x8000) {
        bus.mem.fill(0);
        bus.ticks = 0;
        bus.irq = false;
        bus.nmi = false;
        bus.reads.clear();
        bus.writes.clear();
        bus.trigger_irq_read_enabled = false;
        bus.trigger_nmi_read_enabled = false;
        bus.trigger_nmi_write_enabled = false;
        bus.mem[0xFFFC] = static_cast<uint8_t>(start & 0x00FFu);
        bus.mem[0xFFFD] = static_cast<uint8_t>((start >> 8) & 0x00FFu);
        cpu.power_on();
        bus.ticks = 0; // ignore reset sequence bus ticks
        bus.reads.clear();
        bus.writes.clear();
    }

    void load(uint16_t address, std::initializer_list<uint8_t> bytes) {
        size_t offset = 0;
        for (uint8_t value : bytes) {
            bus.mem[static_cast<uint16_t>(address + offset)] = value;
            ++offset;
        }
    }

    void vector(uint16_t address, uint16_t target) {
        bus.mem[address] = static_cast<uint8_t>(target & 0x00FFu);
        bus.mem[static_cast<uint16_t>(address + 1u)] = static_cast<uint8_t>((target >> 8) & 0x00FFu);
    }

    uint32_t step() { return cpu.step(); }
};

bool flag(const Cpu& cpu, uint8_t mask) {
    return (cpu.status() & mask) != 0;
}

// Independent 6502 base-cycle oracle (0 = unofficial opcode). Kept separate
// from the production opcode table so mapping/cycle mistakes cannot validate
// themselves.
constexpr std::array<uint8_t, 256> kOfficialCycles = {
    // 00-0F
    7, 6, 0, 0, 0, 3, 5, 0, 3, 2, 2, 0, 0, 4, 6, 0,
    // 10-1F
    2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
    // 20-2F
    6, 6, 0, 0, 3, 3, 5, 0, 4, 2, 2, 0, 4, 4, 6, 0,
    // 30-3F
    2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
    // 40-4F
    6, 6, 0, 0, 0, 3, 5, 0, 3, 2, 2, 0, 3, 4, 6, 0,
    // 50-5F
    2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
    // 60-6F
    6, 6, 0, 0, 0, 3, 5, 0, 4, 2, 2, 0, 5, 4, 6, 0,
    // 70-7F
    2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
    // 80-8F
    0, 6, 0, 0, 3, 3, 3, 0, 2, 0, 2, 0, 4, 4, 4, 0,
    // 90-9F
    2, 6, 0, 0, 4, 4, 4, 0, 2, 5, 2, 0, 0, 5, 0, 0,
    // A0-AF
    2, 6, 2, 0, 3, 3, 3, 0, 2, 2, 2, 0, 4, 4, 4, 0,
    // B0-BF
    2, 5, 0, 0, 4, 4, 4, 0, 2, 4, 2, 0, 4, 4, 4, 0,
    // C0-CF
    2, 6, 0, 0, 3, 3, 5, 0, 2, 2, 2, 0, 4, 4, 6, 0,
    // D0-DF
    2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
    // E0-EF
    2, 6, 0, 0, 3, 3, 5, 0, 2, 2, 2, 0, 4, 4, 6, 0,
    // F0-FF
    2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
};

} // namespace

TEST(CPU_OfficialOpcodeTable) {
    int official = 0;
    for (unsigned op = 0; op < 256u; ++op) {
        const uint8_t opcode = static_cast<uint8_t>(op);
        const bool expected_official = kOfficialCycles[op] != 0;
        CHECK_EQ(Cpu::is_official_opcode(opcode), expected_official);
        if (expected_official) {
            ++official;
            CHECK_EQ(Cpu::base_cycles(opcode), kOfficialCycles[op]);
        }
    }
    CHECK_EQ(official, 151);

    CHECK(Cpu::is_official_opcode(0x00)); // BRK
    CHECK(Cpu::is_official_opcode(0xEA)); // NOP
    CHECK(Cpu::is_official_opcode(0x6C)); // JMP (ind)
    CHECK(!Cpu::is_official_opcode(0x02));
    CHECK(!Cpu::is_official_opcode(0x80)); // stable undocumented NOP
    CHECK(!Cpu::is_official_opcode(0xFF));
    CHECK_EQ(Cpu::base_cycles(0xEA), 2);
    CHECK_EQ(Cpu::base_cycles(0x20), 6); // JSR
    CHECK_EQ(Cpu::base_cycles(0x6C), 5); // JMP (ind)
}

TEST(CPU_ResetState) {
    CpuFixture f;
    f.reset(0x8123);
    CHECK_EQ(f.cpu.pc(), 0x8123);
    CHECK_EQ(f.cpu.sp(), 0xFD);
    CHECK_EQ(f.cpu.a(), 0);
    CHECK_EQ(f.cpu.x(), 0);
    CHECK_EQ(f.cpu.y(), 0);
    CHECK(flag(f.cpu, Cpu::kFlagI));
    CHECK(flag(f.cpu, Cpu::kFlagU));
    CHECK(!flag(f.cpu, Cpu::kFlagB));
    CHECK_EQ(static_cast<unsigned>(f.cpu.status() & (Cpu::kFlagI | Cpu::kFlagU)),
             static_cast<unsigned>(Cpu::kFlagI | Cpu::kFlagU));
}

TEST(CPU_HardwareResetPreservesState) {
    CpuFixture f;
    f.reset(0x0200);
    f.load(0x0200, {
        0xA2, 0x80,       // LDX #$80
        0x9A,             // TXS -> SP=$80
        0xA9, 0x42,       // LDA #$42
        0xA0, 0x24,       // LDY #$24
        0x85, 0x10,       // STA $10
    });
    f.step(); f.step(); f.step(); f.step(); f.step();
    CHECK_EQ(f.cpu.sp(), 0x80);
    CHECK_EQ(f.cpu.a(), 0x42);
    CHECK_EQ(f.cpu.x(), 0x80);
    CHECK_EQ(f.cpu.y(), 0x24);
    CHECK_EQ(f.bus.mem[0x0010], 0x42);

    f.vector(0xFFFC, 0x9000);
    f.bus.ticks = 0;
    f.bus.reads.clear();
    f.bus.writes.clear();
    f.cpu.reset();

    // Hardware reset: 7 cycles, three stack reads (SP -= 3, no writes), vector fetch.
    CHECK_EQ(f.bus.ticks, 7u);
    CHECK_EQ(f.cpu.sp(), 0x7D);
    CHECK_EQ(f.cpu.pc(), 0x9000);
    CHECK_EQ(f.cpu.a(), 0x42);
    CHECK_EQ(f.cpu.x(), 0x80);
    CHECK_EQ(f.cpu.y(), 0x24);
    CHECK_EQ(f.bus.mem[0x0010], 0x42);
    CHECK(flag(f.cpu, Cpu::kFlagI));
    CHECK(f.bus.writes.empty());
    REQUIRE(f.bus.reads.size() == 7u);
    CHECK_EQ(f.bus.reads[2], 0x0180u);
    CHECK_EQ(f.bus.reads[3], 0x017Fu);
    CHECK_EQ(f.bus.reads[4], 0x017Eu);
    CHECK_EQ(f.bus.reads[5], 0xFFFCu);
    CHECK_EQ(f.bus.reads[6], 0xFFFDu);
}

TEST(CPU_LoadStoreZeroPageAndAbsolute) {
    CpuFixture f;
    f.reset(0x0200);
    f.load(0x0200, {
        0xA9, 0x42,       // LDA #$42
        0x85, 0x10,       // STA $10
        0xA9, 0x00,       // LDA #$00
        0xA5, 0x10,       // LDA $10
        0xA2, 0x81,       // LDX #$81
        0xA0, 0x7F,       // LDY #$7F
        0x86, 0x11,       // STX $11
        0x84, 0x12,       // STY $12
        0xA6, 0x12,       // LDX $12
        0xA4, 0x10,       // LDY $10
    });

    CHECK_EQ(f.step(), 2); CHECK_EQ(f.cpu.a(), 0x42);
    CHECK_EQ(f.step(), 3); CHECK_EQ(f.bus.mem[0x0010], 0x42);
    CHECK_EQ(f.step(), 2); CHECK(flag(f.cpu, Cpu::kFlagZ));
    CHECK_EQ(f.step(), 3); CHECK_EQ(f.cpu.a(), 0x42);
    CHECK_EQ(f.step(), 2); CHECK_EQ(f.cpu.x(), 0x81); CHECK(flag(f.cpu, Cpu::kFlagN));
    CHECK_EQ(f.step(), 2); CHECK_EQ(f.cpu.y(), 0x7F);
    CHECK_EQ(f.step(), 3); CHECK_EQ(f.bus.mem[0x0011], 0x81);
    CHECK_EQ(f.step(), 3); CHECK_EQ(f.bus.mem[0x0012], 0x7F);
    CHECK_EQ(f.step(), 3); CHECK_EQ(f.cpu.x(), 0x7F);
    CHECK_EQ(f.step(), 3); CHECK_EQ(f.cpu.y(), 0x42);

    // Zero-page indexed addressing wraps inside page zero.
    f.reset(0x0200);
    f.bus.mem[0x0001] = 0x77;
    f.bus.mem[0x0002] = 0x88;
    f.load(0x0200, {
        0xA2, 0xFF,       // LDX #$FF
        0xA0, 0xF0,       // LDY #$F0
        0xB5, 0x02,       // LDA $02,X -> $01
        0x95, 0x13,       // STA $13,X -> $12
        0xB6, 0x12,       // LDX $12,Y -> $02
        0x96, 0x00,       // STX $00,Y -> $F0
        0x94, 0xFF,       // STY $FF,X -> $FE
    });
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.cpu.a(), 0x77);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.bus.mem[0x0012], 0x77);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.cpu.x(), 0x88);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.bus.mem[0x00F0], 0x88);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.bus.mem[0x0087], 0xF0); // X is now $88: $FF+$88 wraps to $87

    // Absolute indexed addressing, including page-cross timing and store timing.
    f.reset(0x0200);
    f.bus.mem[0x1201] = 0x33;
    f.bus.mem[0x1202] = 0x55;
    f.bus.mem[0x1300] = 0x5A;
    f.load(0x0200, {
        0xA2, 0x01,       // LDX #1
        0xA0, 0x02,       // LDY #2
        0xBD, 0xFF, 0x12, // LDA $12FF,X -> $1300 (page cross, 5 cycles)
        0xBD, 0x00, 0x12, // LDA $1200,X -> $1201 (no cross, 4 cycles)
        0xB9, 0x00, 0x12, // LDA $1200,Y -> $1202 (no cross, 4 cycles)
        0x9D, 0xFF, 0x12, // STA $12FF,X -> $1300 (always 5 cycles)
        0x99, 0x00, 0x12, // STA $1200,Y -> $1202 (always 5 cycles)
        0xBE, 0x00, 0x12, // LDX $1200,Y -> $1202 (no cross, 4 cycles)
    });
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.cpu.a(), 0x5A);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.cpu.a(), 0x33);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.cpu.a(), 0x55);
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.bus.mem[0x1300], 0x55);
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.bus.mem[0x1202], 0x55);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.cpu.x(), 0x55);
}

TEST(CPU_IndexedIndirectAndIndirectIndexed) {
    CpuFixture f;
    f.reset(0x0400);
    f.bus.mem[0x0014] = 0x00;
    f.bus.mem[0x0015] = 0x03;
    f.bus.mem[0x0300] = 0x5A;
    f.bus.mem[0x0020] = 0xF0;
    f.bus.mem[0x0021] = 0x02;
    f.bus.mem[0x02F0] = 0x88;
    f.bus.mem[0x0310] = 0x77;
    f.load(0x0400, {
        0xA2, 0x04,       // LDX #4
        0xA0, 0x20,       // LDY #$20
        0xA1, 0x10,       // LDA ($10,X) -> $0300
        0xB1, 0x20,       // LDA ($20),Y -> $0310 (page cross)
        0x91, 0x20,       // STA ($20),Y -> $0310 (always 6)

        0xA0, 0x00,       // LDY #0
        0xB1, 0x20,       // LDA ($20),Y -> $02F0 (no cross, 5 cycles)
        0x91, 0x20,       // STA ($20),Y -> $02F0 (always 6)
    });
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 6); CHECK_EQ(f.cpu.a(), 0x5A);
    CHECK_EQ(f.step(), 6); CHECK_EQ(f.cpu.a(), 0x77);
    CHECK_EQ(f.step(), 6); CHECK_EQ(f.bus.mem[0x0310], 0x77);
    CHECK_EQ(f.step(), 2); CHECK_EQ(f.cpu.y(), 0);
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.cpu.a(), 0x88);
    CHECK_EQ(f.step(), 6); CHECK_EQ(f.bus.mem[0x02F0], 0x88);

    // NMOS JMP (indirect) page-wrap bug.
    f.reset(0x0400);
    f.bus.mem[0x02FF] = 0x34;
    f.bus.mem[0x0200] = 0x12;
    f.bus.mem[0x0300] = 0xAB; // must be ignored
    f.load(0x0400, {0x6C, 0xFF, 0x02}); // JMP ($02FF)
    CHECK_EQ(f.step(), 5);
    CHECK_EQ(f.cpu.pc(), 0x1234);
}

TEST(CPU_ArithmeticCarryOverflowAndDecimalFlag) {
    CpuFixture f;

    // 0x50 + 0x50 = 0xA0: signed overflow, no carry, negative.
    f.reset(0x0200);
    f.load(0x0200, {0x18, 0xA9, 0x50, 0x69, 0x50}); // CLC; LDA #$50; ADC #$50
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0xA0);
    CHECK(!flag(f.cpu, Cpu::kFlagC));
    CHECK(flag(f.cpu, Cpu::kFlagV));
    CHECK(flag(f.cpu, Cpu::kFlagN));
    CHECK(!flag(f.cpu, Cpu::kFlagZ));

    // 0xFF + 1 = 0x00 with carry and zero.
    f.reset(0x0200);
    f.load(0x0200, {0x18, 0xA9, 0xFF, 0x69, 0x01});
    f.step(); f.step();
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x00);
    CHECK(flag(f.cpu, Cpu::kFlagC));
    CHECK(flag(f.cpu, Cpu::kFlagZ));
    CHECK(!flag(f.cpu, Cpu::kFlagN));
    CHECK(!flag(f.cpu, Cpu::kFlagV));

    // 0x00 - 1 = 0xFF with borrow (C=0).
    f.reset(0x0200);
    f.load(0x0200, {0x38, 0xA9, 0x00, 0xE9, 0x01}); // SEC; LDA #0; SBC #1
    f.step(); f.step();
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0xFF);
    CHECK(!flag(f.cpu, Cpu::kFlagC));
    CHECK(flag(f.cpu, Cpu::kFlagN));
    CHECK(!flag(f.cpu, Cpu::kFlagV));

    // 0x80 - 1 = 0x7F: signed overflow (negative minus positive = positive).
    f.reset(0x0200);
    f.load(0x0200, {0x38, 0xA9, 0x80, 0xE9, 0x01});
    f.step(); f.step();
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x7F);
    CHECK(flag(f.cpu, Cpu::kFlagC));
    CHECK(flag(f.cpu, Cpu::kFlagV));
    CHECK(!flag(f.cpu, Cpu::kFlagN));

    // 0x7F + 0 + 1 = 0x80: overflow from carry-in.
    f.reset(0x0200);
    f.load(0x0200, {0x38, 0xA9, 0x7F, 0x69, 0x00});
    f.step(); f.step();
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x80);
    CHECK(!flag(f.cpu, Cpu::kFlagC));
    CHECK(flag(f.cpu, Cpu::kFlagV));
    CHECK(flag(f.cpu, Cpu::kFlagN));

    // 0x80 + 0x80 = 0x00 carry, overflow and zero.
    f.reset(0x0200);
    f.load(0x0200, {0x18, 0xA9, 0x80, 0x69, 0x80});
    f.step(); f.step();
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x00);
    CHECK(flag(f.cpu, Cpu::kFlagC));
    CHECK(flag(f.cpu, Cpu::kFlagV));
    CHECK(flag(f.cpu, Cpu::kFlagZ));
    CHECK(!flag(f.cpu, Cpu::kFlagN));

    // Decimal flag is stored but ignored by ADC/SBC on the 2A03.
    f.reset(0x0200);
    f.load(0x0200, {0xF8, 0x18, 0xA9, 0x09, 0x69, 0x01}); // SED; CLC; LDA #9; ADC #1
    CHECK_EQ(f.step(), 2); CHECK(flag(f.cpu, Cpu::kFlagD));
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x0A); // would be 0x10 in BCD mode
    CHECK(flag(f.cpu, Cpu::kFlagD));
    CHECK(!flag(f.cpu, Cpu::kFlagC));

    f.reset(0x0200);
    f.load(0x0200, {0xF8, 0x38, 0xA9, 0x10, 0xE9, 0x01}); // SED; SEC; LDA #$10; SBC #1
    f.step(); f.step(); f.step();
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x0F); // would be 0x09 in BCD mode
    CHECK(flag(f.cpu, Cpu::kFlagC));
    CHECK(flag(f.cpu, Cpu::kFlagD));

    f.reset(0x0200);
    f.load(0x0200, {0xD8}); // CLD
    f.step();
    CHECK(!flag(f.cpu, Cpu::kFlagD));
}

TEST(CPU_CompareLogicAndBit) {
    CpuFixture f;
    f.reset(0x0200);
    f.bus.mem[0x0030] = 0xC0;
    f.load(0x0200, {
        0xA9, 0x40,       // LDA #$40
        0xC9, 0x40,       // CMP #$40 -> equal
        0xC9, 0x41,       // CMP #$41 -> less
        0xC9, 0x3F,       // CMP #$3F -> greater
        0xA2, 0x10,       // LDX #$10
        0xE0, 0x20,       // CPX #$20 -> less
        0xA0, 0x20,       // LDY #$20
        0xC0, 0x20,       // CPY #$20 -> equal
        0xA9, 0x01,       // LDA #$01
        0x24, 0x30,       // BIT $30 -> Z=1, N=1, V=1
        0xA9, 0x80,       // LDA #$80
        0x2C, 0x30, 0x00, // BIT $0030 -> Z=0, N=1, V=1
        0x29, 0x0F,       // AND #$0F -> 0
        0x09, 0x80,       // ORA #$80 -> $80
        0x49, 0xFF,       // EOR #$FF -> $7F
    });
    f.step(); CHECK_EQ(f.cpu.a(), 0x40);
    f.step(); CHECK(flag(f.cpu, Cpu::kFlagC)); CHECK(flag(f.cpu, Cpu::kFlagZ)); CHECK(!flag(f.cpu, Cpu::kFlagN)); CHECK_EQ(f.cpu.a(), 0x40);
    f.step(); CHECK(!flag(f.cpu, Cpu::kFlagC)); CHECK(!flag(f.cpu, Cpu::kFlagZ)); CHECK(flag(f.cpu, Cpu::kFlagN));
    f.step(); CHECK(flag(f.cpu, Cpu::kFlagC)); CHECK(!flag(f.cpu, Cpu::kFlagZ)); CHECK(!flag(f.cpu, Cpu::kFlagN));
    f.step(); f.step();
    CHECK(!flag(f.cpu, Cpu::kFlagC)); CHECK(flag(f.cpu, Cpu::kFlagN));
    f.step(); f.step();
    CHECK(flag(f.cpu, Cpu::kFlagC)); CHECK(flag(f.cpu, Cpu::kFlagZ));
    f.step();
    f.step(); // BIT $30
    CHECK(flag(f.cpu, Cpu::kFlagZ)); CHECK(flag(f.cpu, Cpu::kFlagN)); CHECK(flag(f.cpu, Cpu::kFlagV));
    CHECK_EQ(f.cpu.a(), 0x01);
    f.step(); // LDA #$80
    f.step(); // BIT $0030
    CHECK(!flag(f.cpu, Cpu::kFlagZ)); CHECK(flag(f.cpu, Cpu::kFlagN)); CHECK(flag(f.cpu, Cpu::kFlagV));
    f.step(); CHECK_EQ(f.cpu.a(), 0x00); CHECK(flag(f.cpu, Cpu::kFlagZ));
    f.step(); CHECK_EQ(f.cpu.a(), 0x80); CHECK(flag(f.cpu, Cpu::kFlagN));
    f.step(); CHECK_EQ(f.cpu.a(), 0x7F); CHECK(!flag(f.cpu, Cpu::kFlagN)); CHECK(!flag(f.cpu, Cpu::kFlagZ));
}

TEST(CPU_StackPhaPlaPhpPlp) {
    CpuFixture f;
    f.reset(0x0200);
    f.load(0x0200, {
        0xA2, 0xFF, // LDX #$FF
        0x9A,       // TXS
        0xA9, 0xAB, // LDA #$AB
        0x48,       // PHA
        0xA9, 0x00, // LDA #$00
        0x68,       // PLA
    });
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2); CHECK_EQ(f.cpu.sp(), 0xFF);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 3); CHECK_EQ(f.cpu.sp(), 0xFE); CHECK_EQ(f.bus.mem[0x01FF], 0xAB);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 4); CHECK_EQ(f.cpu.a(), 0xAB); CHECK_EQ(f.cpu.sp(), 0xFF); CHECK(flag(f.cpu, Cpu::kFlagN));

    // PHP pushes B=1 and U=1; PLP restores C/D/I but keeps internal B clear.
    f.reset(0x0200);
    f.load(0x0200, {
        0xA2, 0xFF, // LDX #$FF
        0x9A,       // TXS
        0x38,       // SEC
        0xF8,       // SED
        0x08,       // PHP
        0x18,       // CLC
        0xD8,       // CLD
        0x28,       // PLP
    });
    f.step(); f.step(); f.step(); f.step();
    CHECK_EQ(f.step(), 3);
    CHECK_EQ(f.cpu.sp(), 0xFE);
    CHECK_EQ(f.bus.mem[0x01FF], 0xBD); // N|B|U|D|I|C (LDX #$FF set N), Z/V clear
    CHECK_EQ(f.step(), 2); CHECK(!flag(f.cpu, Cpu::kFlagC));
    CHECK_EQ(f.step(), 2); CHECK(!flag(f.cpu, Cpu::kFlagD));
    CHECK_EQ(f.step(), 4);
    CHECK_EQ(f.cpu.sp(), 0xFF);
    CHECK(flag(f.cpu, Cpu::kFlagC));
    CHECK(flag(f.cpu, Cpu::kFlagD));
    CHECK(flag(f.cpu, Cpu::kFlagI));
    CHECK(flag(f.cpu, Cpu::kFlagU));
    CHECK(!flag(f.cpu, Cpu::kFlagB)); // B is not a real internal flag
}

TEST(CPU_ShiftsRotatesAndReadModifyWrite) {
    CpuFixture f;
    f.reset(0x0200);
    f.load(0x0200, {
        0xA9, 0x81, // LDA #$81
        0x0A,       // ASL A
        0x4A,       // LSR A
        0x38,       // SEC
        0x2A,       // ROL A
        0xA9, 0x01, // LDA #$01
        0x38,       // SEC
        0x6A,       // ROR A
    });
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x02); CHECK(flag(f.cpu, Cpu::kFlagC)); CHECK(!flag(f.cpu, Cpu::kFlagN));
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x01); CHECK(!flag(f.cpu, Cpu::kFlagC));
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x03); CHECK(!flag(f.cpu, Cpu::kFlagC));
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x80); CHECK(flag(f.cpu, Cpu::kFlagC)); CHECK(flag(f.cpu, Cpu::kFlagN));

    f.reset(0x0200);
    f.bus.mem[0x0020] = 0x3F;
    f.bus.mem[0x0300] = 0x10;
    f.load(0x0200, {
        0xE6, 0x20,       // INC $20
        0xC6, 0x20,       // DEC $20
        0x06, 0x20,       // ASL $20
        0x46, 0x20,       // LSR $20
        0x38,             // SEC
        0x66, 0x20,       // ROR $20
        0xA2, 0x02,       // LDX #2
        0xFE, 0xFE, 0x02, // INC $02FE,X -> $0300
    });
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.bus.mem[0x0020], 0x40);
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.bus.mem[0x0020], 0x3F);
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.bus.mem[0x0020], 0x7E); CHECK(!flag(f.cpu, Cpu::kFlagC));
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.bus.mem[0x0020], 0x3F); CHECK(!flag(f.cpu, Cpu::kFlagC));
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 5); CHECK_EQ(f.bus.mem[0x0020], 0x9F); CHECK(flag(f.cpu, Cpu::kFlagC)); CHECK(flag(f.cpu, Cpu::kFlagN));
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 7); CHECK_EQ(f.bus.mem[0x0300], 0x11);
}

TEST(CPU_BranchesSubroutinesAndTiming) {
    CpuFixture f;
    f.reset(0x0200);
    f.load(0x0200, {
        0x18,       // CLC
        0xA2, 0x00, // LDX #0
        0xE8,       // INX        <- loop at $0203
        0xE0, 0x0A, // CPX #10
        0xD0, 0xFB, // BNE $0203 (-5)
    });
    uint32_t total = 0;
    total += f.step(); // CLC
    total += f.step(); // LDX
    CHECK_EQ(total, 4);
    for (int i = 0; i < 10; ++i) {
        total += f.step(); // INX
        total += f.step(); // CPX
        total += f.step(); // BNE
    }
    CHECK_EQ(f.cpu.x(), 10);
    CHECK_EQ(total, 73); // 4 + 9*(2+2+3) + (2+2+2)
    CHECK_EQ(f.cpu.pc(), 0x0208);

    // Branch taken across a page boundary: 2 (base) + 1 (taken) + 1 (page cross).
    f.reset(0x80FB);
    f.load(0x80FB, {
        0xA9, 0x01, // LDA #$01 at $80FB-$80FC: Z=0, N=0
        0xD0, 0x01, // BNE +1 at $80FD-$80FE: PC after operand $80FF -> target $8100
    });
    f.bus.mem[0x8100] = 0xEA;
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 4);
    CHECK_EQ(f.cpu.pc(), 0x8100);
    CHECK_EQ(f.step(), 2);

    // Same-page taken branch and not-taken branch.
    f.reset(0x0200);
    f.load(0x0200, {
        0xA9, 0x01, // LDA #1 -> Z=0
        0xD0, 0x02, // BNE +2 -> target $0206, same page, 3 cycles
        0xEA, 0xEA, // skipped bytes
        0xEA,       // target
        0xA9, 0x00, // LDA #0 -> Z=1
        0xD0, 0x02, // BNE not taken, 2 cycles
        0xEA, 0xEA,
    });
    f.step();
    CHECK_EQ(f.step(), 3);
    CHECK_EQ(f.cpu.pc(), 0x0206);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.pc(), 0x020B);

    // JSR pushes address of the last JSR byte; RTS adds one and returns to JSR+3.
    f.reset(0x0200);
    f.load(0x0200, {
        0x20, 0x10, 0x02, // JSR $0210
        0xA9, 0x55,       // LDA #$55 at $0203
    });
    f.load(0x0210, {
        0xE8, // INX
        0x60, // RTS
    });
    CHECK_EQ(f.step(), 6);
    CHECK_EQ(f.cpu.pc(), 0x0210);
    CHECK_EQ(f.cpu.sp(), 0xFB);
    CHECK_EQ(f.bus.mem[0x01FD], 0x02);
    CHECK_EQ(f.bus.mem[0x01FC], 0x02);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.x(), 1);
    CHECK_EQ(f.step(), 6);
    CHECK_EQ(f.cpu.pc(), 0x0203);
    CHECK_EQ(f.cpu.sp(), 0xFD);
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.a(), 0x55);
}

TEST(CPU_BrkRtiAndIrqNmi) {
    // BRK: 7 cycles, skips padding byte, pushes PC+2 with B set, sets I.
    {
        CpuFixture f;
        f.reset(0x8000);
        f.vector(0xFFFE, 0x9000);
        f.load(0x8000, {0x58, 0x00, 0xEA, 0xEA}); // CLI; BRK (padding at $8002); NOP at $8003
        f.load(0x9000, {0xE8, 0x40});             // INX; RTI
        CHECK_EQ(f.step(), 2); // CLI
        CHECK(!flag(f.cpu, Cpu::kFlagI));
        CHECK_EQ(f.step(), 7); // BRK
        CHECK_EQ(f.cpu.pc(), 0x9000);
        CHECK_EQ(f.cpu.sp(), 0xFA);
        CHECK_EQ(f.bus.mem[0x01FD], 0x80);
        CHECK_EQ(f.bus.mem[0x01FC], 0x03);
        CHECK_EQ(static_cast<unsigned>(f.bus.mem[0x01FB] & (Cpu::kFlagB | Cpu::kFlagU)),
                 static_cast<unsigned>(Cpu::kFlagB | Cpu::kFlagU));
        CHECK((f.bus.mem[0x01FB] & Cpu::kFlagI) == 0);
        CHECK(flag(f.cpu, Cpu::kFlagI));
        CHECK_EQ(f.step(), 2); // INX
        CHECK_EQ(f.cpu.x(), 1);
        CHECK_EQ(f.step(), 6); // RTI
        CHECK_EQ(f.cpu.pc(), 0x8003);
        CHECK_EQ(f.cpu.sp(), 0xFD);
        CHECK(!flag(f.cpu, Cpu::kFlagI));
        CHECK(!flag(f.cpu, Cpu::kFlagB));
    }

    // CLI enables IRQ polling only after the next instruction: the I-flag change
    // is too late for CLI's own poll point (one-instruction delay).
    {
        CpuFixture f;
        f.reset(0x8000);
        f.vector(0xFFFE, 0x9000);
        f.load(0x8000, {0xEA, 0x58, 0xEA, 0xEA}); // NOP; CLI; NOP; NOP
        f.load(0x9000, {0xE8, 0x40});             // INX; RTI
        f.bus.irq = true;
        CHECK_EQ(f.step(), 2); // masked IRQ ignored, NOP at $8000 executes
        CHECK_EQ(f.cpu.pc(), 0x8001);
        f.bus.irq = false;
        CHECK_EQ(f.step(), 2); // CLI executes; its poll still saw I=1
        CHECK_EQ(f.cpu.pc(), 0x8002);
        CHECK(!flag(f.cpu, Cpu::kFlagI));
        f.bus.irq = true;
        CHECK_EQ(f.step(), 2); // one more instruction executes before IRQ is recognized
        CHECK_EQ(f.cpu.pc(), 0x8003);
        CHECK_EQ(f.step(), 7); // IRQ taken
        CHECK_EQ(f.cpu.pc(), 0x9000);
        CHECK_EQ(f.cpu.sp(), 0xFA);
        CHECK_EQ(f.bus.mem[0x01FD], 0x80);
        CHECK_EQ(f.bus.mem[0x01FC], 0x03);
        CHECK_EQ(static_cast<unsigned>(f.bus.mem[0x01FB] & (Cpu::kFlagB | Cpu::kFlagU)),
                 static_cast<unsigned>(Cpu::kFlagU)); // B clear in hardware interrupt frame
        CHECK(flag(f.cpu, Cpu::kFlagI));
        f.bus.irq = false;
        CHECK_EQ(f.step(), 2); // INX
        CHECK_EQ(f.cpu.x(), 1);
        CHECK_EQ(f.step(), 6); // RTI
        CHECK_EQ(f.cpu.pc(), 0x8003);
        CHECK_EQ(f.cpu.sp(), 0xFD);
        CHECK(!flag(f.cpu, Cpu::kFlagI));
        CHECK_EQ(f.step(), 2); // NOP at $8003
        CHECK_EQ(f.cpu.pc(), 0x8004);
    }

    // SEI also delays its I-flag change: an IRQ that asserts during SEI (while
    // I is still 0 at the poll point) is serviced immediately after SEI.
    {
        CpuFixture f;
        f.reset(0x8000);
        f.vector(0xFFFE, 0x9000);
        f.load(0x8000, {0x58, 0xEA, 0x78, 0xEA}); // CLI; NOP; SEI; NOP
        f.load(0x9000, {0xE8, 0x40});             // INX; RTI
        CHECK_EQ(f.step(), 2); // CLI (I=0, delayed poll)
        CHECK_EQ(f.step(), 2); // NOP -> next poll sees I=0
        CHECK_EQ(f.cpu.pc(), 0x8002);
        f.bus.trigger_irq_read_enabled = true;
        f.bus.trigger_irq_read = 0x8002; // IRQ line asserts during SEI's opcode fetch
        CHECK_EQ(f.step(), 2); // SEI executes, sets I=1
        CHECK(flag(f.cpu, Cpu::kFlagI));
        CHECK_EQ(f.cpu.pc(), 0x8003);
        CHECK_EQ(f.step(), 7); // poll used old I=0 -> IRQ still taken after SEI
        CHECK_EQ(f.cpu.pc(), 0x9000);
        CHECK_EQ(f.bus.mem[0x01FD], 0x80);
        CHECK_EQ(f.bus.mem[0x01FC], 0x03);
        f.bus.irq = false;
        CHECK_EQ(f.step(), 2); // INX
        CHECK_EQ(f.step(), 6); // RTI restores the pushed I=1; no delay for RTI itself
        CHECK_EQ(f.cpu.pc(), 0x8003);
        CHECK(flag(f.cpu, Cpu::kFlagI));
    }

    // NMI has priority over IRQ, clears the latched NMI, and pushes B=0.
    {
        CpuFixture f;
        f.reset(0x8000);
        f.vector(0xFFFA, 0xA000);
        f.vector(0xFFFE, 0x9000);
        f.load(0x8000, {0x58, 0xEA}); // CLI; NOP
        f.load(0xA000, {0xE8, 0x40}); // INX; RTI
        f.load(0x9000, {0xC8, 0x40}); // INY; RTI (must not run)
        CHECK_EQ(f.step(), 2); // CLI
        f.bus.irq = true;
        f.bus.nmi = true;
        CHECK_EQ(f.step(), 7);
        CHECK_EQ(f.cpu.pc(), 0xA000);
        CHECK(!f.bus.nmi); // cleared on acknowledge
        CHECK(f.bus.irq);  // pending IRQ remains
        CHECK_EQ(f.bus.mem[0x01FB] & Cpu::kFlagB, 0);
        CHECK_EQ(static_cast<unsigned>(f.bus.mem[0x01FB] & Cpu::kFlagU),
                 static_cast<unsigned>(Cpu::kFlagU));
        CHECK_EQ(f.bus.mem[0x01FD], 0x80);
        CHECK_EQ(f.bus.mem[0x01FC], 0x01);
        CHECK(flag(f.cpu, Cpu::kFlagI));
        f.bus.irq = false;
        CHECK_EQ(f.step(), 2); // INX
        CHECK_EQ(f.cpu.x(), 1);
        CHECK_EQ(f.step(), 6); // RTI
        CHECK_EQ(f.cpu.pc(), 0x8001);
        CHECK_EQ(f.cpu.y(), 0);
        CHECK_EQ(f.cpu.sp(), 0xFD);
        CHECK(!flag(f.cpu, Cpu::kFlagI));
    }
}

TEST(CPU_NmiHijacksBrkAndIrqVectorFetch) {
    // NMI asserted during BRK before the vector fetch redirects entry to the
    // NMI vector while keeping BRK's stack frame (B=1, PC+2).
    {
        CpuFixture f;
        f.reset(0x8000);
        f.vector(0xFFFA, 0xA000);
        f.vector(0xFFFE, 0x9000);
        f.load(0x8000, {0x00, 0xEA}); // BRK; padding
        f.bus.trigger_nmi_write_enabled = true;
        f.bus.trigger_nmi_write = 0x01FD; // first PCH push asserts NMI
        CHECK_EQ(f.step(), 7);
        CHECK_EQ(f.cpu.pc(), 0xA000);
        CHECK(!f.bus.nmi); // consumed by hijack
        CHECK_EQ(f.cpu.sp(), 0xFA);
        CHECK_EQ(f.bus.mem[0x01FD], 0x80);
        CHECK_EQ(f.bus.mem[0x01FC], 0x02); // BRK pushed PC+2
        CHECK_EQ(static_cast<unsigned>(f.bus.mem[0x01FB] & (Cpu::kFlagB | Cpu::kFlagU)),
                 static_cast<unsigned>(Cpu::kFlagB | Cpu::kFlagU));
    }

    // NMI asserted during IRQ entry before the vector fetch hijacks the IRQ
    // vector while keeping the B=0 hardware-interrupt frame.
    {
        CpuFixture f;
        f.reset(0x8000);
        f.vector(0xFFFA, 0xA000);
        f.vector(0xFFFE, 0x9000);
        f.load(0x8000, {0x58, 0xEA, 0xEA, 0xEA}); // CLI; NOP; NOP; ...
        CHECK_EQ(f.step(), 2); // CLI
        CHECK_EQ(f.step(), 2); // NOP clears the delayed poll
        CHECK_EQ(f.cpu.pc(), 0x8002);
        f.bus.irq = true;
        f.bus.trigger_nmi_read_enabled = true;
        f.bus.trigger_nmi_read = 0x8002; // first interrupt dummy read asserts NMI
        CHECK_EQ(f.step(), 7);
        CHECK_EQ(f.cpu.pc(), 0xA000);
        CHECK(!f.bus.nmi);
        CHECK(f.bus.irq);
        CHECK_EQ(f.bus.mem[0x01FB] & Cpu::kFlagB, 0);
        CHECK_EQ(static_cast<unsigned>(f.bus.mem[0x01FB] & Cpu::kFlagU),
                 static_cast<unsigned>(Cpu::kFlagU));
        CHECK_EQ(f.bus.mem[0x01FD], 0x80);
        CHECK_EQ(f.bus.mem[0x01FC], 0x02);
    }
}

TEST(CPU_DummyReadsUseRealBusCycles) {
    // LDA $20,X (zp,X): dummy read of the unindexed zero-page address $20,
    // then the actual read at $25.
    {
        CpuFixture f;
        f.reset(0x0200);
        f.load(0x0200, {0xA2, 0x05, 0xB5, 0x20});
        f.step(); // LDX #$05
        f.bus.reads.clear();
        f.bus.mem[0x0020] = 0x11;
        f.bus.mem[0x0025] = 0x77;
        CHECK_EQ(f.step(), 4);
        CHECK_EQ(f.cpu.a(), 0x77);
        REQUIRE(f.bus.reads.size() == 4u);
        CHECK_EQ(f.bus.reads[0], 0x0202u); // opcode
        CHECK_EQ(f.bus.reads[1], 0x0203u); // base operand
        CHECK_EQ(f.bus.reads[2], 0x0020u); // dummy read of base
        CHECK_EQ(f.bus.reads[3], 0x0025u); // actual read base+X
    }

    // LDA ($20,X): dummy read at $20 before reading the pointer at $25/$26.
    {
        CpuFixture f;
        f.reset(0x0200);
        f.load(0x0200, {0xA2, 0x05, 0xA1, 0x20});
        f.bus.mem[0x0025] = 0x00;
        f.bus.mem[0x0026] = 0x03;
        f.bus.mem[0x0300] = 0x99;
        f.step(); // LDX #$05
        f.bus.reads.clear();
        CHECK_EQ(f.step(), 6);
        CHECK_EQ(f.cpu.a(), 0x99);
        REQUIRE(f.bus.reads.size() == 6u);
        CHECK_EQ(f.bus.reads[0], 0x0202u); // opcode
        CHECK_EQ(f.bus.reads[1], 0x0203u); // pointer operand
        CHECK_EQ(f.bus.reads[2], 0x0020u); // dummy read of unindexed pointer
        CHECK_EQ(f.bus.reads[3], 0x0025u); // pointer low
        CHECK_EQ(f.bus.reads[4], 0x0026u); // pointer high
        CHECK_EQ(f.bus.reads[5], 0x0300u); // effective address
    }

    // Taken BNE at $1FFE with offset $82: target $1F82, wrong-page dummy read at
    // $2082 (which is a $2002 mirror on the real CPU bus).
    {
        CpuFixture f;
        f.reset(0x1FFE);
        f.bus.mem[0x1FFE] = 0xD0; // BNE
        f.bus.mem[0x1FFF] = 0x82; // -126
        f.bus.mem[0x1F82] = 0xEA;
        f.bus.reads.clear();
        CHECK_EQ(f.step(), 4);
        CHECK_EQ(f.cpu.pc(), 0x1F82);
        REQUIRE(f.bus.reads.size() == 4u);
        CHECK_EQ(f.bus.reads[0], 0x1FFEu);
        CHECK_EQ(f.bus.reads[1], 0x1FFFu);
        CHECK_EQ(f.bus.reads[2], 0x2000u); // dummy read at next instruction
        CHECK_EQ(f.bus.reads[3], 0x2082u); // page-cross fixup dummy read
    }

    // PHA: dummy read of next byte before pushing; SP/stack empty read for PLA.
    {
        CpuFixture f;
        f.reset(0x8000);
        f.load(0x8000, {0x48}); // PHA at $8000
        f.bus.reads.clear();
        f.bus.writes.clear();
        CHECK_EQ(f.step(), 3);
        REQUIRE(f.bus.reads.size() == 2u);
        CHECK_EQ(f.bus.reads[0], 0x8000u);
        CHECK_EQ(f.bus.reads[1], 0x8001u); // dummy read of PC
        REQUIRE(f.bus.writes.size() == 1u);
        CHECK_EQ(f.bus.writes[0], 0x01FDu);
    }

    // IRQ entry performs two discarded reads at PC before the stack frame pushes.
    {
        CpuFixture f;
        f.reset(0x8000);
        f.vector(0xFFFE, 0x9000);
        f.load(0x8000, {0x58, 0xEA, 0xEA}); // CLI; NOP
        f.step(); // CLI
        f.step(); // NOP
        f.bus.irq = true;
        f.bus.reads.clear();
        f.bus.writes.clear();
        CHECK_EQ(f.step(), 7);
        REQUIRE(f.bus.reads.size() == 4u);
        CHECK_EQ(f.bus.reads[0], 0x8002u);
        CHECK_EQ(f.bus.reads[1], 0x8002u);
        CHECK_EQ(f.bus.reads[2], 0xFFFEu);
        CHECK_EQ(f.bus.reads[3], 0xFFFFu);
        REQUIRE(f.bus.writes.size() == 3u);
        CHECK_EQ(f.bus.writes[0], 0x01FDu);
        CHECK_EQ(f.bus.writes[1], 0x01FCu);
        CHECK_EQ(f.bus.writes[2], 0x01FBu);
    }
}

TEST(CPU_AllOfficialOpcodesExecuteWithExpectedCycles) {
    int checked_official = 0;
    for (unsigned raw = 0; raw < 256u; ++raw) {
        const uint8_t opcode = static_cast<uint8_t>(raw);
        if (kOfficialCycles[raw] == 0) {
            continue;
        }
        ++checked_official;
        CpuFixture f;
        f.reset(0x8000);
        f.bus.mem[0x8000] = opcode;
        // Operands at $8001/$8002 are zero (BRK/IRQ vectors are zero too).
        const uint32_t cycles = f.step();

        uint8_t expected = kOfficialCycles[raw];
        // Reset status has N=0, V=0, Z=0, C=0. With operand offset 0 at $8001
        // (PC after operand = $8002), taken branches take 3 cycles, untaken 2.
        switch (opcode) {
        case 0x10: expected = 3; break; // BPL taken
        case 0x30: expected = 2; break; // BMI not taken
        case 0x50: expected = 3; break; // BVC taken
        case 0x70: expected = 2; break; // BVS not taken
        case 0x90: expected = 3; break; // BCC taken
        case 0xB0: expected = 2; break; // BCS not taken
        case 0xD0: expected = 3; break; // BNE taken
        case 0xF0: expected = 2; break; // BEQ not taken
        default: break;
        }
        CHECK_EQ(cycles, expected);
        CHECK_EQ(f.bus.ticks, static_cast<uint64_t>(cycles));
    }
    CHECK_EQ(checked_official, 151);
}

TEST(CPU_StableUndocumentedNopsAndIllegalSafety) {
    CpuFixture f;
    f.reset(0x8000);
    // 1-byte implied NOPs.
    constexpr uint8_t kImpliedNops[] = {0x1A, 0x3A, 0x5A, 0x7A, 0xDA, 0xFA};
    for (uint8_t op : kImpliedNops) {
        f.reset(0x8000);
        f.bus.mem[0x8000] = op;
        f.bus.mem[0x8001] = 0xEA;
        CHECK(!Cpu::is_official_opcode(op));
        CHECK_EQ(f.step(), 2);
        CHECK_EQ(f.cpu.pc(), 0x8001);
    }
    // Immediate NOP: consumes one operand byte.
    f.reset(0x8000);
    f.load(0x8000, {0x80, 0x42, 0xEA});
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.cpu.pc(), 0x8002);
    CHECK_EQ(f.cpu.a(), 0);
    // Zero-page NOP.
    f.reset(0x8000);
    f.load(0x8000, {0x04, 0x10, 0xEA});
    CHECK_EQ(f.step(), 3);
    CHECK_EQ(f.cpu.pc(), 0x8002);
    // Absolute NOP.
    f.reset(0x8000);
    f.load(0x8000, {0x0C, 0x34, 0x12, 0xEA});
    CHECK_EQ(f.step(), 4);
    CHECK_EQ(f.cpu.pc(), 0x8003);
    // Absolute,X NOP: 4 cycles, +1 on page crossing (dummy read).
    f.reset(0x8000);
    f.load(0x8000, {0xA2, 0xFF, 0x1C, 0x01, 0x12});
    CHECK_EQ(f.step(), 2);
    CHECK_EQ(f.step(), 5);
    CHECK_EQ(f.cpu.pc(), 0x8005);
    CHECK_EQ(f.cpu.x(), 0xFF);

    // Every remaining undocumented opcode must be harmless: no crash, bounded
    // cycles, A/X/Y/SP/P unchanged and PC advanced over the opcode/operands.
    int illegal_count = 0;
    for (unsigned raw = 0; raw < 256u; ++raw) {
        const uint8_t opcode = static_cast<uint8_t>(raw);
        if (Cpu::is_official_opcode(opcode)) {
            continue;
        }
        ++illegal_count;
        f.reset(0x8000);
        f.load(0x8000, {opcode, 0x34, 0x12});
        f.bus.mem[0xFFFE] = 0x00;
        f.bus.mem[0xFFFF] = 0x90;
        const uint8_t a_before = f.cpu.a();
        const uint8_t x_before = f.cpu.x();
        const uint8_t y_before = f.cpu.y();
        const uint8_t sp_before = f.cpu.sp();
        const uint8_t p_before = f.cpu.status();
        const uint32_t cycles = f.step();
        CHECK(cycles >= 2 && cycles <= 8);
        CHECK_EQ(f.cpu.a(), a_before);
        CHECK_EQ(f.cpu.x(), x_before);
        CHECK_EQ(f.cpu.y(), y_before);
        CHECK_EQ(f.cpu.sp(), sp_before);
        CHECK_EQ(f.cpu.status(), p_before);
        CHECK(f.cpu.pc() >= 0x8001u && f.cpu.pc() <= 0x8003u);
        CHECK_EQ(f.bus.ticks, static_cast<uint64_t>(cycles));
    }
    CHECK_EQ(illegal_count, 105);
}
