#!/usr/bin/env python3
"""Exercise monitoring via HTTP with temporary synthetic sysfs and Replay storage."""

import json
import os
from pathlib import Path
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "api"))
from integration import create_iio_device, write
from waveform_operations import Server


def main(binary):
    with tempfile.TemporaryDirectory(prefix="edgesense-monitor-") as directory:
        root = Path(directory)
        feature = create_iio_device(root, "serial0-0", 3)
        create_iio_device(root, "serial0-0", 8, "_raw")
        create_iio_device(root, "serial0-0", 9, "_sound")
        # These are synthetic boundaries for lifecycle testing.
        profile = {"basis": "synthetic-test-table", "group": "test", "support": "rigid",
                   "channel": "velocity_x_rms", "lowHz": 10, "highHz": 1000,
                   "minRpm": 1000, "maxRpm": 1800, "boundariesMmS": [0.05, 0.10, 0.20]}
        config = {"schemaVersion": 1, "iioRoot": str(root / "iio"), "host": "127.0.0.1", "port": 0,
                  "pollIntervalMs": 100, "staleAfterMs": 1000,
                  "sensors": [{"id": "point-1", "name": "Point", "port": "RS485-1", "model": "xyzs", "parent": "serial0-0"}],
                  "storage": {"enabled": True, "directory": str(root / "replay")},
                  "monitoring": {"stateFile": str(root / "monitoring.json"), "holdSeconds": 1,
                                 "operators": {"inspector": "EDGESENSE_TEST_MONITOR_TOKEN"},
                                 "sensors": {"point-1": {"temperatureC": 100, "vibrationProfiles": [
                                     {**profile, "standard": "GB/T 6075.3-2011"},
                                     {**profile, "standard": "GB/T 41850.1-2024"}]}}}}
        path = root / "config.json"
        write(path, json.dumps(config))
        os.environ["EDGESENSE_TEST_MONITOR_TOKEN"] = "host-fixture-token-not-for-production"
        headers = {"Authorization": "Bearer " + os.environ["EDGESENSE_TEST_MONITOR_TOKEN"]}
        server = Server(binary, path)
        try:
            server.until("/snapshot", lambda status, data: status == 200 and data["sensors"][0]["online"])
            machine = {"id": "pump", "name": "Fixture pump", "kind": "pump", "ratedPowerKw": 20, "ratedRpm": 1500}
            assert server.request("/machines", "POST", machine)[0] == 403
            assert server.request("/machines", "POST", machine, {**headers, "Origin": "http://invalid.example"})[0] == 403
            assert server.request("/machines", "POST", machine, {**headers, "Origin": server.base})[0] == 200
            binding = {"sensorId": "point-1", "machineId": "pump", "point": "drive-end", "nonRotating": True,
                       "verification": "fixture verification"}
            assert server.request("/monitoring/bindings", "POST", binding, headers)[0] == 200
            unsettled = server.until("/monitoring", lambda status, data: status == 200 and data["evaluations"].get("point-1"))
            assert {item["zone"] for item in unsettled["evaluations"]["point-1"]} == {"?"}
            assert server.request("/monitoring/work", "POST", {"machineId": "pump", "kind": "steady", "rpm": 1500}, headers)[0] == 200
            triggered = server.until("/snapshot", lambda _, data: len([a for a in data["alarms"] if "gb" in a["eventType"]]) == 2)
            assert {item["zone"] for item in triggered["sensors"][0]["vibrationEvaluations"]} == {"D"}
            alarm = triggered["alarms"][0]
            assert alarm["condition"] == "active" and alarm["severity"] == "critical"
            status, confirmed, _ = server.request(f"/alarms/{alarm['id']}/acknowledge", "POST", {"note": "fixture"}, headers)
            assert status == 200 and confirmed["alarms"][0]["condition"] == "active"
            assert confirmed["alarms"][0]["acknowledged"] and confirmed["alarms"][0]["confirmedBy"] == "inspector"
            write(feature / "in_velocity_x_rms_raw", 2)
            recovered = server.until("/snapshot", lambda _, data: all(a["condition"] == "recovered" for a in data["alarms"]))
            assert {item["zone"] for item in recovered["sensors"][0]["vibrationEvaluations"]} == {"A"}
            begin = time.time_ns() // 1000 - 60_000_000
            end = begin + 120_000_000
            archived = server.until(f"/history/events?startUs={begin}&endUs={end}", lambda status, data: status == 200 and
                                    len(data["items"]) == 2 and any(a["id"] == alarm["id"] and a["confirmed"] and
                                                                   a["endUs"] > alarm["endUs"] for a in data["items"]))
            assert all(a["source"] == "edgesense.monitor" for a in archived["items"])
            assert server.request("/monitoring/work", "POST", {"machineId": "pump", "kind": "replacement"}, headers)[0] == 200
            assert server.request("/monitoring")[1]["bindings"]["point-1"]["verification"] == ""
        finally:
            server.close()
        server = Server(binary, path)
        try:
            _, persisted, _ = server.request("/snapshot")
            assert persisted["machines"][0]["id"] == "pump" and persisted["alarms"][0]["note"] == "fixture"
            assert persisted["operations"] and persisted["operations"][0]["actor"] == "inspector"
        finally:
            server.close()


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
