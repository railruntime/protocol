// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pairing.hpp"

namespace railruntime::pairing::storage {
// One NVS value binds the counter to the keys. CRC detects accidental damage only.
using Image = std::array<std::uint8_t, sizeof(Record) + 8>;
enum class Read { ok, missing, error };

inline std::uint32_t checksum(const Image& image) {
    std::uint32_t crc = UINT32_MAX;
    for (std::size_t i = 0; i < image.size() - 4; ++i) {
        crc ^= image[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

inline Image encode(const Record& record, std::uint32_t epoch) {
    Image bytes{};
    std::memcpy(bytes.data(), &record, sizeof record);
    for (unsigned i = 0; i < 4; ++i)
        bytes[sizeof record + i] = static_cast<std::uint8_t>(epoch >> (8 * i));
    const auto crc = checksum(bytes);
    for (unsigned i = 0; i < 4; ++i)
        bytes[sizeof record + 4 + i] = static_cast<std::uint8_t>(crc >> (8 * i));
    return bytes;
}

template<class Backend>
class Store {
    std::uint32_t epoch_{};
    bool ready_{};

    bool publish(const Record& r, std::uint32_t epoch) {
        ready_ = false;
        const auto bytes = encode(r, epoch);
        Image check{};
        if (!backend.write(bytes) || !backend.commit() ||
            backend.read(check) != Read::ok || check != bytes) return false;
        epoch_ = epoch;
        ready_ = true;
        return true;
    }
public:
    Backend backend{};

    template<class Generate>
    bool load(Record& r, Role role, const Address& mac, Generate generate) {
        ready_ = false;
        r = {};
        Image bytes{};
        Record candidate{};
        const auto status = backend.read(bytes);
        if (status == Read::missing) {
            candidate.local = {role, generate(), mac};
            if (!valid(candidate, role, mac) || !publish(candidate, 0)) return false;
        } else {
            if (status != Read::ok) return false;
            std::memcpy(&candidate, bytes.data(), sizeof candidate);
            std::uint32_t epoch = 0;
            for (unsigned i = 0; i < 4; ++i)
                epoch |= std::uint32_t{bytes[sizeof candidate + i]} << (8 * i);
            if (encode(candidate, epoch) != bytes || !valid(candidate, role, mac)) return false;
            epoch_ = epoch;
            ready_ = true;
        }
        r = candidate;
        return true;
    }

    bool save(const Record& r) { return ready_ && publish(r, epoch_); }

    bool reserve(const Record& r, std::uint32_t& epoch) {
        epoch = 0;
        if (!ready_ || !r.paired() || epoch_ == UINT32_MAX || !publish(r, epoch_ + 1))
            return false;
        epoch = epoch_;
        return true;
    }
};
}  // namespace railruntime::pairing::storage
