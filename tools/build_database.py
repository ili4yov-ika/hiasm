"""Build a staged SQLite database without modifying the source catalog."""
import argparse
import sqlite3
import tempfile
from contextlib import closing
from pathlib import Path


def build_database(output, sources):
    if not sources:
        raise ValueError("Provide at least one source database or SQL script")
    if any(source.resolve() == output.resolve() for source in sources):
        raise ValueError("The destination must differ from the source files")
    for source in sources:
        if not source.is_file():
            raise ValueError(f"Source file not found: {source}")
    output.parent.mkdir(parents=True, exist_ok=True)
    # A file in the destination directory inherits its Windows access permissions.
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as temp:
        staged = Path(temp.name)
    try:
        with closing(sqlite3.connect(staged)) as db:
            if sources[0].suffix.lower() == ".db":
                uri = sources[0].resolve().as_uri() + "?mode=ro"
                with closing(sqlite3.connect(uri, uri=True)) as source:
                    source.backup(db)
                sources = sources[1:]
            for script in sources:
                db.executescript(script.read_text(encoding="utf-8-sig"))
                if db.in_transaction:
                    raise ValueError(f"{script}: transaction is missing COMMIT or ROLLBACK")
            if db.execute("PRAGMA integrity_check").fetchall() != [("ok",)]:
                raise ValueError(f"Invalid database: {output}")
        staged.replace(output)
    finally:
        staged.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("sources", type=Path, nargs="+")
    args = parser.parse_args()
    try:
        build_database(args.output, args.sources)
    except (OSError, sqlite3.Error, ValueError) as error:
        parser.exit(1, f"Could not build {args.output}: {error}\n")


if __name__ == "__main__":
    main()
