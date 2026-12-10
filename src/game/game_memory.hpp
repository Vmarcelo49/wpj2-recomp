/*
 * WPJ2 Recomp - access to the game's RDRAM from host code.
 *
 * N64Recomp keeps RDRAM in host byte order with every 32-bit word stored
 * natively. Bytes and halfwords are addressed with an XOR (3 and 2) inside
 * their word, exactly like the generated MEM_B/MEM_H macros. These helpers
 * take N64 virtual addresses (0x80000000-based) and hide that layout.
 *
 * Only call the read/write helpers from a game thread (for example the
 * input callbacks): ultramodern runs one game thread at a time, so that is
 * where game memory can be touched without racing the game itself.
 */

#ifndef WPJ2_GAME_MEMORY_HPP
#define WPJ2_GAME_MEMORY_HPP

#include <cstdint>
#include <filesystem>
#include <string>

namespace wpj2::mem {

// Size of the RDRAM window the helpers accept (the game uses 8 MiB).
constexpr uint32_t kRdramSize = 0x800000;

void set_rdram(uint8_t* rdram);
bool ready();

// True when [vaddr, vaddr + size) lies inside the accepted RDRAM window.
bool valid(uint32_t vaddr, uint32_t size);

uint8_t  read_u8(uint32_t vaddr);
uint16_t read_u16(uint32_t vaddr);
uint32_t read_u32(uint32_t vaddr);
float    read_f32(uint32_t vaddr);

void write_u8(uint32_t vaddr, uint8_t value);
void write_u16(uint32_t vaddr, uint16_t value);
void write_u32(uint32_t vaddr, uint32_t value);
void write_f32(uint32_t vaddr, float value);

// Host pointer to the 32-bit word holding vaddr (for debuggers), or null.
uint8_t* host_word(uint32_t vaddr);

// Writes RDRAM as a big-endian image (byte 0 = 0x80000000), the layout used
// by emulators and the decompilation, so offline tools can diff dumps.
bool dump(const std::filesystem::path& path, std::string* error = nullptr);

} // namespace wpj2::mem

#endif // WPJ2_GAME_MEMORY_HPP
