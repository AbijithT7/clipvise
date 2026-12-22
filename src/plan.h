// How to spend the bytes. Knows nothing of Windows, so that it can be tested anywhere.
#pragma once
#include <cstdint>
#include <string>

namespace clipvise {

struct Source {
    double seconds = 0;
    unsigned width = 0, height = 0;
    double fps = 30;
    bool sound = true;
    uint64_t bytes = 0;
};

struct Plan {
    enum class Kind { Shrink, Fits, TooLong } kind = Kind::Shrink;
    unsigned width = 0, height = 0;
    double fps = 30;
    unsigned video = 0, sound = 0;  // bits per second
    double longest = 0;             // seconds that fit at the lowest quality that is still watchable
};

constexpr uint64_t MB = 1000 * 1000;

// "squeeze" is below 1 when an earlier try came out too large
Plan plan(const Source& source, uint64_t limit, double squeeze = 1);

std::wstring sizeText(uint64_t bytes, bool comma);
std::wstring timeText(double seconds);

}  // namespace clipvise
