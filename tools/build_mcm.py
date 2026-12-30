"""Builds the optional MCM in package/MCM: compiles its script and writes its plugin.

Usage: python build_mcm.py PapyrusCompiler.exe SOURCE_FOLDER...

The source folders are SkyUI's script headers (SKI_ConfigBase.psc, SKI_QuestBase.psc),
SKSE's scripts, and Skyrim's scripts with TESV_Papyrus_Flags.flg, in that order.
"""
import pathlib
import struct
import subprocess
import sys

MCM = pathlib.Path(__file__).resolve().parent.parent / "package" / "MCM"
SCRIPT = "UviSkyUIVRControlsMCM"
PLUGIN = "SkyUI_VR-Control_Edit_Uvi.esp"


def compile_script(compiler, folders):
    source = MCM / "Source" / "Scripts"
    imports = ";".join([str(source), *folders])
    subprocess.run([compiler, SCRIPT + ".psc", "-f=TESV_Papyrus_Flags.flg", "-i=" + imports,
                    "-o=" + str(MCM / "Scripts")], check=True)
    remove_names(MCM / "Scripts" / (SCRIPT + ".pex"))


def remove_names(path):
    """The compiler puts the Windows user and computer names in the file. Blank them."""
    data = path.read_bytes()
    assert data[:4] == b"\xFA\x57\xC0\xDE"
    at = 16  # magic, version, game, time
    size = struct.unpack_from(">H", data, at)[0]
    start = end = at + 2 + size
    for _ in range(2):
        end += 2 + struct.unpack_from(">H", data, end)[0]
    path.write_bytes(data[:start] + b"\0\0\0\0" + data[end:])


def text(value):
    return value.encode() + b"\0"


def wide(value):
    return struct.pack("<H", len(value)) + value.encode()


def field(kind, data=b""):
    return kind + struct.pack("<H", len(data)) + data


def record(kind, flags, form, data):
    return kind + struct.pack("<IIIIHH", len(data), flags, form, 0, 44, 0) + data


def write_plugin():
    """A start-game-enabled quest with the MCM script, and a player alias that tells
    SkyUI when a save loads. This is the usual setup for an MCM."""
    light = 0x200
    quest = 0x01000800  # the first ID a light plugin can use

    def script(name, properties=()):
        data = wide(name) + b"\0" + struct.pack("<H", len(properties))
        for key, value in properties:
            data += wide(key) + b"\x02\x01" + wide(value)  # a string property
        return data

    scripts = struct.pack("<HHH", 5, 2, 1) + script(SCRIPT, [("ModName", "SkyUI VR Controls")])
    scripts += struct.pack("<bHH", 2, 0, 0)  # no quest fragments
    scripts += struct.pack("<HHhIHHH", 1, 0, 0, quest, 5, 2, 1) + script("SKI_PlayerLoadGameAlias")

    body = b"".join([
        field(b"EDID", text(SCRIPT)),
        field(b"VMAD", scripts),
        field(b"DNAM", struct.pack("<HBBII", 0x0111, 0, 0xFF, 0, 0)),
        field(b"NEXT"),
        field(b"ANAM", struct.pack("<I", 1)),
        field(b"ALST", struct.pack("<I", 0)),
        field(b"ALID", text("PlayerAlias")),
        field(b"FNAM", struct.pack("<I", 0)),
        field(b"ALFR", struct.pack("<I", 0x14)),  # the player
        field(b"VTCK", struct.pack("<I", 0)),
        field(b"ALED"),
    ])
    quests = record(b"QUST", 0, quest, body)
    header = b"".join([
        field(b"HEDR", struct.pack("<fII", 1.7, 2, 0x801)),
        field(b"CNAM", text("Uvithryn")),
        field(b"SNAM", text("The optional MCM for SkyUI VR - Improved Controls")),
        field(b"MAST", text("Skyrim.esm")),
        field(b"DATA", struct.pack("<Q", 0)),
        field(b"INTV", struct.pack("<I", 1)),
    ])
    group = b"GRUP" + struct.pack("<I4sIII", 24 + len(quests), b"QUST", 0, 0, 0)
    (MCM / PLUGIN).write_bytes(record(b"TES4", light, 0, header) + group + quests)


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    compile_script(sys.argv[1], sys.argv[2:])
    write_plugin()
    print("Built", MCM)
