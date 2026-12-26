#pragma once

#include <array>
#include <cstdint>

namespace nes {

class Cartridge;

// 2C02 PPU: CPU register interface, loopy scroll registers, background and
// sprite pipelines, vblank/NMI generation and the 256x240 XRGB framebuffer.
class Ppu {
public:
    static constexpr int kWidth = 256;
    static constexpr int kHeight = 240;
    static constexpr int kDotsPerScanline = 341;
    static constexpr int kScanlinesPerFrame = 262;
    static constexpr int kPreRenderScanline = 261;
    static constexpr int kVBlankScanline = 241;

    using Framebuffer = std::array<uint32_t, kWidth * kHeight>;

    Ppu();

    // Cartridge must outlive the PPU. Mapper 0 maps pattern tables to 8 KiB CHR.
    void set_cartridge(Cartridge* cartridge);

    // Cold power-on: clears VRAM, palette, OAM and framebuffer, then resets
    // registers and timing.
    void power_on();

    // Hardware reset: resets registers, scroll latches, NMI and timing while
    // preserving VRAM, palette RAM, OAM and the framebuffer contents.
    void reset();

    // Advances the PPU by exactly one PPU dot. The Bus calls this three times
    // per CPU cycle.
    void clock();

    // CPU-facing registers mirrored at $2000-$3FFF (index = address & 7).
    uint8_t cpu_read(uint8_t reg);
    void cpu_write(uint8_t reg, uint8_t value);
    // Side-effect-free read of the value a CPU $2002-$2007 read would return.
    uint8_t peek_register(uint8_t reg) const;

    // $4014 OAM DMA helper: copies 256 bytes starting at OAMADDR, wrapping in
    // OAM. Bus::read/$4014 models the actual timed DMA bus sequence.
    void dma_oam(const uint8_t* data);

    // PPU address space ($0000-$3FFF): pattern tables, nametables, palette.
    uint8_t ppu_read(uint16_t address) const;
    void ppu_write(uint16_t address, uint8_t value);

    // NMI edge handshake with the CPU (through Bus).
    bool nmi_pending() const { return nmi_pending_; }
    void consume_nmi() { nmi_pending_ = false; }

    const Framebuffer& framebuffer() const { return framebuffer_; }
    uint64_t frame_count() const { return frame_count_; }
    int scanline() const { return scanline_; }
    int dot() const { return dot_; }
    uint8_t status() const { return status_; }
    uint8_t control() const { return ctrl_; }
    uint8_t mask() const { return mask_; }
    uint8_t oam_address() const { return oam_addr_; }
    uint16_t vram_address() const { return v_; }
    uint16_t temp_address() const { return t_; }
    uint8_t fine_x() const { return fine_x_; }
    bool write_latch() const { return w_; }
    bool rendering_enabled() const { return (mask_ & 0x18u) != 0; }
    const std::array<uint8_t, 32>& palette() const { return palette_; }
    const std::array<uint8_t, 256>& oam() const { return oam_; }

private:
    struct LineSprite {
        uint8_t x = 0;
        uint8_t attr = 0;
        uint8_t lo = 0;
        uint8_t hi = 0;
        bool zero = false;
    };

    // PPU address decoding.
    uint16_t mirror_nametable(uint16_t address) const;
    static uint8_t mirrored_palette_index(uint16_t address);
    uint8_t palette_read(uint16_t address) const;
    void palette_write(uint16_t address, uint8_t value);
    uint8_t pattern_read(uint16_t address) const;
    uint32_t color_from_palette(uint16_t palette_address) const;
    void render_backdrop_pixel(int x);

    // Loopy v/t/x/w helpers.
    void increment_x();
    void increment_y();
    void copy_x();
    void copy_y();
    void increment_vram_address();
    void update_nmi_line();

    // Background pipeline.
    void background_fetch_step(int dot);
    void reload_background_low();
    void shift_background();
    void render_pixel(int x);

    // Sprite pipeline.
    void evaluate_sprites(int target_scanline);

    void advance_position();

    Cartridge* cartridge_ = nullptr;

    std::array<uint8_t, 2048> vram_{};   // 2 KiB nametable RAM
    std::array<uint8_t, 32> palette_{};  // 28 used entries, mirrored
    std::array<uint8_t, 256> oam_{};
    std::array<LineSprite, 8> line_sprites_{};
    int line_sprite_count_ = 0;

    // Registers.
    uint8_t ctrl_ = 0;
    uint8_t mask_ = 0;
    uint8_t status_ = 0;
    uint8_t oam_addr_ = 0;
    uint8_t io_db_ = 0; // PPU I/O open-bus latch
    uint16_t v_ = 0;
    uint16_t t_ = 0;
    uint8_t fine_x_ = 0;
    bool w_ = false;
    uint8_t read_buffer_ = 0;

    bool nmi_line_ = false;
    bool nmi_pending_ = false;
    bool suppress_vblank_ = false;

    // Background fetch latches and 16-bit shifters.
    uint8_t bg_next_tile_id_ = 0;
    uint8_t bg_next_tile_attr_ = 0;
    uint8_t bg_next_tile_lo_ = 0;
    uint8_t bg_next_tile_hi_ = 0;
    uint16_t bg_shifter_lo_ = 0;
    uint16_t bg_shifter_hi_ = 0;
    uint16_t bg_shifter_attr_lo_ = 0;
    uint16_t bg_shifter_attr_hi_ = 0;

    int scanline_ = 0;
    int dot_ = 0;
    bool odd_frame_ = false;
    uint64_t frame_count_ = 0;
    Framebuffer framebuffer_{};
};

} // namespace nes
