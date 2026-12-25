"""Build the XIAO ESP32-C6 USB installer site with Arduino CLI."""

import argparse
import json
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from prepare_web_distribution import add_distribution


ROOT = Path(__file__).resolve().parents[1]
SKETCH = "GPS_RaceChrono_sample"
BOARD = "esp32:esp32:XIAO_ESP32C6:CDCOnBoot=cdc,FlashSize=4M,PartitionScheme=default"
VARIANTS = (
    ("wifi", "無線LAN + USBシリアル出力", 0, 1),
    ("ble", "BLE + USBシリアル出力", 1, 0),
)


def build_site(output, version, arduino_cli, distribution):
    with TemporaryDirectory(prefix="gps-web-") as temp:
        scratch = Path(temp)
        sketch = scratch / SKETCH
        sketch.mkdir()
        for filename in (f"{SKETCH}.ino", "config.h", "build_opt.h", "partitions.csv"):
            shutil.copy2(ROOT / filename, sketch)
        shutil.copytree(ROOT / "src", sketch / "src")
        build_options = sketch / "build_opt.h"
        default_options = build_options.read_text(encoding="utf-8")

        site = scratch / "site"
        shutil.copytree(ROOT / "web", site)
        shutil.copy2(ROOT / "LICENSE", site)
        maps = {}
        for variant, name, ble, wifi in VARIANTS:
            build = scratch / variant
            # The web variants take precedence over manual Arduino IDE settings.
            build_options.write_text(
                f"{default_options}\n"
                f"-UENABLE_RACECHRONO_DIY\n-DENABLE_RACECHRONO_DIY={ble}\n"
                f"-UENABLE_RACECHRONO_NMEA0183\n-DENABLE_RACECHRONO_NMEA0183={wifi}\n",
                encoding="utf-8",
            )
            subprocess.run(
                [arduino_cli, "compile", "--fqbn", BOARD, "--build-path", str(build), str(sketch)],
                check=True,
            )

            prefix = build / f"{SKETCH}.ino"
            maps[variant] = prefix.with_suffix(".ino.map")
            merged = prefix.with_suffix(".ino.merged.bin").read_bytes()
            firmware = site / "firmware" / variant
            firmware.mkdir(parents=True)
            # Write the same regions as Arduino's upload. A merged image also
            # writes the padding over NVS, even when full flash erase is off.
            regions = (
                ("bootloader.bin", 0x0, prefix.with_suffix(".ino.bootloader.bin").stat().st_size),
                ("partitions.bin", 0x8000, prefix.with_suffix(".ino.partitions.bin").stat().st_size),
                ("boot_app0.bin", 0xE000, 0x2000),
                ("firmware.bin", 0x10000, prefix.with_suffix(".ino.bin").stat().st_size),
            )
            parts = []
            for filename, address, size in regions:
                data = merged[address:address + size]
                if not size or len(data) != size:
                    raise ValueError(f"Invalid {filename} region in {variant} build")
                (firmware / filename).write_bytes(data)
                parts.append({"path": filename, "offset": address})

            manifest = {
                "name": f"RaceChrono GPS ({name})",
                "version": version,
                "new_install_prompt_erase": True,
                "new_install_improv_wait_time": 0,
                "builds": [{"chipFamily": "ESP32-C6", "improv": False, "parts": parts}],
            }
            (firmware / "manifest.json").write_text(
                json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
            )

        if distribution:
            add_distribution(site, scratch, version, BOARD, maps)
        shutil.copytree(site, output, dirs_exist_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--version", default="local")
    parser.add_argument("--arduino-cli", default="arduino-cli")
    parser.add_argument("--distribution", action="store_true",
                        help="Include corresponding source archives and third-party notices")
    args = parser.parse_args()
    build_site(args.output, args.version, args.arduino_cli, args.distribution)
