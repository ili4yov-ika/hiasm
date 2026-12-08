#pragma once

#include <QByteArray>
#include <QtEndian>
#include <cstdlib>
#include <optional>
#include <functional>

#include "lzma/LzmaEnc.h"
#include "lzma/LzmaDec.h"

namespace HiasmFiles {

inline const ISzAlloc lzmaAllocator{
    [](ISzAllocPtr, size_t size) -> void * { return std::malloc(size); },
    [](ISzAllocPtr, void *memory) { std::free(memory); }
};

struct LzmaProgress : ICompressProgress {
    const std::function<void(qint64)> &report;
    explicit LzmaProgress(const std::function<void(qint64)> &callback)
        : ICompressProgress{[](ICompressProgressPtr base, UInt64 input, UInt64) -> SRes {
            const auto &self = *static_cast<const LzmaProgress *>(base);
            if (input != UInt64(-1)) self.report(qint64(input));
            return SZ_OK;
        }}, report(callback) {}
};

inline std::optional<QByteArray> lzmaCompress(QByteArrayView input, int dictionary, int fastBytes, int matchFinder,
                                              int lc, int lp, int pb, bool endMarker, const std::function<void(qint64)> &progress = {}) {
    if (input.size() > 512ll * 1024 * 1024) return std::nullopt;
    CLzmaEncProps props;
    LzmaEncProps_Init(&props);
    props.dictSize = UInt32(1) << qBound(12, dictionary, 28);
    props.reduceSize = input.size();
    props.fb = qBound(5, fastBytes, 273);
    props.numHashBytes = matchFinder == 0 ? 2 : 4;
    props.numThreads = 1;
    props.lc = lc;
    props.lp = lp;
    props.pb = pb;
    QByteArray output(13 + input.size() + input.size() / 3 + 256, Qt::Uninitialized);
    SizeT properties = 5, length = output.size() - 13;
    LzmaProgress notifier(progress);
    if (LzmaEncode(reinterpret_cast<Byte *>(output.data() + 13), &length,
                   reinterpret_cast<const Byte *>(input.data()), input.size(), &props,
                   reinterpret_cast<Byte *>(output.data()), &properties, endMarker, progress ? &notifier : nullptr,
                   &lzmaAllocator, &lzmaAllocator) != SZ_OK) return std::nullopt;
    qToLittleEndian(endMarker ? quint64(-1) : quint64(input.size()), output.data() + 5);
    output.truncate(13 + length);
    return output;
}

inline std::optional<QByteArray> lzmaDecompress(QByteArrayView input, const std::function<void(qint64)> &progress = {}) {
    constexpr quint64 maximum = 512u * 1024 * 1024;
    if (input.size() < 13 || qFromLittleEndian<quint32>(input.data() + 1) > maximum) return std::nullopt;
    const auto advertised = qFromLittleEndian<quint64>(input.data() + 5);
    const bool known = advertised != quint64(-1);
    if (known && advertised > maximum) return std::nullopt;
    CLzmaDec decoder;
    LzmaDec_Construct(&decoder);
    if (LzmaDec_Allocate(&decoder, reinterpret_cast<const Byte *>(input.data()), 5, &lzmaAllocator) != SZ_OK)
        return std::nullopt;
    struct FreeDecoder {
        CLzmaDec &decoder;
        ~FreeDecoder() { LzmaDec_Free(&decoder, &lzmaAllocator); }
    } guard{decoder};
    LzmaDec_Init(&decoder);
    QByteArray output;
    qsizetype offset = 13;
    for (;;) {
        char buffer[65536];
        const auto remaining = known ? advertised - quint64(output.size()) : maximum - quint64(output.size());
        SizeT written = qMin(remaining, quint64(sizeof(buffer))), read = input.size() - offset;
        ELzmaStatus status{};
        const auto finish = remaining <= sizeof(buffer) ? LZMA_FINISH_END : LZMA_FINISH_ANY;
        if (LzmaDec_DecodeToBuf(&decoder, reinterpret_cast<Byte *>(buffer), &written,
                              reinterpret_cast<const Byte *>(input.data() + offset), &read, finish, &status) != SZ_OK)
            return std::nullopt;
        output.append(buffer, written);
        offset += read;
        if (progress) progress(output.size());
        if (known && quint64(output.size()) == advertised)
            return status == LZMA_STATUS_FINISHED_WITH_MARK || status == LZMA_STATUS_MAYBE_FINISHED_WITHOUT_MARK
                ? std::optional<QByteArray>(std::move(output)) : std::nullopt;
        if (status == LZMA_STATUS_FINISHED_WITH_MARK)
            return known ? std::nullopt : std::optional<QByteArray>(std::move(output));
        if ((!read && !written) || quint64(output.size()) == maximum) return std::nullopt;
    }
}

}
