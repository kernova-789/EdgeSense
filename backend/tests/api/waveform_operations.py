#!/usr/bin/env python3
"""Waveform API contracts using a test-only executor and temporary sysfs inputs."""
import base64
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
            assert server.request("/history/status")[0] == 501
            assert server.request("/history/events", "POST", {})[0] == 501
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

    run_full_capabilities_contract(binary)
    print("waveform/feature/configuration HTTP contracts, automatic streams, manual refresh, OTA guard, fake-device refusal: PASS (host only)")


def run_full_capabilities_contract(binary):
    with tempfile.TemporaryDirectory(prefix="edgesense-full-driver-api-") as folder:
        root = Path(folder)
        config_path, sounds = create_fixture(root)
        # 补齐驱动全部可配置属性、手动状态与批次历史节点，启用全部后端能力（OTA 保持关闭）。
        history_text = (
            "first_seq=1 last_seq=1\n"
            "seq id source expected_samples published_samples sampling_rate_millihz packets "
            "sequence_gaps crc_errors frame_errors ignored_bytes elapsed_ms error\n"
            "1 3 1 1024 1024 1333350 16 0 0 0 0 18 0"
        )
        for index, model in enumerate(["xyzs", "xyzs", "xyz"]):
            parent = root / "physical" / f"serial{index}-0"
            feature = parent / f"iio:device{index * 10 + 1}"
            raw = parent / f"iio:device{index * 10 + 2}"
            for k, v in {
                "sensor_acquisition_mode_available": "raw feature sound alternating off" if model == "xyzs" else "raw feature alternating off",
                "sensor_alternating_feature_en": 1,
                "sensor_feature_duration_ms": 1000,
                "sensor_raw_duration_ms": 1000,
                "sensor_raw_batch_samples": 1024,
                "sensor_raw_batch_samples_available": "1024 2048 4096 8192 16384 32768" if model == "xyzs" else "1024",
                "sensor_poll_mode": "fixed",
                "sensor_poll_mode_available": "fixed adaptive",
                "sensor_poll_fixed_interval_ms": 1000,
                "sensor_poll_min_interval_ms": 500,
                "sensor_poll_max_interval_ms": 5000,
                "sensor_baudrate": 115200,
                "sensor_sampling_rate_index": 0,
                "sensor_sampling_frequency": "533.34",
                "sensor_sampling_length_index": 0,
                "sensor_sampling_length": 1024,
                "sensor_feature_capture": "never-trigger",
                "sensor_firmware_update": "never-trigger",
                "current_timestamp_clock": "realtime",
            }.items():
                write(feature / k, v)
            if model == "xyzs":
                write(feature / "sensor_sound_duration_ms", 1000)
                write(feature / "sensor_feature_enable", 63)
                write(feature / "sensor_firmware_update_status", "state=idle error=0")
                sound = parent / f"iio:device{index * 10 + 3}"
                write(sound / "sound_manual_capture_status", (sound / "sound_capture_status").read_text().strip())
                write(sound / "sound_capture_history", history_text.replace("1024 1024 1333350 16", "4096 4096 16000000 64"))
            write(raw / "current_timestamp_clock", "realtime")
            write(raw / "raw_manual_capture_status", (raw / "raw_capture_status").read_text().strip())
            write(raw / "raw_capture_history", history_text)

        cfg = json.loads(config_path.read_text(encoding="utf-8"))
        cfg["enableFeatureCapture"] = True
        cfg["enableConfiguration"] = True
        cfg["storage"] = {
            "enabled": True,
            "directory": str(root / "replay-history"),
            "exportDirectory": str(root / "replay-exports"),
            "minFreeBytes": 0,
            "retentionSeconds": 86400,
        }
        write(config_path, json.dumps(cfg))

        server = Server(binary, config_path)
        try:
            telemetry = server.until("/sensors/sensor-1/telemetry", lambda _, v:
                                     bool(v.get("deviceGeneration")) and
                                     v.get("configuration", {}).get("sensor", {}).get("baudrate") == 115200)
            _, snapshot, _ = server.request("/snapshot")
            caps = snapshot["serviceCapabilities"]
            assert caps == {
                "readOnly": False,
                "featureObservation": True,
                "featureCapture": True,
                "rawCapture": True,
                "soundCapture": True,
                "configuration": True,
                "historyStorage": True,
                "firmwareUpdate": False,
            }
            cfg_meta = telemetry["configuration"]
            assert cfg_meta["schedule"]["availableModes"] == ["raw", "feature", "sound", "alternating", "off"]
            assert 1000000 in cfg_meta["sensor"]["availableBaudrates"]
            assert len(cfg_meta["sensor"]["availableSamplingRates"]) == 10
            assert cfg_meta["schedule"]["durationRangeMs"] == {"min": 100, "max": 60000}
            assert cfg_meta["sensor"]["availableSamplingLengths"] == [
                {"index": i, "samples": 1024 << i} for i in range(6)]
            assert cfg_meta["sensor"]["featureEnable"]["supported"] is True
            assert cfg_meta["sensor"]["featureEnable"]["mask"] == 63
            assert len(cfg_meta["sensor"]["featureEnable"]["flags"]) == 6
            assert telemetry["raw"]["history"]["lastSequence"] == "1"

            op_path = "/sensors/sensor-1/iio/operations"
            base_meta = {"expectedRevision": telemetry["revision"],
                         "expectedDeviceGeneration": telemetry["deviceGeneration"]}

            # OTA 固件升级接口必须明确返回 501。
            status, ota_err, _ = server.request(op_path, "POST", {
                **base_meta, "clientRequestId": "ota-denied",
                "key": "feature/sensor_firmware_update", "value": "1"})
            assert status == 501 and ota_err["code"] == "firmware_update_disabled"

            # 全量关闭在请求校验时拒绝，只关闭最后一条则需结合当前设备状态。
            for roles, expected_status, expected_code in [
                (("feature", "raw", "sound"), 400, "invalid_request"),
                (("feature",), 409, "invalid_alternating_routes"),
            ]:
                status, err, _ = server.request(op_path, "POST", {
                    **base_meta, "clientRequestId": f"disable-{len(roles)}-routes",
                    "settings": {f"feature/sensor_alternating_{role}_en": "0" for role in roles}})
                assert status == expected_status and err["code"] == expected_code, (status, err)

            # 1. 组合配置切换至 alternating（开启 raw + sound，设置窗口时长、轮询、串口参数与时钟）。
            status, cfg_op, _ = server.request(op_path, "POST", {
                **base_meta,
                "clientRequestId": "cfg-alternating-full",
                "settings": {
                    "feature/sensor_acquisition_mode": "alternating",
                    "feature/sensor_alternating_feature_en": "0",
                    "feature/sensor_alternating_raw_en": "1",
                    "feature/sensor_alternating_sound_en": "1",
                    "feature/sensor_raw_duration_ms": "2000",
                    "feature/sensor_sound_duration_ms": "1500",
                    "feature/sensor_raw_batch_samples": "2048",
                    "feature/sensor_poll_mode": "adaptive",
                    "feature/sensor_poll_min_interval_ms": "300",
                    "feature/sensor_poll_max_interval_ms": "6000",
                    "feature/sensor_baudrate": "256000",
                    "feature/sensor_sampling_rate_index": "4",
                    "feature/sensor_sampling_length_index": "2",
                    "feature/sensor_feature_enable": "21",
                    "raw/current_timestamp_clock": "boottime",
                },
            })
            assert status == 202
            cfg_done = server.until(op_path + "/" + cfg_op["id"], lambda _, v: v.get("state") == "succeeded")
            assert cfg_done["report"]["kind"] == "configuration"
            assert cfg_done["result"]["configuration"]["sensor"]["baudrate"] == 256000
            assert cfg_done["result"]["configuration"]["clocks"]["raw"] == "boottime"
            assert cfg_done["result"]["configuration"]["schedule"]["mode"] == "alternating"
            assert cfg_done["result"]["configuration"]["schedule"]["routes"]["raw"]["durationMs"] == 2000
            assert cfg_done["result"]["configuration"]["schedule"]["routes"]["sound"]["alternatingEnabled"] is True
            assert cfg_done["result"]["configuration"]["poll"]["mode"] == "adaptive"
            assert cfg_done["result"]["configuration"]["sensor"]["featureEnable"]["mask"] == 21

            # 等待自动 raw 与 sound 流同时消费并发布 automatic 批次。
            streaming_tel = server.until("/sensors/sensor-1/telemetry", lambda _, v:
                                         v["raw"]["streaming"] and v["sound"]["streaming"] and
                                         (v["raw"]["batch"] or {}).get("source") == "automatic" and
                                         (v["sound"]["batch"] or {}).get("source") == "automatic")
            assert streaming_tel["deviceCapabilities"]["soundCapture"]["available"] is True
            assert streaming_tel["deviceCapabilities"]["rawCapture"]["available"] is True
            assert streaming_tel["deviceCapabilities"]["featureCapture"]["available"] is True

            # 2. 在自动流运行期间手动触发单次声音采集与单次特征采集，刷新最新数据。
            status, manual_snd, _ = server.request(op_path, "POST", {
                **base_meta, "clientRequestId": "manual-snd-in-alt",
                "key": "feature/sensor_sound_capture", "value": "1"})
            assert status == 202
            snd_done = server.until(op_path + "/" + manual_snd["id"], lambda _, v: v.get("state") == "succeeded")
            assert snd_done["result"]["sound"]["batch"]["source"] == "manual"

            status, manual_feat, _ = server.request(op_path, "POST", {
                **base_meta, "clientRequestId": "manual-feat-in-alt",
                "key": "feature/sensor_feature_capture", "value": "1"})
            assert status == 202
            feat_done = server.until(op_path + "/" + manual_feat["id"], lambda _, v: v.get("state") == "succeeded")
            assert feat_done["report"]["kind"] == "feature_capture"
            assert feat_done["result"]["feature"]["values"]["temp"]["value"] == 29.5

            # 3. 逐一验证其余采集模式（raw、sound、off、feature）切换与 off 模式服务就绪。
            for idx_mode, target_mode in enumerate(["raw", "sound", "off", "feature"]):
                status, m_op, _ = server.request(op_path, "POST", {
                    **base_meta, "clientRequestId": f"mode-{idx_mode}-{target_mode}",
                    "key": "feature/sensor_acquisition_mode", "value": target_mode})
                assert status == 202
                server.until(op_path + "/" + m_op["id"], lambda _, v: v.get("state") == "succeeded")
                cur = server.until("/sensors/sensor-1/telemetry", lambda _, v:
                                   (v.get("acquisition") or {}).get("appliedMode") == target_mode)
                if target_mode == "off":
                    assert server.request("/health/ready")[0] == 200
                    server.until("/sensors/sensor-1/telemetry", lambda _, v:
                                 not v["raw"]["streaming"] and not v["sound"]["streaming"])

            # 4. 验证 XYZ 型号边界：拒绝 sound 模式与高低频特征掩码。
            xyz_tel = server.until("/sensors/sensor-3/telemetry", lambda _, v: bool(v.get("deviceGeneration")))
            assert xyz_tel["configuration"]["sensor"]["featureEnable"]["supported"] is False
            xyz_meta = {"expectedRevision": xyz_tel["revision"],
                        "expectedDeviceGeneration": xyz_tel["deviceGeneration"]}
            for bad_k, bad_v in [("feature/sensor_acquisition_mode", "sound"),
                                 ("feature/sensor_feature_enable", "7")]:
                st, err, _ = server.request("/sensors/sensor-3/iio/operations", "POST", {
                    **xyz_meta, "clientRequestId": f"xyz-reject-{bad_v}", "key": bad_k, "value": bad_v})
                assert st == 409 and err["code"] == "model_not_supported"

            # 5. 验证 Replay 历史存储 HTTP 契约：入库账本、系列摘要、记录查询、三轴标定抽稀绘图、事件与切片/备份导出。
            hist_status = server.until("/history/status", lambda s, v:
                                       s == 200 and v["ledger"]["committedBatches"] >= 4 and v["ledger"]["queuedBatches"] == 0)
            assert hist_status["enabled"] is True and hist_status["batchState"]["storedReceipts"] >= 4
            for path in (
                "/history/series?limit=0",
                "/history/series?limit=abc",
                "/history/series?cursor=not-base64!",
                "/history/records?startUs=0&endUs=1&order=invalid",
                "/history/events?startUs=0&endUs=1&order=invalid",
                "/history/events/example/evidence?cursor=not-base64!",
                "/history/records?startUs=0&endUs=1&limit=5001",
                "/history/records?startUs=1&endUs=1",
                "/history/overview?startUs=-1&endUs=1",
                "/history/plot?sensorId=sensor-1&dataType=temp&unit=C&startUs=0&endUs=1&buckets=4097",
                "/history/events?startUs=0&endUs=1&limit=1001",
                "/history/events/example/evidence?limit=2001",
            ):
                status, error, _ = server.request(path)
                assert status == 400 and error["code"] == "invalid_request", (path, status, error)
            assert server.request("/history/series?limit=1000")[0] == 200
            _, series_doc, _ = server.request("/history/series")
            series_types = {(item["sensorId"], item["dataType"]) for item in series_doc["items"]}
            assert ("sensor-1", "temp") in series_types
            assert ("sensor-1", "vibration_waveform") in series_types
            assert ("sensor-1", "sound_waveform") in series_types
            st, series1, _ = server.request("/history/series?limit=1")
            assert st == 200 and series1["hasMore"]
            token = series1["nextCursor"]
            st, series2, _ = server.request(f"/history/series?limit=1&cursor={token}")
            assert st == 200 and series2["snapshot"] == series1["snapshot"]
            assert series2["items"][0] != series1["items"][0]
            assert server.request(f"/history/series?cursor={token}=extra")[0] == 400
            assert server.request(f"/history/records?startUs=0&endUs=1&cursor={token}")[0] == 400

            vib_entry = next(i for i in series_doc["items"]
                             if i["sensorId"] == "sensor-1" and i["dataType"] == "vibration_waveform")
            w_start, w_end = vib_entry["startUs"], vib_entry["endUs"] + 1000000
            st, plot_doc, _ = server.request(
                f"/history/plot?sensorId=sensor-1&dataType=vibration_waveform&unit=count&startUs={w_start}&endUs={w_end}&buckets=32")
            assert st == 200 and len(plot_doc["channels"]) == 3
            assert plot_doc["channels"][0]["unit"] == "m/s²" and plot_doc["samplesVisited"] >= 1024
            st, block_list, _ = server.request(
                f"/history/records?sensorId=sensor-1&dataType=vibration_waveform&startUs={w_start}&endUs={w_end}&includePayload=false")
            assert st == 200 and block_list["items"]
            block = block_list["items"][0]
            at = block["timestampUs"]
            st, block_payload, _ = server.request(
                f"/history/records?sensorId=sensor-1&dataType=vibration_waveform&startUs={at}&endUs={at + 1}&batchId={block['batchId']}&limit=1")
            assert st == 200 and block_payload["items"][0]["id"] == block["id"]
            assert [ch["name"] for ch in block_payload["items"][0]["channels"]] == ["x", "y", "z"]
            assert all(ch["unit"] == "m/s²" and ch["scale"] > 0 for ch in block_payload["items"][0]["channels"])
            assert len(block_payload["items"][0]["samples"]) >= 1024

            records_url = (f"/history/records?sensorId=sensor-1&startUs={w_start - 60000000}"
                           f"&endUs={w_end + 60000000}&limit=2&includePayload=false")
            st, rec_doc, _ = server.request(records_url)
            assert st == 200 and len(rec_doc["items"]) == 2
            assert rec_doc["hasMore"] is True and rec_doc["nextCursor"]
            st, rec_page2, _ = server.request(
                f"{records_url}&cursor={rec_doc['nextCursor']}")
            assert st == 200 and len(rec_page2["items"]) >= 1
            assert rec_page2["items"][0]["id"] != rec_doc["items"][0]["id"]
            assert rec_doc["snapshot"] == rec_page2["snapshot"]
            cursor = json.loads(base64.urlsafe_b64decode(rec_doc["nextCursor"] + "==="))
            cursor["d"] += 2**32
            oversized = base64.urlsafe_b64encode(json.dumps(cursor).encode()).decode().rstrip("=")
            assert server.request(f"{records_url}&cursor={oversized}")[0] == 400
            assert server.request(
                f"/history/records?sensorId=sensor-1&startUs={w_start - 60000000}&endUs={w_end + 60000000}&cursor=not-base64!")[0] == 400

            event = {
                "id": "http-ev-1", "sensorId": "sensor-1", "dataType": "temp",
                "startUs": w_start - 60000000, "endUs": w_end + 60000000,
                "assessment": "warning", "severity": "warning",
                "eventType": "temp.high", "description": "HTTP event test",
                "source": "http-test", "requestId": "ev-req-1", "actor": "tester",
                "reason": "threshold exceeded"}
            for field in ("assessment", "severity"):
                status, err, _ = server.request("/history/events", "POST", {**event, field: "unknown"})
                assert status == 400 and err["code"] == "invalid_request"
            st, ev_created, _ = server.request("/history/events", "POST", event)
            assert st == 201 and ev_created["event"]["revision"] == 1
            assert ev_created["event"]["assessment"] == ev_created["event"]["severity"] == "warning"
            assert server.request("/history/events/http-ev-1/confirm", "POST", {
                "expectedRevision": 1, "confirmed": "wrong-type",
                "requestId": "ev-req-bad", "actor": "tester", "reason": "bad bool"})[0] == 400
            st, ev_conf, _ = server.request("/history/events/http-ev-1/confirm", "POST", {
                "expectedRevision": 1, "confirmed": True, "note": "confirmed via API",
                "requestId": "ev-req-2", "actor": "tester", "reason": "operator review"})
            assert st == 200 and ev_conf["event"]["confirmed"] is True
            st, ev_rev, _ = server.request("/history/events/http-ev-1/revise", "POST", {
                "expectedRevision": 2, "sensorId": "sensor-1", "dataType": "temp",
                "startUs": w_start - 60000000, "endUs": w_end + 60000000,
                "assessment": "abnormal", "severity": "critical",
                "eventType": "temp.critical", "description": "escalated severity",
                "source": "http-test", "requestId": "ev-req-3", "actor": "tester",
                "reason": "re-evaluated"})
            assert st == 200 and ev_rev["event"]["revision"] == 3 and ev_rev["event"]["confirmed"] is False
            assert ev_rev["event"]["assessment"] == "abnormal" and ev_rev["event"]["severity"] == "critical"
            st, ev_list, _ = server.request(
                f"/history/events?sensorId=sensor-1&startUs={w_start - 60000000}&endUs={w_end + 60000000}")
            assert st == 200 and ev_list["summary"]["active"] == 1 and ev_list["summary"]["unconfirmed"] == 1
            st, ev_evidence, _ = server.request("/history/events/http-ev-1/evidence?limit=1")
            assert st == 200 and "nextCursor" in ev_evidence
            update = {"expectedRevision": 3, "requestId": "ev-req-4", "actor": "tester",
                      "reason": "follow-up", "note": "checked"}
            st, noted, _ = server.request("/history/events/http-ev-1/note", "POST", update)
            assert st == 200 and noted["event"]["action"] == "note"
            assert noted["event"]["previousRevision"] == 3 and noted["event"]["note"] == "checked"
            st, revoked, _ = server.request("/history/events/http-ev-1/revoke", "POST", {
                **update, "expectedRevision": 4, "requestId": "ev-req-5"})
            assert st == 200 and revoked["event"]["revoked"] is True

            assert server.request("/history/slices", "POST", {
                "fileName": "../escape.db", "startUs": w_start - 60000000, "endUs": w_end + 60000000})[0] == 400
            st, slice_doc, _ = server.request("/history/slices", "POST", {
                "fileName": "sensor1-case.db", "sensorId": "sensor-1",
                "startUs": w_start - 60000000, "endUs": w_end + 60000000})
            assert st == 201 and slice_doc["recordsExported"] >= 3
            if hist_status["backupSupported"]:
                st, bkp_doc, _ = server.request("/history/backups", "POST", {"name": "online-bkp-1"})
                assert st == 201 and bkp_doc["verified"] is True
            assert server.request("/history/maintain", "POST", {})[0] == 200
        finally:
            server.close()


if __name__ == "__main__":
    # CTest supplies production first, then the explicitly test-only host.
    run_contract(Path(sys.argv[2]).resolve(), Path(sys.argv[1]).resolve())
