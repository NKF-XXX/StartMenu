#pragma once
#include <QString>
#include <atomic>

// Звук и видео средствами Windows (Media Foundation), без сторонних программ. Всё блокирующее: звать из фонового потока
namespace MediaWork
{
    struct Control
    {
        std::atomic<int> permille{0};            // ход, 0…1000
        int base = 0, span = 1000;               // доля текущего файла; трогает только рабочий поток
        std::atomic<bool> cancel{false};
    };
    struct Info
    {
        bool ok = false;                         // Windows умеет это читать
        qint64 ms = 0;
        bool audio = false, video = false;
        int rate = 0, channels = 0, bits = 0;
        int width = 0, height = 0;
        double fps = 0;
    };
    Info probe(const QString& path);
    enum class Code { Ok, Cancelled, CantRead, NoAudio, NoVideo, CantWrite, TooSmall };
    // format: wav, mp3, m4a, flac. rate — кбит/с у mp3 и m4a, биты (16 или 24) у wav и flac
    Code audio(const QString& in, const QString& out, const QString& format, int rate, Control* ctl);
    // MP4 (H.264 + AAC) не больше limit байт; limit = 0 — без заметной потери
    Code video(const QString& in, const QString& out, qint64 limit, Control* ctl);
    qint64 audioBytes(const Info& i, const QString& format, int rate); // примерный размер
    int rateFor(const Info& i, qint64 limit);                          // битрейт MP3, чтобы уложиться; 0 — даже 64 кбит/с много
    struct Plan { int videoBps = 0, audioBps = 0, width = 0, height = 0; };
    Plan plan(const Info& i, qint64 size, qint64 limit);               // videoBps = 0 — не уложиться
    void copyTags(const QString& from, const QString& to);
}
