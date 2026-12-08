#pragma once

#include "package_utilities.h"
#include <QSaveFile>
#include <array>
#include <cmath>

namespace HiasmMedia {

struct Format {
    int rate = 44100;
    int channels = 1;
    bool operator==(const Format &other) const { return rate == other.rate && channels == other.channels; }
};

inline HiasmPackage::Stream memoryStream(QByteArray data) {
    auto buffer = std::make_shared<QBuffer>();
    buffer->setData(std::move(data));
    buffer->open(QIODevice::ReadOnly);
    return buffer;
}

template<class T> void appendLittle(QByteArray &bytes, T value) {
    const auto offset = bytes.size();
    bytes.resize(offset + sizeof(T));
    qToLittleEndian(value, bytes.data() + offset);
}

inline QByteArray waveFile(const QByteArray &pcm, Format format, int bits = 16) {
    if (format.rate < 1 || format.rate > 768000 || format.channels < 1 || format.channels > 8 ||
        (bits != 8 && bits != 16 && bits != 24 && bits != 32)) return {};
    const int stride = format.channels * 2;
    const auto samples = pcm.size() / stride * format.channels;
    const qint64 size = samples * (bits / 8);
    if (size > std::numeric_limits<quint32>::max() - 37) return {};
    QByteArray data("RIFF", 4);
    appendLittle(data, quint32(size + 36 + (size & 1)));
    data.append("WAVEfmt ", 8);
    appendLittle(data, quint32(16));
    appendLittle(data, quint16(1));
    appendLittle(data, quint16(format.channels));
    appendLittle(data, quint32(format.rate));
    appendLittle(data, quint32(format.rate * format.channels * (bits / 8)));
    appendLittle(data, quint16(format.channels * (bits / 8)));
    appendLittle(data, quint16(bits));
    data.append("data", 4);
    appendLittle(data, quint32(size));
    if (bits == 16) {
        data.append(pcm.constData(), samples * 2);
    } else {
        for (qsizetype i = 0; i < samples; ++i) {
            const auto v = qFromLittleEndian<qint16>(pcm.constData() + 2 * i);
            if (bits == 8) data.append(char((int(v) + 32768) / 256));
            else if (bits == 24) {
                data.append('\0');
                appendLittle(data, v);
            } else appendLittle(data, qint32(v) * 65536);
        }
    }
    if (size & 1) data.append('\0');
    return data;
}

struct Samples {
    Format format;
    QByteArray pcm;
    bool wave = false;
    bool valid = true;

    qsizetype frames() const { return pcm.size() / (2 * format.channels); }
    int at(qsizetype frame, int channel) const {
        return qFromLittleEndian<qint16>(pcm.constData() + 2 * (frame * format.channels + channel));
    }
    void append(int value) { appendLittle(pcm, qint16(qBound(-32768, value, 32767))); }
    HiasmPackage::Stream stream() const { return memoryStream(wave ? waveFile(pcm, format) : pcm); }
};

inline Samples readSamples(const QByteArray &bytes) {
    if (!bytes.startsWith("RIFF")) return {{}, bytes.first(bytes.size() & ~qsizetype(1))};
    const auto failure = Samples{{}, {}, true, false};
    if (bytes.size() < 12 || bytes.mid(8, 4) != "WAVE") return failure;
    Format format;
    int bits = 0, encoding = 0, stride = 0;
    QByteArrayView payload;
    for (qsizetype at = 12; at + 8 <= bytes.size();) {
        const auto id = QByteArrayView(bytes).sliced(at, 4);
        const auto size = qFromLittleEndian<quint32>(bytes.constData() + at + 4);
        at += 8;
        if (size > bytes.size() - at) return failure;
        const auto *chunk = bytes.constData() + at;
        if (id == "fmt " && size >= 16) {
            encoding = qFromLittleEndian<quint16>(chunk);
            format.channels = qFromLittleEndian<quint16>(chunk + 2);
            format.rate = int(qFromLittleEndian<quint32>(chunk + 4));
            stride = qFromLittleEndian<quint16>(chunk + 12);
            bits = qFromLittleEndian<quint16>(chunk + 14);
            if (encoding == 0xfffe && size >= 40) encoding = qFromLittleEndian<quint16>(chunk + 24);
        } else if (id == "data") {
            payload = QByteArrayView(chunk, size);
        }
        at += qsizetype(size) + (size & 1);
    }
    if (format.channels < 1 || format.channels > 8 || format.rate < 1 || format.rate > 768000 ||
        (encoding != 1 && (encoding != 3 || bits != 32)) ||
        (bits != 8 && bits != 16 && bits != 24 && bits != 32) || stride != bits / 8 * format.channels ||
        payload.isNull()) return failure;
    Samples out{format, {}, true};
    const auto count = payload.size() / stride * format.channels;
    out.pcm.reserve(count * 2);
    for (qsizetype i = 0; i < count; ++i) {
        const auto *data = payload.data() + i * (bits / 8);
        if (encoding == 3) {
            const auto value = qFromLittleEndian<float>(data);
            out.append(std::isfinite(value) ? qRound(qBound(-1.0f, value, 1.0f) * 32767) : 0);
        } else if (bits == 8) out.append((uchar(*data) - 128) * 256);
        else out.append(qFromLittleEndian<qint16>(data + (bits / 8 - 2)));
    }
    return out;
}

inline Samples transform(Samples input, int operation, int level) {
    if (!input.valid) return input;
    level = qBound(1, level, 1000000);
    Samples output{input.format, {}, input.wave};
    const auto frames = input.frames();
    const auto channels = input.format.channels;
    if (operation == 0 || operation == 3) {
        // Block mean and block peak. PCM streams keep their original byte representation.
        if (input.wave) output.format.rate = qMax(1, input.format.rate / level);
        for (qsizetype begin = 0; begin < frames; begin += level) {
            const auto end = qMin(begin + level, frames);
            for (int channel = 0; channel < channels; ++channel) {
                qint64 sum = 0;
                int peak = 0;
                for (auto frame = begin; frame < end; ++frame) {
                    const auto value = input.at(frame, channel);
                    sum += value;
                    peak = qMax(peak, qAbs(value));
                }
                output.append(operation == 0 ? qRound(double(sum) / (end - begin)) : peak);
            }
        }
        return output;
    }
    output.pcm.reserve(input.pcm.size());
    std::array<qint64, 8> sum{};
    std::array<double, 8> smooth{};
    for (qsizetype frame = 0; frame < frames; ++frame) {
        for (int channel = 0; channel < channels; ++channel) {
            const auto value = input.at(frame, channel);
            if (operation == 1) {
                sum[channel] += value;
                if (frame >= level) sum[channel] -= input.at(frame - level, channel);
                output.append(qRound(double(sum[channel]) / qMin(frame + 1, qsizetype(level))));
            } else {
                smooth[channel] += (value - smooth[channel]) / level;
                output.append(qRound(smooth[channel]));
            }
        }
    }
    return output;
}

class Detector final : public QObject {
public:
    using QObject::QObject;
    int level = 1000, minimum = 10, delay = 8000;

    QList<HiasmPackage::Stream> detect(const Samples &input) {
        QList<HiasmPackage::Stream> results;
        if (!input.valid) return results;
        if (!(current_.format == input.format) || current_.wave != input.wave || activeLevel_ != level) {
            reset();
            current_.format = input.format;
            current_.wave = input.wave;
            activeLevel_ = level;
        }
        const int stride = input.format.channels * 2;
        for (qsizetype frame = 0; frame < input.frames(); ++frame) {
            int signal = 0;
            for (int channel = 0; channel < input.format.channels; ++channel)
                signal = qMax(signal, qAbs(input.at(frame, channel)));
            const bool loud = signal > qBound(0, level, 32767);
            if (!active_ && !loud) { reset(); continue; }
            current_.pcm.append(input.pcm.constData() + frame * stride, stride);
            if (!active_) active_ = ++streak_ >= qBound(1, minimum, 1000000);
            if (active_) quiet_ = loud ? 0 : quiet_ + 1;
            if ((active_ && quiet_ >= qMax(1, delay)) || current_.pcm.size() >= 64 * 1024 * 1024) {
                results.append(current_.stream());
                reset();
            }
        }
        return results;
    }

private:
    Samples current_;
    int activeLevel_ = 1000, streak_ = 0, quiet_ = 0;
    bool active_ = false;
    void reset() { current_.pcm.clear(); active_ = false; quiet_ = streak_ = 0; }
};

struct SoundBuffer final : QObject {
    explicit SoundBuffer(QObject *parent) : QObject(parent), buffer(std::make_shared<QBuffer>()) {
        buffer->open(QIODevice::ReadWrite);
    }
    std::shared_ptr<QBuffer> buffer;
    int capacity = 100000;

    bool add(const QByteArray &bytes) {
        const auto limit = qBound(1, capacity, 64 * 1024 * 1024);
        const auto tail = buffer->size() - buffer->pos();
        if (bytes.isEmpty() || bytes.size() > limit - tail) return false;
        if (buffer->pos()) {
            buffer->buffer().remove(0, buffer->pos());
            buffer->seek(0);
        }
        buffer->buffer().append(bytes);
        return true;
    }
    int full() const { return qRound(100.0 * (buffer->size() - buffer->pos()) / qMax(1, capacity)); }
    HiasmPackage::Stream stream() const { return buffer; }
};

class SoundLibrary final : public QObject {
public:
    using QObject::QObject;
    QString folder;

    void load(const QString &path) {
        if (path.isEmpty()) return;
        folder = QDir(path).absolutePath();
        const QDir directory(folder);
        for (const auto &name : directory.entryList(QDir::Files | QDir::Readable | QDir::NoSymLinks)) {
            QFile file(directory.filePath(name));
            if (file.size() > 64 * 1024 * 1024 || !file.open(QIODevice::ReadOnly)) continue;
            const auto p = profile(readSamples(file.readAll()));
            if (p.duration > 0) rows_.insert(name, p);
        }
    }

    bool add(const QString &name, const QByteArray &data) {
        if (name.isEmpty() || name == "." || name == ".." || QFileInfo(name).fileName() != name ||
            name.contains(u'\\') || name.contains(u':')) return false;
        const auto value = profile(readSamples(data));
        if (value.duration <= 0) return false;
        if (!folder.isEmpty()) {
            if (!QDir().mkpath(folder)) return false;
            QSaveFile file(QDir(folder).filePath(name));
            if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) return false;
        }
        rows_.insert(name, value);
        return true;
    }

    QString match(const Samples &samples) const {
        const auto value = profile(samples);
        double best = 0.21;
        QString name;
        for (auto row = rows_.cbegin(); row != rows_.cend(); ++row) {
            const auto durationError = qAbs(row->duration - value.duration) / qMax(row->duration, value.duration);
            if (value.duration <= 0 || durationError > 0.25) continue;
            double error = 0;
            for (size_t i = 0; i < value.bands.size(); ++i)
                error += qAbs(row->bands[i] - value.bands[i]) + 0.5 * qAbs(row->crossings[i] - value.crossings[i]);
            error = error / value.bands.size() + durationError * 0.25;
            if (error < best) { best = error; name = row.key(); }
        }
        return name;
    }

private:
    struct Profile {
        double duration = 0;
        std::array<double, 48> bands{}, crossings{};
    };
    QMap<QString, Profile> rows_;

    static Profile profile(const Samples &samples) {
        Profile result;
        if (!samples.valid || samples.frames() == 0) return result;
        const auto count = samples.frames();
        result.duration = double(count) / samples.format.rate;
        double max = 1;
        int previous = 0;
        for (size_t i = 0; i < result.bands.size(); ++i) {
            const auto begin = qsizetype(i) * count / qsizetype(result.bands.size());
            const auto end = qMax(begin + 1, qsizetype(i + 1) * count / qsizetype(result.bands.size()));
            qint64 sum = 0, crossings = 0;
            for (auto j = begin; j < end; ++j) {
                const auto sample = samples.at(j, 0);
                sum += qAbs(sample);
                if ((sample >= 0) != (previous >= 0)) ++crossings;
                previous = sample;
            }
            result.bands[i] = double(sum) / (end - begin);
            result.crossings[i] = qMin(1.0, double(crossings) * samples.format.rate / (12000 * (end - begin)));
            max = qMax(max, result.bands[i]);
        }
        for (auto &band : result.bands) band /= max;
        return result;
    }
};

inline QByteArray tone(int frequency, int milliseconds) {
    constexpr Format format{44100, 1};
    const auto count = qBound(1, milliseconds, 60000) * format.rate / 1000;
    constexpr double turn = 6.283185307179586;
    frequency = qBound(20, frequency, 20000);
    Samples samples{format, {}, true};
    samples.pcm.reserve(count * 2);
    for (int i = 0; i < count; ++i) {
        const auto envelope = qMin(1.0, qMin(i, count - i - 1) / 100.0);
        samples.append(qRound(12000 * envelope * std::sin(i * turn * frequency / format.rate)));
    }
    return waveFile(samples.pcm, format);
}

}
