#include "nes/ppu.hpp"

#include <cstddef>

#include "nes/cartridge.hpp"

namespace nes {

namespace {

constexpr uint8_t kStatusSpriteOverflow = 0x20;
constexpr uint8_t kStatusSprite0Hit = 0x40;
constexpr uint8_t kStatusVBlank = 0x80;

constexpr uint32_t rgb(uint32_t value) {
    return 0xFF000000u | value;
}

// Standard 2C02 master palette (2C02G, "2C02" column of the NESdev palette).
// Indexed by the 6-bit palette RAM value; framebuffer format is XRGB8888.
constexpr std::array<uint32_t, 64> kMasterPalette = {
    rgb(0x666666), rgb(0x002A88), rgb(0x1412A7), rgb(0x3B00A4),
    rgb(0x5C007E), rgb(0x6E0040), rgb(0x6C0600), rgb(0x561D00),
    rgb(0x333500), rgb(0x0B4800), rgb(0x005200), rgb(0x004F08),
    rgb(0x00404D), rgb(0x000000), rgb(0x000000), rgb(0x000000),
    rgb(0xADADAD), rgb(0x155FD9), rgb(0x4240FF), rgb(0x7527FE),
    rgb(0xA01ACC), rgb(0xB71E7B), rgb(0xB53120), rgb(0x994E00),
    rgb(0x6B6D00), rgb(0x388700), rgb(0x0C9300), rgb(0x008F32),
    rgb(0x007C8D), rgb(0x000000), rgb(0x000000), rgb(0x000000),
    rgb(0xFFFEFF), rgb(0x64B0FF), rgb(0x9290FF), rgb(0xC676FF),
    rgb(0xF36AFF), rgb(0xFE6ECC), rgb(0xFE8170), rgb(0xEA9E22),
    rgb(0xBCBE00), rgb(0x88D800), rgb(0x5CE430), rgb(0x45E082),
    rgb(0x48CDDE), rgb(0x4F4F4F), rgb(0x000000), rgb(0x000000),
    rgb(0xFFFEFF), rgb(0xC0DFFF), rgb(0xD3D2FF), rgb(0xE8C8FF),
    rgb(0xFBC2FF), rgb(0xFEC4EA), rgb(0xFECCC5), rgb(0xF7D8A5),
    rgb(0xE4E594), rgb(0xCFEF96), rgb(0xBDF4AB), rgb(0xB3F3CC),
    rgb(0xB5EBF2), rgb(0xB8B8B8), rgb(0x000000), rgb(0x000000),
};

} // namespace

Ppu::Ppu() {
    power_on();
}

void Ppu::set_cartridge(Cartridge* cartridge) {
    cartridge_ = cartridge;
}

void Ppu::power_on() {
    vram_.fill(0);
    palette_.fill(0);
    oam_.fill(0);
    framebuffer_.fill(rgb(0x000000));
    reset();
}

void Ppu::reset() {
    for (LineSprite& sprite : line_sprites_) {
        sprite = LineSprite{};
    }
    line_sprite_count_ = 0;

    ctrl_ = 0;
    mask_ = 0;
    status_ = 0;
    oam_addr_ = 0;
    io_db_ = 0;
    v_ = 0;
    t_ = 0;
    fine_x_ = 0;
    w_ = false;
    read_buffer_ = 0;

    nmi_line_ = false;
    nmi_pending_ = false;
    suppress_vblank_ = false;

    bg_next_tile_id_ = 0;
    bg_next_tile_attr_ = 0;
    bg_next_tile_lo_ = 0;
    bg_next_tile_hi_ = 0;
    bg_shifter_lo_ = 0;
    bg_shifter_hi_ = 0;
    bg_shifter_attr_lo_ = 0;
    bg_shifter_attr_hi_ = 0;

    scanline_ = 0;
    dot_ = 0;
    odd_frame_ = false;
    frame_count_ = 0;
}

// ---------------------------------------------------------------------------
// PPU memory map
// ---------------------------------------------------------------------------

uint16_t Ppu::mirror_nametable(uint16_t address) const {
    const uint16_t offset = static_cast<uint16_t>((address - 0x2000u) & 0x0FFFu);
    const uint16_t nametable = static_cast<uint16_t>((offset >> 10) & 0x0003u);
    const uint16_t low = static_cast<uint16_t>(offset & 0x03FFu);

    uint16_t physical_table = 0;
    if (cartridge_ != nullptr && cartridge_->mirroring() == Mirroring::Vertical) {
        // Vertical mirroring: NT0 == NT2, NT1 == NT3 (CIRAM A10 = PPU A10).
        physical_table = static_cast<uint16_t>(nametable & 0x0001u);
    } else {
        // Horizontal mirroring: NT0 == NT1, NT2 == NT3 (CIRAM A10 = PPU A11).
        physical_table = static_cast<uint16_t>((nametable >> 1) & 0x0001u);
    }
    return static_cast<uint16_t>((physical_table << 10) | low);
}

uint8_t Ppu::mirrored_palette_index(uint16_t address) {
    uint8_t index = static_cast<uint8_t>(address & 0x001Fu);
    // $3F10/$3F14/$3F18/$3F1C mirror $3F00/$3F04/$3F08/$3F0C.
    if ((index & 0x13u) == 0x10u) {
        index = static_cast<uint8_t>(index & 0x0Fu);
    }
    return index;
}

uint8_t Ppu::palette_read(uint16_t address) const {
    return static_cast<uint8_t>(palette_[mirrored_palette_index(address)] & 0x3Fu);
}

void Ppu::palette_write(uint16_t address, uint8_t value) {
    palette_[mirrored_palette_index(address)] = static_cast<uint8_t>(value & 0x3Fu);
}

uint8_t Ppu::pattern_read(uint16_t address) const {
    if (cartridge_ == nullptr) {
        return 0;
    }
    return cartridge_->ppu_read(static_cast<uint16_t>(address & 0x1FFFu));
}

uint8_t Ppu::ppu_read(uint16_t address) const {
    const uint16_t a = static_cast<uint16_t>(address & 0x3FFFu);
    if (a < 0x2000u) {
        return pattern_read(a);
    }
    if (a < 0x3F00u) {
        return vram_[mirror_nametable(a)];
    }
    return palette_read(a);
}

void Ppu::ppu_write(uint16_t address, uint8_t value) {
    const uint16_t a = static_cast<uint16_t>(address & 0x3FFFu);
    if (a < 0x2000u) {
        if (cartridge_ != nullptr) {
            cartridge_->ppu_write(a, value);
        }
    } else if (a < 0x3F00u) {
        vram_[mirror_nametable(a)] = value;
    } else {
        palette_write(a, value);
    }
}

uint32_t Ppu::color_from_palette(uint16_t palette_address) const {
    uint8_t index = static_cast<uint8_t>(palette_read(palette_address) & 0x3Fu);
    if ((mask_ & 0x01u) != 0) {
        index = static_cast<uint8_t>(index & 0x30u); // greyscale
    }
    return kMasterPalette[index];
}

void Ppu::render_backdrop_pixel(int x) {
    // When rendering is disabled, v can still point into palette RAM; the PPU
    // then shows that palette entry instead of the universal backdrop.
    uint16_t palette_address = 0x3F00u;
    if ((v_ & 0x3F00u) == 0x3F00u) {
        palette_address = static_cast<uint16_t>(0x3F00u | (v_ & 0x001Fu));
    }
    framebuffer_[static_cast<std::size_t>(scanline_) * kWidth + static_cast<std::size_t>(x)] =
        color_from_palette(palette_address);
}

// ---------------------------------------------------------------------------
// Loopy scroll registers
// ---------------------------------------------------------------------------

void Ppu::increment_x() {
    if ((v_ & 0x001Fu) == 31u) {
        v_ = static_cast<uint16_t>(v_ & static_cast<uint16_t>(~0x001Fu)); // coarse X = 0
        v_ = static_cast<uint16_t>(v_ ^ 0x0400u);                        // toggle NT X
    } else {
        v_ = static_cast<uint16_t>(v_ + 1u);
    }
}

void Ppu::increment_y() {
    if ((v_ & 0x7000u) != 0x7000u) {
        v_ = static_cast<uint16_t>(v_ + 0x1000u); // fine Y++
        return;
    }

    v_ = static_cast<uint16_t>(v_ & static_cast<uint16_t>(~0x7000u)); // fine Y = 0
    uint16_t coarse_y = static_cast<uint16_t>((v_ >> 5) & 0x001Fu);
    if (coarse_y == 29u) {
        coarse_y = 0;
        v_ = static_cast<uint16_t>(v_ ^ 0x0800u); // toggle NT Y
    } else if (coarse_y == 31u) {
        coarse_y = 0; // attribute-area wrap does not toggle NT Y
    } else {
        coarse_y = static_cast<uint16_t>(coarse_y + 1u);
    }
    v_ = static_cast<uint16_t>((v_ & static_cast<uint16_t>(~0x03E0u)) | static_cast<uint16_t>(coarse_y << 5));
}

void Ppu::copy_x() {
    v_ = static_cast<uint16_t>((v_ & static_cast<uint16_t>(~0x041Fu)) | (t_ & 0x041Fu));
}

void Ppu::copy_y() {
    v_ = static_cast<uint16_t>((v_ & static_cast<uint16_t>(~0x7BE0u)) | (t_ & 0x7BE0u));
}

void Ppu::increment_vram_address() {
    // During rendering (visible or pre-render scanlines with rendering enabled)
    // a PPUDATA access triggers the rendering coarse-X and Y increments
    // instead of the linear +1/+32 increment. Outside rendering it uses the
    // PPUCTRL increment bit as usual.
    if (rendering_enabled() && (scanline_ < kHeight || scanline_ == kPreRenderScanline)) {
        increment_x();
        increment_y();
        return;
    }
    const uint16_t increment = ((ctrl_ & 0x04u) != 0) ? 32u : 1u;
    v_ = static_cast<uint16_t>((v_ + increment) & 0x7FFFu);
}

void Ppu::update_nmi_line() {
    const bool line = ((status_ & kStatusVBlank) != 0) && ((ctrl_ & 0x80u) != 0);
    if (line && !nmi_line_) {
        nmi_pending_ = true; // rising edge: latch until the CPU acknowledges
    }
    nmi_line_ = line;
}

// ---------------------------------------------------------------------------
// CPU register interface ($2000-$2007)
// ---------------------------------------------------------------------------

uint8_t Ppu::cpu_read(uint8_t reg) {
    switch (reg & 0x07u) {
    case 2: {
        const uint8_t value = static_cast<uint8_t>((status_ & 0xE0u) | (io_db_ & 0x1Fu));
        // A PPUSTATUS read in the race window around scanline 241 dot 1
        // suppresses this frame's vblank flag and NMI edge. Bus::read calls
        // this before clocking the three PPU dots of the CPU cycle, so include
        // the event if it falls within those dots.
        const int event_position = kVBlankScanline * kDotsPerScanline + 1;
        const int current_position = scanline_ * kDotsPerScanline + dot_;
        const int distance = event_position - current_position;
        if (distance >= 0 && distance < 3) {
            suppress_vblank_ = true;
        }
        status_ = static_cast<uint8_t>(status_ & static_cast<uint8_t>(~kStatusVBlank));
        w_ = false; // reading PPUSTATUS resets the $2005/$2006 write toggle
        update_nmi_line();
        io_db_ = value;
        return value;
    }
    case 4: {
        const uint8_t value = oam_[oam_addr_];
        io_db_ = value;
        // Attribute byte bits 2-4 do not exist in OAM and read back as zero.
        if ((oam_addr_ & 0x03u) == 0x02u) {
            return static_cast<uint8_t>(value & 0xE3u);
        }
        return value;
    }
    case 7: {
        const uint16_t address = static_cast<uint16_t>(v_ & 0x3FFFu);
        uint8_t data = 0;
        if (address >= 0x3F00u) {
            uint8_t value = palette_read(address);
            if ((mask_ & 0x01u) != 0) {
                value = static_cast<uint8_t>(value & 0x30u); // greyscale affects palette reads
            }
            data = static_cast<uint8_t>((value & 0x3Fu) | (io_db_ & 0xC0u));
            read_buffer_ = ppu_read(static_cast<uint16_t>(address & 0x2FFFu));
        } else {
            data = read_buffer_;
            read_buffer_ = ppu_read(address);
        }
        io_db_ = data;
        increment_vram_address();
        return data;
    }
    default:
        // Write-only registers return the PPU I/O open-bus latch.
        return io_db_;
    }
}

uint8_t Ppu::peek_register(uint8_t reg) const {
    switch (reg & 0x07u) {
    case 2:
        return static_cast<uint8_t>((status_ & 0xE0u) | (io_db_ & 0x1Fu));
    case 4: {
        const uint8_t value = oam_[oam_addr_];
        if ((oam_addr_ & 0x03u) == 0x02u) {
            return static_cast<uint8_t>(value & 0xE3u);
        }
        return value;
    }
    case 7: {
        const uint16_t address = static_cast<uint16_t>(v_ & 0x3FFFu);
        if (address >= 0x3F00u) {
            uint8_t value = palette_read(address);
            if ((mask_ & 0x01u) != 0) {
                value = static_cast<uint8_t>(value & 0x30u);
            }
            return static_cast<uint8_t>((value & 0x3Fu) | (io_db_ & 0xC0u));
        }
        return read_buffer_;
    }
    default:
        return io_db_;
    }
}

void Ppu::cpu_write(uint8_t reg, uint8_t value) {
    const uint8_t r = static_cast<uint8_t>(reg & 0x07u);
    io_db_ = value;

    switch (r) {
    case 0:
        ctrl_ = value;
        t_ = static_cast<uint16_t>((t_ & 0xF3FFu) | (static_cast<uint16_t>(value & 0x03u) << 10));
        update_nmi_line();
        break;
    case 1:
        mask_ = value;
        break;
    case 3:
        oam_addr_ = value;
        break;
    case 4:
        oam_[oam_addr_] = value;
        oam_addr_ = static_cast<uint8_t>(oam_addr_ + 1u);
        break;
    case 5:
        if (!w_) {
            fine_x_ = static_cast<uint8_t>(value & 0x07u);
            t_ = static_cast<uint16_t>((t_ & 0xFFE0u) | static_cast<uint16_t>(value >> 3));
            w_ = true;
        } else {
            t_ = static_cast<uint16_t>((t_ & 0x8FFFu) | (static_cast<uint16_t>(value & 0x07u) << 12));
            t_ = static_cast<uint16_t>((t_ & 0xFC1Fu) | (static_cast<uint16_t>(value & 0xF8u) << 2));
            w_ = false;
        }
        break;
    case 6:
        if (!w_) {
            t_ = static_cast<uint16_t>((t_ & 0x00FFu) | (static_cast<uint16_t>(value & 0x3Fu) << 8));
            w_ = true;
        } else {
            t_ = static_cast<uint16_t>((t_ & 0xFF00u) | value);
            v_ = t_;
            w_ = false;
        }
        break;
    case 7:
        ppu_write(static_cast<uint16_t>(v_ & 0x3FFFu), value);
        increment_vram_address();
        break;
    default:
        break; // $2002 is read-only
    }
}

void Ppu::dma_oam(const uint8_t* data) {
    for (unsigned i = 0; i < 256u; ++i) {
        oam_[static_cast<uint8_t>(oam_addr_ + static_cast<uint8_t>(i))] = data[i];
    }
    // OAMADDR advances by 256 bytes, i.e. wraps back to its original value.
}

// ---------------------------------------------------------------------------
// Background pipeline
// ---------------------------------------------------------------------------

void Ppu::background_fetch_step(int dot) {
    // Each tile fetch occupies 8 dots:
    //   +0 NT, +2 AT, +4 pattern low, +6 pattern high, +7 coarse X increment.
    const int phase = (dot - 1) & 7;
    switch (phase) {
    case 0:
        bg_next_tile_id_ = ppu_read(static_cast<uint16_t>(0x2000u | (v_ & 0x0FFFu)));
        break;
    case 2: {
        const uint16_t addr = static_cast<uint16_t>(0x23C0u | (v_ & 0x0C00u) |
                                                    ((v_ >> 4) & 0x0038u) | ((v_ >> 2) & 0x0007u));
        uint8_t attr = ppu_read(addr);
        // coarse Y bit 1 selects top/bottom half; coarse X bit 1 selects left/right half.
        if ((v_ & 0x0040u) != 0) {
            attr = static_cast<uint8_t>(attr >> 4);
        }
        if ((v_ & 0x0002u) != 0) {
            attr = static_cast<uint8_t>(attr >> 2);
        }
        bg_next_tile_attr_ = static_cast<uint8_t>(attr & 0x03u);
        break;
    }
    case 4:
    case 6: {
        const uint16_t table = ((ctrl_ & 0x10u) != 0) ? 0x1000u : 0x0000u;
        const uint16_t fine_y = static_cast<uint16_t>((v_ >> 12) & 0x0007u);
        const uint16_t addr = static_cast<uint16_t>(table | (static_cast<uint16_t>(bg_next_tile_id_) << 4) | fine_y);
        if (phase == 4) {
            bg_next_tile_lo_ = ppu_read(addr);
        } else {
            bg_next_tile_hi_ = ppu_read(static_cast<uint16_t>(addr | 0x0008u));
        }
        break;
    }
    case 7:
        increment_x();
        break;
    default:
        break;
    }
}

void Ppu::reload_background_low() {
    bg_shifter_lo_ = static_cast<uint16_t>((bg_shifter_lo_ & 0xFF00u) | bg_next_tile_lo_);
    bg_shifter_hi_ = static_cast<uint16_t>((bg_shifter_hi_ & 0xFF00u) | bg_next_tile_hi_);
    bg_shifter_attr_lo_ = static_cast<uint16_t>(
        (bg_shifter_attr_lo_ & 0xFF00u) | (((bg_next_tile_attr_ & 0x01u) != 0) ? 0x00FFu : 0x0000u));
    bg_shifter_attr_hi_ = static_cast<uint16_t>(
        (bg_shifter_attr_hi_ & 0xFF00u) | (((bg_next_tile_attr_ & 0x02u) != 0) ? 0x00FFu : 0x0000u));
}

void Ppu::shift_background() {
    bg_shifter_lo_ = static_cast<uint16_t>(bg_shifter_lo_ << 1);
    bg_shifter_hi_ = static_cast<uint16_t>(bg_shifter_hi_ << 1);
    bg_shifter_attr_lo_ = static_cast<uint16_t>(bg_shifter_attr_lo_ << 1);
    bg_shifter_attr_hi_ = static_cast<uint16_t>(bg_shifter_attr_hi_ << 1);
}

// ---------------------------------------------------------------------------
// Sprite evaluation (simplified: scan all 64 entries at dot 257 for next line)
// ---------------------------------------------------------------------------

void Ppu::evaluate_sprites(int target_scanline) {
    line_sprite_count_ = 0;
    if (target_scanline < 0 || target_scanline >= kHeight) {
        return;
    }

    const int height = ((ctrl_ & 0x20u) != 0) ? 16 : 8;
    bool overflow = false;

    for (int i = 0; i < 64; ++i) {
        const std::size_t base = static_cast<std::size_t>(i) * 4u;
        const int top = static_cast<int>(oam_[base]) + 1; // OAM Y is top minus one
        if (target_scanline < top || target_scanline >= top + height) {
            continue;
        }
        if (line_sprite_count_ >= 8) {
            overflow = true;
            break;
        }

        const uint8_t tile = oam_[base + 1u];
        const uint8_t attr = oam_[base + 2u];
        const uint8_t x = oam_[base + 3u];

        int row = target_scanline - top;
        if ((attr & 0x80u) != 0) {
            row = height - 1 - row; // vertical flip
        }

        uint16_t address = 0;
        if (height == 8) {
            const uint16_t table = ((ctrl_ & 0x08u) != 0) ? 0x1000u : 0x0000u;
            address = static_cast<uint16_t>(table | (static_cast<uint16_t>(tile) << 4) |
                                            static_cast<uint16_t>(row));
        } else {
            // 8x16: bit 0 of the tile number selects the pattern table ($0000/$1000)
            // and the low bit of the tile index is ignored within the pair.
            const uint16_t table = ((tile & 0x01u) != 0) ? 0x1000u : 0x0000u;
            uint16_t tile_index = static_cast<uint16_t>(tile & 0xFEu);
            if (row >= 8) {
                tile_index = static_cast<uint16_t>(tile_index + 1u);
                row -= 8;
            }
            address = static_cast<uint16_t>(table | (tile_index << 4) | static_cast<uint16_t>(row));
        }

        LineSprite sprite;
        sprite.x = x;
        sprite.attr = attr;
        sprite.lo = ppu_read(address);
        sprite.hi = ppu_read(static_cast<uint16_t>(address + 8u));
        sprite.zero = (i == 0);
        line_sprites_[static_cast<std::size_t>(line_sprite_count_)] = sprite;
        ++line_sprite_count_;
    }

    if (overflow) {
        status_ = static_cast<uint8_t>(status_ | kStatusSpriteOverflow);
    }
}

// ---------------------------------------------------------------------------
// Pixel composition
// ---------------------------------------------------------------------------

void Ppu::render_pixel(int x) {
    const bool bg_enabled = (mask_ & 0x08u) != 0;
    const bool sp_enabled = (mask_ & 0x10u) != 0;
    const bool bg_left = (mask_ & 0x02u) != 0;
    const bool sp_left = (mask_ & 0x04u) != 0;

    uint8_t bg_pixel = 0;
    uint8_t bg_palette = 0;
    if (bg_enabled && (bg_left || x >= 8)) {
        const uint16_t bit = static_cast<uint16_t>(0x8000u >> fine_x_);
        const uint8_t p0 = ((bg_shifter_lo_ & bit) != 0) ? 1u : 0u;
        const uint8_t p1 = ((bg_shifter_hi_ & bit) != 0) ? 1u : 0u;
        bg_pixel = static_cast<uint8_t>((p1 << 1) | p0);
        const uint8_t a0 = ((bg_shifter_attr_lo_ & bit) != 0) ? 1u : 0u;
        const uint8_t a1 = ((bg_shifter_attr_hi_ & bit) != 0) ? 1u : 0u;
        bg_palette = static_cast<uint8_t>((a1 << 1) | a0);
    }

    uint8_t sp_pixel = 0;
    uint8_t sp_palette = 0;
    bool sp_behind_bg = false;
    bool sp_is_zero = false;
    if (sp_enabled && (sp_left || x >= 8)) {
        for (int i = 0; i < line_sprite_count_; ++i) {
            const LineSprite& s = line_sprites_[static_cast<std::size_t>(i)];
            const int dx = x - static_cast<int>(s.x);
            if (dx < 0 || dx >= 8) {
                continue;
            }
            const unsigned bit_index = ((s.attr & 0x40u) != 0) ? static_cast<unsigned>(dx)
                                                                : static_cast<unsigned>(7 - dx);
            const uint8_t pixel = static_cast<uint8_t>(((s.lo >> bit_index) & 1u) |
                                                       (((s.hi >> bit_index) & 1u) << 1));
            if (pixel == 0) {
                continue; // transparent: let a lower-priority OAM sprite win
            }
            sp_pixel = pixel;
            sp_palette = static_cast<uint8_t>(s.attr & 0x03u);
            sp_behind_bg = (s.attr & 0x20u) != 0;
            sp_is_zero = s.zero;
            break;
        }
    }

    // Sprite 0 hit: opaque sprite 0 pixel over opaque BG pixel, never at x=255.
    if (sp_is_zero && sp_pixel != 0 && bg_pixel != 0 && x != 255) {
        status_ = static_cast<uint8_t>(status_ | kStatusSprite0Hit);
    }

    uint16_t palette_address = 0x3F00u;
    if (bg_pixel == 0 && sp_pixel == 0) {
        palette_address = 0x3F00u;
    } else if (bg_pixel == 0) {
        palette_address = static_cast<uint16_t>(0x3F10u | (static_cast<uint16_t>(sp_palette) << 2) | sp_pixel);
    } else if (sp_pixel == 0) {
        palette_address = static_cast<uint16_t>(0x3F00u | (static_cast<uint16_t>(bg_palette) << 2) | bg_pixel);
    } else if (!sp_behind_bg) {
        palette_address = static_cast<uint16_t>(0x3F10u | (static_cast<uint16_t>(sp_palette) << 2) | sp_pixel);
    } else {
        palette_address = static_cast<uint16_t>(0x3F00u | (static_cast<uint16_t>(bg_palette) << 2) | bg_pixel);
    }

    framebuffer_[static_cast<std::size_t>(scanline_) * kWidth + static_cast<std::size_t>(x)] =
        color_from_palette(palette_address);
}

// ---------------------------------------------------------------------------
// Dot clock
// ---------------------------------------------------------------------------

void Ppu::advance_position() {
    // Odd frames with rendering enabled skip dot 340 of the pre-render scanline.
    if (scanline_ == kPreRenderScanline && dot_ == 339 && odd_frame_ && rendering_enabled()) {
        dot_ = 0;
        scanline_ = 0;
        odd_frame_ = !odd_frame_;
        ++frame_count_;
        return;
    }

    ++dot_;
    if (dot_ >= kDotsPerScanline) {
        dot_ = 0;
        ++scanline_;
        if (scanline_ >= kScanlinesPerFrame) {
            scanline_ = 0;
            odd_frame_ = !odd_frame_;
            ++frame_count_;
        }
    }
}

void Ppu::clock() {
    const bool rendering = rendering_enabled();
    const bool visible_line = (scanline_ < kHeight);
    const bool pre_render_line = (scanline_ == kPreRenderScanline);

    // VBlank and pre-render flag events.
    if (pre_render_line && dot_ == 1) {
        status_ = static_cast<uint8_t>(status_ & static_cast<uint8_t>(~(kStatusVBlank | kStatusSprite0Hit | kStatusSpriteOverflow)));
        update_nmi_line();
    }
    if (scanline_ == kVBlankScanline && dot_ == 1) {
        if (suppress_vblank_) {
            // An earlier $2002 read in the race window suppressed this frame's
            // vblank flag and NMI.
            suppress_vblank_ = false;
        } else {
            status_ = static_cast<uint8_t>(status_ | kStatusVBlank);
            update_nmi_line();
        }
    }

    // Visible pixels.
    if (visible_line && dot_ >= 1 && dot_ <= 256) {
        if (rendering) {
            // Reload the low byte of the 16-bit shifters at dots 9, 17, ..., 249.
            if (dot_ >= 9 && dot_ <= 249 && ((dot_ - 1) & 7) == 0) {
                reload_background_low();
            }
            render_pixel(dot_ - 1);
        } else {
            render_backdrop_pixel(dot_ - 1);
        }
    }

    if (rendering && (visible_line || pre_render_line)) {
        // Tile fetches for the current line (1-256) and the next line (321-336).
        if ((dot_ >= 1 && dot_ <= 256) || (dot_ >= 321 && dot_ <= 336)) {
            background_fetch_step(dot_);
        }

        if (visible_line) {
            if (dot_ >= 1 && dot_ <= 256) {
                shift_background();
                if (dot_ == 256) {
                    increment_y();
                }
            }
            if (dot_ == 257) {
                copy_x();
                reload_background_low(); // keep latches coherent; overwritten by prefetch
                const int target = scanline_ + 1;
                if (target < kHeight) {
                    evaluate_sprites(target);
                } else {
                    line_sprite_count_ = 0;
                }
            }
            // Prefetch: dot 329 loads tile 0 into the low byte; dots 330-337
            // shift it into the high byte; dot 337 then loads tile 1.
            if (dot_ == 329) {
                reload_background_low();
            }
            if (dot_ >= 330 && dot_ <= 337) {
                shift_background();
                if (dot_ == 337) {
                    reload_background_low();
                }
            }
        } else {
            // Pre-render scanline: same fetch rhythm, no pixels emitted.
            if (dot_ == 256) {
                increment_y();
            }
            if (dot_ == 257) {
                copy_x();
                evaluate_sprites(0);
            }
            if (dot_ == 280) {
                // Real hardware copies vertical bits during dots 280-304.
                copy_y();
            }
            if (dot_ == 329) {
                reload_background_low();
            }
            if (dot_ >= 330 && dot_ <= 337) {
                shift_background();
                if (dot_ == 337) {
                    reload_background_low();
                }
            }
        }
    }

    advance_position();
}

} // namespace nes
