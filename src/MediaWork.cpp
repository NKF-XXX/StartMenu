#include "MediaWork.h"

#include <QFileInfo>
#include <QDir>
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include <windows.h>
#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propkey.h>
#include <propsys.h>
#include <shobjidl.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace MediaWork
{
namespace
{
constexpr DWORD Aud = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), Vid = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                Media = static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), Any = static_cast<DWORD>(MF_SOURCE_READER_ANY_STREAM), All = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);

struct Session
{
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    bool mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    ~Session()
    {
        if (mf)
            MFShutdown();
        if (com)
            CoUninitialize();
    }
};

std::wstring wide(const QString& p) { return QDir::toNativeSeparators(p).toStdWString(); }

ComPtr<IMFAttributes> attributes(bool video)
{
    ComPtr<IMFAttributes> a;
    MFCreateAttributes(&a, 3);
    if (a && video)
    {
        a->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE); // цвет и размер кадра меняет сам читатель
        a->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        a->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    }
    return a;
}

ComPtr<IMFSourceReader> open(const QString& path, bool video)
{
    ComPtr<IMFSourceReader> r;
    if (FAILED(MFCreateSourceReaderFromURL(wide(path).c_str(), attributes(video).Get(), &r)))
        return {};
    return r;
}

UINT32 num(IMFMediaType* t, const GUID& key)
{
    UINT32 v = 0;
    t->GetUINT32(key, &v);
    return v;
}

Info info(IMFSourceReader* r)
{
    Info i;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(r->GetPresentationAttribute(Media, MF_PD_DURATION, &v)) && v.vt == VT_UI8)
        i.ms = static_cast<qint64>(v.uhVal.QuadPart / 10000);
    PropVariantClear(&v);
    ComPtr<IMFMediaType> t;
    if (SUCCEEDED(r->GetNativeMediaType(Aud, 0, &t)))
    {
        i.audio = true;
        i.rate = static_cast<int>(num(t.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND));
        i.channels = static_cast<int>(num(t.Get(), MF_MT_AUDIO_NUM_CHANNELS));
        i.bits = static_cast<int>(num(t.Get(), MF_MT_AUDIO_BITS_PER_SAMPLE));
    }
    t.Reset();
    if (SUCCEEDED(r->GetNativeMediaType(Vid, 0, &t)))
    {
        UINT32 w = 0, h = 0, n = 0, d = 0;
        MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h);
        MFGetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, &n, &d);
        i.video = w > 0 && h > 0;
        i.width = static_cast<int>(w);
        i.height = static_cast<int>(h);
        i.fps = n && d ? static_cast<double>(n) / d : 30;
    }
    i.ok = i.ms > 0 && (i.audio || i.video);
    return i;
}

ComPtr<IMFMediaType> pcm(int rate, int channels, int bits)
{
    ComPtr<IMFMediaType> t;
    MFCreateMediaType(&t);
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, static_cast<UINT32>(bits));
    t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, static_cast<UINT32>(rate));
    t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, static_cast<UINT32>(channels));
    t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, static_cast<UINT32>(channels * bits / 8));
    t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, static_cast<UINT32>(rate * channels * bits / 8));
    t->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    return t;
}

// Из того, что предлагает кодер: нужная частота и каналы, битрейт — ближайший, но не выше просимого
ComPtr<IMFMediaType> encoded(const GUID& sub, int rate, int channels, int kbps, int bits)
{
    ComPtr<IMFCollection> list;
    DWORD n = 0;
    if (FAILED(MFTranscodeGetAudioOutputAvailableTypes(sub, MFT_ENUM_FLAG_ALL, nullptr, &list)) || FAILED(list->GetElementCount(&n)))
        return {};
    ComPtr<IMFMediaType> best;
    int gap = INT_MAX;
    for (DWORD i = 0; i < n; ++i)
    {
        ComPtr<IUnknown> u;
        ComPtr<IMFMediaType> t;
        if (FAILED(list->GetElement(i, &u)) || FAILED(u.As(&t)) || num(t.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND) != static_cast<UINT32>(rate)
            || num(t.Get(), MF_MT_AUDIO_NUM_CHANNELS) != static_cast<UINT32>(channels))
            continue;
        if (sub == MFAudioFormat_AAC && num(t.Get(), MF_MT_AAC_PAYLOAD_TYPE) != 0)
            continue;
        const int have = static_cast<int>(num(t.Get(), MF_MT_AUDIO_AVG_BYTES_PER_SECOND)) / 125;
        const int d = kbps > 0 ? (have > kbps + 1 ? 10000 + have - kbps : kbps - have) : std::abs(static_cast<int>(num(t.Get(), MF_MT_AUDIO_BITS_PER_SAMPLE)) - bits);
        if (d < gap)
        {
            gap = d;
            best = t;
        }
    }
    return best;
}

void step(Control* ctl, LONGLONG ts, qint64 ms)
{
    if (ctl && ms > 0)
        ctl->permille = ctl->base + static_cast<int>(std::clamp<qint64>(ts / 10 / ms, 0, 1000) * ctl->span / 1000);
}

bool stopped(Control* ctl) { return ctl && ctl->cancel; }
}

Info probe(const QString& path)
{
    const Session s;
    const ComPtr<IMFSourceReader> r = s.mf ? open(path, false) : nullptr;
    return r ? info(r.Get()) : Info();
}

Code audio(const QString& in, const QString& out, const QString& format, int rate, Control* ctl)
{
    const Session session;
    const ComPtr<IMFSourceReader> r = session.mf ? open(in, false) : nullptr;
    if (!r)
        return Code::CantRead;
    const Info i = info(r.Get());
    if (!i.audio)
        return i.ok ? Code::NoAudio : Code::CantRead;
    const bool plain = format == QLatin1String("wav"), flac = format == QLatin1String("flac"), aac = format == QLatin1String("m4a");
    const int bits = (plain || flac) && rate == 24 ? 24 : 16;
    int hz = i.rate > 0 ? i.rate : 48000, ch = i.channels > 0 ? i.channels : 2;
    if (!plain && !flac)
    {
        hz = hz == 44100 || hz == 88200 ? 44100 : 48000;
        ch = std::min(ch, 2);
    }
    r->SetStreamSelection(All, FALSE);
    r->SetStreamSelection(Aud, TRUE);
    ComPtr<IMFMediaType> full, to;
    if (FAILED(r->SetCurrentMediaType(Aud, nullptr, pcm(hz, ch, bits).Get())) || FAILED(r->GetCurrentMediaType(Aud, &full)))
        return Code::CantRead;
    to = plain ? full : encoded(flac ? MFAudioFormat_FLAC : aac ? MFAudioFormat_AAC : MFAudioFormat_MP3, hz, ch, flac ? 0 : rate, bits);
    ComPtr<IMFSinkWriter> w;
    DWORD st = 0;
    if (!to || FAILED(MFCreateSinkWriterFromURL(wide(out).c_str(), nullptr, nullptr, &w)) || FAILED(w->AddStream(to.Get(), &st))
        || FAILED(w->SetInputMediaType(st, full.Get(), nullptr)) || FAILED(w->BeginWriting()))
        return Code::CantWrite;
    for (;;)
    {
        if (stopped(ctl))
            return Code::Cancelled;
        DWORD flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> s;
        if (FAILED(r->ReadSample(Aud, 0, nullptr, &flags, &ts, &s)) || (flags & MF_SOURCE_READERF_ERROR))
            return Code::CantRead;
        if (s && FAILED(w->WriteSample(st, s.Get())))
            return Code::CantWrite;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
        step(ctl, ts, i.ms);
    }
    return SUCCEEDED(w->Finalize()) ? Code::Ok : Code::CantWrite;
}

namespace
{
Code videoPass(const QString& in, const QString& out, const Plan& pl, bool strict, Control* ctl)
{
    const ComPtr<IMFSourceReader> r = open(in, true);
    if (!r)
        return Code::CantRead;
    const Info i = info(r.Get());
    if (!i.video)
        return Code::NoVideo;
    r->SetStreamSelection(All, FALSE);
    r->SetStreamSelection(Vid, TRUE);
    ComPtr<IMFMediaType> native, want, frame, to;
    r->GetNativeMediaType(Vid, 0, &native);
    const UINT32 turn = num(native.Get(), MF_MT_VIDEO_ROTATION);
    MFCreateMediaType(&want);
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    MFSetAttributeSize(want.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(pl.width), static_cast<UINT32>(pl.height));
    if (FAILED(r->SetCurrentMediaType(Vid, nullptr, want.Get())) || FAILED(r->GetCurrentMediaType(Vid, &frame)))
        return Code::CantRead;
    ComPtr<IMFSinkWriter> w;
    if (FAILED(MFCreateSinkWriterFromURL(wide(out).c_str(), nullptr, attributes(true).Get(), &w)))
        return Code::CantWrite;
    MFCreateMediaType(&to);
    to->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    to->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    to->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(pl.videoBps));
    to->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    to->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    MFSetAttributeSize(to.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(pl.width), static_cast<UINT32>(pl.height));
    MFSetAttributeRatio(to.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(std::lround(std::min(i.fps, 240.0) * 1000)), 1000);
    MFSetAttributeRatio(to.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (turn)
        to->SetUINT32(MF_MT_VIDEO_ROTATION, turn); // снято телефоном боком: поворот — пометка в файле
    ComPtr<IMFAttributes> tune;
    if (strict) // короткий ролик: обычный режим не успевает выйти на заданный битрейт
    {
        MFCreateAttributes(&tune, 2);
        tune->SetUINT32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
        tune->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, static_cast<UINT32>(pl.videoBps));
    }
    DWORD vs = 0, as = MAXDWORD;
    if (FAILED(w->AddStream(to.Get(), &vs)) || FAILED(w->SetInputMediaType(vs, frame.Get(), tune.Get())))
        return Code::CantWrite;
    if (i.audio && pl.audioBps > 0)
    {
        const int hz = i.rate == 44100 ? 44100 : 48000;
        r->SetStreamSelection(Aud, TRUE);
        ComPtr<IMFMediaType> full;
        const ComPtr<IMFMediaType> aac = encoded(MFAudioFormat_AAC, hz, 2, pl.audioBps / 1000, 16);
        if (FAILED(r->SetCurrentMediaType(Aud, nullptr, pcm(hz, 2, 16).Get())) || FAILED(r->GetCurrentMediaType(Aud, &full)))
            return Code::CantRead;
        if (!aac || FAILED(w->AddStream(aac.Get(), &as)) || FAILED(w->SetInputMediaType(as, full.Get(), nullptr)))
            return Code::CantWrite;
    }
    if (FAILED(w->BeginWriting()))
        return Code::CantWrite;
    bool some = false;
    int left = as == MAXDWORD ? 1 : 2;
    while (left > 0)
    {
        if (stopped(ctl))
            return Code::Cancelled;
        DWORD index = 0, flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> s;
        if (FAILED(r->ReadSample(Any, 0, &index, &flags, &ts, &s)) || (flags & MF_SOURCE_READERF_ERROR))
            return Code::CantRead;
        ComPtr<IMFMediaType> now;
        GUID major = {};
        if (SUCCEEDED(r->GetCurrentMediaType(index, &now)))
            now->GetGUID(MF_MT_MAJOR_TYPE, &major);
        const DWORD dst = major == MFMediaType_Audio ? as : vs;
        if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) && now)
            w->SetInputMediaType(dst, now.Get(), nullptr);
        DWORD bytes = 0;
        if (s)
            s->GetTotalLength(&bytes);
        if (s && bytes == 0) // декодер VP9 не пишет длину кадра, хотя кадр на месте
        {
            ComPtr<IMFMediaBuffer> b;
            BYTE* data = nullptr;
            if (SUCCEEDED(s->ConvertToContiguousBuffer(&b)) && SUCCEEDED(b->Lock(&data, nullptr, &bytes)))
            {
                b->Unlock();
                b->SetCurrentLength(bytes);
            }
        }
        if (bytes > 0 && dst != MAXDWORD)
        {
            if (FAILED(w->WriteSample(dst, s.Get())))
                return Code::CantWrite;
            some |= dst == vs;
        }
        if (flags & MF_SOURCE_READERF_STREAMTICK)
            w->SendStreamTick(dst, ts);
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
        {
            w->NotifyEndOfSegment(dst); // иначе короткая дорожка держит вторую
            --left;
        }
        if (dst == vs && s)
            step(ctl, ts, i.ms);
    }
    if (!some)
        return Code::CantRead;
    return SUCCEEDED(w->Finalize()) ? Code::Ok : Code::CantWrite;
}
}

Plan plan(const Info& i, qint64 size, qint64 limit)
{
    Plan p{0, i.audio ? 128000 : 0, i.width & ~1, i.height & ~1};
    if (i.ms <= 0 || i.width < 2 || i.height < 2)
        return p;
    const double sec = i.ms / 1000.0, fps = std::clamp(i.fps, 1.0, 240.0);
    const double source = size * 8 / sec;
    const auto dot = [&p, fps](double bps) { return bps / (static_cast<double>(p.width) * p.height * fps); };
    if (limit <= 0)
    {
        p.audioBps = i.audio ? 192000 : 0;
        p.videoBps = static_cast<int>(std::clamp(std::min(source * 1.1, p.width * static_cast<double>(p.height) * fps * 0.2), 500000.0, 80000000.0));
        return p;
    }
    const double total = limit * 8 / sec * 0.95; // запас на обёртку файла и неточность кодера
    if (total < 1000000)
        p.audioBps = std::min(p.audioBps, 96000);
    const double video = total - p.audioBps;
    if (video < 120000)
        return p;
    p.videoBps = static_cast<int>(std::min(video, 80000000.0));
    // Мало данных на точку — лучше кадр меньше, чем каша из квадратов
    const int w = p.width, h = p.height;
    for (const int side : {1440, 1080, 720, 540, 360})
        if (dot(video) < 0.022 && std::min(w, h) > side)
        {
            const double k = static_cast<double>(side) / std::min(w, h);
            p.width = static_cast<int>(std::lround(w * k / 2)) * 2;
            p.height = static_cast<int>(std::lround(h * k / 2)) * 2;
        }
    return p;
}

Code video(const QString& in, const QString& out, qint64 limit, Control* ctl)
{
    const Session session;
    Info i;
    {
        const ComPtr<IMFSourceReader> r = session.mf ? open(in, false) : nullptr;
        if (!r)
            return Code::CantRead;
        i = info(r.Get());
    }
    if (!i.video)
        return i.ok ? Code::NoVideo : Code::CantRead;
    Plan p = plan(i, QFileInfo(in).size(), limit);
    for (int turn = 0; turn < 4; ++turn)
    {
        if (p.videoBps < 60000)
            return Code::TooSmall;
        const Code c = videoPass(in, out, p, turn > 0, ctl);
        const qint64 got = QFileInfo(out).size();
        if (c != Code::Ok || limit <= 0 || got <= limit)
            return c;
        p.videoBps = static_cast<int>(p.videoBps * (static_cast<double>(limit) / got) * 0.9); // кодер вышел за рамки: ещё раз и строже
    }
    return Code::TooSmall;
}

qint64 audioBytes(const Info& i, const QString& format, int rate)
{
    const int ch = i.channels > 0 ? i.channels : 2, hz = i.rate > 0 ? i.rate : 48000;
    const double sec = i.ms / 1000.0;
    if (format == QLatin1String("wav"))
        return static_cast<qint64>(sec * hz * ch * rate / 8);
    if (format == QLatin1String("flac"))
        return static_cast<qint64>(sec * hz * ch * rate / 8 * 0.6);
    return static_cast<qint64>(sec * rate * 125);
}

int rateFor(const Info& i, qint64 limit)
{
    if (i.ms <= 0)
        return 0;
    const double kbps = limit * 8.0 / i.ms * 0.98;
    for (const int k : {320, 256, 224, 192, 160, 128, 112, 96, 80, 64})
        if (k <= kbps)
            return k;
    return 0;
}

void copyTags(const QString& from, const QString& to)
{
    const Session session;
    ComPtr<IPropertyStore> a, b;
    if (FAILED(SHGetPropertyStoreFromParsingName(wide(from).c_str(), nullptr, GPS_BESTEFFORT, IID_PPV_ARGS(&a)))
        || FAILED(SHGetPropertyStoreFromParsingName(wide(to).c_str(), nullptr, GPS_READWRITE, IID_PPV_ARGS(&b))))
        return; // у WAV подписей нет
    bool any = false;
    for (const PROPERTYKEY& key : {PKEY_Title, PKEY_Music_Artist, PKEY_Music_AlbumTitle, PKEY_Music_AlbumArtist, PKEY_Music_TrackNumber, PKEY_Media_Year, PKEY_Music_Genre, PKEY_ThumbnailStream})
    {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(a->GetValue(key, &v)) && v.vt != VT_EMPTY)
        {
            if (v.vt == VT_STREAM && v.pStream) // обложка
                v.pStream->Seek({}, STREAM_SEEK_SET, nullptr);
            any |= SUCCEEDED(b->SetValue(key, v));
        }
        PropVariantClear(&v);
    }
    if (any)
        b->Commit();
}
}
