#pragma once

#include <QByteArray>
#include <QObject>
#include <array>
#include <algorithm>
#include <vector>

namespace HiasmTools {

class ReedSolomon {
public:
    static constexpr int DataSize = 223;
    static constexpr int ParitySize = 32;

    ReedSolomon() {
        int value = 1;
        for (int i = 0; i < 255; ++i) {
            powers_[i] = powers_[i + 255] = value;
            logs_[value] = i;
            value <<= 1;
            if (value & 256) value ^= 0x11d;
        }
        generator_[0] = 1;
        for (int i = 1; i <= ParitySize; ++i) {
            for (int j = i; j > 0; --j)
                generator_[j] = generator_[j - 1] ^ multiply(generator_[j], powers_[i]);
            generator_[0] = multiply(generator_[0], powers_[i]);
        }
    }

    QByteArray encode(const QByteArray &data) const {
        std::array<int, ParitySize> parity{};
        for (auto it = data.rbegin(); it != data.rend(); ++it) {
            const int feedback = uchar(*it) ^ parity.back();
            for (int j = ParitySize - 1; j > 0; --j)
                parity[j] = parity[j - 1] ^ multiply(generator_[j], feedback);
            parity[0] = multiply(generator_[0], feedback);
        }
        QByteArray result(ParitySize, Qt::Uninitialized);
        for (int i = 0; i < ParitySize; ++i) result[i] = char(parity[i]);
        return result;
    }

    // The codeword is stored from lowest to highest polynomial degree.
    int correct(QByteArray &code) const {
        const auto syndromes = syndrome(code);
        if (allZero(syndromes)) return 0;
        std::array<int, ParitySize + 1> locator{1}, prior{1};
        int degree = 0, distance = 1, scale = 1;
        for (int i = 0; i < ParitySize; ++i) {
            int discrepancy = syndromes[i];
            for (int j = 1; j <= degree; ++j) discrepancy ^= multiply(locator[j], syndromes[i - j]);
            if (discrepancy == 0) { ++distance; continue; }

            const auto saved = locator;
            const auto ratio = multiply(discrepancy, inverse(scale));
            for (int j = 0; j + distance <= ParitySize; ++j)
                locator[j + distance] ^= multiply(ratio, prior[j]);
            if (2 * degree <= i) {
                degree = i + 1 - degree;
                prior = saved;
                scale = discrepancy;
                distance = 1;
            } else {
                ++distance;
            }
        }
        if (degree < 1 || degree > ParitySize / 2) return -1;

        std::vector<int> positions;
        for (int i = 0; i < code.size(); ++i) {
            const auto root = powers_[255 - i];
            int value = locator[degree];
            for (int j = degree - 1; j >= 0; --j) value = multiply(value, root) ^ locator[j];
            if (value == 0) positions.push_back(i);
        }
        if (positions.size() != size_t(degree)) return -1;

        // Solve the syndrome equations for the error magnitudes over GF(256).
        std::array<std::array<int, ParitySize / 2 + 1>, ParitySize / 2> matrix{};
        for (int row = 0; row < degree; ++row) {
            for (int col = 0; col < degree; ++col)
                matrix[row][col] = powers_[(positions[col] * (row + 1)) % 255];
            matrix[row][degree] = syndromes[row];
        }
        for (int col = 0; col < degree; ++col) {
            int pivot = col;
            while (pivot < degree && !matrix[pivot][col]) ++pivot;
            if (pivot == degree) return -1;
            std::swap(matrix[pivot], matrix[col]);
            const auto factor = inverse(matrix[col][col]);
            for (int i = col; i <= degree; ++i) matrix[col][i] = multiply(matrix[col][i], factor);
            for (int row = 0; row < degree; ++row) {
                if (row == col) continue;
                const auto coefficient = matrix[row][col];
                for (int i = col; i <= degree; ++i)
                    matrix[row][i] ^= multiply(coefficient, matrix[col][i]);
            }
        }
        auto corrected = code;
        for (int i = 0; i < degree; ++i) corrected[positions[i]] ^= char(matrix[i][degree]);
        if (!allZero(syndrome(corrected))) return -1;
        code = std::move(corrected);
        return degree;
    }

private:
    std::array<int, 510> powers_{};
    std::array<int, 256> logs_{};
    std::array<int, ParitySize + 1> generator_{};

    int multiply(int a, int b) const { return a && b ? powers_[logs_[a] + logs_[b]] : 0; }
    int inverse(int a) const { return powers_[255 - logs_[a]]; }

    std::array<int, ParitySize> syndrome(const QByteArray &code) const {
        std::array<int, ParitySize> result{};
        for (int i = 0; i < ParitySize; ++i) {
            for (auto it = code.rbegin(); it != code.rend(); ++it)
                result[i] = multiply(result[i], powers_[i + 1]) ^ uchar(*it);
        }
        return result;
    }

    static bool allZero(const std::array<int, ParitySize> &values) {
        return std::all_of(values.begin(), values.end(), [](int value) { return value == 0; });
    }
};

struct RSRepair : QObject {
    using QObject::QObject;
    QByteArray data, parity, remainder, restored;
    int length = ReedSolomon::DataSize;
    int fill = 0, errors = 0;

    void encode(const QByteArray &bytes) {
        data = bytes.left(length);
        remainder = bytes.mid(length);
        parity = codec().encode(data.leftJustified(ReedSolomon::DataSize, char(fill)));
    }

    int decode(const QByteArray &broken, const QByteArray &check) {
        errors = 0;
        restored.clear();
        if (broken.size() > ReedSolomon::DataSize) return 3;
        if (check.size() != ReedSolomon::ParitySize) return 4;
        const auto bytes = broken.left(length);
        auto word = check + bytes.leftJustified(ReedSolomon::DataSize, char(fill));
        const auto count = codec().correct(word);
        restored = word.mid(ReedSolomon::ParitySize, bytes.size());
        if (count < 0) return 2;
        errors = count;
        return count == 0 ? 0 : 1;
    }

private:
    static const ReedSolomon &codec() {
        static const ReedSolomon code;
        return code;
    }
};

}
