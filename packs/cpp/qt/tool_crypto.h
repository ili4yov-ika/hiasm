#pragma once

#include "package_utilities.h"
#include <QCryptographicHash>
#include <QFile>
#include <QVariant>
#include <array>
#include <limits>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <wincrypt.h>
#endif

namespace HiasmTools {

inline QByteArray xorBytes(QByteArray data, const QByteArray &key) {
    if (!key.isEmpty())
        for (qsizetype i = 0; i < data.size(); ++i) data[i] ^= key[i % key.size()];
    return data;
}

inline QCryptographicHash::Algorithm hashAlgorithm(int type) {
    constexpr QCryptographicHash::Algorithm types[]{
        QCryptographicHash::Md5, QCryptographicHash::Sha1, QCryptographicHash::Sha256,
        QCryptographicHash::Sha384, QCryptographicHash::Sha512
    };
    return types[qBound(0, type, int(std::size(types)) - 1)];
}

inline QString checksum(const QVariant &input, int type) {
    return QString::fromLatin1(QCryptographicHash::hash(HiasmPackage::bytes(input), hashAlgorithm(type)).toHex());
}

inline QVariant fileChecksum(const QString &path, int type) {
    QFile file(path);
    QCryptographicHash hash(hashAlgorithm(type));
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return {};
    return QString::fromLatin1(hash.result().toHex());
}

inline quint32 hexNumber(QString text, quint32 fallback) {
    text = text.trimmed();
    if (text.startsWith(u'$')) text.remove(0, 1);
    else if (text.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive)) text.remove(0, 2);
    bool ok = false;
    const auto value = text.toUInt(&ok, 16);
    return ok ? value : fallback;
}

inline QString crc(QByteArray bytes, bool hex, int mode, const QString &polynomial, const QString &initial, bool swap) {
    constexpr quint32 poly[]{0xA001, 0x8408, 0xA6BC, 0x1021, 0xEDB88320};
    mode = qBound(0, mode, 4);
    if (hex) bytes = QByteArray::fromHex(bytes.replace("$", ""));
    const quint32 mask = mode == 4 ? 0xFFFFFFFFu : 0xFFFFu;
    const auto generator = hexNumber(polynomial, poly[mode]) & mask;
    quint32 value = hexNumber(initial, mode >= 3 ? mask : 0) & mask;
    for (const uchar byte : bytes) {
        if (mode == 3) {
            value ^= quint32(byte) << 8;
            for (int bit = 0; bit < 8; ++bit)
                value = ((value << 1) ^ ((value & 0x8000) ? generator : 0)) & mask;
        } else {
            value ^= byte;
            for (int bit = 0; bit < 8; ++bit)
                value = (value >> 1) ^ ((value & 1) ? generator : 0);
        }
    }
    if (!bytes.isEmpty() && (mode == 2 || mode == 4)) value ^= mask;
    if (mode != 4 && ((!bytes.isEmpty() && (mode == 1 || mode == 2)) != swap)) value = (value >> 8) | ((value & 255) << 8);
    return QString::number(value, 16).rightJustified(mode == 4 ? 8 : 4, u'0').toUpper();
}

struct CryptoResult {
    int error;
    QVariantList values = {};
};

#ifdef Q_OS_WIN

struct CryptoProvider {
    HCRYPTPROV handle = 0;
    ~CryptoProvider() { if (handle) CryptReleaseContext(handle, 0); }

    bool acquire(DWORD flags = CRYPT_VERIFYCONTEXT, const wchar_t *container = nullptr,
                 const wchar_t *provider = nullptr, DWORD type = PROV_RSA_FULL) {
        return CryptAcquireContextW(&handle, container, provider, type, flags);
    }
};
struct CryptoKey {
    HCRYPTKEY handle = 0;
    ~CryptoKey() { if (handle) CryptDestroyKey(handle); }

    bool import(const CryptoProvider &provider, const QByteArray &bytes, DWORD flags = CRYPT_EXPORTABLE,
                HCRYPTKEY wrapping = 0) {
        return !bytes.isEmpty() && bytes.size() <= std::numeric_limits<DWORD>::max() &&
            CryptImportKey(provider.handle, reinterpret_cast<const BYTE *>(bytes.constData()),
                           DWORD(bytes.size()), wrapping, flags, &handle);
    }
};
struct CryptoHash {
    HCRYPTHASH handle = 0;
    ~CryptoHash() { if (handle) CryptDestroyHash(handle); }

    int calculate(const CryptoProvider &provider, const QByteArray &bytes, bool sha) {
        if (!CryptCreateHash(provider.handle, sha ? CALG_SHA1 : CALG_MD5, 0, 0, &handle)) return 10;
        if (bytes.size() > std::numeric_limits<DWORD>::max() ||
            !CryptHashData(handle, reinterpret_cast<const BYTE *>(bytes.constData()), DWORD(bytes.size()), 0)) return 11;
        return 0;
    }
};

inline QByteArray exportBlob(HCRYPTKEY key, DWORD type, HCRYPTKEY wrapping = 0) {
    DWORD length = 0;
    if (!CryptExportKey(key, wrapping, type, 0, nullptr, &length)) return {};
    QByteArray bytes(length, Qt::Uninitialized);
    if (!CryptExportKey(key, wrapping, type, 0, reinterpret_cast<BYTE *>(bytes.data()), &length)) return {};
    bytes.resize(length);
    return bytes;
}

inline CryptoResult keyPair(HCRYPTKEY key) {
    const auto privateKey = exportBlob(key, PRIVATEKEYBLOB);
    if (privateKey.isNull()) return {14};
    const auto publicKey = exportBlob(key, PUBLICKEYBLOB);
    if (publicKey.isNull()) return {15};
    return {0, {privateKey, publicKey}};
}

inline CryptoResult legacyCipher(QByteArray data, const QByteArray &pass, int mode, bool sha, bool decrypt) {
    constexpr ALG_ID algorithms[]{CALG_RC2, CALG_RC4, CALG_DES, CALG_3DES_112, CALG_3DES,
                                   CALG_AES_128, CALG_AES_192, CALG_AES_256, 26124};
    if (pass.isEmpty()) return {2};
    if (mode < 0 || mode >= int(std::size(algorithms)) ||
        data.size() > std::numeric_limits<DWORD>::max() - 32) return {1};
    CryptoProvider provider;
    DWORD type = PROV_RSA_FULL;
    const wchar_t *name = MS_ENHANCED_PROV_W;
    if (mode > 4 && mode < 8) {
        type = PROV_RSA_AES;
        name = MS_ENH_RSA_AES_PROV_W;
    } else if (mode == 8) {
        type = PROV_DH_SCHANNEL;
        name = MS_DEF_DH_SCHANNEL_PROV_W;
    }
    if (!provider.acquire(CRYPT_VERIFYCONTEXT, nullptr, name, type)) return {3};
    CryptoHash hash;
    if (int status = hash.calculate(provider, pass, sha)) return {status};
    CryptoKey key;
    if (!CryptDeriveKey(provider.handle, algorithms[mode], hash.handle, 0, &key.handle)) return {7};
    DWORD length = DWORD(data.size());
    if (decrypt) {
        if (!CryptDecrypt(key.handle, 0, TRUE, 0, reinterpret_cast<BYTE *>(data.data()), &length)) return {9};
    } else {
        data.resize(data.size() + 32);
        if (!CryptEncrypt(key.handle, 0, TRUE, 0, reinterpret_cast<BYTE *>(data.data()), &length, DWORD(data.size()))) return {8};
    }
    data.resize(length);
    return {0, {data}};
}

inline CryptoResult generateKeys(int mode, int length) {
    constexpr DWORD lengths[]{384, 512, 1024, 2048, 4096};
    CryptoProvider provider;
    if (!provider.acquire()) return {3};
    CryptoKey key;
    if (!CryptGenKey(provider.handle, mode == 0 ? AT_KEYEXCHANGE : AT_SIGNATURE,
                     (lengths[qBound(0, length, 4)] << 16) | CRYPT_EXPORTABLE, &key.handle)) return {5};
    return keyPair(key.handle);
}

inline CryptoResult extractPublicKey(const QByteArray &privateKey) {
    CryptoProvider provider;
    if (!provider.acquire()) return {3};
    CryptoKey key;
    if (!key.import(provider, privateKey)) return {18};
    const auto value = exportBlob(key.handle, PUBLICKEYBLOB);
    return value.isNull() ? CryptoResult{15} : CryptoResult{0, {value}};
}

inline CryptoResult keyContainers() {
    CryptoProvider provider;
    if (!provider.acquire(CRYPT_VERIFYCONTEXT)) return {3};
    QVariantList names;
    DWORD flags = CRYPT_FIRST;
    DWORD size = 0;
    if (!CryptGetProvParam(provider.handle, PP_ENUMCONTAINERS, nullptr, &size, flags)) return {27};
    QByteArray name(size, Qt::Uninitialized);
    for (;;) {
        DWORD length = DWORD(name.size());
        if (!CryptGetProvParam(provider.handle, PP_ENUMCONTAINERS, reinterpret_cast<BYTE *>(name.data()), &length, flags))
            break;
        names.append(QString::fromLocal8Bit(name.constData(), length && !name[length - 1] ? length - 1 : length));
        flags = CRYPT_NEXT;
    }
    return names.isEmpty() ? CryptoResult{27} : CryptoResult{0, names};
}

inline CryptoResult keyContainer(int operation, const QString &name, const QByteArray &blob) {
    if (name.isEmpty() || name.contains(QChar(0))) return {22};
    const auto wideName = name.toStdWString();
    CryptoProvider provider;
    if (operation == 1) {
        HCRYPTPROV unused = 0;
        if (CryptAcquireContextW(&unused, wideName.c_str(), nullptr, PROV_RSA_FULL, CRYPT_DELETEKEYSET)) return {0};
        return {GetLastError() == DWORD(NTE_BAD_KEYSET) ? 25 : 24};
    }
    if (operation == 0) {
        if (provider.acquire(CRYPT_NEWKEYSET, wideName.c_str())) return {0};
        return {GetLastError() == DWORD(NTE_EXISTS) ? 26 : 23};
    }
    if (!provider.acquire(CRYPT_SILENT, wideName.c_str())) return {25};
    CryptoKey key;
    if (operation == 2) return {key.import(provider, blob) ? 0 : 18};
    if (!CryptGetUserKey(provider.handle, AT_KEYEXCHANGE, &key.handle) &&
        !CryptGetUserKey(provider.handle, AT_SIGNATURE, &key.handle)) return {6};
    return keyPair(key.handle);
}

inline CryptoResult exportSession(const QByteArray &publicKey, const QByteArray &pass, bool random) {
    CryptoProvider provider;
    if (!provider.acquire()) return {3};
    CryptoKey remote, key;
    if (!remote.import(provider, publicKey, 0)) return {19};
    if (random) {
        if (!CryptGenKey(provider.handle, CALG_3DES, CRYPT_EXPORTABLE, &key.handle)) return {4};
    } else {
        CryptoHash hash;
        if (int status = hash.calculate(provider, pass, true)) return {status};
        if (!CryptDeriveKey(provider.handle, CALG_3DES, hash.handle, CRYPT_EXPORTABLE, &key.handle)) return {7};
    }
    const auto session = exportBlob(key.handle, PLAINTEXTKEYBLOB);
    if (session.isNull()) return {16};
    const auto exchange = exportBlob(key.handle, SIMPLEBLOB, remote.handle);
    return exchange.isNull() ? CryptoResult{17} : CryptoResult{0, {session, exchange}};
}

inline CryptoResult importSession(const QByteArray &privateKey, const QByteArray &exchange) {
    CryptoProvider provider;
    if (!provider.acquire()) return {3};
    CryptoKey key, session;
    if (!key.import(provider, privateKey)) return {18};
    if (!session.import(provider, exchange, CRYPT_EXPORTABLE, key.handle)) return {21};
    const auto bytes = exportBlob(session.handle, PLAINTEXTKEYBLOB);
    return bytes.isNull() ? CryptoResult{16} : CryptoResult{0, {bytes}};
}

inline CryptoResult sign(const QByteArray &data, const QByteArray &privateKey, bool sha) {
    CryptoProvider provider;
    if (!provider.acquire()) return {3};
    CryptoKey key;
    if (!key.import(provider, privateKey)) return {18};
    CryptoHash hash;
    if (int status = hash.calculate(provider, data, sha)) return {status};
    DWORD length = 0;
    if (!CryptSignHashW(hash.handle, AT_SIGNATURE, nullptr, 0, nullptr, &length)) return {13};
    QByteArray signature(length, Qt::Uninitialized);
    if (!CryptSignHashW(hash.handle, AT_SIGNATURE, nullptr, 0, reinterpret_cast<BYTE *>(signature.data()), &length))
        return {13};
    signature.resize(length);
    return {0, {signature}};
}

inline CryptoResult verify(const QByteArray &data, const QByteArray &publicKey, const QByteArray &signature, bool sha) {
    CryptoProvider provider;
    if (!provider.acquire()) return {3};
    CryptoKey key;
    if (!key.import(provider, publicKey, 0)) return {19};
    CryptoHash hash;
    if (int status = hash.calculate(provider, data, sha)) return {status};
    if (signature.size() > std::numeric_limits<DWORD>::max()) return {1};
    const bool valid = CryptVerifySignatureW(hash.handle, reinterpret_cast<const BYTE *>(signature.constData()),
                                            DWORD(signature.size()), key.handle, nullptr, 0);
    return {0, {int(valid)}};
}

#else

// Microsoft provider blobs and user key containers are platform-specific.
inline CryptoResult legacyCipher(QByteArray, const QByteArray &, int, bool, bool) { return {50}; }
inline CryptoResult generateKeys(int, int) { return {50}; }
inline CryptoResult extractPublicKey(const QByteArray &) { return {50}; }
inline CryptoResult keyContainers() { return {50}; }
inline CryptoResult keyContainer(int, const QString &, const QByteArray &) { return {50}; }
inline CryptoResult exportSession(const QByteArray &, const QByteArray &, bool) { return {50}; }
inline CryptoResult importSession(const QByteArray &, const QByteArray &) { return {50}; }
inline CryptoResult sign(const QByteArray &, const QByteArray &, bool) { return {50}; }
inline CryptoResult verify(const QByteArray &, const QByteArray &, const QByteArray &, bool) { return {50}; }

#endif

}
