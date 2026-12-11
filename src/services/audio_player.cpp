#include "services/audio_player.h"

#include "core/log.h"

#include <QFile>
#include <QFileInfo>
#include <QtConcurrent/QtConcurrent>

#include <windows.h>
#include <mmsystem.h>

#include <cstring>

namespace {

struct WavData {
    QByteArray pcm;
    WAVEFORMATEX fmt{};
};

// 只接受 16-bit PCM（素材仓库里都是我们自己转的 WAV）
bool readWav(const QString& path, WavData* out) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        logger::warn("audio", QStringLiteral("读 WAV 失败：%1").arg(path));
        return false;
    }
    const QByteArray all = f.readAll();
    if (all.size() < 44) {
        return false;
    }
    const auto* bytes = reinterpret_cast<const unsigned char*>(all.constData());
    if (std::memcmp(bytes, "RIFF", 4) != 0 || std::memcmp(bytes + 8, "WAVE", 4) != 0) {
        return false;
    }
    int pos = 12;
    int channels = 0;
    int rate = 0;
    int bits = 0;
    int dataOff = -1;
    int dataLen = 0;
    while (pos + 8 <= all.size()) {
        const char* id = all.constData() + pos;
        int len = 0;
        std::memcpy(&len, all.constData() + pos + 4, 4);
        const int body = pos + 8;
        if (std::memcmp(id, "fmt ", 4) == 0 && body + 16 <= all.size()) {
            unsigned short tag = 0;
            std::memcpy(&tag, all.constData() + body, 2);
            std::memcpy(&channels, all.constData() + body + 2, 2);
            std::memcpy(&rate, all.constData() + body + 4, 4);
            std::memcpy(&bits, all.constData() + body + 14, 2);
            if (tag != 1) {  // 非 PCM
                return false;
            }
        } else if (std::memcmp(id, "data", 4) == 0) {
            dataOff = body;
            dataLen = qMin(len, int(all.size()) - body);
            break;
        }
        pos = body + len + (len & 1);
    }
    if (dataOff < 0 || dataLen <= 0 || channels <= 0 || rate <= 0 || bits != 16) {
        return false;
    }
    out->pcm = all.mid(dataOff, dataLen);
    out->fmt.wFormatTag = 1;
    out->fmt.nChannels = WORD(channels);
    out->fmt.nSamplesPerSec = DWORD(rate);
    out->fmt.wBitsPerSample = 16;
    out->fmt.nBlockAlign = WORD(channels * 2);
    out->fmt.nAvgBytesPerSec = DWORD(rate) * out->fmt.nBlockAlign;
    out->fmt.cbSize = 0;
    return true;
}

}  // namespace

WavPlayer::WavPlayer() = default;

WavPlayer::~WavPlayer() { stop(); }

bool WavPlayer::available() const { return waveOutGetNumDevs() > 0; }

QByteArray WavPlayer::scalePcm(const QByteArray& data, int volume) {
    const int vol = qBound(0, volume, 100);
    if (vol >= 100 || data.isEmpty()) {
        return data;
    }
    QByteArray out = data;
    auto* samples = reinterpret_cast<qint16*>(out.data());
    const int count = out.size() / 2;
    for (int i = 0; i < count; ++i) {
        int v = int(samples[i]) * vol / 100;
        samples[i] = qint16(qBound(-32768, v, 32767));
    }
    return out;
}

void WavPlayer::playAsync(const QString& path, int volume) {
    quint64 gen = 0;
    {
        QMutexLocker lock(&m_mutex);
        ++m_gen;
        gen = m_gen;
    }
    // 不能再调 stop()：它会再 ++m_gen，让下面的 gen 永远对不上，声音直接不出。
    // 上一段音频由 playNow() 开头的 releaseLocked() 负责停掉。
    QtConcurrent::run([this, path, volume, gen] {
        QMutexLocker lock(&m_mutex);
        if (gen != m_gen) {
            return;
        }
        playNow(path, volume, gen);
    });
}

void WavPlayer::releaseLocked() {
    if (m_handle == nullptr) {
        return;
    }
    auto* handle = static_cast<HWAVEOUT>(m_handle);
    waveOutReset(handle);
    if (m_header != nullptr) {
        auto* hdr = static_cast<WAVEHDR*>(m_header);
        waveOutUnprepareHeader(handle, hdr, sizeof(WAVEHDR));
        delete hdr;
        m_header = nullptr;
    }
    waveOutClose(handle);
    m_handle = nullptr;
    m_buffer.clear();
}

void WavPlayer::stop() {
    QMutexLocker lock(&m_mutex);
    ++m_gen;
    releaseLocked();
}

void WavPlayer::playNow(const QString& path, int volume, quint64 gen) {
    releaseLocked();
    if (waveOutGetNumDevs() == 0) {
        logger::info("audio", QStringLiteral("没有可用音频设备，跳过播放"));
        return;
    }
    WavData wav;
    if (!readWav(path, &wav)) {
        return;
    }
    m_buffer = scalePcm(wav.pcm, volume);
    if (m_buffer.isEmpty()) {
        return;
    }
    HWAVEOUT handle = nullptr;
    MMRESULT rc = waveOutOpen(&handle, WAVE_MAPPER, &wav.fmt, 0, 0, CALLBACK_NULL);
    if (rc != MMSYSERR_NOERROR) {
        logger::warn("audio", QStringLiteral("打开声卡失败：%1").arg(int(rc)));
        return;
    }
    if (gen != m_gen) {
        waveOutClose(handle);
        return;
    }
    auto* hdr = new WAVEHDR();
    std::memset(hdr, 0, sizeof(WAVEHDR));
    hdr->lpData = m_buffer.data();
    hdr->dwBufferLength = DWORD(m_buffer.size());
    if (waveOutPrepareHeader(handle, hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR ||
        waveOutWrite(handle, hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
        waveOutClose(handle);
        delete hdr;
        logger::warn("audio", QStringLiteral("写入声卡失败：%1").arg(path));
        return;
    }
    m_handle = handle;
    m_header = hdr;
    const int bytesPerSec = int(wav.fmt.nAvgBytesPerSec);
    const int ms = bytesPerSec > 0 ? int(qint64(m_buffer.size()) * 1000 / bytesPerSec) : 0;
    logger::info("audio", QStringLiteral("开始播放音效：%1（%2 ms，音量 %3）")
                              .arg(QFileInfo(path).fileName()).arg(ms).arg(volume));
}
