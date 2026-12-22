#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// Minimal ZIP reader (stored + deflate) with a self-contained inflate, so the
// build keeps its "no external libraries" rule. Only what a ROM archive needs:
// no encryption, no zip64, no multi-disk.
namespace zip {

namespace detail {

constexpr uint32_t kMaxEntryBytes = 16u * 1024u * 1024u;

struct Huffman {
    short count[16];
    short symbol[288];
};

// LSB-first bit reader over the raw deflate stream.
class Inflater {
public:
    Inflater(const uint8_t* data, size_t size, std::vector<uint8_t>& out)
        : m_in(data), m_size(size), m_out(out) {}

    bool Run() {
        bool last = false;
        while (!last && !m_error) {
            last = Bits(1) != 0;
            const int type = Bits(2);
            if (m_error) return false;
            switch (type) {
                case 0: Stored(); break;
                case 1: FixedBlock(); break;
                case 2: DynamicBlock(); break;
                default: m_error = true; break;
            }
        }
        return !m_error;
    }

private:
    const uint8_t* m_in;
    size_t m_size;
    size_t m_pos = 0;
    std::vector<uint8_t>& m_out;
    uint32_t m_bitbuf = 0;
    int m_bitcount = 0;
    bool m_error = false;

    int Bits(int need) {
        while (m_bitcount < need) {
            if (m_pos >= m_size) {
                m_error = true;
                return 0;
            }
            m_bitbuf |= static_cast<uint32_t>(m_in[m_pos++]) << m_bitcount;
            m_bitcount += 8;
        }
        const int value = static_cast<int>(m_bitbuf & ((1u << need) - 1u));
        m_bitbuf >>= need;
        m_bitcount -= need;
        return value;
    }

    void Build(Huffman& h, const short* lengths, int count) {
        for (int len = 0; len < 16; ++len) h.count[len] = 0;
        for (int i = 0; i < count; ++i) h.count[lengths[i]]++;
        h.count[0] = 0;
        short offsets[16] = {0};
        for (int len = 1; len < 15; ++len) offsets[len + 1] = static_cast<short>(offsets[len] + h.count[len]);
        for (int i = 0; i < count; ++i) {
            if (lengths[i]) h.symbol[offsets[lengths[i]]++] = static_cast<short>(i);
        }
    }

    int Decode(const Huffman& h) {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len < 16; ++len) {
            code |= Bits(1);
            if (m_error) return -1;
            const int count = h.count[len];
            if (code - count < first) return h.symbol[index + (code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }

    void Stored() {
        m_bitbuf = 0;
        m_bitcount = 0;
        if (m_pos + 4 > m_size) {
            m_error = true;
            return;
        }
        const unsigned len = static_cast<unsigned>(m_in[m_pos]) | (static_cast<unsigned>(m_in[m_pos + 1]) << 8);
        const unsigned nlen = static_cast<unsigned>(m_in[m_pos + 2]) | (static_cast<unsigned>(m_in[m_pos + 3]) << 8);
        m_pos += 4;
        if ((len ^ 0xFFFFu) != nlen || m_pos + len > m_size || m_out.size() + len > kMaxEntryBytes) {
            m_error = true;
            return;
        }
        m_out.insert(m_out.end(), m_in + m_pos, m_in + m_pos + len);
        m_pos += len;
    }

    void Codes(const Huffman& lencode, const Huffman& distcode) {
        static constexpr short kLengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                                  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr short kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                                   3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static constexpr short kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                                                193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                                6145, 8193, 12289, 16385, 24577};
        static constexpr short kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                                 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

        while (!m_error) {
            const int symbol = Decode(lencode);
            if (symbol < 0) {
                m_error = true;
                return;
            }
            if (symbol < 256) {
                if (m_out.size() >= kMaxEntryBytes) {
                    m_error = true;
                    return;
                }
                m_out.push_back(static_cast<uint8_t>(symbol));
                continue;
            }
            if (symbol == 256) return;

            const int lengthIndex = symbol - 257;
            if (lengthIndex >= 29) {
                m_error = true;
                return;
            }
            const int length = kLengthBase[lengthIndex] + Bits(kLengthExtra[lengthIndex]);
            const int distSymbol = Decode(distcode);
            if (distSymbol < 0 || distSymbol >= 30) {
                m_error = true;
                return;
            }
            const int distance = kDistBase[distSymbol] + Bits(kDistExtra[distSymbol]);
            if (m_error || distance <= 0 || static_cast<size_t>(distance) > m_out.size()) {
                m_error = true;
                return;
            }
            const size_t start = m_out.size() - static_cast<size_t>(distance);
            for (int i = 0; i < length; ++i) m_out.push_back(m_out[start + static_cast<size_t>(i)]);
            if (m_out.size() > kMaxEntryBytes) m_error = true;
        }
    }

    void FixedBlock() {
        Huffman lencode{};
        Huffman distcode{};
        short lengths[288];
        int index = 0;
        for (; index < 144; ++index) lengths[index] = 8;
        for (; index < 256; ++index) lengths[index] = 9;
        for (; index < 280; ++index) lengths[index] = 7;
        for (; index < 288; ++index) lengths[index] = 8;
        Build(lencode, lengths, 288);
        for (index = 0; index < 30; ++index) lengths[index] = 5;
        Build(distcode, lengths, 30);
        Codes(lencode, distcode);
    }

    void DynamicBlock() {
        static constexpr short kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int nlen = Bits(5) + 257;
        const int ndist = Bits(5) + 1;
        const int ncode = Bits(4) + 4;
        if (m_error || nlen > 286 || ndist > 30) {
            m_error = true;
            return;
        }

        short lengths[320] = {0};
        for (int i = 0; i < ncode; ++i) lengths[kOrder[i]] = static_cast<short>(Bits(3));
        Huffman lencode{};
        Build(lencode, lengths, 19);

        int index = 0;
        while (index < nlen + ndist) {
            int symbol = Decode(lencode);
            if (symbol < 0) {
                m_error = true;
                return;
            }
            if (symbol < 16) {
                lengths[index++] = static_cast<short>(symbol);
                continue;
            }
            short value = 0;
            int repeat = 0;
            if (symbol == 16) {
                if (index == 0) {
                    m_error = true;
                    return;
                }
                value = lengths[index - 1];
                repeat = 3 + Bits(2);
            } else if (symbol == 17) {
                repeat = 3 + Bits(3);
            } else {
                repeat = 11 + Bits(7);
            }
            if (m_error || index + repeat > nlen + ndist) {
                m_error = true;
                return;
            }
            while (repeat-- > 0) lengths[index++] = value;
        }

        if (lengths[256] == 0) {
            m_error = true;
            return;
        }
        Huffman litcode{};
        Huffman distcode{};
        Build(litcode, lengths, nlen);
        Build(distcode, lengths + nlen, ndist);
        Codes(litcode, distcode);
    }
};

}  // namespace detail

inline uint16_t Read16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

inline uint32_t Read32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

struct Entry {
    std::string name;
    uint16_t method = 0;
    uint32_t compressedSize = 0;
    uint32_t uncompressedSize = 0;
    uint32_t localOffset = 0;
};

inline bool ReadCentralDirectory(const std::vector<uint8_t>& archive, std::vector<Entry>& entries) {
    if (archive.size() < 22) return false;

    // The end-of-central-directory record sits at the end, after an optional
    // comment of up to 64 KB.
    const size_t searchLimit = archive.size() > 65557 ? archive.size() - 65557 : 0;
    size_t eocd = archive.size();
    for (size_t i = archive.size() - 22;; --i) {
        if (Read32(&archive[i]) == 0x06054b50u) {
            eocd = i;
            break;
        }
        if (i == searchLimit) return false;
    }

    const uint16_t count = Read16(&archive[eocd + 10]);
    size_t cursor = Read32(&archive[eocd + 16]);
    for (uint16_t i = 0; i < count; ++i) {
        if (cursor + 46 > archive.size() || Read32(&archive[cursor]) != 0x02014b50u) return false;
        Entry entry;
        entry.method = Read16(&archive[cursor + 10]);
        entry.compressedSize = Read32(&archive[cursor + 20]);
        entry.uncompressedSize = Read32(&archive[cursor + 24]);
        const uint16_t nameLen = Read16(&archive[cursor + 28]);
        const uint16_t extraLen = Read16(&archive[cursor + 30]);
        const uint16_t commentLen = Read16(&archive[cursor + 32]);
        entry.localOffset = Read32(&archive[cursor + 42]);
        if (cursor + 46 + nameLen > archive.size()) return false;
        entry.name.assign(reinterpret_cast<const char*>(&archive[cursor + 46]), nameLen);
        entries.push_back(entry);
        cursor += 46u + nameLen + extraLen + commentLen;
    }
    return !entries.empty();
}

inline bool ExtractEntry(const std::vector<uint8_t>& archive, const Entry& entry, std::vector<uint8_t>& out) {
    const size_t local = entry.localOffset;
    if (local + 30 > archive.size() || Read32(&archive[local]) != 0x04034b50u) return false;
    const uint16_t nameLen = Read16(&archive[local + 26]);
    const uint16_t extraLen = Read16(&archive[local + 28]);
    const size_t dataStart = local + 30 + nameLen + extraLen;
    if (dataStart + entry.compressedSize > archive.size()) return false;

    out.clear();
    out.reserve(entry.uncompressedSize < detail::kMaxEntryBytes ? entry.uncompressedSize : 0);
    const uint8_t* data = &archive[dataStart];

    if (entry.method == 0) {
        out.assign(data, data + entry.compressedSize);
    } else if (entry.method == 8) {
        detail::Inflater inflater(data, entry.compressedSize, out);
        if (!inflater.Run()) return false;
    } else {
        return false;
    }
    return out.size() == entry.uncompressedSize;
}

inline std::string ToLower(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

inline bool HasRomExtension(const std::string& name) {
    const std::string lower = ToLower(name);
    static constexpr const char* kExtensions[] = {".smc", ".sfc", ".fig", ".swc", ".bin"};
    for (const char* ext : kExtensions) {
        const size_t len = std::strlen(ext);
        if (lower.size() > len && lower.compare(lower.size() - len, len, ext) == 0) return true;
    }
    return false;
}

// Returns the first ROM-looking entry, or the largest entry when the archive
// does not name anything recognisable.
inline bool FindRomEntry(const std::vector<Entry>& entries, Entry& found) {
    bool haveRom = false;
    for (const Entry& entry : entries) {
        if (entry.uncompressedSize == 0) continue;
        if (!HasRomExtension(entry.name)) continue;
        if (!haveRom || entry.uncompressedSize > found.uncompressedSize) {
            found = entry;
            haveRom = true;
        }
    }
    if (haveRom) return true;

    for (const Entry& entry : entries) {
        if (entry.uncompressedSize == 0) continue;
        if (found.name.empty() || entry.uncompressedSize > found.uncompressedSize) found = entry;
    }
    return !found.name.empty();
}

inline bool IsZip(const std::vector<uint8_t>& data) {
    return data.size() > 4 && data[0] == 'P' && data[1] == 'K' && data[2] == 3 && data[3] == 4;
}

}  // namespace zip
