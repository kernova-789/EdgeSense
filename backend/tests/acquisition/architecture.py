#!/usr/bin/env python3
"""Check the actual public boundaries of the backend."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
local_include = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)

sensor_dependencies = {
    "detail": set(),
    "device_io": {"device_io"},
    "scan": {"scan"},
    "iio": {"iio", "device_io", "catalog"},
    "iio_session": {"iio_session", "device_io", "scan"},
    "catalog": {"catalog", "detail", "device_io"},
    "sensor": {"sensor", "detail", "iio", "catalog", "waveform"},
    "feature": {"detail", "iio"},
    "waveform": {"waveform", "detail", "device_io", "iio", "iio_session", "catalog"},
    "waveform_parameters": {"waveform"},
}

def allowed(source, target):
    layer = source.parts[0]
    target_layer = target.parts[0]
    if layer in {"common", "domain"}:
        return target_layer in ({"common"} if layer == "common" else {"common", "domain"})
    if layer == "sensor":
        if source.name in {"sensor.hpp", "catalog.hpp"}:
            return target_layer in {"common", "domain"}
        return target_layer in {"common", "domain"} or (
            target_layer == "sensor" and target.stem in sensor_dependencies[source.stem])
    if layer == "collector" and target_layer == "api":
        return False
    if target_layer != "sensor":
        return True
    if layer == "api":
        return target.as_posix() == "sensor/catalog.hpp"
    return target.as_posix() in {"sensor/sensor.hpp", "sensor/catalog.hpp"}

sources = [root / "main.cpp"]
for directory in ("common", "domain", "sensor", "collector", "api"):
    sources.extend(path for path in (root / directory).rglob("*") if path.suffix in {".cpp", ".hpp"})
for source in sources:
    relative = source.relative_to(root)
    content = source.read_text(encoding="utf-8")
    for header in local_include.findall(content):
        assert (root / header).is_file(), (relative, header)
        assert allowed(relative, Path(header)), (relative, header)
    if relative.parts[0] in {"common", "domain", "sensor", "collector"}:
        assert not re.search(r'#\s*include\s*<\s*(?:nlohmann/|httplib)', content), relative
    assert not re.search(r'write_text\([^;]*sensor_feature_capture', content), relative

print("Core/API boundaries, sensor facade and waveform scope: PASS")
