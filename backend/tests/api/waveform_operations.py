#!/usr/bin/env python3
"""Waveform API contracts using a test-only executor and temporary sysfs inputs."""
import json
import re
import select
import signal
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(str(text) + "\n", encoding="utf-8")


def create_iio_device(root, parent, number, name):
    actual = root / "physical" / parent / f"iio:device{number}"
    write(actual / "name", name)
    (root / "iio").mkdir(exist_ok=True)
    (root / "iio" / actual.name).symlink_to(actual, target_is_directory=True)
    write(actual / "buffer/enable", "0")
    write(actual / "buffer/length", "64")
    write(actual / "buffer/watermark", "1")
    return actual


def create_fixture(root):
    configured = []
    sound_paths = []
    for index, model in enumerate(["xyzs", "xyzs", "xyz"]):
        parent = f"serial{index}-0"
        feature = create_iio_device(root, parent, index * 10 + 1, "ssf_mems_" + model)
        raw = create_iio_device(root, parent, index * 10 + 2, "ssf_mems_" + model + "_raw")
        write(raw / "raw_capture_status", "active_id=0 id=0 source=0 expected_samples=0 published_samples=0 sampling_rate_millihz=0 packets=0 sequence_gaps=0 crc_errors=0 frame_errors=0 ignored_bytes=0 elapsed_ms=0 error=0")
        write(feature / "sensor_raw_capture", "never-trigger")
        write(feature / "sensor_alternating_raw_en", 0)
        for name, value in {"sensor_online": 1, "sensor_sample_age_ms": 0,
                            "sensor_acquisition_mode": "feature",
                            "sensor_acquisition_status": "connection=ready route=feature busy=0 manual_active=0 manual_pending=0 idle_reason=interval requested_mode=feature applied_mode=feature config_version=1 applied_config_version=1 config_pending=0 feature_valid=1",
                            "in_temp_raw": 2500,
                            "in_temp_scale": 10}.items():
            write(feature / name, value)
        if model == "xyzs":
            write(feature / "sensor_alternating_sound_en", 0)
            write(feature / "sensor_sound_capture", "never-trigger")
            sound = create_iio_device(root, parent, index * 10 + 3, "ssf_mems_xyzs_sound")
            sound_paths.append(sound)
            write(sound / "sampling_frequency", 16000)
            write(sound / "sound_batch_samples", 4096)
            write(sound / "current_timestamp_clock", "monotonic")
            write(sound / "sound_capture_status", "active_id=0 id=0 source=0 expected_samples=0 published_samples=0 sampling_rate_millihz=0 packets=0 sequence_gaps=0 crc_errors=0 frame_errors=0 ignored_bytes=0 elapsed_ms=0 error=0")
            for number, (name, scan_type) in enumerate([
                    ("in_count0_sound", "le:s32/32>>0"),
                    ("in_count1_packet_sequence", "le:u16/16>>0"),
                    ("in_count2_sample_index", "le:u16/16>>0"),
                    ("in_count3_batch_id", "le:u64/64>>0"),
                    ("in_count4_source", "le:u8/8>>0"),
                    ("in_timestamp", "le:s64/64>>0")]):
                for suffix, value in {"en": 0, "index": number, "type": scan_type}.items():
                    write(sound / "scan_elements" / (name + "_" + suffix), value)
        configured.append({"id": f"sensor-{index + 1}", "name": parent,
                           "port": f"RS485-{index + 1}", "parent": parent, "model": model})
    config = {"schemaVersion": 1, "iioRoot": str(root / "iio"), "host": "127.0.0.1", "port": 0,
              "pollIntervalMs": 100, "staleAfterMs": 5000, "enableSoundCapture": True, "enableRawCapture": True,
              "corsOrigins": ["http://localhost:5173"], "sensors": configured}
    path = root / "config.json"
    write(path, json.dumps(config))
    return path, sound_paths


class Server:
    def __init__(self, binary, config):
        self.process = subprocess.Popen([str(binary), "--config", str(config)],
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        readable, _, _ = select.select([self.process.stdout], [], [], 8)
        assert readable, "server did not announce listener"
        line = self.process.stdout.readline()
        matched = re.search(r"http://127\.0\.0\.1:(\d+)", line)
        assert matched, line
        self.base = "http://127.0.0.1:" + matched.group(1)

    def close(self):
        if self.process.poll() is None:
            self.process.send_signal(signal.SIGTERM)
        stdout, stderr = self.process.communicate(timeout=8)
        assert self.process.returncode == 0, (self.process.returncode, stdout, stderr)

    def request(self, path, method="GET", body=None, headers=None):
        payload = json.dumps(body).encode() if isinstance(body, dict) else body
        request = urllib.request.Request(self.base + "/api/v1" + path, data=payload, method=method,
                                         headers={"Content-Type": "application/json", **(headers or {})})
        try:
            response = urllib.request.urlopen(request, timeout=4)
        except urllib.error.HTTPError as error:
            response = error
        with response:
            raw = response.read()
            return response.status, json.loads(raw) if raw else None, response.headers

    def until(self, path, predicate):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            status, value, _ = self.request(path)
            if predicate(status, value):
                return value
            time.sleep(0.02)
        raise AssertionError((path, status, value))


def sound_request(telemetry, identifier):
    return {"key": "feature/sensor_sound_capture", "value": "1",
            "expectedRevision": telemetry["revision"],
            "expectedDeviceGeneration": telemetry["deviceGeneration"], "clientRequestId": identifier}


def run_contract(binary, production_binary):
    with tempfile.TemporaryDirectory(prefix="edgesense-sound-api-") as folder:
        root = Path(folder)
        config, sounds = create_fixture(root)
        before = {str(path): path.read_bytes() for path in (root / "physical").rglob("*") if path.is_file()}
        server = Server(binary, config)
        try:
            telemetry = server.until("/sensors/sensor-1/telemetry", lambda _, value: bool(value.get("deviceGeneration")))
            _, snapshot, _ = server.request("/snapshot")
            assert snapshot["serviceCapabilities"]["readOnly"] is False
            assert snapshot["serviceCapabilities"]["soundCapture"] is True
            assert snapshot["serviceCapabilities"]["rawCapture"] is True
            _, live, _ = server.request("/health/live")
            assert live["rawCapture"] and live["soundCapture"]
            assert all(snapshot["serviceCapabilities"][key] is False for key in [
                "configuration", "firmwareUpdate"])
            assert telemetry["sound"]["batch"] is None
            assert telemetry["sound"]["cleanupRequired"] is False and "recoveryRequired" not in telemetry
            operation_path = "/sensors/sensor-1/iio/operations"
            valid = sound_request(telemetry, "one-action")
            for payload in [{}, {**valid, "expectedRevision": ""},
                            {**valid, "expectedDeviceGeneration": ""}, {**valid, "clientRequestId": ""}]:
                assert server.request(operation_path, "POST", payload)[0] == 400
            assert server.request(operation_path, "POST", b"{broken")[0] == 400
            for key in ["feature/../sensor_sound_capture",
                        "feature/sensor_feature_capture", "feature/sensor_baudrate"]:
                assert server.request(operation_path, "POST", {**valid, "key": key})[0] == 501
            assert server.request(operation_path, "POST", {**valid, "value": "0"})[0] == 400
            assert server.request(operation_path, "POST", {**valid, "expectedRevision": "stale"})[0] == 409
            assert server.request(operation_path, "POST", {**valid, "expectedDeviceGeneration": "stale"})[0] == 409
            assert server.request(operation_path, "POST", valid, {"Origin": "http://untrusted.example"})[0] == 403
            status, _, headers = server.request(operation_path, "OPTIONS", headers={
                "Origin": "http://localhost:5173", "Access-Control-Request-Method": "POST",
                "Access-Control-Request-Headers": "content-type"})
            assert status == 204 and "POST" in headers.get("Access-Control-Allow-Methods", "")
            assert "content-type" in headers.get("Access-Control-Allow-Headers", "").lower()
            assert server.request("/learning", "POST", {})[0] == 501
            assert server.request("/sensors/sensor-1/config", "PUT", {})[0] == 501
            xyz = server.until("/sensors/sensor-3/telemetry", lambda _, value: bool(value.get("deviceGeneration")))
            assert server.request("/sensors/sensor-3/iio/operations", "POST", sound_request(xyz, "xyz"))[0] == 409

            # 默认交替声音会产生额外批次；能力和 POST 都拒绝，服务不替用户切模式。
            feature = sounds[0].parent / "iio:device1"
            scheduler = feature / "sensor_acquisition_status"
            original_status = scheduler.read_text()
            write(scheduler, original_status.replace("requested_mode=feature", "requested_mode=alternating")
                  .replace("applied_mode=feature", "applied_mode=alternating"))
            write(feature / "sensor_alternating_sound_en", 1)
            server.until("/sensors/sensor-1/telemetry", lambda _, value:
                         value["deviceCapabilities"]["soundCapture"]["reason"] == "automatic_sound_active")
            status, rejected, _ = server.request(operation_path, "POST", sound_request(telemetry, "automatic-conflict"))
            assert status == 409 and rejected["code"] == "automatic_sound_active"
            write(feature / "sensor_alternating_sound_en", 0)
            mode = feature / "sensor_acquisition_mode"
            write(mode, "off")
            write(scheduler, "connection=ready route=none busy=0 manual_active=0 manual_pending=0 idle_reason=off "
                             "requested_mode=off applied_mode=off config_version=2 applied_config_version=2 config_pending=0 feature_valid=1")
            # 特征和振动消费者可以继续使用各自 Buffer。
            raw = sounds[0].parent / "iio:device2"
            write(feature / "buffer/enable", 1)
            write(raw / "buffer/enable", 1)
            off_telemetry = server.until("/sensors/sensor-1/telemetry", lambda _, value:
                                         (value.get("acquisition") or {}).get("appliedMode") == "off")
            assert off_telemetry["acquisition"]["requestedMode"] == "off"
            assert off_telemetry["acquisition"]["route"] == "none"
            assert off_telemetry["acquisition"]["idleReason"] == "off"
            assert off_telemetry["deviceCapabilities"]["soundCapture"]["available"] is True

            started = time.monotonic()
            status, first, _ = server.request(operation_path, "POST", valid)
            assert status == 202 and first["state"] in ["queued", "running"]
            assert time.monotonic() - started < 0.8, "HTTP waited for device execution"
            status, duplicate, _ = server.request(operation_path, "POST", valid)
            assert status in [200, 202] and duplicate["id"] == first["id"]
            assert server.request(operation_path, "POST", {**valid, "expectedRevision": "changed"})[0] == 409
            assert server.request("/sensors/sensor-2/iio/operations/" + first["id"])[0] == 404
            _, one_pending, _ = server.request("/sensors/sensor-1/telemetry")
            assert one_pending["sound"]["busy"] and one_pending["deviceCapabilities"]["soundCapture"]["available"]
            second_request = sound_request(telemetry, "second-action")
            status, second, _ = server.request(operation_path, "POST", second_request)
            assert status == 202
            _, full, _ = server.request("/sensors/sensor-1/telemetry")
            assert full["deviceCapabilities"]["soundCapture"]["reason"] == "device_busy"
            assert server.request(operation_path, "POST", sound_request(telemetry, "overflow"))[0] == 409
            first_done = server.until(operation_path + "/" + first["id"], lambda _, value: value.get("state") == "succeeded")
            assert first_done["report"]["finishedAt"] and first_done["report"]["phase"] == "completed"
            assert "evidence" not in first_done
            assert first_done["report"]["cleanupErrors"] == []
            assert first_done["report"]["route"] == "sound"
            assert "beforeStatus" not in first_done["report"]
            server.until(operation_path + "/" + second["id"], lambda _, value: value.get("state") == "succeeded")
            assert (feature / "buffer/enable").read_text().strip() == "1"
            assert (raw / "buffer/enable").read_text().strip() == "1"
            write(feature / "buffer/enable", 0)
            write(raw / "buffer/enable", 0)
            latest = server.until("/sensors/sensor-1/telemetry", lambda _, value: (value.get("sound", {}).get("batch") or {}).get("operationId") == second["id"])
            batch = latest["sound"]["batch"]
            assert batch["samples"][1] == 2, "duplicate request caused an additional execution"
            assert batch["samples"][0] == -2147483648 and batch["samples"][-1] == 2147483647
            assert len(batch["samples"]) == 4096 and batch["quality"]["packets"] == 64
            assert batch["firstIioTimestampNs"] == "900000000000000001"
            assert batch["lastIioTimestampNs"] == batch["firstIioTimestampNs"]
            assert batch["revision"] == telemetry["revision"] == latest["revision"]
            assert batch["deviceGeneration"] == telemetry["deviceGeneration"]
            # 声音动作使特征失效时，健康检查按独立声音路线判断。
            feature_age = sounds[0].parent / "iio:device1" / "sensor_sample_age_ms"
            write(feature_age, 60000)
            server.until("/sensors/sensor-1/telemetry", lambda _, value: value.get("feature", {}).get("fresh") is False)
            assert server.request("/health/ready")[0] == 200, "valid sound route was rejected because feature values expired"
            assert mode.read_text().strip() == "off"
            write(mode, "feature")
            scheduler.write_text(original_status, encoding="utf-8")
            write(feature_age, 0)
            server.until("/sensors/sensor-1/telemetry", lambda _, value: value.get("feature", {}).get("fresh") is True)
            _, snapshot, _ = server.request("/snapshot")
            assert all((sensor["sound"]["batch"] is None or "samples" not in sensor["sound"]["batch"]) for sensor in snapshot["sensors"])
            wire_fixture = {"snapshot": snapshot, "telemetry": [latest]}
            for sensor_id in ["sensor-2", "sensor-3"]:
                wire_fixture["telemetry"].append(server.request("/sensors/" + sensor_id + "/telemetry")[1])
            (binary.parent / "waveform-contract-fixture.json").write_text(json.dumps(wire_fixture), encoding="utf-8")
            _, duplicate_done, _ = server.request(operation_path, "POST", valid)
            assert duplicate_done["id"] == first["id"] and duplicate_done["state"] == "succeeded"

            raw_uri = "/sensors/sensor-3"
            assert xyz["deviceCapabilities"]["rawCapture"]["available"]
            raw_request = {**sound_request(xyz, "vibration-batch"), "key": "feature/sensor_raw_capture", "value": "default"}
            assert server.request(raw_uri + "/iio/operations", "POST", {**raw_request, "value": "1"})[0] == 400
            status, raw_task, _ = server.request(raw_uri + "/iio/operations", "POST", raw_request)
            assert status == 202
            raw_done = server.until(raw_uri + "/iio/operations/" + raw_task["id"],
                                    lambda _, value: value.get("state") == "succeeded")
            assert raw_done["report"]["route"] == "raw"
            raw_batch = raw_done["result"]["raw"]["batch"]
            assert raw_batch["expectedSamples"] == 1024 and raw_batch["sampleRate"] == 1333.35
            assert raw_batch["samples"][0] == [-32768, 12, 32767] and len(raw_batch["samples"]) == 1024
            assert raw_batch["unit"] == "count" and raw_batch["physicalUnit"] == "m/s²"
            assert raw_batch["scales"]["z"] == 0.004788403 and raw_batch["axisOrder"] == ["x", "y", "z"]
            _, summary, _ = server.request("/snapshot")
            assert "samples" not in summary["sensors"][2]["raw"]["batch"]

            sound_link = root / "iio" / sounds[0].name
            sound_link.unlink()
            missing = server.until("/sensors/sensor-1/telemetry", lambda _, value: value["mapping"]["soundDevice"] is None)
            assert missing["sound"]["batch"] is None
            _, duplicate_missing, _ = server.request(operation_path, "POST", valid)
            assert duplicate_missing["id"] == first["id"], "disconnect lost accepted idempotency record"
            sound_link.symlink_to(sounds[0], target_is_directory=True)
            reconnected = server.until("/sensors/sensor-1/telemetry", lambda _, value: value["mapping"]["soundDevice"] is not None)
            assert reconnected["deviceGeneration"] != telemetry["deviceGeneration"]
            assert server.request(operation_path, "POST", sound_request(telemetry, "old-generation"))[0] == 409
        finally:
            server.close()
        after = {str(path): path.read_bytes() for path in (root / "physical").rglob("*") if path.is_file()}
        assert before == after, "synthetic executor changed a device fixture"

        # Production execution must reject this ordinary-file fixture. The test
        # executor above is linked only into its separate test binary.
        server = Server(production_binary, config)
        try:
            telemetry = server.until("/sensors/sensor-1/telemetry", lambda _, value: bool(value.get("deviceGeneration")))
            path = "/sensors/sensor-1/iio/operations"
            status, operation, _ = server.request(path, "POST", sound_request(telemetry, "production-refuses-fake-device"))
            assert status == 202
            failed = server.until(path + "/" + operation["id"], lambda _, value: value.get("state") == "failed")
            assert failed.get("report", {}).get("error"), "production fake-device refusal lacks evidence"
            assert server.request("/sensors/sensor-1/telemetry")[1]["sound"]["batch"] is None
            assert (sounds[0].parent / "iio:device1" / "sensor_sound_capture").read_text().strip() == "never-trigger"
        finally:
            server.close()
    print("waveform HTTP queue/idempotency, capability, generation, isolation, CORS, fake-device refusal: PASS (host only)")


if __name__ == "__main__":
    # CTest supplies production first, then the explicitly test-only host.
    run_contract(Path(sys.argv[2]).resolve(), Path(sys.argv[1]).resolve())
