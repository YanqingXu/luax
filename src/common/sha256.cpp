#include "common/sha256.hpp"

#include <array>
#include <bit>
#include <cstdint>

namespace Lua {
namespace {

constexpr std::array<std::uint32_t, 64> roundConstants = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
};

constexpr std::array<std::uint32_t, 8> initialState = {
    0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU, 0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
};

class Hasher final {
public:
    void update(std::span<const std::byte> input) noexcept {
        totalBytes_ += static_cast<std::uint64_t>(input.size());
        for (const std::byte value : input) {
            block_[blockSize_++] = value;
            if (blockSize_ == block_.size()) {
                transform();
                blockSize_ = 0;
            }
        }
    }

    [[nodiscard]] Sha256Digest finish() noexcept {
        const std::uint64_t bitCount = totalBytes_ * 8U;
        block_[blockSize_++] = std::byte{0x80};
        if (blockSize_ > 56) {
            while (blockSize_ < block_.size()) {
                block_[blockSize_++] = std::byte{0};
            }
            transform();
            blockSize_ = 0;
        }
        while (blockSize_ < 56) {
            block_[blockSize_++] = std::byte{0};
        }
        for (unsigned index = 0; index < 8; ++index) {
            const unsigned shift = (7U - index) * 8U;
            block_[blockSize_++] = std::byte((bitCount >> shift) & 0xffU);
        }
        transform();

        Sha256Digest digest{};
        for (std::size_t word = 0; word < state_.size(); ++word) {
            for (unsigned byte = 0; byte < 4; ++byte) {
                digest[word * 4 + byte] = std::byte((state_[word] >> ((3U - byte) * 8U)) & 0xffU);
            }
        }
        return digest;
    }

private:
    std::array<std::uint32_t, 8> state_ = initialState;
    std::array<std::byte, 64> block_{};
    std::size_t blockSize_ = 0;
    std::uint64_t totalBytes_ = 0;

    void transform() noexcept {
        std::array<std::uint32_t, 64> words{};
        for (std::size_t index = 0; index < 16; ++index) {
            words[index] = (static_cast<std::uint32_t>(std::to_integer<unsigned char>(block_[index * 4])) << 24U) |
                           (static_cast<std::uint32_t>(std::to_integer<unsigned char>(block_[index * 4 + 1])) << 16U) |
                           (static_cast<std::uint32_t>(std::to_integer<unsigned char>(block_[index * 4 + 2])) << 8U) |
                           static_cast<std::uint32_t>(std::to_integer<unsigned char>(block_[index * 4 + 3]));
        }
        for (std::size_t index = 16; index < words.size(); ++index) {
            const std::uint32_t x = words[index - 15];
            const std::uint32_t y = words[index - 2];
            const std::uint32_t sigma0 = std::rotr(x, 7) ^ std::rotr(x, 18) ^ (x >> 3U);
            const std::uint32_t sigma1 = std::rotr(y, 17) ^ std::rotr(y, 19) ^ (y >> 10U);
            words[index] = words[index - 16] + sigma0 + words[index - 7] + sigma1;
        }

        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];
        for (std::size_t index = 0; index < words.size(); ++index) {
            const std::uint32_t sum1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
            const std::uint32_t choice = (e & f) ^ (~e & g);
            const std::uint32_t temporary1 = h + sum1 + choice + roundConstants[index] + words[index];
            const std::uint32_t sum0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
            const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temporary2 = sum0 + majority;
            h = g;
            g = f;
            f = e;
            e = d + temporary1;
            d = c;
            c = b;
            b = a;
            a = temporary1 + temporary2;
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
};

} // namespace

Sha256Digest sha256(std::span<const std::byte> input) noexcept {
    Hasher hasher;
    hasher.update(input);
    return hasher.finish();
}

} // namespace Lua
