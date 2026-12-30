"""Packs the built plugin, the optional MCM and the installer into dist/."""
import pathlib
import re
import xml.dom.minidom
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
NAME = "SkyUI_VR-Control_Edit_Uvi"
PACKAGE = ROOT / "package"

version = re.search(r"<Version>(.+?)</Version>", (PACKAGE / "fomod" / "info.xml").read_text("utf-8"))[1]
files = {
    f"Core/SKSE/Plugins/{NAME}.dll": ROOT / "build" / f"{NAME}.dll",
    f"Core/SKSE/Plugins/{NAME}-LICENSE.txt": ROOT / "LICENSE",
}
for path in sorted(PACKAGE.rglob("*")):
    if path.is_file():
        files[path.relative_to(PACKAGE).as_posix()] = path
        if path.suffix == ".xml":
            xml.dom.minidom.parse(str(path))  # stop if it's malformed

target = ROOT / "dist" / f"SkyUI VR - Improved Controls {version}.zip"
target.parent.mkdir(exist_ok=True)
with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
    for name, path in files.items():
        archive.write(path, name)
        print(f"{path.stat().st_size:>8}  {name}")
print("Wrote", target)
