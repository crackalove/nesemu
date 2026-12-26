#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace nes {

enum class Mirroring : uint8_t {
    Horizontal = 0,
    Vertical = 1,
};

enum class RomError : uint8_t {
    None = 0,
    TooSmall,
    BadMagic,
    Nes2Unsupported,
    TrainerUnsupported,
    UnsupportedMapper,
    UnsupportedMirroring,
    UnsupportedSystem,
    UnsupportedPrgSize,
    UnsupportedChrSize,
    UnsupportedBatteryRam,
    UnsupportedPrgRam,
    UnsupportedTvSystem,
    Truncated,
};

// iNES 1.0 cartridge with mapper 0 (NROM) support:
//   - NROM-128 (16 KiB PRG mirrored at $8000-$FFFF) or NROM-256 (32 KiB PRG)
//   - 8 KiB CHR ROM, or 8 KiB CHR RAM when the header specifies 0 CHR banks
//   - horizontal or vertical nametable mirroring
class Cartridge {
public:
    Cartridge() = default;

    // Parses an iNES image. On failure returns the error code, fills `error`
    // with a human-readable message and leaves `out` untouched.
    static RomError parse(std::span<const uint8_t> data, Cartridge& out, std::string& error);

    uint8_t cpu_read(uint16_t address) const;
    void cpu_write(uint16_t address, uint8_t value);
    uint8_t ppu_read(uint16_t address) const;
    void ppu_write(uint16_t address, uint8_t value);

    int mapper() const { return mapper_; }
    Mirroring mirroring() const { return mirroring_; }
    const char* mirroring_name() const;
    bool loaded() const { return loaded_; }
    bool chr_is_ram() const { return chr_is_ram_; }
    std::size_t prg_size() const { return prg_.size(); }
    std::size_t chr_size() const { return chr_.size(); }

private:
    int mapper_ = 0;
    Mirroring mirroring_ = Mirroring::Horizontal;
    bool loaded_ = false;
    bool chr_is_ram_ = false;
    std::vector<uint8_t> prg_; // 16 KiB or 32 KiB (power of two)
    std::vector<uint8_t> chr_; // always 8 KiB: CHR ROM or CHR RAM
};

} // namespace nes
