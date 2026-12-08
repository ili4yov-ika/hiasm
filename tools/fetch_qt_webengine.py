"""Install the Qt 6.9.3 WebEngine extension alongside the CI Qt SDK."""
import argparse
import hashlib
import platform
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
from urllib.request import urlopen

ARCHIVES = {
    "linux": (
        "linux_x64/extensions/qtwebengine/693/x86_64/extensions.qtwebengine.693.linux_gcc_64",
        "qtwebengine-Linux-RHEL_8_10-GCC-Linux-RHEL_8_10-X86_64.7z",
        "8ac7e13152a1d3415e8d274a905c692633152286d815b165378d42a829801236",
    ),
    "darwin": (
        "mac_x64/extensions/qtwebengine/693/clang_64/extensions.qtwebengine.693.clang_64",
        "qtwebengine-MacOS-MacOS_15-Clang-MacOS-MacOS_15-X86_64-ARM64.7z",
        "95a1fc974e50936dfe15f74007748c11de030397f419ad5b4f09766374d1648d",
    ),
}


def install_archive(archive, destination, checksum):
    digest = hashlib.sha256()
    with archive.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    if digest.hexdigest() != checksum:
        raise ValueError("Qt WebEngine archive checksum mismatch")
    try:
        import py7zr
    except ModuleNotFoundError as error:
        if error.name != "py7zr":
            raise
        raise RuntimeError("Install py7zr in the Python environment before extracting WebEngine") from error
    with py7zr.SevenZipFile(archive) as bundle:
        bundle.extractall(path=destination)


def fetch(destination):
    if not (destination / "lib/cmake/Qt6/Qt6Config.cmake").is_file():
        raise ValueError(f"Qt SDK not found in {destination}")
    versions = (destination / "lib/cmake/Qt6").glob("Qt6ConfigVersion*.cmake")
    if not any('set(PACKAGE_VERSION "6.9.3")' in path.read_text(encoding="utf-8") for path in versions):
        raise ValueError(f"The WebEngine archive requires Qt 6.9.3: {destination}")
    if sys.platform not in ARCHIVES or (sys.platform == "linux" and platform.machine() != "x86_64"):
        raise ValueError("The pinned WebEngine archives support Linux x86-64 and macOS")
    repo, name, checksum = ARCHIVES[sys.platform]
    relative = f"online/qtsdkrepository/{repo}/6.9.3-0-202509261208{name}"
    with TemporaryDirectory(prefix="hiasm-qt-webengine-") as directory:
        archive = Path(directory) / name
        for mirror in ("https://ftp.fau.de/qtproject", "https://qt.mirror.constant.com"):
            try:
                with urlopen(f"{mirror}/{relative}", timeout=90) as source, archive.open("wb") as target:
                    shutil.copyfileobj(source, target)
                break
            except OSError as error:
                print(f"{mirror}: {error}", file=sys.stderr)
        else:
            raise RuntimeError("Could not download the Qt WebEngine extension")
        install_archive(archive, destination, checksum)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path, help="Qt 6.9.3 SDK directory")
    args = parser.parse_args()
    try:
        fetch(args.destination)
    except (OSError, RuntimeError, ValueError) as error:
        parser.exit(1, f"Could not install Qt WebEngine: {error}\n")


if __name__ == "__main__":
    main()
