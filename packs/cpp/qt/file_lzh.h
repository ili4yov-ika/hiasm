#pragma once

#include <QByteArray>
#include <QHash>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <optional>
#include <functional>

namespace HiasmFiles {

// Legacy LZH streams use a little-endian length and adaptive Huffman coding
// over literals and LZ matches (4 KiB window, 60-byte maximum match).
class LzhTree {
public:
    static constexpr int Window = 4096, Match = 60, Alphabet = 314;
    static constexpr int Nodes = 2 * Alphabet - 1, Root = Nodes - 1;

    LzhTree() {
        for (int i = 0; i < Alphabet; ++i) {
            weight[i] = 1;
            child[i] = i + Nodes;
            parent[i + Nodes] = i;
        }
        for (int i = Alphabet, j = 0; i < Nodes; ++i, j += 2) {
            weight[i] = weight[j] + weight[j + 1];
            child[i] = j;
            parent[j] = parent[j + 1] = i;
        }
        weight[Nodes] = 65535;
    }

    template<class Bit> void encode(int symbol, Bit bit) {
        std::array<int, Nodes> path;
        int length = 0;
        for (int node = parent[symbol + Nodes]; node != Root; node = parent[node])
            path[length++] = node & 1;
        while (length) bit(path[--length]);
        update(symbol);
    }

    template<class Bit> int decode(Bit bit) {
        int node = child[Root];
        while (node < Nodes) node = child[node + bit()];
        const int symbol = node - Nodes;
        update(symbol);
        return symbol;
    }

private:
    std::array<int, Nodes + 1> weight{};
    std::array<int, Nodes> child{};
    std::array<int, Nodes + Alphabet> parent{};

    void rebuild() {
        int next = 0;
        for (int i = 0; i < Nodes; ++i) {
            if (child[i] < Nodes) continue;
            weight[next] = (weight[i] + 1) / 2;
            child[next++] = child[i];
        }
        for (int i = Alphabet, j = 0; i < Nodes; ++i, j += 2) {
            const int sum = weight[j] + weight[j + 1];
            int insert = i;
            while (insert > 0 && sum < weight[insert - 1]) --insert;
            std::copy_backward(weight.begin() + insert, weight.begin() + i, weight.begin() + i + 1);
            std::copy_backward(child.begin() + insert, child.begin() + i, child.begin() + i + 1);
            weight[insert] = sum;
            child[insert] = j;
        }
        for (int i = 0; i < Nodes; ++i) {
            parent[child[i]] = i;
            if (child[i] < Nodes) parent[child[i] + 1] = i;
        }
    }

    void update(int symbol) {
        if (weight[Root] == 32768) rebuild();
        int node = parent[symbol + Nodes];
        do {
            const int sum = ++weight[node];
            int swap = node;
            while (sum > weight[swap + 1]) ++swap;
            if (swap != node) {
                std::swap(weight[node], weight[swap]);
                std::swap(child[node], child[swap]);
                for (const int index : {node, swap}) {
                    parent[child[index]] = index;
                    if (child[index] < Nodes) parent[child[index] + 1] = index;
                }
                node = swap;
            }
            node = parent[node];
        } while (node);
    }
};

inline constexpr auto lzhPositionCodes() {
    struct Prefix { int bits, length; };
    std::array<Prefix, 64> codes{};
    constexpr int counts[]{1, 3, 8, 12, 24, 16};
    for (int length = 3, code = 0, index = 0; length <= 8; ++length, code *= 2)
        for (int i = 0; i < counts[length - 3]; ++i) codes[index++] = Prefix{code++, length};
    return codes;
}
inline constexpr auto lzhCodes = lzhPositionCodes();

inline QByteArray lzhCompress(QByteArrayView source, const std::function<void(qint64)> &progress = {}) {
    if (source.size() > INT_MAX) return {};
    QByteArray result(4, Qt::Uninitialized);
    qToLittleEndian(quint32(source.size()), result.data());
    int bits = 0, pending = 0;
    const auto bit = [&](int value) {
        pending = (pending << 1) | value;
        if (++bits == 8) { result.append(char(pending)); pending = bits = 0; }
    };
    LzhTree tree;
    QHash<quint32, qsizetype> heads;
    std::array<qsizetype, LzhTree::Window> previous{};
    const auto key = [&](qsizetype position) {
        return quint32(quint8(source.at(position))) << 16 | quint32(quint8(source.at(position + 1))) << 8
            | quint8(source.at(position + 2));
    };
    const auto remember = [&](qsizetype position) {
        const auto old = position - LzhTree::Window;
        if (old >= 0 && heads.value(key(old), -1) == old) heads.remove(key(old));
        if (position + 2 >= source.size()) return;
        const auto prefix = key(position);
        previous[position % LzhTree::Window] = heads.value(prefix, -1);
        heads.insert(prefix, position);
    };
    for (qsizetype position = 0; position < source.size();) {
        const auto limit = qMin(qsizetype(LzhTree::Match), source.size() - position);
        qsizetype length = 0, distance = 0;
        if (limit >= 3) {
            auto candidate = heads.value(key(position), -1);
            const auto first = qMax(qsizetype(0), position - LzhTree::Window);
            for (int checked = 0; candidate >= first && checked < 64; ++checked) {
                qsizetype match = 3;
                while (match < limit && source.at(candidate + match) == source.at(position + match)) ++match;
                if (match > length) { length = match; distance = position - candidate - 1; }
                if (length == limit) break;
                candidate = previous[candidate % LzhTree::Window];
            }
        }
        if (length >= 3) {
            tree.encode(int(length) + 253, bit);
            const auto prefix = lzhCodes[distance >> 6];
            for (int i = prefix.length - 1; i >= 0; --i) bit((prefix.bits >> i) & 1);
            for (int i = 5; i >= 0; --i) bit((distance >> i) & 1);
        } else {
            tree.encode(quint8(source.at(position)), bit);
            length = 1;
        }
        for (qsizetype i = 0; i < length; ++i) remember(position + i);
        position += length;
        if (progress) progress(position);
    }
    if (bits) result.append(char(pending << (8 - bits)));
    return result;
}

inline std::optional<QByteArray> lzhDecompress(QByteArrayView source, const std::function<void(qint64)> &progress = {}) {
    if (source.size() < 4) return std::nullopt;
    const auto size = qFromLittleEndian<quint32>(source.data());
    if (size > 512u * 1024 * 1024 || (size && source.size() == 4)) return std::nullopt;
    QByteArray result;
    result.reserve(qMin(qsizetype(size), qsizetype(1024 * 1024)));
    std::array<char, LzhTree::Window> window{};
    window.fill(' ');
    int cursor = LzhTree::Window - LzhTree::Match;
    qsizetype offset = 32;
    const auto bit = [&] {
        const auto byte = offset / 8;
        const int index = 7 - offset++ % 8;
        return byte < source.size() ? (quint8(source.at(byte)) >> index) & 1 : 0;
    };
    const auto output = [&](char ch) {
        result.append(ch);
        window[cursor] = ch;
        cursor = (cursor + 1) % LzhTree::Window;
    };
    LzhTree tree;
    while (result.size() < size) {
        const int symbol = tree.decode(bit);
        if (symbol < 256) output(char(symbol));
        else {
            int prefix = 0, index = -1;
            for (int length = 1; length <= 8 && index < 0; ++length) {
                prefix = (prefix << 1) | bit();
                for (int i = 0; i < int(lzhCodes.size()); ++i)
                    if (lzhCodes[i].length == length && lzhCodes[i].bits == prefix) { index = i; break; }
            }
            if (index < 0 || result.size() + symbol - 253 > size) return std::nullopt;
            int distance = index;
            for (int i = 0; i < 6; ++i) distance = (distance << 1) | bit();
            int start = (cursor - distance - 1 + LzhTree::Window) % LzhTree::Window;
            for (int i = 0; i < symbol - 253; ++i)
                output(window[(start + i) % LzhTree::Window]);
        }
        if (offset > source.size() * 8) return std::nullopt;
        if (progress) progress(result.size());
    }
    return result;
}

}
