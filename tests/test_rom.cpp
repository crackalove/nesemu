#include "test_framework.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include "nes/cartridge.hpp"
#include "nes/demo_rom.hpp"
#include "nes/nes.hpp"
#include "nes/ppu.hpp"

namespace {

using nes::Cartridge;
using nes::RomError;

std::vector<uint8_t> make_rom_header_image(uint8_t prg_units, uint8_t chr_units, uint8_t flags6 = 0,
                                           uint8_t flags7 = 0) {
    const std::size_t size = 16u + static_cast<std::size_t>(prg_units) * 16384u +
                             static_cast<std::size_t>(chr_units) * 8192u;
    std::vector<uint8_t> bytes(size, 0u);
    bytes[0] = 'N';
    bytes[1] = 'E';
    bytes[2] = 'S';
    bytes[3] = 0x1A;
    bytes[4] = prg_units;
    bytes[5] = chr_units;
    bytes[6] = flags6;
    bytes[7] = flags7;
    return bytes;
}

// The high-level facade owns reference-wired CPU/Bus/PPU members and must not
// be copied or moved accidentally.
static_assert(!std::is_copy_constructible_v<nes::Nes>);
static_assert(!std::is_copy_assignable_v<nes::Nes>);
static_assert(!std::is_move_constructible_v<nes::Nes>);
static_assert(!std::is_move_assignable_v<nes::Nes>);

struct InvalidCase {
    const char* name;
    RomError expected;
    std::vector<uint8_t> data;
};

} // namespace

TEST(Rom_DemoImageStructure) {
    const std::vector<uint8_t> rom = nes::make_demo_rom();
    CHECK_EQ(rom.size(), static_cast<std::size_t>(16 + 32768 + 8192));

    // Header is generated purely in code: iNES 1.0, mapper 0, NROM-256, 8 KiB CHR ROM.
    CHECK_EQ(static_cast<char>(rom[0]), 'N');
    CHECK_EQ(static_cast<char>(rom[1]), 'E');
    CHECK_EQ(static_cast<char>(rom[2]), 'S');
    CHECK_EQ(static_cast<unsigned>(rom[3]), 0x1Au);
    CHECK_EQ(static_cast<unsigned>(rom[4]), 2u); // 32 KiB PRG
    CHECK_EQ(static_cast<unsigned>(rom[5]), 1u); // 8 KiB CHR
    CHECK_EQ(static_cast<unsigned>(rom[6] & 0x0Fu), 0x01u); // vertical mirroring, mapper low 0
    CHECK_EQ(static_cast<unsigned>(rom[7]), 0x00u);

    // Deterministic generator.
    CHECK(nes::make_demo_rom() == rom);

    Cartridge cart;
    std::string error;
    REQUIRE(Cartridge::parse(rom, cart, error) == RomError::None);
    CHECK(error.empty());
    CHECK(cart.loaded());
    CHECK_EQ(cart.mapper(), 0);
    CHECK(cart.mirroring() == nes::Mirroring::Vertical);
    CHECK_EQ(std::string(cart.mirroring_name()), std::string("Vertical"));
    CHECK_EQ(cart.prg_size(), 32768u);
    CHECK_EQ(cart.chr_size(), 8192u);
    CHECK(!cart.chr_is_ram());

    // Vectors point into the 32 KiB PRG window and the ROM contains real code/data.
    const std::size_t prg_base = 16;
    const auto read16 = [&rom, prg_base](std::size_t offset) -> uint16_t {
        return static_cast<uint16_t>(rom[prg_base + offset] | (static_cast<uint16_t>(rom[prg_base + offset + 1]) << 8));
    };
    const uint16_t nmi = read16(0x7FFA);
    const uint16_t reset = read16(0x7FFC);
    const uint16_t irq = read16(0x7FFE);
    CHECK(nmi >= 0x8000u);
    CHECK(reset == 0x8000u);
    CHECK(irq >= 0x8000u);
    CHECK_EQ(static_cast<unsigned>(cart.cpu_read(reset)), 0x78u); // SEI at reset entry

    int nonzero_prg = 0;
    for (std::size_t i = prg_base; i < prg_base + 32768u; ++i) {
        if (rom[i] != 0) {
            ++nonzero_prg;
        }
    }
    int nonzero_chr = 0;
    for (std::size_t i = prg_base + 32768u; i < rom.size(); ++i) {
        if (rom[i] != 0) {
            ++nonzero_chr;
        }
    }
    CHECK(nonzero_prg > 300); // generated code + tables
    CHECK(nonzero_chr > 300); // generated CHR tiles

    nes::Nes nes;
    error.clear();
    CHECK(nes.load_rom(rom, error) == RomError::None);
    CHECK(nes.rom_loaded());
    CHECK_EQ(nes.mapper(), 0);
    CHECK(nes.framebuffer() != nullptr);
}

TEST(Rom_Nrom128MirroringAndChrRam) {
    std::vector<uint8_t> rom = make_rom_header_image(1, 0, 0x00, 0x00); // 16 KiB PRG, CHR RAM, horizontal
    const std::size_t prg = 16;
    rom[prg + 0x0000] = 0x11;
    rom[prg + 0x0001] = 0x22;
    rom[prg + 0x1234] = 0x44;
    rom[prg + 0x3FFF] = 0x33;

    Cartridge cart;
    std::string error;
    REQUIRE(Cartridge::parse(rom, cart, error) == RomError::None);
    CHECK_EQ(cart.mapper(), 0);
    CHECK_EQ(cart.prg_size(), 16384u);
    CHECK_EQ(cart.chr_size(), 8192u);
    CHECK(cart.chr_is_ram());
    CHECK(cart.mirroring() == nes::Mirroring::Horizontal);
    CHECK_EQ(std::string(cart.mirroring_name()), std::string("Horizontal"));

    // CHR RAM: PPU writes are stored and wrap within 8 KiB.
    const auto& const_cart = cart;
    CHECK_EQ(const_cart.ppu_read(0x1234), 0x00);
    cart.ppu_write(0x1234, 0xAB);
    CHECK_EQ(const_cart.ppu_read(0x1234), 0xAB);
    cart.ppu_write(0x9234, 0xCD); // $9234 & $1FFF == $1234
    CHECK_EQ(const_cart.ppu_read(0x1234), 0xCD);

    // NROM-128: 16 KiB PRG is mirrored at both $8000 and $C000.
    CHECK_EQ(cart.cpu_read(0x8000), 0x11);
    CHECK_EQ(cart.cpu_read(0x8001), 0x22);
    CHECK_EQ(cart.cpu_read(0xC000), 0x11);
    CHECK_EQ(cart.cpu_read(0xC001), 0x22);
    CHECK_EQ(cart.cpu_read(0x9234), 0x44);
    CHECK_EQ(cart.cpu_read(0xD234), 0x44); // $D234 & $3FFF == $1234
    CHECK_EQ(cart.cpu_read(0xFFFF), 0x33);
    CHECK_EQ(cart.cpu_read(0x4000), 0x00); // not cartridge space

    cart.cpu_write(0x8000, 0x99); // PRG writes are ignored on NROM
    CHECK_EQ(cart.cpu_read(0x8000), 0x11);

    // The PPU uses the cartridge's CHR RAM for pattern-table reads/writes.
    nes::Ppu ppu;
    ppu.set_cartridge(&cart);
    ppu.reset();
    ppu.ppu_write(0x0100, 0x5A);
    CHECK_EQ(ppu.ppu_read(0x0100), 0x5A);
    CHECK_EQ(cart.ppu_read(0x2100), 0x5A); // Cartridge CHR access mirrors every 8 KiB
    CHECK_NE(ppu.ppu_read(0x2100), 0x5A);  // $2100 is nametable space in PPU address space

    // Full-system view: NROM-128 is visible at both halves of $8000-$FFFF.
    nes::Nes nes;
    REQUIRE(nes.load_rom(rom, error) == RomError::None);
    CHECK_EQ(nes.peek_cpu(0x8000), 0x11);
    CHECK_EQ(nes.peek_cpu(0xC000), 0x11);
    CHECK_EQ(nes.peek_cpu(0xFFFF), 0x33);
}

TEST(Rom_Nrom256AndChrRom) {
    std::vector<uint8_t> rom = make_rom_header_image(2, 1, 0x01, 0x00); // 32 KiB PRG, CHR ROM, vertical
    const std::size_t prg = 16;
    const std::size_t chr = 16 + 32768;
    rom[prg + 0x0000] = 0x5A;
    rom[prg + 0x4000] = 0xA5;
    rom[prg + 0x7FFF] = 0x3C;
    rom[chr + 0x0000] = 0xDE;
    rom[chr + 0x1FFF] = 0xAD;

    Cartridge cart;
    std::string error;
    REQUIRE(Cartridge::parse(rom, cart, error) == RomError::None);
    CHECK_EQ(cart.prg_size(), 32768u);
    CHECK_EQ(cart.chr_size(), 8192u);
    CHECK(!cart.chr_is_ram());
    CHECK(cart.mirroring() == nes::Mirroring::Vertical);

    // NROM-256: $8000 and $C000 map to different halves of PRG ROM.
    CHECK_EQ(cart.cpu_read(0x8000), 0x5A);
    CHECK_EQ(cart.cpu_read(0xC000), 0xA5);
    CHECK_EQ(cart.cpu_read(0xFFFF), 0x3C);
    CHECK_NE(cart.cpu_read(0x8000), cart.cpu_read(0xC000));

    // CHR ROM is read-only.
    CHECK_EQ(cart.ppu_read(0x0000), 0xDE);
    CHECK_EQ(cart.ppu_read(0x1FFF), 0xAD);
    CHECK_EQ(cart.ppu_read(0x2000), 0xDE); // 8 KiB mirror
    cart.ppu_write(0x0000, 0xFF);
    CHECK_EQ(cart.ppu_read(0x0000), 0xDE);

    nes::Nes nes;
    REQUIRE(nes.load_rom(rom, error) == RomError::None);
    CHECK_EQ(nes.peek_cpu(0x8000), 0x5A);
    CHECK_EQ(nes.peek_cpu(0xC000), 0xA5);
    CHECK_EQ(nes.cartridge().ppu_read(0x1FFF), 0xAD);
}

TEST(Rom_ValidationRejectsInvalidImagesWithoutCrashing) {
    std::vector<InvalidCase> cases;

    cases.push_back({"empty_file", RomError::TooSmall, {}});
    cases.push_back({"15_bytes", RomError::TooSmall, std::vector<uint8_t>(15, 0x00)});

    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1);
        data[3] = 0x1B; // bad signature
        cases.push_back({"bad_magic", RomError::BadMagic, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1, 0x04); // trainer flag
        cases.push_back({"trainer_flag", RomError::TrainerUnsupported, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1, 0x00, 0x08); // NES 2.0 marker
        cases.push_back({"nes2_header", RomError::Nes2Unsupported, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1, 0x10); // mapper 1
        cases.push_back({"mapper_1", RomError::UnsupportedMapper, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1, 0x40); // mapper 4
        cases.push_back({"mapper_4", RomError::UnsupportedMapper, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1, 0x00, 0x10); // mapper 16 (high nibble)
        cases.push_back({"mapper_16", RomError::UnsupportedMapper, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1, 0x00, 0x01); // VS Unisystem flag
        cases.push_back({"vs_system", RomError::UnsupportedSystem, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1, 0x08); // four-screen mirroring
        cases.push_back({"four_screen", RomError::UnsupportedMirroring, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1, 0x02); // battery-backed PRG RAM
        cases.push_back({"battery_ram_flag", RomError::UnsupportedBatteryRam, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1);
        data[8] = 1; // header declares 8 KiB PRG RAM
        cases.push_back({"prg_ram_byte8", RomError::UnsupportedPrgRam, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1);
        data[9] = 1; // PAL TV system
        cases.push_back({"pal_tv_system", RomError::UnsupportedTvSystem, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1);
        data[9] = 3; // Dendy TV system
        cases.push_back({"dendy_tv_system", RomError::UnsupportedTvSystem, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(0, 1); // zero PRG banks
        cases.push_back({"zero_prg", RomError::UnsupportedPrgSize, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(3, 1); // 48 KiB PRG
        cases.push_back({"prg_48k", RomError::UnsupportedPrgSize, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 2); // 16 KiB CHR
        cases.push_back({"chr_16k", RomError::UnsupportedChrSize, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1);
        data.resize(16 + 100); // header promises full PRG + CHR
        cases.push_back({"truncated_prg", RomError::Truncated, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(2, 1);
        data.pop_back(); // one CHR byte missing
        cases.push_back({"truncated_chr", RomError::Truncated, data});
    }
    {
        std::vector<uint8_t> data = make_rom_header_image(1, 0);
        data.resize(16); // header only, no PRG
        cases.push_back({"header_only", RomError::Truncated, data});
    }

    // Valid baseline used both as the kept-old-ROM state and as an unchanged-out guard.
    const std::vector<uint8_t> demo = nes::make_demo_rom();
    Cartridge guard;
    std::string guard_error;
    REQUIRE(Cartridge::parse(demo, guard, guard_error) == RomError::None);
    const Cartridge guard_before = guard;

    nes::Nes nes;
    std::string error;
    REQUIRE(nes.load_demo(error) == RomError::None);
    const uint8_t first_prg_byte = nes.cartridge().cpu_read(0x8000);

    for (const InvalidCase& test_case : cases) {
        std::string message;
        const RomError result = Cartridge::parse(test_case.data, guard, message);
        CHECK(result == test_case.expected);
        CHECK(!message.empty());
        // Failure leaves the output cartridge untouched.
        CHECK(guard.loaded());
        CHECK_EQ(guard.prg_size(), guard_before.prg_size());
        CHECK_EQ(guard.chr_size(), guard_before.chr_size());
        CHECK_EQ(guard.cpu_read(0x8000), guard_before.cpu_read(0x8000));

        // Full-system API reports the error, keeps the currently loaded ROM and survives run_frame.
        std::string core_error;
        const RomError nes_result = nes.load_rom(test_case.data, core_error);
        CHECK(nes_result == test_case.expected);
        CHECK(!core_error.empty());
        CHECK(nes.rom_loaded());
        CHECK_EQ(nes.cartridge().prg_size(), 32768u);
        CHECK_EQ(nes.cartridge().cpu_read(0x8000), first_prg_byte);
        nes.run_frame(); // must not crash after a failed load
    }

    // Specific diagnostics mention the mapper number / missing signature.
    {
        Cartridge tmp;
        std::string message;
        const auto it = std::find_if(cases.begin(), cases.end(), [](const InvalidCase& c) {
            return std::string(c.name) == "mapper_4";
        });
        REQUIRE(it != cases.end());
        CHECK(Cartridge::parse(it->data, tmp, message) == RomError::UnsupportedMapper);
        CHECK(message.find("mapper 4") != std::string::npos);
        CHECK(!tmp.loaded());
    }
    {
        Cartridge tmp;
        std::string message;
        const auto it = std::find_if(cases.begin(), cases.end(), [](const InvalidCase& c) {
            return std::string(c.name) == "bad_magic";
        });
        REQUIRE(it != cases.end());
        CHECK(Cartridge::parse(it->data, tmp, message) == RomError::BadMagic);
        CHECK(message.find("NES\\x1A") != std::string::npos);
        CHECK(!tmp.loaded());
    }
    {
        const auto find_case = [&cases](const char* name) -> const InvalidCase& {
            const auto it = std::find_if(cases.begin(), cases.end(), [name](const InvalidCase& c) {
                return std::string(c.name) == name;
            });
            REQUIRE(it != cases.end());
            return *it;
        };
        Cartridge tmp;
        std::string message;
        CHECK(Cartridge::parse(find_case("battery_ram_flag").data, tmp, message) ==
              RomError::UnsupportedBatteryRam);
        CHECK(message.find("battery") != std::string::npos);
        CHECK(Cartridge::parse(find_case("prg_ram_byte8").data, tmp, message) ==
              RomError::UnsupportedPrgRam);
        CHECK(message.find("PRG RAM") != std::string::npos);
        CHECK(Cartridge::parse(find_case("pal_tv_system").data, tmp, message) ==
              RomError::UnsupportedTvSystem);
        CHECK(message.find("TV system") != std::string::npos);
    }

    // A fresh Nes that never loaded a valid ROM remains usable after failed loads.
    {
        nes::Nes fresh;
        std::string message;
        const auto it = std::find_if(cases.begin(), cases.end(), [](const InvalidCase& c) {
            return std::string(c.name) == "mapper_1";
        });
        REQUIRE(it != cases.end());
        CHECK(fresh.load_rom(it->data, message) == RomError::UnsupportedMapper);
        CHECK(!fresh.rom_loaded());
        fresh.run_frame(); // guarded no-op
        CHECK(fresh.framebuffer() != nullptr);
        CHECK(fresh.load_rom(demo, message) == RomError::None);
        fresh.run_frame();
        CHECK_EQ(fresh.frame_count(), 1u);
    }

    // Trailing bytes after the declared PRG/CHR payload are tolerated.
    {
        std::vector<uint8_t> data = make_rom_header_image(1, 0);
        data.resize(data.size() + 512, 0xAA);
        Cartridge cart;
        std::string message;
        CHECK(Cartridge::parse(data, cart, message) == RomError::None);
        CHECK_EQ(cart.prg_size(), 16384u);
        CHECK(cart.chr_is_ram());
        CHECK(message.empty());
    }
}
