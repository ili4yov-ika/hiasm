"""Verify the C++ Media palette and run generated Qt schemes on known audio data."""

import os
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import wave
import zlib

from qt_package_ports_test import Scheme


PARTS = (
    "MediaPlayer", "PlaySound", "WaveArray", "Beep", "Volume", "MP3_Info", "Record",
    "VolControl", "PlayMIDI", "MediaCapture", "DirectShowPlayer", "*BASS2.4", "BASS_Init", "BASS_Device",
    "BASS_Volume", "BASS_Version", "BASS_CPU", "*BASS потоки", "BASS_StreamCreateFile",
    "*BASS каналы", "BASS_ChannelPlay", "BASS_ChannelPause", "BASS_ChannelStop",
    "BASS_ChannelPosition", "BASS_ChannelAttribute", "*Модификаторы звука", "VolumeDetector",
    "VolumeSummator", "VolumeSmoothing", "VolumeEdge", "VolumeComparator", "SoundBuffer",
)
BASS_PLANNED = {
    "BASS_ChannelEnumTags", "BASS_ChannelFX_Eq", "BASS_ChannelVisibleOcilloScope",
    "BASS_ChannelVisibleSpectrum", "BASS_InputControl", "BASS_MusicLoad", "BASS_RecordCenter",
    "BASS_RecordDevices", "BASS_RecordInput", "BASS_RecordStart", "BASS_StreamCreate",
    "BASS_StreamCreateURL",
}


def verify_catalog(root):
    with sqlite3.connect(":memory:") as db:
        db.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = db.execute("SELECT e.name,e.info FROM elements e JOIN groups g ON e.tab=g.id "
                          "WHERE g.name='Media' ORDER BY e.pos").fetchall()
        catalog = tuple("*" + info if name.startswith("*") else name for name, info in rows)
        assert catalog == PARTS, catalog
        assert db.execute("SELECT 1 FROM elements e JOIN groups g ON e.tab=g.id WHERE e.name='VideoPlayer' "
                          "AND g.name='Widgets' AND e.pos > (SELECT pos FROM elements WHERE name='*Widgets_Graphics') "
                          "AND e.pos < (SELECT pos FROM elements WHERE name='*Widgets_Dynamic')").fetchone()
        assert not db.execute("SELECT 1 FROM groups WHERE name='BASS'").fetchone()
        planned = {name for name, in db.execute("SELECT name FROM planned_elements WHERE group_name='Media'")}
        assert planned == BASS_PLANNED, planned
        assert not db.execute("SELECT 1 FROM planned_elements WHERE group_name='BASS'").fetchone()
        for name, _ in rows:
            if not name.startswith("*"):
                assert (root / f"packs/cpp/conf/{name}.ini").is_file(), name
                assert (root / f"packs/cpp/code/{name}.hws").is_file(), name


def build_and_run(app, where, name, scheme, env):
    source = where / (name + ".sha")
    program = where / (name + (".exe" if os.name == "nt" else ""))
    source.write_text(scheme.text(), encoding="utf-8")
    for command, timeout in (((app, "--build", source, program), 120), ((program,), 35)):
        run(command, env, timeout)


def run(command, env, timeout):
    result = subprocess.run(command, env=env, capture_output=True, timeout=timeout)
    if result.returncode:
        output = (result.stdout + result.stderr).decode("utf-8", "replace")
        raise RuntimeError(f"{command}: exit code {result.returncode}\n{output}")


def write_samples(path, samples, rate):
    with wave.open(str(path), "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(2)
        file.setframerate(rate)
        file.writeframes(struct.pack(f"<{len(samples)}h", *samples))


def read_samples(path):
    with wave.open(str(path), "rb") as file:
        size = file.getnframes()
        width = file.getsampwidth()
        payload = file.readframes(size)
        return file.getframerate(), width, struct.unpack(f"<{size}h", payload) if width == 2 else payload


def id3_fixture(path):
    def sync_safe(length):
        return bytes((length >> shift) & 127 for shift in (21, 14, 7, 0))

    def entry(key, payload):
        return key + sync_safe(len(payload)) + b"\0\0" + payload

    tags = entry(b"TIT2", b"\x03" + "Песня".encode()) + entry(b"TPE1", b"\x03Qt artist")
    tags += entry(b"TCON", b"\x03(17)") + entry(b"COMM", b"\x03engmessage\0Comment")
    fixed = b"Old title".ljust(30, b"\0") + b"Old artist".ljust(30, b"\0") + b"Album".ljust(30, b"\0")
    path.write_bytes(b"ID3\x04\0\0" + sync_safe(len(tags)) + tags + b"\0" * 32
                     + b"TAG" + fixed + b"2001" + b"Track".ljust(28, b"\0") + b"\0\x07\x11")


def exercise_processing(app, where, env):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    source = where / "signal.wav"
    samples = (0, 0, 1000, -1800, 3000, 0, 0, 0)
    write_samples(source, samples, 8000)
    tags = where / "tags.mp3"
    id3_fixture(tags)
    status = where / "processing.txt"
    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (20, "doOpen"), (21, "doSumm"), (22, "doSumm"), (23, "doSmoothing"), (24, "doEdge"),
        (25, "doDetect"), (26, "doAdd"), (28, "doData"), (46, "doEvent1"), (30, "doData"),
        (31, "doAdd"), (31, "doCompare"), (33, "doReadInfo"), (4, "doSave"), (1, "doClose"))
    add("Memo", 4, f'FileName="{status.as_posix()}"')
    add("FileStream", 20, f'FileName="{source.as_posix()}"')
    add("VolumeSummator", 21, "Level=2", link("Stream", 20, "Stream"), link("onResult", 40, "doCopyFromStream"))
    add("VolumeSummator", 22, "Level=2", "Mode=1", link("Stream", 20, "Stream"), link("onResult", 41, "doCopyFromStream"))
    add("VolumeSmoothing", 23, "Level=2", link("Stream", 20, "Stream"), link("onResult", 42, "doCopyFromStream"))
    add("VolumeEdge", 24, "Samplings=2", link("Stream", 20, "Stream"), link("onResult", 43, "doCopyFromStream"))
    add("VolumeDetector", 25, "DetectLevel=900", "DetectLength=2", "Delay=2", link("Stream", 20, "Stream"),
        link("onDetect", 44, "doCopyFromStream"))
    add("SoundBuffer", 26, "Size=128", link("SoundStream", 20, "Stream"))
    add("DoData", 28, link("Data", 26, "FullState"), link("onEventData", 4, "doAdd"))
    add("StreamCopy", 29, f"Count={source.stat().st_size}", link("Source", 26, "Stream"), link("Dest", 45, "Stream"))
    add("DoData", 30, link("Data", 26, "FullState"), link("onEventData", 4, "doAdd"))
    add("VolumeComparator", 31, f'Volumes="{(where / "profiles").as_posix()}"', link("Stream", 20, "Stream"),
        link("Name", 32, "Value"), link("onOk", 4, "doAdd"))
    add("Memory", 32, "Default=String(reference.wav)")
    add("MP3_Info", 33, "Genre=1", "Point(onReadInfoV2)", "Point(TagsV2)", link("FileName", 34, "Value"),
        link("onReadInfo", 35, "doData"), link("onReadInfoV2", 36, "doData"))
    add("Memory", 34, f"Default=String({tags.as_posix()})")
    add("DoData", 35, "Data=Integer(0)", link("onEventData", 37, "doRead"))
    add("DoData", 36, "Data=Integer(0)", link("onEventData", 38, "doRead"))
    add("ArrayRW", 37, link("Array", 33, "Tags"), link("onRead", 4, "doAdd"))
    add("ArrayRW", 38, link("Array", 33, "TagsV2"), link("onRead", 4, "doAdd"))
    for number, name in enumerate(("mean", "blur", "smoothing", "envelope", "detect"), 40):
        add("FileStream", number, f'FileName="{(where / (name + ".wav")).as_posix()}"',
            "AutoCopy=0", "Mode=1", "Point(doCopyFromStream)")
    add("FileStream", 45, f'FileName="{(where / "buffer.wav").as_posix()}"', "Mode=1")
    hub(46, (45, "doOpen"), (29, "doCopy"))
    build_and_run(app, where, "processing", scheme, env)
    assert read_samples(where / "mean.wav") == (4000, 2, (0, -400, 1500, 0))
    assert read_samples(where / "blur.wav") == (8000, 2, (0, 0, 500, -400, 600, 1500, 0, 0))
    assert read_samples(where / "smoothing.wav") == (8000, 2, (0, 0, 500, -650, 1175, 588, 294, 147))
    assert read_samples(where / "envelope.wav") == (4000, 2, (0, 1800, 3000, 0))
    assert read_samples(where / "detect.wav") == (8000, 2, (1000, -1800, 3000, 0, 0))
    assert (where / "buffer.wav").read_bytes() == source.read_bytes()
    assert (where / "profiles/reference.wav").read_bytes() == source.read_bytes()
    values = status.read_text(encoding="utf-8-sig").splitlines()
    assert values == ["47", "0", "reference.wav", "Old title", "Песня"], values


def exercise_players(app, where, env):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    source = where / "test.wav"
    write_samples(source, [0, 2500, 0, -2500] * 1000, 8000)
    binary = source.read_bytes()
    embedded = "[ZIP" + (struct.pack("<I", len(binary)) + zlib.compress(binary)).hex().upper() + "]"
    midi = where / "tone.mid"
    track = bytes.fromhex("00903c6460803c0000ff2f00")
    midi.write_bytes(b"MThd" + struct.pack(">IHHH", 6, 0, 1, 96) + b"MTrk" + struct.pack(">I", len(track)) + track)
    status = where / "players.txt"
    recording = where / "recording.wav"

    add("MainForm", 1)
    add("Timer", 2, "Interval=35", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (10, "doOpen"), (20, "doRecord"), (21, "doData"), (20, "doSave"), (22, "doData"),
        (27, "doVolume"), (28, "doGetVolume"), (33, "doData"), (53, "doWrite"), (53, "doRead"),
        (54, "doWrite"), (30, "doPlay"))
    add("Memo", 4, f'FileName="{status.as_posix()}"')
    add("FileStream", 10, f'FileName="{source.as_posix()}"')
    add("Record", 20, f'Filename="{recording.as_posix()}"', "Point(InputStream)", link("InputStream", 10, "Stream"))
    add("DoData", 21, link("Data", 20, "isOpen"), link("onEventData", 4, "doAdd"))
    add("DoData", 22, link("Data", 20, "isOpen"), link("onEventData", 4, "doAdd"))
    add("Memory", 25, "Default=Integer(16384)")
    add("Memory", 26, "Default=Integer(32768)")
    add("Volume", 27, link("Left", 25, "Value"), link("Right", 26, "Value"))
    add("Volume", 28, link("onLVolume", 4, "doAdd"), link("onRVolume", 4, "doAdd"))
    add("MediaPlayer", 30, f'Filename="{source.as_posix()}"', "Point(onReady)", "Point(doClose)",
        link("onReady", 31, "doEvent1"), link("FileName", 51, "Value"))
    hub(31, (32, "doData"), (30, "doClose"), (34, "doPlay"))
    add("DoData", 32, link("Data", 30, "Length"), link("onEventData", 4, "doAdd"))
    add("DoData", 33, "Data=Integer(1)", link("onEventData", 40, "doMute"))
    add("DirectShowPlayer", 34, f'Filename="{source.as_posix()}"', "Point(onReady)", "Point(doClose)",
        link("onReady", 35, "doEvent1"), link("FileName", 51, "Value"))
    hub(35, (36, "doData"), (34, "doClose"), (42, "doPlay"))
    add("DoData", 36, link("Data", 34, "Length"), link("onEventData", 4, "doAdd"))
    add("VolControl", 40, "Device=5")
    add("PlayMIDI", 42, f'FileName="{midi.as_posix()}"', "Point(onReady)", link("onReady", 43, "doEvent1"),
        link("FileName", 52, "Value"))
    hub(43, (44, "doData"), (42, "doStop"), (45, "doData"), (46, "doData"))
    add("DoData", 44, link("Data", 42, "Length"), link("onEventData", 4, "doAdd"))
    add("DoData", 45, link("Data", 47, "Count"), link("onEventData", 4, "doAdd"))
    add("DoData", 46, "Data=String(tone)", link("onEventData", 47, "doPlay"))
    add("WaveArray", 47, f"Waves=['blank'=[], 'tone'={embedded}]", "Point(onEndPlay)", link("onEndPlay", 48, "doPlay"))
    add("PlaySound", 48, f"Sound={embedded}", "PlayType=0", "Point(onPlaybackFinished)",
        link("onPlaybackFinished", 49, "doBeep"))
    add("Beep", 49, "Duration=60", link("onBeep", 50, "doEvent1"))
    hub(50, (4, "doSave"), (1, "doClose"))
    add("Memory", 51, f"Default=String({source.as_posix()})")
    add("Memory", 52, f"Default=String({midi.as_posix()})")
    add("ArrayRW", 53, "Point(Value)", link("Array", 40, "Volume"), link("Value", 55, "Value"),
        link("onRead", 4, "doAdd"))
    add("ArrayRW", 54, "Point(Value)", link("Array", 40, "Mute"), link("Value", 56, "Value"))
    add("Memory", 55, "Default=Integer(8192)")
    add("Memory", 56, "Default=Integer(1)")
    build_and_run(app, where, "players", scheme, env)
    assert read_samples(recording) == read_samples(source)
    values = status.read_text(encoding="utf-8-sig").splitlines()
    assert values[:5] == ["1", "0", "16384", "32768", "8192"], values
    assert len(values) == 9 and 490 <= int(values[5]) <= 510 and 0.49 <= float(values[6]) <= 0.51, values
    assert values[7:] == ["500", "2"], values


def exercise_video_player(app, where, env):
    scheme = Scheme()
    add, link = scheme.add, scheme.link
    video = where / "красный кадр.y4m"
    frame = b"FRAME\n" + bytes([82]) * (64 * 48) + bytes([90]) * (32 * 24) + bytes([240]) * (32 * 24)
    video.write_bytes(b"YUV4MPEG2 W64 H48 F25:1 Ip A1:1 C420jpeg\n" + frame * 50)

    def lines(*rows):
        return "#" + "".join(f"{len(row)}:{row}|" for row in rows)

    add("MainForm", 1, "Width=256", "Height=180")
    add("VideoPlayer", 2, "AutoPlay=0", f'FileName="{video.as_posix()}"', "Width=192", "Height=128",
        link("onReady", 4, "doEvent1"), link("onError", 3, "Failed"), link("onEndPlay", 3, "Finished"))
    add("InlineCode", 3, "WorkPoints=" + lines("Ready", "Failed", "Finished"), "Code=" + lines(
        'const bool expectError = qEnvironmentVariableIsSet("HIASM_TEST_VIDEO_MISSING");',
        'if (point == "Failed") {',
        '    if (!expectError) qWarning() << data.toString();',
        '    QCoreApplication::exit(expectError && data.toString().contains("LibVLC") ? 0 : 19);',
        '} else if (point == "Ready") {',
        '    const auto duration = data.toLongLong();',
        '    if (expectError || duration < 1900 || duration > 2100) QCoreApplication::exit(20);',
        '    qApp->setProperty("videoReady", true);',
        '} else if (point == "Finished") {',
        '    QWidget *video = nullptr;',
        '    for (auto *window : QApplication::topLevelWidgets()) {',
        '        video = window->findChild<QWidget *>("VideoPlayer2");',
        '        if (video) break;',
        '    }',
        '    const auto image = video ? video->grab().toImage() : QImage();',
        '    const auto pixel = image.isNull() ? QColor() : image.pixelColor(image.rect().center());',
        '    const bool red = pixel.isValid() && pixel.red() > 170 && pixel.green() < 60 && pixel.blue() < 60;',
        '    QCoreApplication::exit(!expectError && qApp->property("videoReady").toBool() && red ? 0 : 21);',
        '}',
        'return {};'))
    scheme.hub(4, (3, "Ready"), (2, "doPause"), (5, "doData"), (6, "doData"), (7, "doTimer"))
    add("DoData", 5, "Data=Integer(400)", link("onEventData", 2, "doPosition"))
    add("DoData", 6, "Data=Integer(0)", link("onEventData", 2, "doVolume"))
    add("Timer", 7, "Enable=1", "Interval=180", "AutoStop=1", link("onTimer", 2, "doResume"))
    source = where / "libvlc.sha"
    program = where / ("libvlc.exe" if os.name == "nt" else "libvlc")
    source.write_text(scheme.text(), encoding="utf-8")
    run((app, "--build", source, program), env, 120)
    missing = dict(env, HIASM_LIBVLC_DIR=str(where / "missing-vlc"), HIASM_TEST_VIDEO_MISSING="1")
    run((program,), missing, 15)
    if directory := env.get("HIASM_TEST_LIBVLC_DIR"):
        playback = dict(env, HIASM_LIBVLC_DIR=directory)
        playback.pop("HIASM_TEST_VIDEO_MISSING", None)
        run((program,), playback, 15)


def exercise_media_capture(app, where, env):
    scheme = Scheme()
    add, link = scheme.add, scheme.link
    output = where / "запись.mp4"

    def lines(*rows):
        return "#" + "".join(f"{len(row)}:{row}|" for row in rows)

    add("MainForm", 1, link("onCreate", 4, "doData"))
    add("MediaCapture", 2, "Source=3", "FrameRate=24", f'FileName="{output.as_posix()}"',
        link("onNeedFrame", 3, "NeedFrame"), link("onError", 3, "Failed"), link("onRecorded", 5, "doData"))
    add("InlineCode", 3, "WorkPoints=" + lines("NeedFrame", "Failed", "Verify"),
        "EventPoints=" + lines("Start", "Frame", "Stop"), "Code=" + lines(
        'static int frameCount = 0;',
        'static bool testedUnavailableDevice = false;',
        'if (point == "Failed") {',
        '    if (!testedUnavailableDevice && data.toString().contains("camera")) {',
        '        testedUnavailableDevice = true;',
        '        emitEvent("Start", QVariant{});',
        '    } else {',
        '        qWarning() << data.toString();',
        '        QCoreApplication::exit(19);',
        '    }',
        '} else if (point == "NeedFrame") {',
        '    if (frameCount >= 24) { emitEvent("Stop", QVariant{}); return {}; }',
        '    QImage frame(160, 96, QImage::Format_RGB32);',
        '    frame.fill(frameCount++ % 2 ? Qt::red : Qt::blue);',
        '    emitEvent("Frame", QVariant::fromValue(frame));',
        '} else if (point == "Verify") {',
        '    const auto bytes = HiasmPackage::bytes(data);',
        '    if (!testedUnavailableDevice || frameCount != 24 || !bytes.contains("ftyp") || !bytes.contains("mdat")) {',
        '        QCoreApplication::exit(20);',
        '    } else { QCoreApplication::quit(); }',
        '}',
        'return {};'), link("Start", 2, "doRecord"), link("Frame", 2, "doFrame"), link("Stop", 2, "doStop"))
    add("DoData", 4, "Data=Integer(99999)", link("onEventData", 2, "doPreview"))
    add("DoData", 5, link("Data", 2, "Stream"), link("onEventData", 3, "Verify"))
    build_and_run(app, where, "camera-capture", scheme, dict(env, QT_MEDIA_BACKEND="ffmpeg"))
    assert output.stat().st_size > 512
    assert not list(where.glob(".hiasm-capture-*"))


def main():
    app = Path(sys.argv[1]).resolve()
    verify_catalog(Path(sys.argv[2]))
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")
    with TemporaryDirectory(prefix="hiasm-media-ports-") as name:
        work = Path(name)
        exercise_processing(app, work, env)
        exercise_video_player(app, work, env)
        if sys.argv[3] == "1":
            exercise_players(app, work, env)
            exercise_media_capture(app, work, env)
        else:
            print("Playback and capture scenarios require Qt Multimedia Widgets")


if __name__ == "__main__":
    main()
