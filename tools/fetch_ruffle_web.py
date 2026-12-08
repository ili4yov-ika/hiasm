"""Download and unpack the pinned Ruffle Self-Hosted runtime."""
import argparse
import hashlib
from io import BytesIO
from pathlib import Path, PurePosixPath
import shutil
import tarfile
from tempfile import TemporaryDirectory
from urllib.request import urlopen


VERSION = "0.8.0"
SHA256 = "33e36db218a69723bf9263ccaddcabf2a8cf59d4634e28fa89a60d6969357363"


def fetch(destination):
    url = f"https://registry.npmjs.org/@ruffle-rs/ruffle/-/ruffle-{VERSION}.tgz"
    with urlopen(url, timeout=90) as response:
        bundle = response.read()
    if hashlib.sha256(bundle).hexdigest() != SHA256:
        raise ValueError("Ruffle Self-Hosted archive checksum mismatch")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="hiasm-ruffle-", dir=destination.parent) as temp:
        staged = Path(temp)
        with tarfile.open(fileobj=BytesIO(bundle), mode="r:gz") as archive:
            for entry in archive:
                name = PurePosixPath(entry.name)
                if name.parent != PurePosixPath("package") or not entry.isfile():
                    continue
                if name.suffix not in {".js", ".wasm"} and not name.name.startswith("LICENSE"):
                    continue
                with archive.extractfile(entry) as source, (staged / name.name).open("wb") as target:
                    shutil.copyfileobj(source, target)
        if not (staged / "ruffle.js").is_file() or not any(staged.glob("*.wasm")):
            raise ValueError("Ruffle Self-Hosted archive is incomplete")
        destination.mkdir(exist_ok=True)
        for path in staged.iterdir():
            path.replace(destination / path.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    try:
        fetch(args.destination)
    except (OSError, ValueError, tarfile.TarError) as error:
        parser.exit(1, f"Could not install Ruffle: {error}\n")


if __name__ == "__main__":
    main()
