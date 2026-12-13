#pragma once

#include <cstddef>
#include <cstdint>

namespace Fasm2 {
enum ValueKind { Empty, Integer, Text, Bytes };
using Event = void (*)(std::uintptr_t, ValueKind, std::size_t);

enum SerialCommand { Enumerate, Open, Close, Toggle, SendBytes, SendText };
struct SerialEvents {
    Event ports, opened, closed, bytes, text, written, error;
};
}
