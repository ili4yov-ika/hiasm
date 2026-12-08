#pragma once

#include <QFile>
#include <QHash>
#include <QObject>
#include <QStringConverter>
#include <QVariant>
#include <QtEndian>

namespace HiasmMedia {

inline QVariant genreValue(int index, bool byName) {
    static const char *const genres[] = {
        "Blues", "Classic Rock", "Country", "Dance", "Disco", "Funk", "Grunge", "Hip-Hop",
        "Jazz", "Metal", "New Age", "Oldies", "Other", "Pop", "R&B", "Rap", "Reggae", "Rock",
        "Techno", "Industrial", "Alternative", "Ska", "Death Metal", "Pranks", "Soundtrack",
        "Euro-Techno", "Ambient", "Trip-Hop", "Vocal", "Jazz+Funk", "Fusion", "Trance",
        "Classical", "Instrumental", "Acid", "House", "Game", "Sound Clip", "Gospel", "Noise",
        "Alternative Rock", "Bass", "Soul", "Punk", "Space", "Meditative", "Instrumental Pop",
        "Instrumental Rock", "Ethnic", "Gothic", "Darkwave", "Techno-Industrial", "Electronic",
        "Pop-Folk", "Eurodance", "Dream", "Southern Rock", "Comedy", "Cult", "Gangsta", "Top 40",
        "Christian Rap", "Pop/Funk", "Jungle", "Native American", "Cabaret", "New Wave",
        "Psychedelic", "Rave", "Showtunes", "Trailer", "Lo-Fi", "Tribal", "Acid Punk", "Acid Jazz",
        "Polka", "Retro", "Musical", "Rock & Roll", "Hard Rock", "Folk", "Folk-Rock", "National Folk",
        "Swing", "Fast Fusion", "Bebob", "Latin", "Revival", "Celtic", "Bluegrass", "Avantgarde",
        "Gothic Rock", "Progressive Rock", "Psychedelic Rock", "Symphonic Rock", "Slow Rock",
        "Big Band", "Chorus", "Easy Listening", "Acoustic", "Humour", "Speech", "Chanson", "Opera",
        "Chamber Music", "Sonata", "Symphony", "Booty Bass", "Primus", "Porn Groove", "Satire",
        "Slow Jam", "Club", "Tango", "Samba", "Folklore", "Ballad", "Power Ballad", "Rhythmic Soul",
        "Freestyle", "Duet", "Punk Rock", "Drum Solo", "A Cappella", "Euro-House", "Dance Hall",
        "Goa", "Drum & Bass", "Club-House", "Hardcore", "Terror", "Indie", "BritPop", "Negerpunk",
        "Polsk Punk", "Beat", "Christian Gangsta Rap", "Heavy Metal", "Black Metal", "Crossover",
        "Contemporary Christian", "Christian Rock", "Merengue", "Salsa", "Thrash Metal",
        "Anime", "JPop", "SynthPop"
    };
    if (byName && index >= 0 && index < int(std::size(genres))) return QString::fromLatin1(genres[index]);
    return index;
}

inline QString id3String(QByteArrayView bytes, int encoding) {
    if (encoding < 0 || encoding > 3) return {};
    QString text;
    if (encoding == 0) text = QString::fromLatin1(bytes);
    else if (encoding == 3) text = QString::fromUtf8(bytes);
    else {
        const auto format = encoding == 2 ? QStringConverter::Utf16BE : QStringConverter::Utf16;
        QStringDecoder decoder(format, QStringConverter::Flag::Stateless);
        text = decoder(bytes);
    }
    const auto end = text.indexOf(u'\0');
    if (end >= 0) text.truncate(end);
    return text.trimmed();
}

inline qsizetype id3Terminator(QByteArrayView bytes, int encoding) {
    const bool wide = encoding == 1 || encoding == 2;
    const auto width = wide ? 2 : 1;
    for (qsizetype i = 0; i + width <= bytes.size(); i += width)
        if (!bytes[i] && (!wide || !bytes[i + 1])) return i + width;
    return bytes.size();
}

inline int syncSafe(const char *data) {
    const auto *b = reinterpret_cast<const uchar *>(data);
    if ((b[0] | b[1] | b[2] | b[3]) & 0x80) return -1;
    return b[0] << 21 | b[1] << 14 | b[2] << 7 | b[3];
}

inline QByteArray deUnsync(QByteArrayView data) {
    QByteArray result;
    result.reserve(data.size());
    for (qsizetype i = 0; i < data.size(); ++i) {
        result.append(data[i]);
        if (uchar(data[i]) == 255 && i + 1 < data.size() && data[i + 1] == '\0') ++i;
    }
    return result;
}

class Mp3Tags final : public QObject {
public:
    using QObject::QObject;
    QVariantList v1, v2;

    bool read(const QString &path, bool byName) {
        v1.clear();
        v2.clear();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return false;
        const auto header = file.read(10);
        if (header.size() == 10 && header.startsWith("ID3")) {
            const int size = syncSafe(header.constData() + 6);
            const int version = uchar(header[3]);
            if (version >= 2 && version <= 4 && size > 0 && size <= 32 * 1024 * 1024 && size <= file.size() - 10)
                readV2(file.read(size), version, uchar(header[5]), byName);
        }
        if (file.size() >= 128 && file.seek(file.size() - 128)) {
            const auto tail = file.read(128);
            if (tail.size() == 128 && tail.startsWith("TAG")) {
                const QByteArrayView data(tail);
                const bool hasTrack = !tail[125] && tail[126];
                v1 = {id3String(data.sliced(3, 30), 0), id3String(data.sliced(33, 30), 0),
                      id3String(data.sliced(63, 30), 0), id3String(data.sliced(93, 4), 0),
                      id3String(data.sliced(97, hasTrack ? 28 : 30), 0),
                      genreValue(uchar(tail[127]), byName), hasTrack ? int(uchar(tail[126])) : 0};
            }
        }
        return !v1.isEmpty() || !v2.isEmpty();
    }

private:
    void readV2(QByteArray raw, int version, uchar flags, bool byName) {
        if (version == 2 && (flags & 0x40)) return;
        const bool unsync = flags & 0x80;
        if (version < 4 && unsync) raw = deUnsync(raw);
        if (version == 4 && (flags & 0x10) && raw.size() >= 10 &&
            QByteArrayView(raw).sliced(raw.size() - 10, 3) == "3DI") raw.chop(10);
        qsizetype pos = 0;
        if (version > 2 && (flags & 0x40)) {
            if (raw.size() < 4) return;
            pos = version == 4 ? syncSafe(raw.constData()) : qint64(qFromBigEndian<quint32>(raw.constData())) + 4;
            if (pos < 4 || pos > raw.size()) return;
        }
        const int frameHeader = version == 2 ? 6 : 10;
        const int idSize = version == 2 ? 3 : 4;
        QHash<QByteArray, QString> values;
        while (pos + frameHeader <= raw.size() && raw[pos]) {
            const auto id = raw.mid(pos, idSize);
            const auto *sizeData = raw.constData() + pos + idSize;
            qint64 size = 0;
            if (version == 2) size = int(uchar(sizeData[0])) << 16 | int(uchar(sizeData[1])) << 8 | uchar(sizeData[2]);
            else if (version == 3) size = qFromBigEndian<quint32>(sizeData);
            else size = syncSafe(sizeData);
            const auto frameFlags = version == 2 ? 0 : uchar(raw[pos + 9]);
            pos += frameHeader;
            if (size < 0 || size > raw.size() - pos) break;
            auto data = QByteArrayView(raw).sliced(pos, size);
            pos += size;
            if (data.isEmpty() || (version == 3 && (frameFlags & 0xc0)) ||
                (version == 4 && (frameFlags & 0x0c))) continue;
            const auto skip = version == 3 ? (frameFlags & 0x20 ? 1 : 0) :
                              version == 4 ? ((frameFlags & 0x40 ? 1 : 0) + (frameFlags & 1 ? 4 : 0)) : 0;
            if (skip >= data.size()) continue;
            data = data.sliced(skip);
            QByteArray decoded;
            if (version == 4 && (unsync || (frameFlags & 2))) {
                decoded = deUnsync(data);
                data = decoded;
            }
            if (data.isEmpty()) continue;
            if (id == "COMM" || id == "COM") {
                if (data.size() <= 4) continue;
                const auto encoding = uchar(data[0]);
                const auto comment = data.sliced(4);
                values.insert(id, id3String(comment.sliced(id3Terminator(comment, encoding)), encoding));
            } else if (id == "WXXX" || id == "WXX") {
                const auto description = data.sliced(1);
                values.insert(id, id3String(description.sliced(id3Terminator(description, uchar(data[0]))), 0));
            } else if (id.startsWith('W')) {
                values.insert(id, id3String(data, 0));
            } else if (id.startsWith('T') && id != "TXXX" && id != "TXX") {
                values.insert(id, id3String(data.sliced(1), uchar(data[0])));
            }
        }
        if (values.isEmpty()) return;
        const auto value = [&values](std::initializer_list<const char *> ids) {
            for (const auto id : ids) if (values.contains(id)) return values.value(id);
            return QString();
        };
        auto genre = value({"TCON", "TCO"});
        if (genre.startsWith(u'(') && genre.contains(u')')) genre = genre.mid(1, genre.indexOf(u')') - 1);
        bool numeric = false;
        const auto number = genre.toInt(&numeric);
        v2 = {value({"TIT2", "TT2"}), value({"TPE1", "TP1"}), value({"TALB", "TAL"}),
              value({"TDRC", "TYER", "TYE"}).left(4), value({"COMM", "COM"}),
              numeric ? genreValue(number, byName) : QVariant(genre), value({"TRCK", "TRK"}),
              value({"TCOM", "TCM"}), value({"TOPE", "TOA"}), value({"TCOP", "TCR"}),
              value({"WXXX", "WXX", "WOAR", "WAR", "WOAF", "WAF"}), value({"TENC", "TEN"})};
    }
};

}
