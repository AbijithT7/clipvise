#include "plan.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace clipvise {

namespace {
constexpr double leastVideo = 150'000, soundLow = 96'000, soundGood = 128'000;
constexpr double bitsPerPixel = 0.055;  // below this, a smaller picture looks better than a blurred large one
unsigned even(double v) { return std::max(2u, static_cast<unsigned>(std::lround(v / 2)) * 2); }
}  // namespace

Plan plan(const Source& s, uint64_t limit, double squeeze) {
    Plan p;
    if (s.bytes && s.bytes <= limit) { p.kind = Plan::Kind::Fits; return p; }
    // The file also holds an index, which grows with the length
    const double usable = std::max(0.0, (static_cast<double>(limit) * 0.975 - 30'000) * 8 * squeeze);
    const double sound = !s.sound ? 0 : soundLow;
    p.longest = usable / (leastVideo + sound);
    if (s.seconds <= 0 || !s.width || !s.height || s.seconds > p.longest) { p.kind = Plan::Kind::TooLong; return p; }

    const double all = usable / s.seconds;
    p.sound = static_cast<unsigned>(s.sound && all > 1'500'000 ? soundGood : sound);
    // More bits than this would not be visible
    const double fpsIn = std::clamp(s.fps, 1.0, 240.0);
    p.fps = std::min(fpsIn, 60.0);
    double video = all - p.sound;
    const double pixels = static_cast<double>(s.width) * s.height;
    double scale = std::min(1.0, 1920.0 / std::max(s.width, s.height));
    const auto fitting = [&] { return std::min(scale, std::sqrt(video / (pixels * p.fps * bitsPerPixel))); };
    // 60 pictures a second are the first thing to give up
    if (p.fps > 30 && fitting() < scale * 0.8) p.fps = fpsIn / std::ceil(fpsIn / 30 - 0.01);
    const double least = std::min(1.0, 240.0 / std::min(s.width, s.height));
    scale = std::max(fitting(), std::min(scale, least));
    p.width = even(s.width * scale);
    p.height = even(s.height * scale);
    video = std::min(video, static_cast<double>(p.width) * p.height * p.fps * 0.25);
    p.video = static_cast<unsigned>(video);
    return p;
}

std::wstring sizeText(uint64_t bytes, bool comma) {
    wchar_t out[32];
    const double mb = static_cast<double>(bytes) / MB;
    // Never rounded down: 10.04 MB must not look like 10
    swprintf(out, 32, mb < 100 ? L"%.1f MB" : L"%.0f MB", mb < 100 ? std::ceil(mb * 10 - 1e-9) / 10 : std::ceil(mb - 1e-9));
    std::wstring s = out;
    if (const auto end = s.find(L".0 "); end != std::wstring::npos) s.erase(end, 2);
    if (comma) std::replace(s.begin(), s.end(), L'.', L',');
    return s;
}

std::wstring timeText(double seconds) {
    const auto all = static_cast<unsigned>(std::max(0.0, seconds));
    wchar_t out[32];
    if (all >= 3600) swprintf(out, 32, L"%u:%02u:%02u", all / 3600, all / 60 % 60, all % 60);
    else swprintf(out, 32, L"%u:%02u", all / 60, all % 60);
    return out;
}

}  // namespace clipvise
