#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>

#include "../src/plan.h"

using namespace clipvise;
static int checks, failed;

static void ok(bool good, const std::string& what) {
    checks++;
    if (!good) { failed++; std::printf("FAILED: %s\n", what.c_str()); }
}
static std::string narrow(const std::wstring& s) { std::string out; for (wchar_t c : s) out += static_cast<char>(c); return out; }
static void same(const std::wstring& wanted, const std::wstring& got) { ok(wanted == got, "wanted " + narrow(wanted) + ", got " + narrow(got)); }

int main() {
    const Source phone{60, 1920, 1080, 30, true, 130 * MB};
    Plan p = plan(phone, 10 * MB);
    ok(p.kind == Plan::Kind::Shrink, "a minute fits into 10 MB");
    ok(p.width < 1920 && p.width >= 1000 && p.width % 2 == 0 && p.height % 2 == 0, "the picture gets smaller, but not tiny: " + std::to_string(p.width));
    ok(std::fabs(p.width / double(p.height) - 16 / 9.0) < 0.02, "the shape stays");

    // Whatever comes in, the plan stays under the limit and keeps to what an encoder takes
    for (double seconds : {0.5, 3.0, 20.0, 60.0, 180.0, 300.0, 1200.0})
        for (uint64_t limit : {10 * MB, 18 * MB, 50 * MB, 100 * MB})
            for (auto [w, h] : {std::pair{1920u, 1080u}, {1080u, 1920u}, {3840u, 2160u}, {640u, 360u}, {200u, 200u}, {853u, 481u}, {2560u, 1080u}})
                for (double fps : {24.0, 29.97, 60.0, 120.0, 144.0})
                    for (double squeeze : {1.0, 0.7}) {
                        const Source s{seconds, w, h, fps, true, 4000 * MB};
                        const Plan q = plan(s, limit, squeeze);
                        const std::string what = std::to_string(seconds) + " s, " + std::to_string(w) + "x" + std::to_string(h) + ", " + std::to_string(limit / MB) + " MB";
                        if (q.kind == Plan::Kind::TooLong) { ok(seconds > q.longest && seconds > 200, "refused without need: " + what); continue; }
                        ok((double(q.video) + q.sound) * seconds / 8 < double(limit), "over the limit: " + what);
                        ok(q.width <= std::max(w + 1, 2u) && q.height <= h + 1 && q.width <= 1920 && q.height <= 1920, "larger than before: " + what);
                        ok(q.width % 2 == 0 && q.height % 2 == 0 && q.fps <= 60 && q.fps <= fps && q.fps > 20 && q.video > 0, "nothing an encoder takes: " + what);
                    }

    ok(plan(phone, 200 * MB).kind == Plan::Kind::Fits, "a small file stays as it is");
    p = plan({3600, 1920, 1080, 30, true, 900 * MB}, 10 * MB);
    ok(p.kind == Plan::Kind::TooLong && p.longest > 290 && p.longest < 330, "an hour does not fit, five minutes do");
    ok(plan({3600, 1920, 1080, 30, false, 900 * MB}, 10 * MB).longest > p.longest, "without sound more fits");
    ok(plan({0, 1920, 1080, 30, true, 900 * MB}, 10 * MB).kind == Plan::Kind::TooLong, "no length");
    ok(plan({60, 0, 0, 30, true, 900 * MB}, 10 * MB).kind == Plan::Kind::TooLong, "no picture");
    ok(plan({120, 1920, 1080, 60, true, 900 * MB}, 10 * MB).fps == 30, "60 pictures become 30 when it is tight");
    ok(plan({10, 1280, 720, 60, true, 900 * MB}, 10 * MB).fps == 60, "and stay 60 when there is room");
    ok(plan(phone, 10 * MB, 0.8).video < plan(phone, 10 * MB).video, "the second try is smaller");

    same(L"9.8 MB", sizeText(9'720'001, false));
    same(L"10 MB", sizeText(10 * MB, false));
    same(L"10.1 MB", sizeText(10'000'001, false));
    same(L"9,8 MB", sizeText(9'720'001, true));
    same(L"131 MB", sizeText(130'200'000, false));
    same(L"0:07", timeText(7.9));
    same(L"1:02:03", timeText(3723));
    std::printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
