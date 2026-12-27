#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

// Little-endian byte writer/reader shared by the savestate blocks. Every block
// starts with a four-character tag and ends with an explicit field count, so a
// state written by another build is rejected instead of half-loaded.
namespace state {

class Writer {
public:
    void U8(uint8_t value) { m_bytes.push_back(value); }
    void U16(uint16_t value) {
        U8(uint8_t(value));
        U8(uint8_t(value >> 8));
    }
    void U32(uint32_t value) {
        U16(uint16_t(value));
        U16(uint16_t(value >> 16));
    }
    void U64(uint64_t value) {
        U32(uint32_t(value));
        U32(uint32_t(value >> 32));
    }
    void I16(int16_t value) { U16(uint16_t(value)); }
    void I32(int32_t value) { U32(uint32_t(value)); }
    void Bool(bool value) { U8(value ? 1 : 0); }
    void Tag(const char* tag) { Bytes(tag, 4); }
    void Bytes(const void* data, size_t size) {
        const auto* first = static_cast<const uint8_t*>(data);
        m_bytes.insert(m_bytes.end(), first, first + size);
    }
    void Append(const std::vector<uint8_t>& other) {
        m_bytes.insert(m_bytes.end(), other.begin(), other.end());
    }
    std::vector<uint8_t>& Data() { return m_bytes; }
    const std::vector<uint8_t>& Data() const { return m_bytes; }

private:
    std::vector<uint8_t> m_bytes;
};

class Reader {
public:
    Reader(const uint8_t* data, size_t size) : m_data(data), m_size(size) {}

    bool Ok() const { return !m_failed; }
    size_t Remaining() const { return m_failed ? 0 : m_size - m_pos; }

    uint8_t U8() {
        if (m_pos + 1 > m_size) {
            m_failed = true;
            return 0;
        }
        return m_data[m_pos++];
    }
    uint16_t U16() {
        const uint16_t low = U8();
        return uint16_t(low | (U8() << 8));
    }
    uint32_t U32() {
        const uint32_t low = U16();
        return low | (uint32_t(U16()) << 16);
    }
    uint64_t U64() {
        const uint64_t low = U32();
        return low | (uint64_t(U32()) << 32);
    }
    int16_t I16() { return int16_t(U16()); }
    int32_t I32() { return int32_t(U32()); }
    bool Bool() { return U8() != 0; }
    bool Tag(const char* tag) {
        if (m_pos + 4 > m_size || std::memcmp(m_data + m_pos, tag, 4) != 0) {
            m_failed = true;
            return false;
        }
        m_pos += 4;
        return true;
    }
    void Bytes(void* out, size_t size) {
        if (m_pos + size > m_size) {
            m_failed = true;
            std::memset(out, 0, size);
            return;
        }
        std::memcpy(out, m_data + m_pos, size);
        m_pos += size;
    }

private:
    const uint8_t* m_data = nullptr;
    size_t m_size = 0;
    size_t m_pos = 0;
    bool m_failed = false;
};

}  // namespace state
