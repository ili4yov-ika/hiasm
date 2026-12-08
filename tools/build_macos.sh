#!/usr/bin/env bash
# Сборка HiAsm Studio на macOS (CMake, Qt 6.9+).
#
# Использование:
#   bash tools/build_macos.sh              # Debug
#   bash tools/build_macos.sh release      # Release
#   bash tools/build_macos.sh debug test   # Debug + ctest
#   HIASM_QT_DIR=/path/to/Qt bash tools/build_macos.sh release run

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_TYPE="Debug"
RUN_TEST=0
RUN_APP=0

for arg in "$@"; do
    case "$arg" in
        release|Release) BUILD_TYPE="Release" ;;
        debug|Debug) BUILD_TYPE="Debug" ;;
        test) RUN_TEST=1 ;;
        run) RUN_APP=1 ;;
        -h|--help)
            echo "Использование: $0 [debug|release] [test] [run]"
            exit 0
            ;;
        *)
            echo "Неизвестный аргумент: $arg"
            echo "Использование: $0 [debug|release] [test] [run]"
            exit 1
            ;;
    esac
done

BUILD_DIR="${PROJECT_ROOT}/build/macos-${BUILD_TYPE}"
configure_args=(-DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
if [[ -n "${HIASM_QT_DIR:-}" ]]; then
    configure_args+=("-DCMAKE_PREFIX_PATH=$HIASM_QT_DIR")
fi

echo "=== HiAsm Studio macOS: ${BUILD_TYPE} ==="
cmake -S "$PROJECT_ROOT" -B "$BUILD_DIR" "${configure_args[@]}"
cmake --build "$BUILD_DIR" --config "$BUILD_TYPE" --parallel

APP_BIN="${BUILD_DIR}/hiasm"
if [[ -x "$BUILD_DIR/$BUILD_TYPE/hiasm" ]]; then
    APP_BIN="$BUILD_DIR/$BUILD_TYPE/hiasm"
fi
if [[ ! -x "$APP_BIN" ]]; then
    echo "[ОШИБКА] Исполняемый файл не найден: $APP_BIN"
    exit 1
fi

echo "Собрано: $APP_BIN"

if [[ "$RUN_TEST" -eq 1 ]]; then
    echo "=== CTest ==="
    ctest --test-dir "$BUILD_DIR" --build-config "$BUILD_TYPE" --output-on-failure --no-tests=error
fi

if [[ "$RUN_APP" -eq 1 ]]; then
    echo "=== Запуск HiAsm Studio ==="
    (cd "$BUILD_DIR" && "$APP_BIN")
fi
