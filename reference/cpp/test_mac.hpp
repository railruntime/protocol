// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pairing.hpp"
#include <openssl/hmac.h>

struct HostMac {
    railruntime::pairing::Keys keys;
    template<class Frame>
    bool sign(Frame& f) const {
        unsigned length{};
        return HMAC(EVP_sha256(), keys.data() + 32, 32, f.data(), (f.size() - 32),
                    f.data() + (f.size() - 32), &length) && length == 32;
    }
    template<class Frame>
    bool verify(Frame f) const {
        const Frame original = f;
        return sign(f) && CRYPTO_memcmp(f.data() + (f.size() - 32),
                                       original.data() + (f.size() - 32), 32) == 0;
    }
};
