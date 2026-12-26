#include "nes/cartridge.hpp"

#include <cstddef>
#include <cstring>
#include <utility>

namespace nes {

RomError Cartridge::parse(std::span<const uint8_t> data, Cartridge& out, std::string& error) {
    error.clear();

    if (data.size() < 16) {
        error = "file is too small to contain a 16-byte iNES header";
        return RomError::TooSmall;
    }

    static constexpr uint8_t kMagic[4] = {'N', 'E', 'S', 0x1A};
    if (std::memcmp(data.data(), kMagic, sizeof(kMagic)) != 0) {
        error = "not an iNES ROM: missing 'NES\\x1A' signature";
        return RomError::BadMagic;
    }

    const uint8_t flags6 = data[6];
    const uint8_t flags7 = data[7];
    const unsigned prg_units = data[4];
    const unsigned chr_units = data[5];

    if ((flags6 & 0x04u) != 0) {
        error = "ROM contains a 512-byte trainer; trainers are not supported";
        return RomError::TrainerUnsupported;
    }

    if ((flags7 & 0x0Cu) == 0x08u) {
        error = "NES 2.0 header detected; only iNES 1.0 (mapper 0, NROM) is supported";
        return RomError::Nes2Unsupported;
    }

    const int mapper = static_cast<int>((flags6 >> 4) | (flags7 & 0xF0u));
    if (mapper != 0) {
        error = "unsupported mapper " + std::to_string(mapper) + "; only mapper 0 (NROM) is supported";
        return RomError::UnsupportedMapper;
    }

    if ((flags7 & 0x03u) != 0) {
        error = "unsupported console type flag in iNES header (VS Unisystem / PlayChoice-10)";
        return RomError::UnsupportedSystem;
    }

    // Bit 3 is the iNES four-screen flag, bit 0 selects horizontal/vertical mirroring.
    if ((flags6 & 0x08u) != 0) {
        error = "four-screen mirroring is not supported; mapper 0 expects horizontal or vertical mirroring";
        return RomError::UnsupportedMirroring;
    }

    if ((flags6 & 0x02u) != 0) {
        error = "battery-backed PRG RAM is not supported (no $6000-$7FFF save RAM)";
        return RomError::UnsupportedBatteryRam;
    }

    if (data[8] != 0) {
        error = "iNES header declares PRG RAM in byte 8 (" +
                std::to_string(static_cast<unsigned>(data[8]) * 8u) +
                " KiB); PRG RAM is not supported";
        return RomError::UnsupportedPrgRam;
    }

    if (data[9] != 0) {
        error = "unsupported TV system in iNES header byte 9 (value " +
                std::to_string(static_cast<unsigned>(data[9])) + "); only NTSC is supported";
        return RomError::UnsupportedTvSystem;
    }

    if (prg_units != 1u && prg_units != 2u) {
        error = "unsupported PRG ROM size for mapper 0: expected 16 KiB or 32 KiB, header declares " +
                std::to_string(prg_units * 16u) + " KiB";
        return RomError::UnsupportedPrgSize;
    }

    if (chr_units > 1u) {
        error = "unsupported CHR size for mapper 0: expected 8 KiB CHR ROM or 8 KiB CHR RAM, header declares " +
                std::to_string(chr_units * 8u) + " KiB";
        return RomError::UnsupportedChrSize;
    }

    const std::size_t prg_bytes = static_cast<std::size_t>(prg_units) * 16384u;
    const std::size_t chr_bytes = static_cast<std::size_t>(chr_units) * 8192u;
    const std::size_t required = 16u + prg_bytes + chr_bytes;
    if (data.size() < required) {
        error = "truncated ROM: header expects " + std::to_string(required) +
                " bytes, file has " + std::to_string(data.size());
        return RomError::Truncated;
    }

    Cartridge parsed;
    parsed.mapper_ = 0;
    parsed.mirroring_ = (flags6 & 0x01u) != 0 ? Mirroring::Vertical : Mirroring::Horizontal;
    parsed.loaded_ = true;
    parsed.chr_is_ram_ = (chr_units == 0u);

    parsed.prg_.assign(data.begin() + 16, data.begin() + 16 + static_cast<std::ptrdiff_t>(prg_bytes));
    if (chr_units == 0u) {
        parsed.chr_.assign(8192u, 0u);
    } else {
        parsed.chr_.assign(data.begin() + 16 + static_cast<std::ptrdiff_t>(prg_bytes),
                           data.begin() + 16 + static_cast<std::ptrdiff_t>(prg_bytes + chr_bytes));
    }

    out = std::move(parsed);
    return RomError::None;
}

uint8_t Cartridge::cpu_read(uint16_t address) const {
    if (!loaded_ || prg_.empty() || address < 0x8000u) {
        return 0;
    }
    // NROM-128 (16 KiB) is mirrored across $8000-$FFFF; NROM-256 uses the full
    // 32 KiB. Both sizes are powers of two, so a mask implements both cases.
    const std::size_t mask = prg_.size() - 1u;
    return prg_[static_cast<std::size_t>(address) & mask];
}

void Cartridge::cpu_write(uint16_t /*address*/, uint8_t /*value*/) {
    // Mapper 0 has no PRG RAM or mapper registers; writes to PRG are ignored.
}

uint8_t Cartridge::ppu_read(uint16_t address) const {
    if (!loaded_ || chr_.empty()) {
        return 0;
    }
    return chr_[static_cast<std::size_t>(address) & 0x1FFFu];
}

void Cartridge::ppu_write(uint16_t address, uint8_t value) {
    if (!loaded_ || !chr_is_ram_ || chr_.empty()) {
        return;
    }
    chr_[static_cast<std::size_t>(address) & 0x1FFFu] = value;
}

const char* Cartridge::mirroring_name() const {
    switch (mirroring_) {
    case Mirroring::Horizontal: return "Horizontal";
    case Mirroring::Vertical: return "Vertical";
    default: return "Unknown";
    }
}

} // namespace nes
