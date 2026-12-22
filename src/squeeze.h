// Reading and writing videos, with what Windows brings along.
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "plan.h"

namespace clipvise {

enum class Trouble { CannotOpen, NoCodec, NoVideo, CannotWrite, TooLong, StillTooLarge, Cancelled, Other };
struct Failure { Trouble what; long code = 0; double longest = 0; };

struct Clip {
    std::wstring path;
    Source source;  // the size as it is seen, so a video filmed upright is upright
    std::vector<uint32_t> frame;  // one picture of it, made small
    unsigned frameWidth = 0, frameHeight = 0;
    bool lying = false;   // the camera was turned by a quarter, so the pictures lie on their side in the file
    std::wstring facts;  // what Windows says about the file, for --info
};

struct Result { std::wstring path; uint64_t bytes = 0; Plan plan; bool untouched = false; };

// Both throw Failure. Call them on a thread of their own.
Clip open(const std::wstring& path);
Result squeeze(const Clip& clip, uint64_t limit, const std::atomic<bool>& stop, const std::function<void(double part, int attempt)>& progress);

}  // namespace clipvise
