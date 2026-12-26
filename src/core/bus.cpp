#include "nes/bus.hpp"

#include "nes/cartridge.hpp"
#include "nes/ppu.hpp"

namespace nes {

void Controller::power_on() {
    buttons_ = 0;
    shift_ = 0;
    strobe_ = false;
}

void Controller::reset() {
    // A hardware reset does not release physical buttons; it only resets the
    // strobe line.
    strobe_ = false;
}

void Controller::set_buttons(uint8_t buttons) {
    buttons_ = buttons;
    if (strobe_) {
        shift_ = buttons_;
    }
}

void Controller::write_strobe(bool high) {
    strobe_ = high;
    if (high) {
        shift_ = buttons_;
    }
}

uint8_t Controller::peek() const {
    if (strobe_) {
        return static_cast<uint8_t>(buttons_ & 0x01u);
    }
    return static_cast<uint8_t>(shift_ & 0x01u);
}

uint8_t Controller::read() {
    const uint8_t bit = peek();
    if (!strobe_) {
        // After the eight real buttons, official pads shift out 1 bits.
        shift_ = static_cast<uint8_t>((shift_ >> 1) | 0x80u);
    }
    return bit;
}

Bus::Bus(Ppu& ppu) : ppu_(ppu) {}

void Bus::set_cartridge(Cartridge* cartridge) {
    cartridge_ = cartridge;
}

void Bus::power_on() {
    ram_.fill(0);
    for (Controller& controller : controllers_) {
        controller.power_on();
    }
    open_bus_ = 0;
    dma_pending_ = false;
    dma_page_ = 0;
    cpu_cycles_ = 0;
    ppu_.power_on();
}

void Bus::reset() {
    // Hardware reset preserves CPU RAM, controller latches and PPU VRAM,
    // palette and OAM. Only registers, timing and transient DMA state reset.
    for (Controller& controller : controllers_) {
        controller.reset();
    }
    dma_pending_ = false;
    dma_page_ = 0;
    cpu_cycles_ = 0;
    ppu_.reset();
}

void Bus::tick_cpu_cycle() {
    // NTSC 2C02: one CPU cycle is three PPU dots.
    ppu_.clock();
    ppu_.clock();
    ppu_.clock();
    ++cpu_cycles_;
}

void Bus::tick_cpu_cycles(uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        tick_cpu_cycle();
    }
}

uint8_t Bus::read_device(uint16_t address) {
    uint8_t value = open_bus_;

    if (address < 0x2000u) {
        // 2 KiB internal RAM mirrored through $1FFF.
        value = ram_[static_cast<std::size_t>(address) & 0x07FFu];
    } else if (address < 0x4000u) {
        // PPU registers mirrored every 8 bytes through $3FFF.
        value = ppu_.cpu_read(static_cast<uint8_t>(address & 0x0007u));
    } else if (address == 0x4016u) {
        // Standard controllers drive only bit 0; upper bits are open bus.
        value = static_cast<uint8_t>((open_bus_ & 0xFEu) | controllers_[0].read());
    } else if (address == 0x4017u) {
        value = static_cast<uint8_t>((open_bus_ & 0xFEu) | controllers_[1].read());
    } else if (address >= 0x8000u && cartridge_ != nullptr) {
        value = cartridge_->cpu_read(address);
    }
    // APU ($4000-$4013, $4015), expansion ($4020-$7FFF), test registers and
    // unmapped addresses have no driving device: they return the bus latch.

    open_bus_ = value;
    return value;
}

uint8_t Bus::peek(uint16_t address) const {
    if (address < 0x2000u) {
        return ram_[static_cast<std::size_t>(address) & 0x07FFu];
    }
    if (address < 0x4000u) {
        return ppu_.peek_register(static_cast<uint8_t>(address & 0x0007u));
    }
    if (address == 0x4016u) {
        return static_cast<uint8_t>((open_bus_ & 0xFEu) | controllers_[0].peek());
    }
    if (address == 0x4017u) {
        return static_cast<uint8_t>((open_bus_ & 0xFEu) | controllers_[1].peek());
    }
    if (address >= 0x8000u && cartridge_ != nullptr) {
        return cartridge_->cpu_read(address);
    }
    return open_bus_;
}

uint8_t Bus::read(uint16_t address) {
    if (dma_pending_) {
        perform_oam_dma();
    }
    const uint8_t value = read_device(address);
    tick_cpu_cycle();
    return value;
}

void Bus::write(uint16_t address, uint8_t value) {
    open_bus_ = value;

    if (address < 0x2000u) {
        ram_[static_cast<std::size_t>(address) & 0x07FFu] = value;
        tick_cpu_cycle();
        return;
    }
    if (address < 0x4000u) {
        ppu_.cpu_write(static_cast<uint8_t>(address & 0x0007u), value);
        tick_cpu_cycle();
        return;
    }
    if (address == 0x4014u) {
        // A 2A03 DMA request cannot halt the CPU on a write cycle. Latch the
        // final page value; the transfer starts on the next CPU read cycle.
        dma_pending_ = true;
        dma_page_ = value;
        tick_cpu_cycle();
        return;
    }
    if (address == 0x4016u) {
        // Only $4016 drives the controller strobe; both pads latch together.
        const bool high = (value & 0x01u) != 0;
        controllers_[0].write_strobe(high);
        controllers_[1].write_strobe(high);
        tick_cpu_cycle();
        return;
    }
    if (address >= 0x8000u) {
        if (cartridge_ != nullptr) {
            cartridge_->cpu_write(address, value);
        }
        tick_cpu_cycle();
        return;
    }

    // APU and other unmapped I/O writes are ignored.
    tick_cpu_cycle();
}

void Bus::idle() {
    if (dma_pending_) {
        perform_oam_dma();
    }
    tick_cpu_cycle();
}

bool Bus::irq_line() const {
    // Mapper 0 has no IRQ source and there is no APU in this build.
    return false;
}

bool Bus::nmi_pending() const {
    return ppu_.nmi_pending();
}

void Bus::clear_nmi() {
    ppu_.consume_nmi();
}

void Bus::set_controller_buttons(int port, uint8_t buttons) {
    if (port >= 0 && port < 2) {
        controllers_[static_cast<std::size_t>(port)].set_buttons(buttons);
    }
}

void Bus::perform_oam_dma() {
    if (!dma_pending_) {
        return;
    }
    dma_pending_ = false;
    const uint8_t page = dma_page_;

    // OAM DMA starts on the next CPU read cycle. The cycle index (number of
    // completed CPU cycles) determines the one-cycle alignment penalty: odd
    // starting cycles take 514 cycles, even starting cycles take 513 cycles.
    // The sequence is one halt cycle plus an optional alignment cycle, then
    // 256 alternating get (source read) and put ($2004 write) cycles.
    const uint32_t start_parity = static_cast<uint32_t>(cpu_cycles_ & 1u);
    tick_cpu_cycles(1u + start_parity);

    const uint16_t base = static_cast<uint16_t>(static_cast<uint16_t>(page) << 8);
    for (unsigned i = 0; i < 256u; ++i) {
        const uint16_t source = static_cast<uint16_t>(base | static_cast<uint16_t>(i));
        const uint8_t value = read_device(source); // get cycle, with bus side effects
        tick_cpu_cycle();

        open_bus_ = value;
        ppu_.cpu_write(0x04u, value); // put cycle: write OAMDATA
        tick_cpu_cycle();
    }
}

} // namespace nes
