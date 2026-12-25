"""Prepare the source and license downloads for a Web installer build."""

from hashlib import sha256
from html import escape
from pathlib import Path, PurePosixPath
import re
import shutil
from urllib.request import urlopen
from zipfile import ZIP_DEFLATED, ZipFile


ROOT = Path(__file__).resolve().parents[1]
ARDUINO = ("espressif/arduino-esp32", "dbfde15b6ac25720c9132ebd33decf6b34d5e2af")
NIMBLE = ("h2zero/NimBLE-Arduino", "f935837329a92a92ff50a4687beb28fc2f09f97b")
IDF = ("espressif/esp-idf", "489d7a2b3a90d0a744a85f533a386b9e7f8f4518")
LICENSE_NAME = re.compile(r"(?:licen[cs]e|notice|copying|copyright)(?:[._-].*)?", re.I)

# These component revisions come from the git submodules of the ESP-IDF
# revision packaged by Arduino-ESP32 3.1.3 for the XIAO ESP32-C6.
COMPONENT_NOTICES = (
    ("espressif/esp32-wifi-lib", "20122025bf72815811c0229a4ed6bc94f0675c4d", ("LICENSE",)),
    ("espressif/esp32c6-bt-lib", "9cf1bbd021d98b3da9ad8465e7fbfca8085f3a1d", ("NOTICE",)),
    ("espressif/esp-phy-lib", "1e3487dc778d48c15229af05ce0f03f78e15528c", ("LICENSE",)),
    ("espressif/esp-coex-lib", "fc436cedff06b00d501b6acc3c8b9ad07db90d91", ("LICENSE",)),
    ("espressif/esp-lwip", "392707e5c3a5d8e2531461db77843b9759cd5a43", ("COPYING",)),
    ("espressif/mbedtls", "98fcfd6d2cea90d306e8fde8e5bffd6087c9cda8", ("LICENSE",)),
    ("espressif/tlsf", "8fc595fe223cd0b3b5d7b29eb86825e4bd38e6e8", ("README.md", "tlsf.h")),
    ("mattconte/tlsf", "046e3031054492dde4d9ff4b2e2e4a2bc61afdc4", ("tlsf.h",)),
    ("DaveGamble/cJSON", "acc76239bee01d8e9c858ae2cab296704e52d916", ("LICENSE",)),
    ("pellepl/spiffs", "0dbb3f71c5f6fae3747a9d935372773762baf852", ("LICENSE",)),
    ("kmackay/micro-ecc", "24c60e243580c7868f4334a1ba3123481fe1aa48", ("LICENSE.txt",)),
    ("protobuf-c/protobuf-c", "abc67a11c6db271bedbb9f58be85d6f4e2ea8389", ("LICENSE",)),
    ("espressif/gcc", "esp-13.2.0_20240530", ("COPYING3", "COPYING.RUNTIME")),
    ("esphome/esp-web-tools", "5925f9e20ed1d9a2c3f40760b5cb7879854d1736", ("LICENSE",)),
)

# These versions are recorded in the ESP32-C6 SDK's dependencies.lock.
REGISTRY_COMPONENTS = (
    ("esp_diagnostics", "1.0.2", "50ee59c7-0835-47c7-a016-6ddfc0f50c7b"),
    ("network_provisioning", "1.0.2", "d79c4b4c-baae-46bb-aacb-09878beadcab"),
)


def fetch(url, output):
    output.parent.mkdir(parents=True, exist_ok=True)
    with urlopen(url, timeout=60) as response, output.open("wb") as destination:
        shutil.copyfileobj(response, destination)
    if not output.stat().st_size:
        raise ValueError(f"Empty file from {url}")


def upstream_archive(upstream, archive, licenses, required):
    repo, revision = upstream
    fetch(f"https://codeload.github.com/{repo}/zip/{revision}", archive)
    copy_notices(archive, f"{repo.split('/')[-1]}-{revision}/", licenses, required)


def copy_notices(archive, prefix, licenses, required):
    found = set()
    with ZipFile(archive) as source:
        for name in source.namelist():
            if name.endswith("/") or not name.startswith(prefix):
                continue
            relative = PurePosixPath(name[len(prefix):])
            if ".." in relative.parts or relative.is_absolute():
                raise ValueError(f"Invalid archive path: {name}")
            if str(relative) in required or LICENSE_NAME.fullmatch(relative.name):
                target = licenses.joinpath(*relative.parts)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(source.read(name))
                found.add(str(relative))
    if not set(required) <= found:
        raise ValueError(f"Missing notices in {archive.name}: {sorted(set(required) - found)}")


def registry_archive_url(name, version, archive_id):
    return f"https://components-file.espressif.com/components/espressif/{name}/{version}/download/{archive_id}.zip"


def zip_project(destination):
    files = [ROOT / filename for filename in (
        "GPS_RaceChrono_sample.ino", "config.h", "build_opt.h", "partitions.csv",
        "LICENSE", "README.md", "tools/build_web_installer.py", "tools/prepare_web_distribution.py",
        "tools/firmware_sources.html",
    )]
    for folder in ("src", "web"):
        files.extend(path for path in (ROOT / folder).rglob("*") if path.is_file())
    with ZipFile(destination, "w", ZIP_DEFLATED) as archive:
        for path in sorted(files):
            archive.write(path, Path("GPS_RaceChrono_sample") / path.relative_to(ROOT))


def write_build_info(site, version, board, maps):
    info = [f"Build: {version}", f"Board: {board}", "Arduino CLI: 1.2.0",
            "Arduino-ESP32: 3.1.3", "NimBLE-Arduino (BLE only): 2.6.0",
            "Precompiled SDK: esp32-arduino-libs idf-release_v5.3-489d7a2b-v1", ""]
    upstreams = [ARDUINO, NIMBLE, IDF]
    upstreams.extend((repo, revision) for repo, revision, _ in COMPONENT_NOTICES)
    for repo, revision in upstreams:
        info.append(f"{repo}: https://github.com/{repo}/tree/{revision}")
    for name, component_version, archive_id in REGISTRY_COMPONENTS:
        info.append(f"espressif/{name} {component_version}: "
                    f"{registry_archive_url(name, component_version, archive_id)}")
    for variant, link_map in maps.items():
        # Record archive names without exposing runner-local paths.
        contents = link_map.read_text(encoding="utf-8", errors="replace")
        libraries = sorted(set(re.findall(r"([\w.-]+\.a)\([^\r\n)]+\)", contents)))
        info.extend(("", f"{variant}: archives referenced by the link map", *libraries,
                     "", f"{variant}: SHA-256"))
        for path in sorted((site / "firmware" / variant).glob("*.bin")):
            info.append(f"{sha256(path.read_bytes()).hexdigest()}  {path.relative_to(site).as_posix()}")
    (site / "build-info.txt").write_text("\n".join(info) + "\n", encoding="utf-8")


def add_distribution(site, scratch, version, board, maps):
    source_dir = site / "source"
    source_dir.mkdir()
    licenses = site / "licenses"
    licenses.mkdir()
    shutil.copy2(ROOT / "LICENSE", licenses / "GPS_RaceChrono_sample-MIT.txt")
    zip_project(source_dir / "GPS_RaceChrono_sample-source.zip")
    upstream_archive(ARDUINO, source_dir / "arduino-esp32-3.1.3-source.zip",
                     licenses / "arduino-esp32", ("LICENSE.md", "cores/esp32/libb64/LICENSE"))
    upstream_archive(NIMBLE, scratch / "nimble-arduino.zip", licenses / "nimble-arduino",
                     ("LICENSE", "NOTICE", "src/nimble/LICENSE", "src/nimble/NOTICE"))
    upstream_archive(IDF, scratch / "esp-idf.zip", licenses / "esp-idf",
                     ("LICENSE", "docs/en/COPYRIGHT.rst", "components/newlib/COPYING.NEWLIB"))
    for repo, revision, files in COMPONENT_NOTICES:
        for filename in files:
            fetch(f"https://raw.githubusercontent.com/{repo}/{revision}/{filename}",
                  licenses / repo / filename)
    for name, component_version, archive_id in REGISTRY_COMPONENTS:
        archive = scratch / f"{name}.zip"
        fetch(registry_archive_url(name, component_version, archive_id), archive)
        copy_notices(archive, f"{name}/", licenses / "espressif" / name, ("LICENSE",))

    with ZipFile(site / "third-party-licenses.zip", "w", ZIP_DEFLATED) as archive:
        for path in sorted(licenses.rglob("*")):
            if path.is_file():
                archive.write(path, path.relative_to(site))

    write_build_info(site, version, board, maps)
    page = (ROOT / "tools" / "firmware_sources.html").read_text(encoding="utf-8")
    (site / "firmware-sources.html").write_text(
        page.replace("{{version}}", escape(version)), encoding="utf-8"
    )
    index = site / "index.html"
    html = index.read_text(encoding="utf-8")
    marker = "<!-- firmware-distribution -->"
    if html.count(marker) != 1:
        raise ValueError("Expected one firmware distribution link marker in index.html")
    index.write_text(html.replace(
        marker, '<a href="firmware-sources.html">ファームウェアのライセンス・対応ソース</a>'
    ), encoding="utf-8")
