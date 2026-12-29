"""Build the adapted Core lessons and exercise the Qt examples."""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


CONSOLE = {
    "CableHelp": ["cable: red=42, green=20"],
    "Check": ["sound branch enabled", "always connected"],
    "Element": ["intro.sha", "second.sha"],
    "EventFromData": ["before request: 0", "10", "20", "requests: 2"],
    "GlobalVar": ["shared state"],
    "Hub": ["first", "second", "third"],
    "Index": ["Intro, Hub, Check, EventFromData, GlobalVar, CableHelp, Element, MultiElementEx, "
              "MultiThread, Stack, Types, Informer, DLL"],
    "Informer": ["information"],
    "MultiElementEx": ["independent: 7,3", "count after delete: 1, remaining: 3", "count after clear: 0"],
    "MultiThread": ["first", "42", "last"],
    "Stack": ["20", "10", "empty: 1"],
    "Types": ["Person: Alice, 21, Moscow", "wrong type rejected: 1", "fields: 2"],
}

PLUGIN_ACTIONS = {
    "chat": [
        'window->findChild<QLineEdit *>("Edit2")->setText("#TEXT: Core probe");',
        'window->findChild<QPushButton *>("Button3")->click();',
        'const bool good = window->findChild<QPlainTextEdit *>("Memo5")->toPlainText().contains("Core probe");',
    ],
    "panex": [
        'window->findChild<QLineEdit *>("Edit2")->setText("probe.txt");',
        'window->findChild<QPushButton *>("Button3")->click();',
        'auto *memo = window->findChild<QPlainTextEdit *>("Memo5");',
        'const bool found = memo->toPlainText().contains("probe.txt");',
        'window->findChild<QPushButton *>("Button6")->click();',
        'const bool good = found && memo->toPlainText().isEmpty() && window->findChild<QLineEdit *>("Edit2")->text().isEmpty();',
    ],
    "std": [
        'window->findChild<QPushButton *>("Button3")->click();',
        'auto *memo = window->findChild<QPlainTextEdit *>("Memo7");',
        'auto *check = window->findChild<QCheckBox *>("CheckBox10");',
        'check->setChecked(true);',
        'const bool shown = !memo->isHidden() && memo->toPlainText().contains("1");',
        'check->setChecked(false);',
        'const bool good = shown && memo->isHidden();',
    ],
}


def main():
    app, source = (Path(arg).resolve() for arg in sys.argv[1:3])
    package = source / "packs/_base"
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")
    suffix = ".exe" if os.name == "nt" else ""

    def run(*command, cwd=None, timeout=100):
        task = subprocess.run(command, cwd=cwd, env=env, capture_output=True, timeout=timeout)
        if task.returncode:
            raise RuntimeError(f"{command}: {task.returncode}\n" + (task.stdout + task.stderr).decode("utf-8", "replace"))
        return task.stdout.decode("utf-8", "replace").splitlines()

    with TemporaryDirectory(prefix="hiasm-core-lessons-") as directory:
        work = Path(directory)

        def verify_console(name):
            folder = work / name
            folder.mkdir()
            output = folder / (name + suffix)
            run(app, "--build", package / "example/tutorial" / (name + ".sha"), output)
            assert run(output, timeout=10) == CONSOLE[name], name

        def verify_plugin(name):
            folder = work / name
            folder.mkdir()
            (folder / "probe.txt").write_text("Core", encoding="utf-8")
            scheme = folder / (name + ".sha")
            original = package / "example/plugs" / scheme.name
            code = [
                'auto *window = qobject_cast<QWidget *>(script->parent());',
                *PLUGIN_ACTIONS[name],
                'QCoreApplication::exit(good ? 0 : 1);',
            ]
            additions = (
                "\nAdd(Timer,901,10,10)\n{\n Interval=20\n AutoStop=1\n link(onTimer,902:Check,[])\n}\n"
                "Add(InlineCode,902,40,10)\n{\n WorkPoints=#5:Check|\n Code=#" +
                "".join(f"{len(line)}:{line}|" for line in code) + "\n}\n"
            )
            # First build the unmodified example, then let an in-scheme probe drive its Qt widgets.
            executable = folder / (name + suffix)
            run(app, "--build", original, executable)
            scheme.write_text(original.read_text(encoding="utf-8-sig") + additions, encoding="utf-8")
            run(app, "--build", scheme, executable)
            run(executable, cwd=folder, timeout=12)
            run(app, "--generate", package / "lang/ru/example/plugs" / scheme.name, folder / "russian.cpp")

        with ThreadPoolExecutor(max_workers=3) as pool:
            list(pool.map(verify_console, CONSOLE))
            list(pool.map(verify_plugin, PLUGIN_ACTIONS))

        library_extension = ".dll" if os.name == "nt" else ".dylib" if sys.platform == "darwin" else ".so"
        library = work / ("core-library" + library_extension)
        run(app, "--build", package / "example/tutorial/DLL.sha", library)
        code = ("import ctypes, os, sys\n"
                "dlls = os.add_dll_directory(sys.argv[2]) if os.name == 'nt' else None\n"
                "assert ctypes.CDLL(sys.argv[1]).hiasm_run() == 0\n")
        assert run(sys.executable, "-c", code, library, app.parent, timeout=10) == ["library entry"]


if __name__ == "__main__":
    main()
