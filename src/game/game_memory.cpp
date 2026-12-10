/*
 * WPJ2 Recomp - access to the game's RDRAM from host code.
 */

#include "game_memory.hpp"

#include <atomic>
#include <cstring>
#include <fstream>
#include <vector>

namespace wpj2::mem {

namespace {
    std::atomic<uint8_t*> g_rdram{nullptr};

    // Offset of the 32-bit host word that holds the given N64 address.
    inline uint32_t offset_of(uint32_t vaddr) {
        return vaddr - 0x80000000u;
    }
}

void set_rdram(uint8_t* rdram) {
    g_rdram.store(rdram);
}

uint8_t* host_word(uint32_t vaddr) {
    if (!valid(vaddr & ~3u, 4)) return nullptr;
    return g_rdram.load() + offset_of(vaddr & ~3u);
}

bool ready() {
    return g_rdram.load() != nullptr;
}

bool valid(uint32_t vaddr, uint32_t size) {
    if (!ready() || vaddr < 0x80000000u) return false;
    const uint64_t end = uint64_t(offset_of(vaddr)) + size;
    return end <= kRdramSize;
}

uint8_t read_u8(uint32_t vaddr) {
    if (!valid(vaddr, 1)) return 0;
    return g_rdram.load()[offset_of(vaddr) ^ 3];
}

uint16_t read_u16(uint32_t vaddr) {
    if (!valid(vaddr, 2) || (vaddr & 1)) return 0;
    uint16_t value;
    std::memcpy(&value, g_rdram.load() + (offset_of(vaddr) ^ 2), sizeof(value));
    return value;
}

uint32_t read_u32(uint32_t vaddr) {
    if (!valid(vaddr, 4) || (vaddr & 3)) return 0;
    uint32_t value;
    std::memcpy(&value, g_rdram.load() + offset_of(vaddr), sizeof(value));
    return value;
}

float read_f32(uint32_t vaddr) {
    const uint32_t bits = read_u32(vaddr);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void write_u8(uint32_t vaddr, uint8_t value) {
    if (!valid(vaddr, 1)) return;
    g_rdram.load()[offset_of(vaddr) ^ 3] = value;
}

void write_u16(uint32_t vaddr, uint16_t value) {
    if (!valid(vaddr, 2) || (vaddr & 1)) return;
    std::memcpy(g_rdram.load() + (offset_of(vaddr) ^ 2), &value, sizeof(value));
}

void write_u32(uint32_t vaddr, uint32_t value) {
    if (!valid(vaddr, 4) || (vaddr & 3)) return;
    std::memcpy(g_rdram.load() + offset_of(vaddr), &value, sizeof(value));
}

void write_f32(uint32_t vaddr, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    write_u32(vaddr, bits);
}

bool dump(const std::filesystem::path& path, std::string* error) {
    uint8_t* rdram = g_rdram.load();
    if (rdram == nullptr) {
        if (error) *error = "RDRAM is not available yet";
        return false;
    }
    std::vector<uint8_t> image(kRdramSize);
    for (uint32_t offset = 0; offset < kRdramSize; offset += 4) {
        uint32_t word;
        std::memcpy(&word, rdram + offset, sizeof(word));
        image[offset + 0] = uint8_t(word >> 24);
        image[offset + 1] = uint8_t(word >> 16);
        image[offset + 2] = uint8_t(word >> 8);
        image[offset + 3] = uint8_t(word);
    }
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out || !out.write(reinterpret_cast<const char*>(image.data()), image.size())) {
        if (error) *error = "cannot write " + path.string();
        return false;
    }
    return true;
}

} // namespace wpj2::mem
