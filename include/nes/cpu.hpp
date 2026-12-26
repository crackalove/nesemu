#pragma once

#include <array>
#include <cstdint>

namespace nes {

// Abstract bus seen by the 6502 core. Every read/write/idle call represents one
// CPU cycle; the concrete Bus implementation uses that to clock the PPU.
class CpuBus {
public:
    virtual ~CpuBus() = default;

    virtual uint8_t read(uint16_t address) = 0;
    virtual void write(uint16_t address, uint8_t value) = 0;
    virtual void idle() = 0;

    // Active-low IRQ/NMI lines as seen by the CPU. NMI is edge-latched by the bus.
    virtual bool irq_line() const = 0;
    virtual bool nmi_pending() const = 0;
    virtual void clear_nmi() = 0;
};

// Ricoh 2A03 CPU core: NMOS 6502 without decimal mode.
class Cpu {
public:
    static constexpr uint8_t kFlagC = 0x01;
    static constexpr uint8_t kFlagZ = 0x02;
    static constexpr uint8_t kFlagI = 0x04;
    static constexpr uint8_t kFlagD = 0x08;
    static constexpr uint8_t kFlagB = 0x10;
    static constexpr uint8_t kFlagU = 0x20;
    static constexpr uint8_t kFlagV = 0x40;
    static constexpr uint8_t kFlagN = 0x80;

    static constexpr uint16_t kNmiVector = 0xFFFA;
    static constexpr uint16_t kResetVector = 0xFFFC;
    static constexpr uint16_t kIrqVector = 0xFFFE;

    explicit Cpu(CpuBus& bus);
    Cpu(const Cpu&) = delete;
    Cpu& operator=(const Cpu&) = delete;
    Cpu(Cpu&&) = delete;
    Cpu& operator=(Cpu&&) = delete;

    // Cold power-on: A/X/Y=0, SP=$FD after the 7-cycle reset sequence, I=1,
    // PC loaded from $FFFC/$FFFD. RAM and external state are not touched.
    void power_on();

    // Hardware reset: preserves A/X/Y and RAM, decrements SP by 3 through three
    // stack reads, sets I=1 and loads PC from $FFFC/$FFFD (7 bus cycles).
    void reset();

    // Executes exactly one instruction (or one taken interrupt). Returns the
    // number of CPU cycles issued by the core; OAM DMA extra cycles are added
    // by Bus::write and are not included in this value.
    uint32_t step();

    uint8_t a() const { return a_; }
    uint8_t x() const { return x_; }
    uint8_t y() const { return y_; }
    uint8_t sp() const { return sp_; }
    uint8_t status() const { return p_; }
    uint16_t pc() const { return pc_; }

    // Introspection helpers for tests and debugging.
    static bool is_official_opcode(uint8_t opcode);
    static uint8_t base_cycles(uint8_t opcode);

private:
    enum class AddrMode : uint8_t {
        Imp, Acc, Imm, Zp, ZpX, ZpY, Rel, Abs, AbsX, AbsY, Ind, IndX, IndY
    };

    enum class Operation : uint8_t {
        ADC, AND, ASL, BCC, BCS, BEQ, BIT, BMI, BNE, BPL, BRK, BVC, BVS,
        CLC, CLD, CLI, CLV, CMP, CPX, CPY, DEC, DEX, DEY, EOR, INC, INX, INY,
        JMP, JSR, LDA, LDX, LDY, LSR, NOP, ORA, PHA, PHP, PLA, PLP, ROL, ROR,
        RTI, RTS, SBC, SEC, SED, SEI, STA, STX, STY, TAX, TAY, TSX, TXA, TXS,
        TYA, Illegal
    };

    struct OpcodeInfo {
        Operation op;
        AddrMode mode;
        uint8_t cycles;
        bool page_penalty;
        bool official;
    };

    struct EffectiveAddress {
        uint16_t address;
        uint8_t value;
        bool immediate;
    };

    uint8_t read(uint16_t address);
    void write(uint16_t address, uint8_t value);

    uint32_t execute_instruction();
    void run_reset_sequence();

    static const std::array<OpcodeInfo, 256>& opcode_table();

    uint16_t fetch16();
    EffectiveAddress fetch_operand(AddrMode mode, bool force_dummy_read);
    void apply_read_op(Operation op, uint8_t value);
    uint8_t apply_rmw(Operation op, uint8_t value);

    void adc(uint8_t value);
    void sbc(uint8_t value);
    void compare(uint8_t reg, uint8_t value);
    void push(uint8_t value);
    uint8_t pull();
    void enter_interrupt(uint16_t vector);
    uint8_t status_for_stack(bool brk) const;

    void set_flag(uint8_t flag, bool on);
    void set_nz(uint8_t value);

    CpuBus& bus_;
    uint8_t a_ = 0;
    uint8_t x_ = 0;
    uint8_t y_ = 0;
    uint8_t sp_ = 0xFD;
    uint8_t p_ = kFlagU | kFlagI;
    uint16_t pc_ = 0;
    uint32_t cycles_ = 0;
    // I-flag value sampled for the next interrupt poll. CLI/SEI/PLP update I at
    // the end of the instruction, after the poll point, so their effect on IRQ
    // recognition is delayed by one instruction.
    bool poll_i_ = true;
    bool delay_irq_poll_ = false;
};

} // namespace nes
