#!/usr/bin/env python3
"""Check the actual public boundaries and functional categorization of the backend."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
local_include = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)

expected_sensor_dirs = {"catalog", "iio", "feature", "waveform", "settings"}
actual_sensor_dirs = {p.name for p in (root / "sensor").iterdir() if p.is_dir()}
assert actual_sensor_dirs == expected_sensor_dirs, actual_sensor_dirs
actual_sensor_root_files = {p.name for p in (root / "sensor").iterdir() if p.is_file()}
assert actual_sensor_root_files == {"sensor.hpp", "sensor.cpp"}, actual_sensor_root_files

sensor_peers = {"feature", "waveform", "settings"}


def allowed(source: Path, target: Path) -> bool:
    layer = source.parts[0]
    target_layer = target.parts[0]

    if layer == "common":
        return target_layer == "common"
    if layer == "domain":
        return target_layer in {"common", "domain"}
    if layer == "storage":
        return target_layer in {"common", "domain", "storage"}
    if layer == "sensor":
        if source.as_posix() in {"sensor/sensor.hpp", "sensor/catalog/catalog.hpp"}:
            return target_layer in {"common", "domain"}
        if target_layer in {"common", "domain"}:
            return True
        if target_layer != "sensor":
            return False
        if len(source.parts) == 2:
            # sensor/sensor.cpp facade
            return True
        sub = source.parts[1]
        target_sub = target.parts[1] if len(target.parts) > 2 else ""
        if sub == "catalog":
            return target_sub == "catalog"
        if sub == "iio":
            return target_sub == "iio" or target.as_posix() == "sensor/catalog/catalog.hpp"
        if sub in sensor_peers:
            return target_sub in {"catalog", "iio", sub}
        return False
    if layer == "collector":
        if target_layer in {"common", "domain", "storage", "collector"}:
            return True
        if target_layer == "sensor":
            return target.as_posix() in {"sensor/sensor.hpp", "sensor/catalog/catalog.hpp"}
        return False
    if layer == "monitoring":
        return target_layer in {"common", "domain", "monitoring", "storage", "collector"}
    if layer == "api":
        if target_layer in {"common", "domain", "storage", "collector", "monitoring", "api"}:
            return True
        if target_layer == "sensor":
            return target.as_posix() == "sensor/catalog/catalog.hpp"
        return False
    if source.name == "main.cpp":
        if target_layer == "sensor":
            return target.as_posix() in {"sensor/sensor.hpp", "sensor/catalog/catalog.hpp"}
        return True
    return False


sources = [root / "main.cpp"]
for directory in ("common", "domain", "sensor", "storage", "collector", "monitoring", "api"):
    sources.extend(path for path in (root / directory).rglob("*") if path.suffix in {".cpp", ".hpp"})

for source in sources:
    relative = source.relative_to(root)
    content = source.read_text(encoding="utf-8")
    for header in local_include.findall(content):
        assert (root / header).is_file(), (relative, header)
        assert allowed(relative, Path(header)), (relative, header)
    if relative.parts[0] in {"common", "domain", "sensor", "storage", "collector"}:
        assert not re.search(r'#\s*include\s*<\s*(?:nlohmann/|httplib)', content), relative
    if relative.parts[0] in {"common", "domain", "sensor"}:
        assert not re.search(r'#\s*include\s*<\s*edgesense_replay/', content), relative
    assert not re.search(r'write_text\([^;]*sensor_firmware_update', content), relative

print("Core/Storage/Sensor/API boundaries, categorized sensor layout and OTA guard: PASS")
