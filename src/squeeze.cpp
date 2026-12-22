#include "squeeze.h"

#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.MediaProperties.h>
#include <winrt/Windows.Media.Transcoding.h>
#include <winrt/Windows.Storage.h>

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace clipvise {

namespace {
using winrt::com_ptr;
namespace fs = std::filesystem;
using namespace winrt::Windows::Media::MediaProperties;
using namespace winrt::Windows::Media::Transcoding;
using winrt::Windows::Foundation::AsyncStatus;
using winrt::Windows::Storage::StorageFile;

constexpr DWORD video = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), sound = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);

struct Apartment {
    Apartment() { winrt::init_apartment(); MFStartup(MF_VERSION); }
    ~Apartment() { MFShutdown(); winrt::uninit_apartment(); }
};

bool codecMissing(HRESULT hr) { return hr == MF_E_TOPO_CODEC_NOT_FOUND || hr == MF_E_INVALIDMEDIATYPE || hr == MF_E_UNSUPPORTED_D3D_TYPE; }

// One picture from the first seconds, small, and turned the way it is seen
void readFrame(IMFSourceReader* reader, Clip& clip, unsigned turn) {
    com_ptr<IMFMediaType> want, got;
    winrt::check_hresult(MFCreateMediaType(want.put()));
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    winrt::check_hresult(reader->SetCurrentMediaType(video, nullptr, want.get()));
    PROPVARIANT at{};
    InitPropVariantFromInt64(static_cast<LONGLONG>(std::min(2.0, clip.source.seconds / 3) * 1e7), &at);
    reader->SetCurrentPosition(GUID_NULL, at);
    com_ptr<IMFSample> sample;
    DWORD flags = 0;
    for (int i = 0; i < 200 && !sample && !(flags & MF_SOURCE_READERF_ENDOFSTREAM); i++)
        winrt::check_hresult(reader->ReadSample(video, 0, nullptr, &flags, nullptr, sample.put()));
    if (!sample) return;
    winrt::check_hresult(reader->GetCurrentMediaType(video, got.put()));
    UINT32 width = 0, height = 0;
    MFGetAttributeSize(got.get(), MF_MT_FRAME_SIZE, &width, &height);
    LONG stride = static_cast<LONG>(MFGetAttributeUINT32(got.get(), MF_MT_DEFAULT_STRIDE, width * 4));
    com_ptr<IMFMediaBuffer> buffer;
    winrt::check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
    BYTE* data = nullptr;
    DWORD length = 0;
    winrt::check_hresult(buffer->Lock(&data, nullptr, &length));
    const size_t row = static_cast<size_t>(std::abs(stride));
    if (width && height && row >= size_t{width} * 4 && row * height <= length) {
        const unsigned step = std::max(1u, std::max(width, height) / 640);
        const unsigned w = width / step, h = height / step;
        const bool upright = turn == 90 || turn == 270;
        clip.frameWidth = upright ? h : w;
        clip.frameHeight = upright ? w : h;
        clip.frame.resize(size_t{w} * h);
        for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w; x++) {
                unsigned sum[3]{};
                for (unsigned j = 0; j < step; j++) {
                    const size_t line = y * step + j;
                    const BYTE* p = data + (stride < 0 ? height - 1 - line : line) * row + size_t{x} * step * 4;
                    for (unsigned i = 0; i < step; i++, p += 4) for (int c = 0; c < 3; c++) sum[c] += p[c];
                }
                const unsigned n = step * step;
                const uint32_t color = 0xFF000000u | sum[2] / n << 16 | sum[1] / n << 8 | sum[0] / n;
                unsigned tx = x, ty = y;
                if (turn == 90) { tx = h - 1 - y; ty = x; }
                if (turn == 180) { tx = w - 1 - x; ty = h - 1 - y; }
                if (turn == 270) { tx = y; ty = w - 1 - x; }
                clip.frame[size_t{ty} * clip.frameWidth + tx] = color;
            }
    }
    buffer->Unlock();
}

// Some files say something wrong about it, and phones change it while they film. So look at the times of the first pictures
void measureRate(IMFSourceReader* reader, Source& source) {
    LONGLONG first = INT64_MAX, last = INT64_MIN;
    int count = 0;
    for (int i = 0; i < 400 && count < 120; i++) {
        DWORD flags = 0;
        LONGLONG at = 0;
        com_ptr<IMFSample> sample;
        if (FAILED(reader->ReadSample(video, 0, nullptr, &flags, &at, sample.put())) || flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!sample) continue;
        first = std::min(first, at);
        last = std::max(last, at);
        count++;
    }
    if (count < 10 || last <= first) return;
    const double seen = (count - 1) * 1e7 / static_cast<double>(last - first);
    if (seen >= 1 && seen <= 1000 && std::abs(seen / source.fps - 1) > 0.05) source.fps = seen;
}

fs::path freeName(const fs::path& source, uint64_t limit) {
    const std::wstring base = source.stem().wstring() + L" (" + sizeText(limit, false) + L")";
    fs::path p = source.parent_path() / (base + L".mp4");
    for (int i = 2; fs::exists(p); i++) p = source.parent_path() / (base + L" " + std::to_wstring(i) + L".mp4");
    return p;
}

// Whatever happens, no half video stays behind
bool isUpright(const std::wstring& path) {
    com_ptr<IMFSourceReader> reader;
    com_ptr<IMFMediaType> type;
    winrt::check_hresult(MFCreateSourceReaderFromURL(path.c_str(), nullptr, reader.put()));
    winrt::check_hresult(reader->GetNativeMediaType(video, 0, type.put()));
    UINT32 width = 0, height = 0;
    MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height);
    const unsigned turn = MFGetAttributeUINT32(type.get(), MF_MT_VIDEO_ROTATION, 0);
    return turn == 90 || turn == 270 ? width > height : height > width;
}

struct Leftover {
    std::wstring path;
    ~Leftover() { if (!path.empty()) DeleteFileW(path.c_str()); }
};
}  // namespace

Clip open(const std::wstring& given) {
    Apartment apartment;
    std::error_code error;
    Clip clip;
    clip.path = fs::absolute(given, error).wstring();
    clip.source.bytes = fs::file_size(clip.path, error);
    if (error || !clip.source.bytes) throw Failure{Trouble::CannotOpen};

    com_ptr<IMFAttributes> options;
    com_ptr<IMFSourceReader> reader;
    winrt::check_hresult(MFCreateAttributes(options.put(), 1));
    options->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    if (const HRESULT hr = MFCreateSourceReaderFromURL(clip.path.c_str(), options.get(), reader.put()); FAILED(hr)) throw Failure{Trouble::CannotOpen, hr};

    com_ptr<IMFMediaType> type, other;
    if (FAILED(reader->GetNativeMediaType(video, 0, type.put()))) throw Failure{Trouble::NoVideo};
    clip.source.sound = SUCCEEDED(reader->GetNativeMediaType(sound, 0, other.put()));
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(video, TRUE);
    UINT32 width = 0, height = 0, rate = 0, per = 0;
    MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height);
    if (SUCCEEDED(MFGetAttributeRatio(type.get(), MF_MT_FRAME_RATE, &rate, &per)) && rate && per) clip.source.fps = static_cast<double>(rate) / per;
    const unsigned turn = MFGetAttributeUINT32(type.get(), MF_MT_VIDEO_ROTATION, 0);
    clip.facts = L"stored " + std::to_wstring(width) + L"x" + std::to_wstring(height) + L", turned by " + std::to_wstring(turn);
    clip.lying = turn == 90 || turn == 270;
    if (clip.lying) std::swap(width, height);
    clip.source.width = width;
    clip.source.height = height;
    PROPVARIANT length{};
    if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &length))) clip.source.seconds = static_cast<double>(length.uhVal.QuadPart) / 1e7;
    if (!width || !height || clip.source.seconds <= 0) throw Failure{Trouble::NoVideo};
    measureRate(reader.get(), clip.source);
    try {
        readFrame(reader.get(), clip, turn);
    } catch (const winrt::hresult_error& e) {
        throw Failure{codecMissing(e.code()) ? Trouble::NoCodec : Trouble::CannotOpen, e.code()};
    }
    return clip;
}

Result squeeze(const Clip& clip, uint64_t limit, const std::atomic<bool>& stop, const std::function<void(double, int)>& progress) {
    Apartment apartment;
    Result result;
    result.plan = plan(clip.source, limit);
    if (result.plan.kind == Plan::Kind::Fits) { result.path = clip.path; result.bytes = clip.source.bytes; result.untouched = true; return result; }

    const fs::path source = clip.path;
    Leftover temp{(source.parent_path() / (source.stem().wstring() + L".clipvise-" + std::to_wstring(GetCurrentProcessId()) + L".tmp")).wstring()};
    double less = 1;
    bool started = false, across = clip.lying, turnedOnce = false;
    try {
        const StorageFile from = StorageFile::GetFileFromPathAsync(clip.path).get();
        for (int attempt = 1; attempt <= 5; attempt++) {
            const Plan p = plan(clip.source, limit, less);
            if (p.kind != Plan::Kind::Shrink) throw Failure{attempt == 1 ? Trouble::TooLong : Trouble::StillTooLarge, 0, p.longest};
            HANDLE file = CreateFileW(temp.path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) throw Failure{Trouble::CannotWrite, static_cast<long>(GetLastError())};
            CloseHandle(file);
            const StorageFile to = StorageFile::GetFileFromPathAsync(temp.path).get();

            MediaEncodingProfile profile = MediaEncodingProfile::CreateMp4(VideoEncodingQuality::HD720p);
            const auto v = profile.Video();
            // For a video that lies on its side, Windows wants the size as it lies, and turns it upright itself
            v.Width(across ? p.height : p.width);
            v.Height(across ? p.width : p.height);
            v.Bitrate(p.video);
            v.FrameRate().Numerator(static_cast<uint32_t>(std::lround(p.fps * 1000)));
            v.FrameRate().Denominator(1000);
            v.PixelAspectRatio().Numerator(1);
            v.PixelAspectRatio().Denominator(1);
            v.ProfileId(H264ProfileIds::High());
            profile.Audio(clip.source.sound ? AudioEncodingProperties::CreateAac(48000, 2, p.sound) : nullptr);

            MediaTranscoder transcoder;
            transcoder.AlwaysReencode(true);
            transcoder.VideoProcessingAlgorithm(MediaVideoProcessingAlgorithm::MrfCrf444);
            // Graphics cards are fast, but some do not keep to the size they are told
            transcoder.HardwareAccelerationEnabled(attempt == 1);
            const auto ready = transcoder.PrepareFileTranscodeAsync(from, to, profile).get();
            if (!ready.CanTranscode()) {
                const auto why = ready.FailureReason();
                throw Failure{why == TranscodeFailureReason::CodecNotFound ? Trouble::NoCodec : Trouble::Other, static_cast<long>(why)};
            }
            started = true;
            const auto work = ready.TranscodeAsync();
            work.Progress([&progress, attempt](const auto&, double percent) { progress(percent / 100, attempt); });
            // Windows takes one listener only, so this waits for an event of its own
            const winrt::handle finished{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
            winrt::check_bool(static_cast<bool>(finished));
            work.Completed([event = finished.get()](const auto&, AsyncStatus) { SetEvent(event); });
            for (bool told = false; WaitForSingleObject(finished.get(), 100) == WAIT_TIMEOUT;)
                if (stop && !told) { told = true; work.Cancel(); }
            if (stop) throw Failure{Trouble::Cancelled};
            work.GetResults();

            const uint64_t bytes = fs::file_size(temp.path);
            if (!bytes) throw Failure{Trouble::Other};
            if (clip.lying && p.width != p.height && !turnedOnce && isUpright(temp.path) != (p.height > p.width)) {
                // That is nowhere written down, so another Windows may see it the other way
                across = !across;
                turnedOnce = true;
                continue;
            }
            if (bytes <= limit) {
                const fs::path name = freeName(source, limit);
                // Without the flag to replace: a file that appeared meanwhile is not ours
                if (!MoveFileExW(temp.path.c_str(), name.c_str(), MOVEFILE_WRITE_THROUGH)) throw Failure{Trouble::CannotWrite, static_cast<long>(GetLastError())};
                temp.path.clear();
                result.path = name.wstring();
                result.bytes = bytes;
                result.plan = p;
                return result;
            }
            less *= 0.96 * static_cast<double>(limit) / static_cast<double>(bytes);
        }
    } catch (const winrt::hresult_error& e) {
        if (stop) throw Failure{Trouble::Cancelled};
        throw Failure{codecMissing(e.code()) ? Trouble::NoCodec : started ? Trouble::Other : Trouble::CannotWrite, e.code()};
    } catch (const fs::filesystem_error& e) {
        throw Failure{Trouble::Other, e.code().value()};
    }
    throw Failure{Trouble::StillTooLarge};
}

}  // namespace clipvise
