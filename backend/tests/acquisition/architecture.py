#!/usr/bin/env python3
"""Check local C++ dependencies, including transitive headers and future acquisition routes."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
SENSOR = ROOT / "sensor"
INCLUDE = re.compile(r'^\s*#\s*include\s*(?:"([^"]+)"|<([^>]+)>)', re.MULTILINE)
ROUTES = {path.name for path in SENSOR.iterdir() if path.is_dir()} - {"models", "iio"}
DOMAIN_PRIMITIVES = {"types", "units", "acquisition", "operation"}
UPPER_LAYERS = {"api", "collector", "sensor"}

def dependencies(source):
    visited = set()
    pending = [source]
    while pending:
        path = pending.pop()
        for quoted, angled in INCLUDE.findall(path.read_text(encoding="utf-8")):
            include = quoted or angled
            candidates = [path.parent / include, ROOT / include] if quoted else [ROOT / include]
            target = next((p.resolve() for p in candidates if p.is_file()), None)
            if target is None:
                assert not quoted, (path, include)
                continue
            if target not in visited:
                visited.add(target)
                pending.append(target)
    return visited

def allowed(source, header):
    layer = source.parts[0]
    parent = source.parent.as_posix()
    target = header.parts[0]
    if layer == "common":
        return target == "common"
    if layer == "domain":
        if source.stem in DOMAIN_PRIMITIVES:
            return target == "common" or (target == "domain" and header.stem in DOMAIN_PRIMITIVES)
        return target not in UPPER_LAYERS
    if layer == "collector":
        return target != "api"
    if layer != "sensor":
        return True
    if target in {"collector", "api"}:
        return False
    if parent == "sensor":
        return True
    if target == "sensor":
        return header.parent.as_posix() in ({"sensor/iio", parent} |
            ({"sensor/models"} if source.parts[1] in ROUTES else set()))
    if target == "domain" and header.stem not in DOMAIN_PRIMITIVES:
        if parent == "sensor/models":
            return header.stem.endswith("_contract")
        route = source.parts[1]
        return route in ROUTES and (header.stem == route or header.stem.startswith(route + "_"))
    return True

for directory in ("common", "domain", "sensor", "collector", "api"):
    for source in (ROOT / directory).rglob("*"):
        if source.suffix not in {".cpp", ".hpp"}:
            continue
        relative = source.relative_to(ROOT)
        for header in dependencies(source):
            assert allowed(relative, header.relative_to(ROOT)), (relative, header.relative_to(ROOT))
        contents = source.read_text(encoding="utf-8")
        if relative.parent.as_posix() == "sensor/iio":
            assert not re.search(r'\b(?:SoundStatus|SoundBatch|SoundHardwareContract|FeatureObservation|DeviceObservation)\b', contents), relative
        if directory == "sensor" and relative.parent.as_posix() != "sensor/vibration":
            assert not re.search(r'write_text\([^;]*sensor_raw_capture', contents), relative

print("Shared dependencies and acquisition route isolation: PASS")
