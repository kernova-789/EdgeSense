#!/usr/bin/env python3
"""Keep shared IIO and domain primitives independent of acquisition businesses."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
common = list((root / "sensor/iio").glob("*.*")) + [
    root / "domain/types.hpp", root / "domain/acquisition.hpp", root / "domain/operation.hpp"]
def dependencies(path, visited=None):
    visited = set() if visited is None else visited
    if path in visited:
        return visited
    visited.add(path)
    for include in re.findall(r'#include\s+"([^"\n]+)"', path.read_text(encoding="utf-8")):
        target = root / include
        if not target.is_file():
            target = path.parent / include
        if target.is_file():
            dependencies(target.resolve(), visited)
    return visited

for path in common:
    text = path.read_text(encoding="utf-8")
    for dependency in dependencies(path.resolve()):
        relative = dependency.relative_to(root).as_posix()
        assert not relative.startswith(("sensor/feature/", "sensor/sound/", "collector/", "api/")), (path, dependency)
        assert relative not in {"domain/feature.hpp", "domain/sound.hpp", "domain/observation.hpp", "sensor/sensor.hpp"}, (path, dependency)
    assert not re.search(r'#include\s+"(?:sensor/(?:feature|sound)/|domain/(?:feature|sound|observation)|collector/|api/)', text), path
    assert not re.search(r'\b(?:SoundStatus|SoundBatch|SoundHardwareContract|SoundCaptureEvidence|FeatureObservation|DeviceObservation)\b', text), path
for business, peer in [("feature", "sound"), ("sound", "feature")]:
    for path in (root / "sensor" / business).glob("*.*"):
        assert not re.search(r'#include\s+"(?:sensor|domain)/' + peer, path.read_text(encoding="utf-8")), path
for path in list((root / "sensor").rglob("*.cpp")) + list((root / "sensor").rglob("*.hpp")):
    text = path.read_text(encoding="utf-8")
    assert "SoundCaptureEvidence" not in text, path
    assert not re.search(r'write_text\([^;]*sensor_raw_capture', text), path
print("Shared-layer dependencies, peer business isolation and no raw capture implementation: PASS")
