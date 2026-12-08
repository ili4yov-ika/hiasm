// Isolate the 32-bit Gentee ABI from the Qt process.
#include <windows.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using Text = std::string;
using Fields = std::vector<Text>;

Fields split(std::string_view input, char separator) {
    Fields fields;
    std::size_t start = 0;
    for (auto end = input.find(separator); end != input.npos; end = input.find(separator, start)) {
        fields.emplace_back(input.substr(start, end - start));
        start = end + 1;
    }
    fields.emplace_back(input.substr(start));
    return fields;
}

Text hex(std::string_view bytes) {
    constexpr char digits[] = "0123456789abcdef";
    Text encoded;
    encoded.reserve(2 * bytes.size());
    for (unsigned char byte : bytes) {
        encoded += digits[byte >> 4];
        encoded += digits[byte & 15];
    }
    return encoded;
}

Text unhex(std::string_view encoded) {
    if (encoded.size() % 2) return {};
    Text bytes;
    bytes.reserve(encoded.size() / 2);
    for (std::size_t i = 0; i < encoded.size(); i += 2) {
        unsigned byte = 0;
        const auto *last = encoded.data() + i + 2;
        const auto result = std::from_chars(last - 2, last, byte, 16);
        if (result.ec != std::errc() || result.ptr != last) return {};
        bytes += char(byte);
    }
    return bytes;
}

struct LegacyValue {
    enum Type : uint8_t { Null = 0, Integer = 1, String = 2, Real = 7 };
    uint8_t type = Null;
    int32_t integer = 0;
    const char *string = nullptr;
    double real = 0;
    void *next = nullptr;
    LegacyValue *tail = nullptr;
};

struct Buffer {
    LegacyValue value;
    Text text;

    LegacyValue *store(std::string_view encoded) {
        value = {};
        if (encoded.empty()) return &value;
        const Text payload(encoded.substr(1));
        if (encoded.front() == 'I') {
            value.type = LegacyValue::Integer;
            std::from_chars(payload.data(), payload.data() + payload.size(), value.integer);
        } else if (encoded.front() == 'S') {
            value.type = LegacyValue::String;
            text = unhex(payload);
            value.string = text.c_str();
        } else if (encoded.front() == 'D') {
            value.type = LegacyValue::Real;
            value.real = std::strtod(payload.c_str(), nullptr);
        }
        return &value;
    }
};

Text encode(const LegacyValue *value) {
    if (value) switch (value->type) {
    case LegacyValue::Integer: return "I" + std::to_string(value->integer);
    case LegacyValue::String: return "S" + hex(value->string ? value->string : "");
    case LegacyValue::Real: {
        char number[64];
        const auto written = std::to_chars(number, number + sizeof(number), value->real);
        if (written.ec == std::errc()) return "D" + Text(number, written.ptr);
        break;
    }
    }
    return "N";
}

// Gentee 3.6 runs on x86. Exposed point values use the old HiAsm calling convention.
struct Diagnostic {
    uint32_t code, flags;
    const char *file;
    uint32_t line, column;
    const char *textArgument;
    uint32_t integerArgument;
    const char *pattern;
};

struct CompileInfo {
    const char *source;
    uint32_t flags;
    const char *libraryDirectories = nullptr, *includes = nullptr, *defines = nullptr, *output = nullptr;
    void *thread = nullptr;
    uint32_t result = 0;
    uint32_t optimization = 0;
    const char *keepNames = nullptr, *keepObjects = nullptr;
};

constexpr uint32_t compileSource = 0x0001, silent = 0x0002, randomTempDir = 0x0010;
constexpr uint32_t findAnyObject = 0x01000000, diagnosticError = 0x00020000;
constexpr uint32_t setPrint = 2, setMessage = 3, setExport = 4;
bool compiling = false;

HMODULE library = nullptr;
Fields events, inputs;
std::unordered_map<LegacyValue *, std::unique_ptr<Buffer>> allocated;
std::vector<std::unique_ptr<Buffer>> readBuffers;

LegacyValue *allocate(Text encoded) {
    auto owner = std::make_unique<Buffer>();
    auto *value = owner->store(encoded);
    allocated.emplace(value, std::move(owner));
    return value;
}

void WINAPI release(LegacyValue *value) { allocated.erase(value); }
LegacyValue *WINAPI toInt(int value) { return allocate("I" + std::to_string(value)); }
LegacyValue *WINAPI toStr(const char *text) { return allocate("S" + hex(text ? text : "")); }
LegacyValue *WINAPI toReal(double real) {
    LegacyValue value;
    value.type = LegacyValue::Real;
    value.real = real;
    return allocate(encode(&value));
}
double WINAPI readReal(const LegacyValue *value) {
    if (!value) return 0;
    if (value->type == LegacyValue::Real) return value->real;
    if (value->type == LegacyValue::Integer) return value->integer;
    if (value->type == LegacyValue::String && value->string) return std::strtod(value->string, nullptr);
    return 0;
}
int WINAPI readInt(const LegacyValue *value) {
    const double real = readReal(value);
    return real >= std::numeric_limits<int>::min() && real <= std::numeric_limits<int>::max()
        ? int(std::nearbyint(real)) : 0;
}
const char *WINAPI copyText(char *, const LegacyValue *value) {
    // The historical 'copy' gate does not write into a buffer of unknown capacity.
    return value && value->type == LegacyValue::String ? value->string : "";
}

Text reply() {
    Text line;
    if (!std::getline(std::cin, line)) return "N";
    const auto parts = split(line, '\t');
    return parts.size() == 2 && parts[0] == "A" ? parts[1] : "N";
}

void WINAPI event(unsigned index, const LegacyValue *value) {
    if (index >= events.size()) return;
    std::cout << "E\t" << index << '\t' << encode(value) << std::endl;
    reply();
}

LegacyValue *data(unsigned index, LegacyValue *target) {
    if (index >= inputs.size()) return nullptr;
    std::cout << "D\t" << index << std::endl;
    const auto encoded = reply();
    if (!target) return allocate(encoded);
    if (const auto slot = allocated.find(target); slot != allocated.end()) return slot->second->store(encoded);
    auto buffer = std::make_unique<Buffer>();
    auto *value = buffer->store(encoded);
    readBuffers.push_back(std::move(buffer)); // Keep strings valid until the invocation returns.
    *target = *value;
    return target;
}

template<std::size_t I> void WINAPI eventPoint(const LegacyValue *value) { event(I, value); }
template<std::size_t I> LegacyValue *WINAPI dataPoint(LegacyValue *value) { return data(I, value); }
template<std::size_t... I> auto eventTable(std::index_sequence<I...>) { return std::array{&eventPoint<I>...}; }
template<std::size_t... I> auto dataTable(std::index_sequence<I...>) { return std::array{&dataPoint<I>...}; }

constexpr int maximumNamedPoints = 128;
void *WINAPI resolve(const char *name) {
    if (!name) return nullptr;
    const auto equals = [name](const Text &candidate) { return _stricmp(name, candidate.c_str()) == 0; };
    if (equals("onEvent")) return reinterpret_cast<void *>(&event);
    if (equals("ToInt")) return reinterpret_cast<void *>(&toInt);
    if (equals("ToStr")) return reinterpret_cast<void *>(&toStr);
    if (equals("ToReal")) return reinterpret_cast<void *>(&toReal);
    if (equals("FreeData")) return reinterpret_cast<void *>(&release);
    if (equals("ReadInt")) return reinterpret_cast<void *>(&readInt);
    if (equals("ReadReal")) return reinterpret_cast<void *>(&readReal);
    if (equals("copy")) return reinterpret_cast<void *>(&copyText);
    const auto output = std::find_if(events.begin(), events.end(), equals);
    if (output != events.end()) {
        static const auto callbacks = eventTable(std::make_index_sequence<maximumNamedPoints>{});
        return reinterpret_cast<void *>(callbacks[output - events.begin()]);
    }
    const auto input = std::find_if(inputs.begin(), inputs.end(), equals);
    if (input != inputs.end()) {
        static const auto callbacks = dataTable(std::make_index_sequence<maximumNamedPoints>{});
        return reinterpret_cast<void *>(callbacks[input - inputs.begin()]);
    }
    return nullptr;
}

void report(std::string_view message) {
    std::cout << "M\t0\t0\t0\t0\t" << hex(message) << std::endl;
}

unsigned WINAPI message(const Diagnostic *d) {
    if (!d || !(d->flags & diagnosticError)) return 0;
    Text text = d->pattern ? d->pattern : "";
    if (const auto at = text.find("%s"); at != Text::npos && d->textArgument)
        text.replace(at, 2, d->textArgument);
    std::cout << "M\t" << compiling << '\t' << d->line << '\t' << d->column
              << '\t' << d->code << '\t' << hex(text) << std::endl;
    return 0;
}
void WINAPI print(const char *text, uint32_t size) { if (text) report(std::string_view(text, size)); }

template<class Function> Function symbol(const char *name) {
    return reinterpret_cast<Function>(GetProcAddress(library, name));
}

void run() {
    auto init = symbol<uint32_t (WINAPI *)(uint32_t)>("gentee_init");
    auto deinit = symbol<uint32_t (WINAPI *)()>("gentee_deinit");
    auto set = symbol<uint32_t (WINAPI *)(uint32_t, void *)>("gentee_set");
    auto compile = symbol<uint32_t (WINAPI *)(CompileInfo *)>("gentee_compile");
    auto lookup = symbol<uint32_t (__cdecl *)(const char *, uint32_t, ...)>("gentee_getid");
    auto call = symbol<uint32_t (__cdecl *)(uint32_t, uintptr_t *, ...)>("gentee_call");
    if (!init || !deinit || !compile || !set || !lookup || !call) {
        report("Use exe/gentee.dll from the Gentee 3.6.3 archive");
        std::cout << "R\tN" << std::endl;
        return;
    }
    init(silent | randomTempDir);
    set(setPrint, reinterpret_cast<void *>(&print));
    set(setMessage, reinterpret_cast<void *>(&message));
    set(setExport, reinterpret_cast<void *>(&resolve));
    bool loaded = false;
    for (Text line; std::getline(std::cin, line);) {
        const auto args = split(line, '\t');
        if (args.front() == "Q") break;
        Text result = "N";
        if (args.front() == "L" && args.size() == 4 && !loaded) {
            events = split(unhex(args[2]), '\n');
            inputs = split(unhex(args[3]), '\n');
            if (events.size() > maximumNamedPoints || inputs.size() > maximumNamedPoints)
                report("Gentee supports up to 128 named event and data points per element");
            else {
                const auto source = unhex(args[1]);
                const char emptyList[2]{};
                CompileInfo program{source.c_str(), compileSource, emptyList, emptyList, emptyList};
                compiling = true;
                loaded = compile(&program) != 0;
                compiling = false;
            }
        } else if (args.front() == "C" && args.size() == 4 && loaded) {
            const auto name = unhex(args[1]);
            if (const auto id = lookup(name.c_str(), findAnyObject)) {
                Buffer input;
                auto *value = input.store(args[3]);
                uintptr_t returned = 0;
                call(id, &returned, value);
                if (args[2] == "1") {
                    auto *data = reinterpret_cast<LegacyValue *>(returned);
                    if (allocated.count(data)) {
                        result = encode(data);
                        release(data);
                    } else if (data == value) result = encode(value);
                    else if (returned) report("GetVar must return a value allocated with ToInt, ToReal or ToStr");
                }
            }
        }
        readBuffers.clear();
        std::cout << "R\t" << result << std::endl;
    }
    deinit();
}

} // namespace

int wmain(int argc, wchar_t **argv) {
    static_assert(sizeof(void *) == 4, "Gentee 3.6 requires an x86 host");
    if (argc != 2) return 1;
    library = LoadLibraryExW(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (library) {
        run();
        FreeLibrary(library);
    } else {
        report("Could not load the 32-bit Gentee compiler DLL");
        std::cout << "R\tN" << std::endl;
    }
}
