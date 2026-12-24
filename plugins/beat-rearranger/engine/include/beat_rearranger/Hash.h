#pragma once
// Stateless, hash-based decisions. Never use a running RNG anywhere in the engine:
// every decision is hash(seed, salt, index, candidate...) so results don't depend on
// where playback started or in what order things were computed.

#include <cstdint>
#include <initializer_list>

namespace beat_rearranger {

constexpr uint64_t splitmix64(uint64_t x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

inline uint64_t hashKeys(uint64_t seed, std::initializer_list<uint64_t> keys)
{
    uint64_t h = splitmix64(seed ^ 0xA0761D6478BD642Full);
    for (uint64_t k : keys)
        h = splitmix64(h ^ splitmix64(k + 0x632BE59BD9B4E019ull));
    return h;
}

// Uniform double in [0, 1).
inline double toUnit(uint64_t h) { return double(h >> 11) * 0x1.0p-53; }

// Uniform double in (0, 1]: safe to take the log of.
inline double toUnitOpen(uint64_t h) { return (double(h >> 11) + 1.0) * 0x1.0p-53; }

// One salt per kind of decision, so decisions never share hash streams.
enum Salt : uint64_t
{
    kSaltSlotChange = 0x5107'0001,
    kSaltCandidate,
    kSaltChunkChange,
    kSaltChunkShift,
    kSaltLengthGate,
    kSaltLengthPick,
    kSaltArbitrary,
    kSaltHitChange,
    kSaltHitCandidate,
    kSaltHitArbitrary,
    kSaltSpread,
    kSaltAddGate,
    kSaltAddSource,
    kSaltRemove,
    kSaltPhase,
    kSaltRepeat,
};

} // namespace beat_rearranger
