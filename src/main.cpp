// The window and the command line.
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <thread>

#include "resource.h"
#include "squeeze.h"

using Microsoft::WRL::ComPtr;
using namespace clipvise;

namespace {

constexpr wchar_t settingsKey[] = L"Software\\clipvise";
constexpr UINT openedMessage = WM_APP + 1, progressMessage = WM_APP + 2, doneMessage = WM_APP + 3, failedMessage = WM_APP + 4;
constexpr float margin = 32, panel = 292;

struct Limit { unsigned mb; const wchar_t* place; };
constexpr Limit limits[] = {{10, L"Discord"}, {25, L"Gmail"}, {50, L"Nitro Basic"}, {100, L"GitHub"}, {500, L"Nitro"}};

D2D1_COLOR_F color(unsigned rgb) { return D2D1::ColorF(rgb); }

struct Colors { D2D1_COLOR_F paper, ink, muted, edge, tile, bench, iron, steel, action, actionInk, red; };
const Colors day{color(0xFFFFFF), color(0x0E211A), color(0x4C6058), color(0xB9C8C1), color(0xEDF3F0), color(0x0B5A43), color(0x073A2B), color(0xDDE6E1), color(0x0B5A43), color(0xFFFFFF), color(0xB3182C)};
const Colors night{color(0x101614), color(0xE9F2EE), color(0x9FB3AA), color(0x3B4C45), color(0x1C2622), color(0x08392B), color(0x04211A), color(0xA9B8B1), color(0xFFC93C), color(0x1E1700), color(0xFF7F8A)};
const auto white = color(0xFFFFFF), mint = color(0xBFE5D5), yellow = color(0xFFC93C);

bool darkApps() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}
DWORD setting(const wchar_t* name, DWORD otherwise) {
    DWORD value = otherwise, size = sizeof value;
    RegGetValueW(HKEY_CURRENT_USER, settingsKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value;
}
LSTATUS remember(const wchar_t* name, DWORD value) { return RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, name, REG_DWORD, &value, sizeof value); }
uint64_t setting64(const wchar_t* name, uint64_t otherwise) {
    ULONGLONG value = otherwise;
    DWORD size = sizeof value;
    RegGetValueW(HKEY_CURRENT_USER, settingsKey, name, RRF_RT_REG_QWORD, nullptr, &value, &size);
    return value;
}
LSTATUS remember64(const wchar_t* name, uint64_t value) { return RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, name, REG_QWORD, &value, sizeof value); }

void check(HRESULT hr) { if (FAILED(hr)) throw hr; }

class Painter {
public:
    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory> write;
    ComPtr<IDWriteTextFormat> title, number, tile, body, note, strong;

    Painter() {
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(write.GetAddressOf())));
        title = format(30, DWRITE_FONT_WEIGHT_BOLD, true);
        number = format(32, DWRITE_FONT_WEIGHT_BOLD, true);
        tile = format(21, DWRITE_FONT_WEIGHT_BOLD, true);
        body = format(15, DWRITE_FONT_WEIGHT_NORMAL);
        note = format(13, DWRITE_FONT_WEIGHT_NORMAL);
        strong = format(15, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    }

    ComPtr<IDWriteTextFormat> format(float size, DWRITE_FONT_WEIGHT weight, bool head = false) {
        ComPtr<IDWriteTextFormat> f;
        check(write->CreateTextFormat(head ? L"Bahnschrift" : L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &f));
        return f;
    }

    // Draws, or only measures when there is no target. Gives back the height.
    float text(ID2D1RenderTarget* to, std::wstring_view s, IDWriteTextFormat* f, float x, float y, float width, D2D1_COLOR_F c, bool center = false, float* wide = nullptr) {
        ComPtr<IDWriteTextLayout> layout;
        check(write->CreateTextLayout(s.data(), static_cast<UINT32>(s.size()), f, std::max(width, 1.0f), 2000, &layout));
        if (center) layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        DWRITE_TEXT_METRICS m{};
        check(layout->GetMetrics(&m));
        if (wide) *wide = m.widthIncludingTrailingWhitespace;
        if (to) to->DrawTextLayout({x, y}, layout.Get(), brush(to, c).Get());
        return m.height;
    }

    static ComPtr<ID2D1SolidColorBrush> brush(ID2D1RenderTarget* to, D2D1_COLOR_F c) {
        ComPtr<ID2D1SolidColorBrush> b;
        check(to->CreateSolidColorBrush(c, &b));
        return b;
    }
    void bar(ID2D1RenderTarget* to, float x, float y, float width, float height, float radius, D2D1_COLOR_F c) { to->FillRoundedRectangle(D2D1::RoundedRect({x, y, x + width, y + height}, radius, radius), brush(to, c).Get()); }
    void ring(ID2D1RenderTarget* to, const D2D1_RECT_F& r, float radius, float thick, D2D1_COLOR_F c) { to->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush(to, c).Get(), thick); }

    // The biting side of a jaw: a row of teeth. They point to the right, or to the left if "way" is -1
    void teeth(ID2D1RenderTarget* to, float x, float y, float height, float way, D2D1_COLOR_F c) {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        check(d2d->CreatePathGeometry(&path));
        check(path->Open(&sink));
        sink->BeginFigure({x - way, y}, D2D1_FIGURE_BEGIN_FILLED);
        const int count = std::max(1, static_cast<int>(height / 12));
        const float each = height / static_cast<float>(count);
        for (int i = 0; i < count; i++) {
            sink->AddLine({x + way * 6, y + each * (static_cast<float>(i) + 0.5f)});
            sink->AddLine({x - way, y + each * static_cast<float>(i + 1)});
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        check(sink->Close());
        to->FillGeometry(path.Get(), brush(to, c).Get());
    }
};

enum Hit { None = -1, LimitFirst = 0, Custom = 5, Choose = 10, Copy, Show, Cancel, Tongue };
struct Button { int id; D2D1_RECT_F box; };

struct View {
    enum class State { Empty, Opening, Working, Done, Failed } state = State::Empty;
    bool dark = false, turkish = false, copied = false, customSelected = false;
    unsigned mb = 10;
    uint64_t customLimit = 0;
    int focus = None, attempt = 1;
    uint64_t limit = 0;  // the one of the command line
    double part = 0;
    std::wstring name;
    Clip clip;
    Result result;
    Failure failure{Trouble::Other};
    std::vector<Button> buttons;
    ComPtr<ID2D1Bitmap> bitmap;  // the picture of the clip, for one target

    const wchar_t* say(const wchar_t* english, const wchar_t* other) const { return turkish ? other : english; }
    bool busy() const { return state == State::Opening || state == State::Working; }

    uint64_t targetLimit() const { return limit ? limit : customSelected ? customLimit : mb * MB; }
    std::wstring room() const { return sizeText(targetLimit(), turkish); }

    std::wstring reason() const {
        switch (failure.what) {
            case Trouble::CannotOpen: return say(L"Windows cannot open this file as a video. MP4, MOV, MKV and WMV usually work.", L"Windows bu dosyayı video olarak açamadı. MP4, MOV, MKV ve WMV genellikle çalışır.");
            case Trouble::NoCodec: return say(L"Windows cannot read this kind of video yet. For clips from newer phones, install the HEVC Video Extensions from the Microsoft Store.", L"Windows bu video türünü henüz okuyamıyor. Yeni telefonların videoları için Microsoft Store'dan HEVC Video Uzantıları'nı kur.");
            case Trouble::NoVideo: return say(L"There is no picture in this file.", L"Bu dosyada görüntü yok.");
            case Trouble::CannotWrite: return say(L"The folder of the video cannot be written to. Copy the video somewhere else and try again.", L"Videonun klasörüne yazılamıyor. Videoyu başka bir yere kopyalayıp yeniden dene.");
            case Trouble::TooLong: return (turkish ? L"Bu video " + timeText(clip.source.seconds) + L" uzunluğunda. " + room() + L" içine en çok " + timeText(failure.longest) + L" izlenebilir biçimde sığar. Daha büyük bir sınır seç ya da videoyu kısalt."
                                                         : L"This video is " + timeText(clip.source.seconds) + L" long. At most " + timeText(failure.longest) + L" fit into " + room() + L" and can still be watched. Choose a larger limit, or cut the video.");
            case Trouble::StillTooLarge: return say(L"Five tries, and it is still too large. Choose a larger limit.", L"Beş denemeden sonra hâlâ çok büyük. Daha büyük bir sınır seç.");
            default: {
                wchar_t code[32];
                swprintf_s(code, L" (0x%08lX)", static_cast<unsigned long>(failure.code));
                return std::wstring(say(L"Windows gave up on this video.", L"Windows bu videoyu çeviremedi.")) + code;
            }
        }
    }

    std::wstring headline() const {
        switch (state) {
            case State::Empty: return say(L"No video yet", L"Henüz video yok");
            case State::Opening: return say(L"Opening the video", L"Video açılıyor");
            case State::Working: return std::wstring(say(L"Shrinking, ", L"Küçültülüyor, ")) + (turkish ? L"%" : L"") + std::to_wstring(static_cast<int>(part * 100)) + (turkish ? L"" : L"%");
            case State::Failed: return failure.what == Trouble::TooLong ? say(L"Too long for this limit", L"Bu sınır için çok uzun") : say(L"That did not work", L"Olmadı");
            default: return result.untouched ? std::wstring(say(L"It already fits: ", L"Zaten sığıyor: ")) + sizeText(result.bytes, turkish) : sizeText(clip.source.bytes, turkish) + L"  \u2192  " + sizeText(result.bytes, turkish);
        }
    }

    std::wstring details() const {
        switch (state) {
            case State::Empty: return say(L"It is saved next to the original, which stays as it is. Nothing leaves your computer.", L"Sonuç orijinalin yanına kaydedilir, orijinale dokunulmaz. Hiçbir şey bilgisayarından çıkmaz.");
            case State::Opening: return name;
            case State::Working: return attempt > 1 ? std::wstring(say(L"The last try was a little too large. Try ", L"Son deneme biraz büyük kaldı. Deneme ")) + std::to_wstring(attempt) + L"." : name;
            case State::Failed: return reason();
            default: return result.untouched ? std::wstring(say(L"Nothing had to be changed.", L"Bir şey değiştirmek gerekmedi."))
                                             : std::to_wstring(result.plan.width) + L" × " + std::to_wstring(result.plan.height) + L", " + timeText(clip.source.seconds) + (turkish ? L". Kaydedildi: " : L". Saved as ") + std::filesystem::path(result.path).filename().wstring();
        }
    }

    void vise(Painter& p, ID2D1RenderTarget* to, const Colors& c, float width, float height) {
        p.bar(to, 0, 0, width, height, 0, c.bench);
        const float middle = height / 2 + 6, tall = height - 84;
        // The jaws close while the work goes on, and the picture gets smaller with them
        const bool picture = state != State::Empty && state != State::Opening && clip.frameWidth;
        const float closing = state == State::Working ? static_cast<float>(part) : state == State::Done && !result.untouched ? 1.0f : 0.0f;
        const float scale = 1 - 0.3f * closing;
        float w = std::min(width - 260, 440.0f), h = tall;
        if (picture) {
            const float shape = static_cast<float>(clip.frameWidth) / static_cast<float>(clip.frameHeight);
            const float most = std::min(tall, (width - 220) / shape);
            h = most * scale;
            w = h * shape;
        }
        const float left = (width - w) / 2, right = left + w, jaw = std::min(tall, h) + 24;
        const float top = middle - jaw / 2;
        for (const float way : {1.0f, -1.0f}) {
            const float edge = way > 0 ? left - 7 : right + 7;
            const auto block = [&](float from, float wide, float y, float high, float radius, D2D1_COLOR_F k) { p.bar(to, way > 0 ? edge - from - wide : edge + from, y, wide, high, radius, k); };
            block(40, width, middle - 15, 30, 0, c.iron);
            for (float at = 86; at < left; at += 13) block(at, 4, middle - 15, 30, 0, c.bench);
            block(16, 62, middle - jaw * 0.36f, jaw * 0.72f, 8, c.iron);
            block(0, 24, top, jaw, 4, c.steel);
            p.teeth(to, edge, top + 5, jaw - 10, way, c.steel);
        }
        if (picture) {
            if (!bitmap) check(to->CreateBitmap({clip.frameWidth, clip.frameHeight}, clip.frame.data(), clip.frameWidth * 4, D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &bitmap));
            to->DrawBitmap(bitmap.Get(), D2D1_RECT_F{left, middle - h / 2, right, middle + h / 2}, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            const auto* big = busy() ? say(L"One moment", L"Bir saniye") : say(L"Drop a video here", L"Videoyu buraya bırak");
            const float inside = w - 40;
            const float high = p.text(nullptr, big, p.title.Get(), 0, 0, inside, white);
            p.text(to, big, p.title.Get(), left + 20, middle - high / 2 - 14, inside, white, true);
            p.text(to, busy() ? L"" : say(L"or click to choose one", L"ya da seçmek için tıkla"), p.body.Get(), left + 20, middle + high / 2 - 8, inside, mint, true);
        }
        if (!busy()) buttons.push_back({Choose, {left, top, right, top + jaw}});
        if (focus == Choose) p.ring(to, {left + 6, top, right - 6, top + jaw}, 6, 2, yellow);
    }

    float button(Painter& p, ID2D1RenderTarget* to, const Colors& c, int id, const wchar_t* label, float x, float y, bool main) {
        float wide = 0;
        const float high = p.text(nullptr, label, p.strong.Get(), 0, 0, 500, c.ink, false, &wide);
        const D2D1_RECT_F box{x, y, x + wide + 36, y + 42};
        if (main) p.bar(to, box.left, box.top, box.right - box.left, 42, 6, c.action);
        else p.ring(to, {box.left + 0.75f, box.top + 0.75f, box.right - 0.75f, box.bottom - 0.75f}, 6, 1.5f, c.edge);
        p.text(to, label, p.strong.Get(), x + 18, y + (42 - high) / 2, wide + 2, main ? c.actionInk : c.ink);
        if (focus == id) p.ring(to, {box.left - 4, box.top - 4, box.right + 4, box.bottom + 4}, 9, 2, c.ink);
        buttons.push_back({id, box});
        return box.right + 12;
    }

    void draw(Painter& p, ID2D1RenderTarget* to, float width, float height) {
        const Colors& c = dark ? night : day;
        buttons.clear();
        to->Clear(c.paper);
        const float scene = height - panel, inner = width - 2 * margin;
        vise(p, to, c, width, scene);
        const auto* tongue = turkish ? L"English" : L"Türkçe";
        float wide = 0;
        p.text(nullptr, tongue, p.strong.Get(), 0, 0, 200, white, false, &wide);
        const D2D1_RECT_F box{width - margin - wide - 8, 6, width - margin + 8, 38};
        p.text(to, tongue, p.strong.Get(), box.left + 8, 12, wide + 2, white);
        if (focus == Tongue) p.ring(to, box, 6, 2, yellow);

        float y = scene + 20;
        y += p.text(to, say(L"It must stay under", L"Şunun altında kalsın"), p.body.Get(), margin, y, inner, c.muted) + 8;
        constexpr float gap = 10;
        constexpr size_t count = std::size(limits) + 1;
        const float each = (inner - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
        for (int i = 0; i < static_cast<int>(std::size(limits)); i++) {
            const bool on = !customSelected && limits[i].mb == mb;
            const float x = margin + (each + gap) * static_cast<float>(i);
            p.bar(to, x, y, each, 64, 6, on ? c.action : c.tile);
            p.text(to, std::to_wstring(limits[i].mb) + L" MB", p.tile.Get(), x, y + 9, each, on ? c.actionInk : c.ink, true);
            p.text(to, limits[i].place, p.note.Get(), x, y + 37, each, on ? c.actionInk : c.muted, true);
            const D2D1_RECT_F r{x, y, x + each, y + 64};
            if (focus == i) p.ring(to, {r.left - 4, r.top - 4, r.right + 4, r.bottom + 4}, 9, 2, c.ink);
            buttons.push_back({i, r});
        }
        {
            const int i = Custom;
            const bool on = customSelected;
            const float x = margin + (each + gap) * static_cast<float>(i);
            p.bar(to, x, y, each, 64, 6, on ? c.action : c.tile);
            p.text(to, say(L"Custom", L"Özel"), p.tile.Get(), x, y + 9, each, on ? c.actionInk : c.ink, true);
            const std::wstring value = customLimit ? sizeText(customLimit, turkish) : say(L"Enter MB", L"MB gir");
            p.text(to, value, p.note.Get(), x, y + 37, each, on ? c.actionInk : c.muted, true);
            const D2D1_RECT_F r{x, y, x + each, y + 64};
            if (focus == i) p.ring(to, {r.left - 4, r.top - 4, r.right + 4, r.bottom + 4}, 9, 2, c.ink);
            buttons.push_back({i, r});
        }
        y += 64 + 20;
        y += p.text(to, headline(), p.number.Get(), margin, y, inner, state == State::Failed ? c.red : c.ink) + 2;
        p.text(to, details(), p.body.Get(), margin, y, inner, c.muted);
        const float row = height - 42 - 20;
        if (state == State::Done) {
            const float x = button(p, to, c, Copy, copied ? say(L"Copied. Now press Ctrl+V in the chat", L"Kopyalandı. Şimdi sohbette Ctrl+V'ye bas") : say(L"Copy the video", L"Videoyu kopyala"), margin, row, true);
            button(p, to, c, Show, say(L"Show in folder", L"Klasörde göster"), x, row, false);
        } else if (state == State::Working) button(p, to, c, Cancel, say(L"Cancel", L"Vazgeç"), margin, row, false);
        else if (state == State::Failed) button(p, to, c, Choose, say(L"Choose another video", L"Başka video seç"), margin, row, true);
        buttons.push_back({Tongue, box});
    }
};

struct CustomLimitDialog {
    bool turkish, dark;
    uint64_t current;
    double entered = 0;
    HBRUSH background = nullptr;
};

INT_PTR CALLBACK customLimitDialog(HWND dialog, UINT message, WPARAM w, LPARAM l) {
    auto* data = reinterpret_cast<CustomLimitDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        data = reinterpret_cast<CustomLimitDialog*>(l);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(data));
        SetWindowTextW(dialog, data->turkish ? L"Özel sınır" : L"Custom limit");
        SetDlgItemTextW(dialog, IDC_CUSTOM_PROMPT, data->turkish ? L"Maksimum boyutu MB olarak girin (0,1–100000):" : L"Enter a maximum size in MB (0.1–100000):");
        SetDlgItemTextW(dialog, IDOK, data->turkish ? L"Tamam" : L"OK");
        SetDlgItemTextW(dialog, IDCANCEL, data->turkish ? L"İptal" : L"Cancel");
        if (data->current) {
            wchar_t value[32];
            swprintf_s(value, L"%.8g", static_cast<double>(data->current) / MB);
            SetDlgItemTextW(dialog, IDC_CUSTOM_VALUE, value);
        }
        SendDlgItemMessageW(dialog, IDC_CUSTOM_VALUE, EM_SETLIMITTEXT, 127, 0);
        if (data->dark) {
            const BOOL on = TRUE;
            DwmSetWindowAttribute(dialog, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &on, sizeof on);
            data->background = CreateSolidBrush(RGB(16, 22, 20));
        }
        SendDlgItemMessageW(dialog, IDC_CUSTOM_VALUE, EM_SETSEL, 0, -1);
        SetFocus(GetDlgItem(dialog, IDC_CUSTOM_VALUE));
        return FALSE;
    }
    if (!data) return FALSE;
    if (message == WM_CTLCOLORDLG || message == WM_CTLCOLORSTATIC || message == WM_CTLCOLOREDIT || message == WM_CTLCOLORBTN) {
        if (data->dark) {
            HDC dc = reinterpret_cast<HDC>(w);
            SetTextColor(dc, RGB(233, 242, 238));
            SetBkColor(dc, RGB(16, 22, 20));
            return reinterpret_cast<INT_PTR>(data->background);
        }
        return FALSE;
    }
    if (message == WM_COMMAND && LOWORD(w) == IDOK) {
        wchar_t text[128]{};
        GetDlgItemTextW(dialog, IDC_CUSTOM_VALUE, text, static_cast<int>(std::size(text)));
        wchar_t* comma = std::wcschr(text, L',');
        if (data->turkish && comma) {
            if (std::wcschr(text, L'.') || std::wcschr(comma + 1, L',')) {
                MessageBoxW(dialog, L"0,1 ile 100000 MB arasında bir sayı girin.", L"Geçersiz boyut", MB_ICONWARNING);
                SetFocus(GetDlgItem(dialog, IDC_CUSTOM_VALUE));
                return TRUE;
            }
            *comma = L'.';
        }
        wchar_t* end = nullptr;
        const double value = std::wcstod(text, &end);
        while (end && *end && std::iswspace(*end)) ++end;
        if (end == text || !end || *end || !std::isfinite(value) || value < 0.1 || value > 100'000) {
            MessageBoxW(dialog, data->turkish ? L"0,1 ile 100000 MB arasında bir sayı girin." : L"Enter a number from 0.1 to 100000 MB.", data->turkish ? L"Geçersiz boyut" : L"Invalid size", MB_ICONWARNING);
            SetFocus(GetDlgItem(dialog, IDC_CUSTOM_VALUE));
            return TRUE;
        }
        data->entered = value;
        EndDialog(dialog, IDOK);
        return TRUE;
    }
    if (message == WM_COMMAND && LOWORD(w) == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (message == WM_DESTROY && data->background) {
        DeleteObject(data->background);
        data->background = nullptr;
    }
    return FALSE;
}

// What is done on the other thread. A number tells late messages of an old job from those of this one.
struct Job {
    std::atomic<bool> stop = false;
    std::thread thread;
    ~Job() { stop = true; if (thread.joinable()) thread.join(); }
};

class App {
public:
    int run(const std::wstring& start) {
        WNDCLASSEXW c{sizeof c};
        c.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
            auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(h, GWLP_USERDATA));
            if (m == WM_NCCREATE) {
                app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
                app->window = h;
                SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
            }
            return app ? app->message(m, w, l) : DefWindowProcW(h, m, w, l);
        };
        c.hInstance = GetModuleHandleW(nullptr);
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        c.hIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(IDI_APP));
        c.lpszClassName = L"clipvise";
        RegisterClassExW(&c);
        view.turkish = setting(L"turkish", PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_TURKISH) != 0;
        view.customLimit = setting64(L"customLimit", 0);
        if (view.customLimit < MB / 10 || view.customLimit > 100'000 * MB) view.customLimit = 0;
        const DWORD last = setting(L"limit", 10);
        if (last == 0 && view.customLimit) view.customSelected = true;
        else {
            for (const auto& l : limits) if (l.mb == last) view.mb = last;
        }
        const UINT dpi = GetDpiForSystem();
        CreateWindowExW(0, c.lpszClassName, L"clipvise", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(760, dpi, 96), MulDiv(690, dpi, 96), nullptr, nullptr, c.hInstance, this);
        if (!window) return 1;
        DragAcceptFiles(window, TRUE);
        look();
        ShowWindow(window, SW_SHOWDEFAULT);
        if (!start.empty()) load(start);
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        return 0;
    }

private:
    HWND window = nullptr;
    Painter painter;
    ComPtr<ID2D1HwndRenderTarget> target;
    View view;
    std::unique_ptr<Job> job;
    WPARAM number = 0;

    void look() {
        view.dark = darkApps();
        const BOOL on = view.dark;
        DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &on, sizeof on);
        refresh();
    }
    void refresh() {
        SetWindowTextW(window, (view.headline() + L" - clipvise").c_str());
        InvalidateRect(window, nullptr, FALSE);
    }

    template <class Work> void begin(View::State state, Work work) {
        job.reset();  // stops the one before and waits for it
        number++;
        view.state = state;
        view.part = 0;
        view.attempt = 1;
        view.copied = false;
        job = std::make_unique<Job>();
        job->thread = std::thread([h = window, n = number, &stop = job->stop, work] {
            try {
                work(h, n, stop);
            } catch (const Failure& f) {
                auto* message = new Failure(f);
                if (!PostMessageW(h, failedMessage, n, reinterpret_cast<LPARAM>(message))) delete message;
            } catch (...) {
                auto* message = new Failure{Trouble::Other};
                if (!PostMessageW(h, failedMessage, n, reinterpret_cast<LPARAM>(message))) delete message;
            }
        });
        refresh();
    }

    void load(const std::wstring& path) {
        view.name = std::filesystem::path(path).filename().wstring();
        begin(View::State::Opening, [path](HWND h, WPARAM n, const std::atomic<bool>&) {
            auto* clip = new Clip(open(path));
            if (!PostMessageW(h, openedMessage, n, reinterpret_cast<LPARAM>(clip))) delete clip;
        });
    }

    void work() {
        begin(View::State::Working, [clip = view.clip, limit = view.targetLimit()](HWND h, WPARAM n, const std::atomic<bool>& stop) {
            auto* result = new Result(squeeze(clip, limit, stop, [h, n](double part, int attempt) { PostMessageW(h, progressMessage, n, MAKELPARAM(std::clamp(static_cast<int>(part * 1000), 0, 1000), attempt)); }));
            if (!PostMessageW(h, doneMessage, n, reinterpret_cast<LPARAM>(result))) delete result;
        });
    }

    void choose() {
        wchar_t path[2048] = L"";
        OPENFILENAMEW o{sizeof o};
        o.hwndOwner = window;
        o.lpstrFilter = L"Video\0*.mp4;*.mov;*.m4v;*.mkv;*.wmv;*.avi;*.webm;*.3gp;*.ts;*.m2ts\0*.*\0*.*\0";
        o.lpstrFile = path;
        o.nMaxFile = static_cast<DWORD>(std::size(path));
        o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_EXPLORER;
        if (GetOpenFileNameW(&o)) load(path);
    }

    void custom() {
        CustomLimitDialog data{view.turkish, view.dark, view.customLimit};
        const INT_PTR result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CUSTOM_LIMIT), window, customLimitDialog, reinterpret_cast<LPARAM>(&data));
        if (result == -1) {
            MessageBoxW(window, view.turkish ? L"Özel boyut penceresi açılamadı." : L"The custom size dialog could not be opened.", L"clipvise", MB_ICONERROR);
            return;
        }
        if (result != IDOK) return;
        const uint64_t bytes = static_cast<uint64_t>(data.entered * MB);
        if (bytes == view.customLimit && view.customSelected) return;
        if ((bytes != view.customLimit && remember64(L"customLimit", bytes) != ERROR_SUCCESS) || remember(L"limit", 0) != ERROR_SUCCESS) {
            MessageBoxW(window, view.turkish ? L"Özel sınır kaydedilemedi." : L"The custom limit could not be saved.", L"clipvise", MB_ICONERROR);
            return;
        }
        view.customLimit = bytes;
        view.customSelected = true;
        if (!view.clip.path.empty() && view.state != View::State::Opening && view.state != View::State::Empty) { work(); return; }
        refresh();
    }

    // The file itself, as if it had been copied in Explorer
    bool copy() {
        const std::wstring& path = view.result.path;
        const size_t bytes = sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
        if (!memory) return false;
        auto* files = static_cast<DROPFILES*>(GlobalLock(memory));
        if (!files) { GlobalFree(memory); return false; }
        files->pFiles = sizeof(DROPFILES);
        files->fWide = TRUE;
        std::memcpy(files + 1, path.data(), path.size() * sizeof(wchar_t));
        GlobalUnlock(memory);
        bool good = false;
        if (OpenClipboard(window)) {
            EmptyClipboard();
            good = SetClipboardData(CF_HDROP, memory) != nullptr;
            CloseClipboard();
        }
        if (!good) GlobalFree(memory);
        return good;
    }

    void paste() {
        if (view.busy() || !OpenClipboard(window)) return;
        std::wstring path;
        if (HANDLE drop = GetClipboardData(CF_HDROP)) path = firstFile(static_cast<HDROP>(drop));
        CloseClipboard();
        if (!path.empty()) load(path);
    }
    static std::wstring firstFile(HDROP drop) {
        std::wstring path(DragQueryFileW(drop, 0, nullptr, 0), L'\0');
        if (!path.empty()) DragQueryFileW(drop, 0, path.data(), static_cast<UINT>(path.size()) + 1);
        return path;
    }

    void press(int id) {
        if (id >= LimitFirst && id < static_cast<int>(std::size(limits))) {
            if (!view.customSelected && view.mb == limits[id].mb) return;
            view.customSelected = false;
            view.mb = limits[id].mb;
            remember(L"limit", view.mb);
            // A video that is already here is done again for the new limit
            if (!view.clip.path.empty() && view.state != View::State::Opening && view.state != View::State::Empty) { work(); return; }
        }
        if (id == Custom) { custom(); return; }
        if (id == Choose) { choose(); return; }
        if (id == Copy) view.copied = copy();
        if (id == Show) {
            if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(view.result.path.c_str())) {
                SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
                ILFree(item);
            }
        }
        if (id == Cancel && job) job->stop = true;
        if (id == Tongue) {
            view.turkish = !view.turkish;
            remember(L"turkish", view.turkish);
        }
        refresh();
    }

    int at(LPARAM l) const {
        const float dpi = static_cast<float>(GetDpiForWindow(window));
        const float x = static_cast<float>(GET_X_LPARAM(l)) * 96 / dpi, y = static_cast<float>(GET_Y_LPARAM(l)) * 96 / dpi;
        for (const auto& b : view.buttons) if (x >= b.box.left && x < b.box.right && y >= b.box.top && y < b.box.bottom) return b.id;
        return None;
    }

    void paint() {
        PAINTSTRUCT ps;
        BeginPaint(window, &ps);
        RECT r;
        GetClientRect(window, &r);
        const D2D1_SIZE_U size{static_cast<UINT32>(r.right), static_cast<UINT32>(r.bottom)};
        const float dpi = static_cast<float>(GetDpiForWindow(window));
        if (size.width && size.height) {
            if (!target) {
                view.bitmap.Reset();
                check(painter.d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(), D2D1::HwndRenderTargetProperties(window, size), &target));
            }
            target->Resize(size);
            target->SetDpi(dpi, dpi);
            target->BeginDraw();
            view.draw(painter, target.Get(), static_cast<float>(size.width) * 96 / dpi, static_cast<float>(size.height) * 96 / dpi);
            if (target->EndDraw() == D2DERR_RECREATE_TARGET) { target.Reset(); InvalidateRect(window, nullptr, FALSE); }
        }
        EndPaint(window, &ps);
    }

    LRESULT message(UINT m, WPARAM w, LPARAM l) {
        switch (m) {
            case WM_PAINT: paint(); return 0;
            case WM_ERASEBKGND: return 1;
            case WM_SIZE: InvalidateRect(window, nullptr, FALSE); return 0;
            case WM_SETTINGCHANGE: look(); return 0;
            case WM_DPICHANGED: {
                const auto* r = reinterpret_cast<const RECT*>(l);
                SetWindowPos(window, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            case WM_GETMINMAXINFO: {
                const int dpi = static_cast<int>(GetDpiForWindow(window));
                reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {MulDiv(620, dpi, 96), MulDiv(560, dpi, 96)};
                return 0;
            }
            case WM_LBUTTONUP: view.focus = None; if (const int id = at(l); id != None) press(id); return 0;
            case WM_SETCURSOR:
                if (LOWORD(l) == HTCLIENT) {
                    POINT p;
                    GetCursorPos(&p);
                    ScreenToClient(window, &p);
                    SetCursor(LoadCursorW(nullptr, at(MAKELPARAM(p.x, p.y)) != None ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
                break;
            case WM_KEYDOWN: {
                const bool control = GetKeyState(VK_CONTROL) < 0;
                if (w == VK_TAB && !view.buttons.empty()) {
                    const int count = static_cast<int>(view.buttons.size());
                    int now = -1;
                    for (int i = 0; i < count; i++) if (view.buttons[static_cast<size_t>(i)].id == view.focus) now = i;
                    now = GetKeyState(VK_SHIFT) < 0 ? (now <= 0 ? count : now) - 1 : (now + 1) % count;
                    view.focus = view.buttons[static_cast<size_t>(now)].id;
                    InvalidateRect(window, nullptr, FALSE);
                } else if (w == VK_SPACE || w == VK_RETURN) {
                    // Only what is there now can be pressed, not the button of a moment ago
                    for (const auto& b : view.buttons) if (b.id == view.focus) { press(b.id); break; }
                } else if (w == VK_ESCAPE && view.state == View::State::Working) press(Cancel);
                else if (control && w == 'V') paste();
                else if (control && w == 'C' && view.state == View::State::Done) press(Copy);
                else if (control && w == 'O' && !view.busy()) choose();
                return 0;
            }
            case WM_DROPFILES: {
                const auto drop = reinterpret_cast<HDROP>(w);
                const std::wstring path = firstFile(drop);
                DragFinish(drop);
                if (!path.empty()) load(path);
                return 0;
            }
            case openedMessage: {
                const std::unique_ptr<Clip> clip(reinterpret_cast<Clip*>(l));
                if (w != number) return 0;
                view.clip = std::move(*clip);
                view.bitmap.Reset();
                work();
                return 0;
            }
            case progressMessage:
                if (w != number || view.state != View::State::Working) return 0;
                view.part = LOWORD(l) / 1000.0;
                view.attempt = HIWORD(l);
                refresh();
                return 0;
            case doneMessage: {
                const std::unique_ptr<Result> result(reinterpret_cast<Result*>(l));
                if (w != number) return 0;
                view.result = std::move(*result);
                view.state = View::State::Done;
                refresh();
                if (GetForegroundWindow() != window) FlashWindow(window, TRUE);
                return 0;
            }
            case failedMessage: {
                const std::unique_ptr<Failure> failure(reinterpret_cast<Failure*>(l));
                if (w != number) return 0;
                view.failure = *failure;
                if (view.state == View::State::Opening) { view.clip = {}; view.bitmap.Reset(); }
                view.state = failure->what == Trouble::Cancelled ? View::State::Empty : View::State::Failed;
                refresh();
                return 0;
            }
            case WM_CLOSE:
                ShowWindow(window, SW_HIDE);
                job.reset();  // a half video is removed before the program ends
                DestroyWindow(window);
                return 0;
            case WM_DESTROY: PostQuitMessage(0); return 0;
            default: break;
        }
        return DefWindowProcW(window, m, w, l);
    }
};

// An invented holiday video for the pictures
Clip example() {
    Clip clip;
    clip.path = L"C:\\Videos\\mountains.mp4";
    clip.source = {74, 1920, 1080, 30, true, 131 * MB};
    clip.frameWidth = 960;
    clip.frameHeight = 540;
    clip.frame.resize(size_t{960} * 540);
    const auto ridge = [](float x, float base, float high, float a, float b) { return base - high * (0.55f + 0.3f * std::sin(x / a) + 0.15f * std::sin(x / b + 1)); };
    for (unsigned y = 0; y < 540; y++)
        for (unsigned x = 0; x < 960; x++) {
            const float fx = static_cast<float>(x), fy = static_cast<float>(y);
            uint32_t k = fy < 120 ? 0xFFF7B267 : fy < 215 ? 0xFFF79D65 : fy < 300 ? 0xFFF4845F : 0xFFF27059;
            if (std::hypot(fx - 640, fy - 210) < 62) k = 0xFFFFF1D0;
            if (fy > ridge(fx, 420, 170, 120, 47)) k = 0xFF9C4668;
            if (fy > ridge(fx + 300, 480, 170, 155, 61)) k = 0xFF5F2F5C;
            if (fy > ridge(fx + 80, 560, 150, 210, 83)) k = 0xFF2B1B3D;
            clip.frame[size_t{y} * 960 + x] = k;
        }
    return clip;
}

// Draws the window into a file
int picture(const wchar_t* path, const wchar_t* which, const wchar_t* real) {
    Painter p;
    View v;
    const std::wstring_view kind = which;
    v.dark = kind == L"dark";
    v.turkish = kind == L"tr";
    v.clip = real ? open(real) : example();
    v.name = std::filesystem::path(v.clip.path).filename().wstring();
    v.state = View::State::Done;
    v.result = {L"C:\\Videos\\mountains (10 MB).mp4", 9'640'000, plan(v.clip.source, 10 * MB), false};
    if (kind == L"empty") v.state = View::State::Empty;
    if (kind == L"work" || kind == L"dark") { v.state = View::State::Working; v.part = 0.43; }
    if (kind == L"long") {
        v.state = View::State::Failed;
        v.clip.source.seconds = 754;
        v.failure = {Trouble::TooLong, 0, plan(v.clip.source, 10 * MB).longest};
    }
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1RenderTarget> to;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    constexpr UINT width = 744, height = 650;
    check(wic->CreateBitmap(width * 2, height * 2, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    check(p.d2d->CreateWicBitmapRenderTarget(bitmap.Get(), D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 192, 192), &to));
    to->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    to->BeginDraw();
    v.draw(p, to.Get(), width, height);
    check(to->EndDraw());
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    check(wic->CreateStream(&stream));
    check(stream->InitializeFromFilename(path, GENERIC_WRITE));
    check(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    check(encoder->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->WriteSource(bitmap.Get(), nullptr));
    check(frame->Commit());
    check(encoder->Commit());
    return 0;
}

void print(std::wstring s) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || GetFileType(out) == FILE_TYPE_UNKNOWN) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
        out = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    s += L"\n";
    DWORD mode = 0, done = 0;
    if (GetConsoleMode(out, &mode)) {
        s.insert(0, L"\n");
        WriteConsoleW(out, s.data(), static_cast<DWORD>(s.size()), &done, nullptr);
        return;
    }
    std::string bytes(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), bytes.data(), static_cast<int>(bytes.size()), nullptr, nullptr);
    WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &done, nullptr);
}

int commandLine(double mb, const wchar_t* path) {
    View v;
    int code = 0;
    std::thread([&] {
        try {
            v.limit = static_cast<uint64_t>(mb * MB);
            v.clip = open(path);
            const std::atomic<bool> stop = false;
            v.result = squeeze(v.clip, v.limit, stop, [](double, int) {});
            v.state = View::State::Done;
        } catch (const Failure& f) {
            v.failure = f;
            code = 1;
        }
    }).join();
    print(code ? v.reason() : v.result.path);
    return code;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // The N editions of Windows come without the media part
    if (HMODULE media = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); !media) {
        MessageBoxW(nullptr, L"This Windows has no media features. Add the Media Feature Pack under Settings, Optional features.", L"clipvise", MB_ICONINFORMATION);
        return 4;
    }
    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    const std::wstring_view first = count > 1 ? args[1] : L"";
    if (first == L"--limit" && count == 4) {
        const double mb = _wtof(args[2]);
        if (mb >= 0.1 && mb <= 100'000) return commandLine(mb, args[3]);
    }
    if (first == L"--info" && count == 3) {
        std::wstring facts;
        std::thread([&] {
            try {
                const Clip c = open(args[2]);
                facts = c.facts + L"\nseen " + std::to_wstring(c.source.width) + L"x" + std::to_wstring(c.source.height) + L", picture " + std::to_wstring(c.frameWidth) + L"x" + std::to_wstring(c.frameHeight)
                      + L", " + std::to_wstring(c.source.fps) + L" a second, " + timeText(c.source.seconds) + (c.source.sound ? L", with sound" : L", no sound");
            } catch (const Failure&) {}
        }).join();
        print(facts.empty() ? L"not a video" : facts);
        return facts.empty();
    }
    try {
        if (first == L"--picture" && count > 4) {
            check(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
            return picture(args[2], args[3], args[4]);
        }
        check(OleInitialize(nullptr));
        if (first == L"--picture" && count > 3) return picture(args[2], args[3], nullptr);
        if (first.starts_with(L"-")) {
            print(L"clipvise                        open the window\nclipvise video.mp4              open the window and start\nclipvise --limit 10 video.mp4   shrink to under 10 MB without a window and print the name of the new file");
            return first == L"--help" ? 0 : 2;
        }
        return App().run(std::wstring(first));
    } catch (HRESULT hr) {
        wchar_t what[64];
        swprintf_s(what, L"Windows could not draw the window (0x%08lX)", static_cast<unsigned long>(hr));
        print(what);
        return 3;
    }
}
