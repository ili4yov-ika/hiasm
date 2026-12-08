#pragma once

#include "media_audio.h"
#include <algorithm>

namespace HiasmMedia {

struct MidiEvent {
    quint64 tick;
    int status, a, b;
};

class MidiSequence {
public:
    bool load(const QByteArray &file) {
        const QByteArrayView data(file);
        if (data.size() < 14 || data.first(4) != "MThd") return false;
        const auto header = qFromBigEndian<quint32>(data.data() + 4);
        const auto type = qFromBigEndian<quint16>(data.data() + 8);
        const auto tracks = qFromBigEndian<quint16>(data.data() + 10);
        division_ = qFromBigEndian<quint16>(data.data() + 12);
        if (header < 6 || header > data.size() - 8 || type > 1 || !tracks || !division_ ||
            ((division_ & 0x8000) && !(division_ & 0xff))) return false;
        auto at = qsizetype(header) + 8;
        for (int i = 0; i < tracks; ++i) {
            if (at + 8 > data.size() || data.sliced(at, 4) != "MTrk") return false;
            const auto length = qFromBigEndian<quint32>(data.data() + at + 4);
            at += 8;
            if (length > data.size() - at || !parseTrack(data.sliced(at, length))) return false;
            at += length;
        }
        std::stable_sort(events_.begin(), events_.end(), [](const auto &a, const auto &b) { return a.tick < b.tick; });
        return end_ > 0;
    }

    QByteArray render() const {
        constexpr Format format{22050, 1};
        constexpr qsizetype maxFrames = format.rate * 600;
        struct Channel {
            int program = 0, volume = 100, expression = 127, pitch = 8192;
            bool sustain = false;
        };
        struct Voice {
            int channel, note, velocity, age = 0;
            bool released = false, sustained = false;
            double phase = 0, step = 0, envelope = 1;
        };
        std::array<Channel, 16> buses{};
        QList<Voice> voices;
        Samples result{format, {}, true};
        int tempo = 500000;
        quint64 tick = 0;
        double frame = 0;
        const auto advance = [&](quint64 next) {
            if (division_ & 0x8000) {
                const auto framesPerSecond = -int(qint8(division_ >> 8));
                const auto fps = framesPerSecond == 29 ? 30000.0 / 1001.0 : framesPerSecond;
                if (fps <= 0) return false;
                frame += double(next - tick) * format.rate / (fps * (division_ & 255));
            } else {
                frame += double(next - tick) * tempo * format.rate / (division_ * 1000000.0);
            }
            tick = next;
            return frame <= maxFrames;
        };
        constexpr double turn = 6.283185307179586;
        const auto retune = [&](Voice &voice) {
            const auto cents = (buses[voice.channel].pitch - 8192) / 4096.0;
            const auto hz = 440.0 * std::pow(2.0, (voice.note - 69 + cents) / 12.0);
            voice.step = turn * qMin(hz, 9000.0) / format.rate;
        };
        const auto produce = [&](qsizetype end) {
            for (auto index = result.frames(); index < end; ++index) {
                double mixed = 0;
                for (auto &voice : voices) {
                    const auto &channel = buses[voice.channel];
                    const double fundamental = std::sin(voice.phase);
                    double wave = fundamental;
                    if (voice.channel == 9) {
                        wave = 0.6 * fundamental + 0.4 * std::sin(voice.phase * 4.71 + voice.age * 0.13);
                        voice.envelope *= 0.998;
                    } else if (channel.program / 8 % 4 == 1) {
                        wave = 0.8 * fundamental + 0.2 * std::sin(2 * voice.phase);
                    } else if (channel.program / 8 % 4 == 2) {
                        wave = 0.7 * fundamental + 0.3 * std::sin(3 * voice.phase);
                    } else if (channel.program / 8 % 4 == 3) {
                        wave = 0.7 * fundamental + 0.2 * std::sin(2 * voice.phase) + 0.1 * std::sin(4 * voice.phase);
                    }
                    voice.phase += voice.step;
                    if (voice.phase >= turn) voice.phase -= turn;
                    const auto attack = qMin(1.0, voice.age++ / 100.0);
                    if (voice.released) voice.envelope *= 0.996;
                    mixed += wave * attack * voice.envelope * voice.velocity * channel.volume * channel.expression;
                }
                erase_if(voices, [](const Voice &voice) { return voice.envelope < 0.01; });
                const auto scale = qMax(1.0, std::sqrt(double(voices.size())));
                result.append(qRound(9000 * mixed / (scale * 127 * 127 * 127)));
            }
        };
        for (const auto &event : events_) {
            if (!advance(event.tick)) return {};
            produce(qRound64(frame));
            if (event.status == 0xff) { tempo = event.a; continue; }
            const auto channel = event.status & 15;
            auto &state = buses[channel];
            const auto type = event.status >> 4;
            if (type == 8 || (type == 9 && !event.b)) {
                for (auto &voice : voices) {
                    if (voice.channel == channel && voice.note == event.a) {
                        voice.sustained = state.sustain;
                        voice.released = !state.sustain;
                    }
                }
            } else if (type == 9) {
                if (voices.size() >= 64) voices.removeFirst();
                voices.append(Voice{channel, event.a, event.b});
                auto &voice = voices.last();
                retune(voice);
            } else if (type == 0xc) {
                state.program = event.a;
            } else if (type == 0xe) {
                state.pitch = event.a + (event.b << 7);
                for (auto &voice : voices) if (voice.channel == channel) retune(voice);
            } else if (type == 0xb) {
                if (event.a == 7) state.volume = event.b;
                else if (event.a == 11) state.expression = event.b;
                else if (event.a == 64) {
                    state.sustain = event.b >= 64;
                    if (!state.sustain)
                        for (auto &voice : voices)
                            if (voice.channel == channel && voice.sustained) voice.released = true;
                } else if (event.a == 120 || event.a == 123) {
                    erase_if(voices, [&](const Voice &voice) { return voice.channel == channel; });
                }
            }
        }
        if (!advance(end_)) return {};
        produce(qRound64(frame));
        return waveFile(result.pcm, format);
    }

private:
    QList<MidiEvent> events_;
    quint64 end_ = 0;
    int division_ = 0;

    static bool variable(QByteArrayView track, qsizetype &pos, int &value) {
        value = 0;
        for (int i = 0; i < 4 && pos < track.size(); ++i) {
            const auto b = uchar(track[pos++]);
            value = (value << 7) | (b & 127);
            if (!(b & 128)) return true;
        }
        return false;
    }

    bool parseTrack(QByteArrayView track) {
        qsizetype pos = 0;
        quint64 tick = 0;
        int running = 0;
        while (pos < track.size()) {
            int delta = 0;
            if (!variable(track, pos, delta) || pos == track.size()) return false;
            tick += quint64(delta);
            int status = uchar(track[pos]);
            if (status & 0x80) ++pos;
            else if (running) status = running;
            else return false;
            if (status == 0xff || status == 0xf0 || status == 0xf7) {
                running = 0;
                if (status == 0xff && pos == track.size()) return false;
                const auto meta = status == 0xff ? uchar(track[pos++]) : 0;
                int length = 0;
                if (!variable(track, pos, length) || length > track.size() - pos) return false;
                if (meta == 0x2f) break;
                if (meta == 0x51 && length == 3) {
                    const auto tempo = int(uchar(track[pos])) << 16 | int(uchar(track[pos + 1])) << 8 | uchar(track[pos + 2]);
                    if (tempo) events_.append({tick, 0xff, tempo, 0});
                }
                pos += length;
                continue;
            }
            if (status < 0x80 || status >= 0xf0) return false;
            running = status;
            const int type = status >> 4;
            const bool two = type != 0xc && type != 0xd;
            if (pos + (two ? 2 : 1) > track.size()) return false;
            const auto a = uchar(track[pos++]);
            const auto b = two ? uchar(track[pos++]) : 0;
            if ((a | b) & 0x80) return false;
            if (type != 0xa && type != 0xd) events_.append({tick, status, a, b});
            if (events_.size() > 1000000) return false;
        }
        end_ = qMax(end_, tick);
        return true;
    }
};

inline QByteArray midiWave(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) return {};
    MidiSequence sequence;
    return sequence.load(file.readAll()) ? sequence.render() : QByteArray();
}

}
