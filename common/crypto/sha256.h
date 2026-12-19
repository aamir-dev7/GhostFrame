#pragma once

// Minimal, dependency-free SHA-256 for integrity checks inside the installer and
// the injection path. Both run in contexts where linking bcrypt would need target
// changes (and the injection path must never pull in more imports than needed),
// so this is a plain implementation. It is only used to compare digests of files
// this installer wrote; it does not pretend to be a general-purpose crypto
// library.

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace ce::crypto {

class Sha256 {
public:
    Sha256() { Reset(); }

    void Reset() {
        state_ = {0x6a09e667ull, 0xbb67ae85ull, 0x3c6ef372ull, 0xa54ff53aull,
                  0x510e527full, 0x9b05688cull, 0x1f83d9abull, 0x5be0cd19ull};
        buffered_ = 0;
        totalBits_ = 0;
    }

    void Update(const void* data, size_t length) {
        const auto* bytes = static_cast<const unsigned char*>(data);
        totalBits_ += static_cast<uint64_t>(length) * 8ull;
        while (length > 0) {
            if (buffered_ == 0 && length >= 64) {
                ProcessBlock(bytes);
                bytes += 64;
                length -= 64;
                continue;
            }
            const size_t take = std::min(length, sizeof(buffer_) - buffered_);
            std::memcpy(buffer_.data() + buffered_, bytes, take);
            buffered_ += take;
            bytes += take;
            length -= take;
            if (buffered_ == 64) {
                ProcessBlock(buffer_.data());
                buffered_ = 0;
            }
        }
    }

    // Returns the digest as 64 lowercase hex characters.
    std::string FinishHex() {
        static constexpr char kHex[] = "0123456789abcdef";
        const uint64_t totalBits = totalBits_;
        const unsigned char oneBit = 0x80;
        Update(&oneBit, 1);
        unsigned char zero = 0;
        while (buffered_ != 56)
            Update(&zero, 1);
        std::array<unsigned char, 8> lengthBytes{};
        for (size_t i = 0; i < 8; ++i)
            lengthBytes[i] = static_cast<unsigned char>((totalBits >> (56 - i * 8)) & 0xff);
        // Update() would add to totalBits_; the length block must not change it.
        const uint64_t savedBits = totalBits_;
        Update(lengthBytes.data(), lengthBytes.size());
        totalBits_ = savedBits;

        std::string hex;
        hex.reserve(64);
        for (const uint32_t word : state_) {
            for (int shift = 24; shift >= 0; shift -= 8) {
                const unsigned char byte = static_cast<unsigned char>((word >> shift) & 0xff);
                hex += kHex[byte >> 4];
                hex += kHex[byte & 15];
            }
        }
        return hex;
    }

private:
    static uint32_t Rotr(uint32_t value, unsigned bits) {
        return (value >> bits) | (value << (32 - bits));
    }

    void ProcessBlock(const unsigned char* block) {
        static constexpr uint32_t kRoundConstants[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

        uint32_t w[64];
        for (size_t i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
                   (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (size_t i = 16; i < 64; ++i) {
            const uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (size_t i = 0; i < 64; ++i) {
            const uint32_t s1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + w[i];
            const uint32_t s0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<uint32_t, 8> state_{};
    std::array<unsigned char, 64> buffer_{};
    size_t buffered_ = 0;
    uint64_t totalBits_ = 0;
};

inline bool IsSha256HexDigest(std::string_view text) {
    if (text.size() != 64)
        return false;
    for (const char character : text) {
        const bool hex = (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f') ||
                         (character >= 'A' && character <= 'F');
        if (!hex)
            return false;
    }
    return true;
}

// Hashes a file in binary chunks. Returns an empty string when the file cannot
// be read (missing, directory, permission error).
inline std::string FileSha256Hex(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return {};
    Sha256 hash;
    std::array<char, 65536> buffer{};
    while (file) {
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize read = file.gcount();
        if (read > 0)
            hash.Update(buffer.data(), static_cast<size_t>(read));
        if (!file)
            break;
    }
    if (file.bad())
        return {};
    return hash.FinishHex();
}

}  // namespace ce::crypto
