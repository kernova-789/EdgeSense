#!/usr/bin/env python3
"""Read-only backend contract/failure tests using a temporary sysfs fixture."""

import json
import os
from pathlib import Path
import re
import select
import signal
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request


# 先写临时文件再替换，避免采集线程读到只写了一半的测试内容。
def write(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".new")
    temporary.write_text(str(value) + "\n", encoding="utf-8")
    temporary.replace(path)


# 用普通目录和符号链接模拟 IIO；仅特征设备提供单值属性。
def create_iio_device(root, parent, number, role=""):
    path = root / "physical" / parent / f"iio:device{number}"
    write(path / "name", "ssf_mems_xyzs" + role)
    (root / "iio").mkdir(exist_ok=True)
    (root / "iio" / path.name).symlink_to(path, target_is_directory=True)
    if not role:
        for name, value in {
            "sensor_online": 1, "sensor_sample_age_ms": 0,
            "sensor_acquisition_mode": "feature",
            "sensor_acquisition_status": "connection=ready route=feature busy=0 manual_active=0 manual_pending=0 idle_reason=interval requested_mode=feature applied_mode=feature config_version=1 applied_config_version=1 config_pending=0 feature_valid=1",
            "in_temp_raw": 2500,
            "in_temp_scale": 10, "in_accel_x_rms_raw": 100,
            "in_accel_x_rms_scale": 0.0980665,
            "in_velocity_x_rms_raw": 25, "in_velocity_x_rms_scale": 0.00001,
            "in_count0_sound_rms_db_raw": 4500,
            "in_count0_sound_rms_db_scale": 0.01,
        }.items():
            write(path / name, value)
    return path


def main():
    # CTest 传入已构建的服务程序路径；所有设备输入均来自临时夹具。
    binary = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="edgesense-http-tests-") as folder:
        root = Path(folder)
        first = create_iio_device(root, "serial0-0", 9)
        second = create_iio_device(root, "serial1-0", 1)
        create_iio_device(root, "serial0-0", 40, "_raw")
        create_iio_device(root, "serial1-0", 4, "_raw")
        sound = create_iio_device(root, "serial0-0", 63, "_sound")
        sound_status = (
            "active_id=0 id=2 source=2 expected_samples=4096 published_samples=4096 sampling_rate_millihz=16000000 packets=64 sequence_gaps=0 crc_errors=0 frame_errors=0 ignored_bytes=0 elapsed_ms=40 error=0"
        )
        write(sound / "sampling_frequency", 16000)
        write(sound / "sound_batch_samples", 4096)
        write(sound / "sound_capture_status", sound_status)
        # 只写触发入口不能被读取或伪造为成功的属性读回。
        os.mkfifo(first / "sensor_sound_capture", 0o200)
        os.mkfifo(first / "sensor_raw_capture", 0o200)
        write(second / "in_temp_raw", -500)
        write(root / "web/index.html", "<!doctype html><title>Fixture only</title>")
        write(root / "web/assets/app.js", "console.log('fixture');")
        write(root / "outside.txt", "must not be served")
        (root / "web/escape.txt").symlink_to(root / "outside.txt")
        # port=0 让系统选择端口，避免测试与其他服务争用固定端口。
        config = {
            "schemaVersion": 1, "iioRoot": str(root / "iio"),
            "host": "127.0.0.1", "port": 0, "pollIntervalMs": 100,
            "staleAfterMs": 1000, "webRoot": str(root / "web"),
            "corsOrigins": ["http://localhost:5173"],
            "sensors": [
                {"id": "sensor-1", "name": "测点一", "port": "RS485-1", "model": "xyzs", "parent": "serial0-0"},
                {"id": "sensor-2", "name": "测点二", "port": "RS485-2", "model": "xyzs", "parent": "serial1-0"},
            ],
        }
        config_path = root / "config.json"
        write(config_path, json.dumps(config, ensure_ascii=False))
        # 先验证命令行发现和 --once，再启动常驻 HTTP 进程。
        discovered = subprocess.run([str(binary), "--discover", "--iio-root", str(root / "iio")],
                                    capture_output=True, text=True, timeout=5, check=True)
        mappings = json.loads(discovered.stdout)
        assert len(mappings) == 2 and mappings[0]["parent"] != mappings[1]["parent"]
        once = subprocess.run([str(binary), "--config", str(config_path), "--once"],
                              capture_output=True, text=True, timeout=5, check=True)
        initial = json.loads(once.stdout)
        assert initial["snapshot"]["sensors"][0]["feature"]["values"]["temp"]["value"] == 25
        assert initial["snapshot"]["sensors"][1]["feature"]["values"]["temp"]["value"] == -5
        assert initial["telemetry"][0]["feature"]["values"]["velocity_x_rms"]["iioUnit"] == "m/s"
        assert initial["telemetry"][0]["feature"]["values"]["velocity_x_rms"]["value"] == 0.25
        assert initial["telemetry"][0]["mapping"]["soundDevice"] == str(sound)
        assert initial["telemetry"][1]["mapping"]["soundDevice"] is None
        assert "desiredConfiguration" not in initial["telemetry"][0]
        acquisition_status = first / "sensor_acquisition_status"
        original_status = acquisition_status.read_text(encoding="utf-8").strip()
        for mode in ("raw", "sound", "off"):
            write(acquisition_status, original_status.replace("requested_mode=feature", f"requested_mode={mode}")
                  .replace("applied_mode=feature", f"applied_mode={mode}").replace("feature_valid=1", "feature_valid=0"))
            observed = subprocess.run([str(binary), "--config", str(config_path), "--once"],
                                      capture_output=True, text=True, timeout=5, check=True)
            assert not json.loads(observed.stdout)["telemetry"][0]["feature"]["fresh"]
        write(first / "sensor_online", 0)
        offline = subprocess.run([str(binary), "--config", str(config_path), "--once"],
                                 capture_output=True, text=True, timeout=5)
        assert offline.returncode == 1 and json.loads(offline.stdout)["telemetry"][0]["online"] is False
        write(first / "sensor_online", 1)
        write(acquisition_status, original_status)
        # 契约样例只保留在忽略的构建目录，不能当作真实传感器测量。
        (binary.parent / "contract-fixture.json").write_text(json.dumps(initial), encoding="utf-8")

        # 保存夹具原文，稍后比较，检查只读服务没有修改设备属性。
        before = {str(path): path.read_bytes() for path in (root / "physical").rglob("*") if path.is_file()}
        process = subprocess.Popen([str(binary), "--config", str(config_path)],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            # 等待 stdout 可读后解析监听端口，超时即失败。
            readable, _, _ = select.select([process.stdout], [], [], 5)
            assert readable, "server did not announce listener"
            line = process.stdout.readline()
            match = re.search(r"http://127\.0\.0\.1:(\d+)", line)
            assert match, line
            base = f"http://127.0.0.1:{match.group(1)}"

            # HTTP 4xx/5xx 也作为响应返回，便于断言预期错误码和内容。
            def request(path, method="GET", headers=None, body=None):
                req = urllib.request.Request(base + path, data=body, method=method, headers=headers or {})
                try:
                    response = urllib.request.urlopen(req, timeout=3)
                except urllib.error.HTTPError as error:
                    response = error
                with response:
                    payload = response.read()
                    kind = response.headers.get("Content-Type", "")
                    value = json.loads(payload) if "application/json" in kind else payload.decode()
                    return response.status, value, response.headers

            # 采集异步更新，用单调时钟限定轮询期限，等待实际条件成立。
            def wait_for(path, predicate):
                deadline = time.monotonic() + 5
                while time.monotonic() < deadline:
                    status, value, headers = request(path)
                    if predicate(status, value):
                        return value
                    time.sleep(0.05)
                raise AssertionError(f"condition not reached: {path}, last={value}")

            # 缓存契约：值、单位、未知能力、错误和未实现接口的响应。
            ready = wait_for("/api/v1/health/ready", lambda status, _: status == 200)
            assert ready["readySensors"] == 2
            status, snapshot, _ = request("/api/v1/snapshot")
            assert status == 200 and "jointAvailable" not in snapshot
            assert snapshot["sensors"][0]["feature"]["values"]["accel_x_rms"]["unit"] == "m/s²"
            assert snapshot["sensors"][0]["feature"]["values"]["count0_sound_rms_db"]["value"] is None
            assert "rawResult" not in snapshot["sensors"][0]
            status, telemetry, _ = request("/api/v1/sensors/sensor-1/telemetry")
            assert status == 200 and telemetry["model"] == "xyzs"
            assert "rawBatch" not in telemetry and "features" not in telemetry
            assert telemetry["feature"]["coherent"] is False
            assert telemetry["feature"]["values"]["count0_sound_rms_db"]["error"]["code"] == "unit_unconfirmed"
            for capabilities in [snapshot["serviceCapabilities"], telemetry["serviceCapabilities"]]:
                assert capabilities["readOnly"] is True
                for capability in ["configuration", "soundCapture", "rawCapture", "firmwareUpdate"]:
                    assert capabilities[capability] is False, capability
            assert telemetry["deviceCapabilities"]["soundCapture"]["supported"] is True
            assert telemetry["deviceCapabilities"]["soundCapture"]["available"] is False
            assert telemetry["deviceCapabilities"]["soundCapture"]["reason"]
            assert telemetry["sound"]["status"] == {
                "activeId": "0", "id": "2", "source": 2, "expectedSamples": 4096,
                "publishedSamples": 4096, "samplingRateMillihz": 16000000, "packets": 64,
                "sequenceGaps": 0, "crcErrors": 0, "ignoredBytes": 0,
                "frameErrors": 0, "elapsedMs": 40, "error": 0,
            }
            assert telemetry["attributes"]["sound/sampling_frequency"]["value"] == "16000"
            assert telemetry["attributes"]["sound/sound_batch_samples"]["value"] == "4096"
            assert "attributeCapabilities" not in telemetry
            sound_metadata = telemetry["attributes"]["sound/sound_capture_status"]
            assert sound_metadata["supported"] is True and sound_metadata["present"] is True
            assert sound_metadata["access"] == "read" and sound_metadata["readPolicy"] == "periodic"
            for trigger in ["feature/sensor_sound_capture", "feature/sensor_raw_capture"]:
                assert telemetry["attributes"][trigger]["value"] is None, "write-only trigger was read"
                assert telemetry["attributes"][trigger]["at"] is None, "probe reported a read timestamp"
                assert telemetry["attributes"][trigger]["access"] == "write"
                assert telemetry["attributes"][trigger]["readPolicy"] == "never"
            assert request("/api/v1/sensors/other/telemetry")[0] == 404
            assert request("/api/v1/does-not-exist", headers={"Accept": "text/html"})[0] == 404
            # 写接口拒绝执行；跨域来源必须匹配配置。
            status, denied, _ = request("/api/v1/sensors/sensor-1/iio/operations", "POST",
                                        {"Content-Type": "application/json"}, b'{"key":"../../anything","value":"1"}')
            assert status == 501 and denied["code"] == "read_only"
            assert request("/api/v1/learning", "POST", body=b"{}")[0] == 501
            assert request("/api/v1/snapshot", headers={"Origin": "http://untrusted.example"})[0] == 403
            status, _, headers = request("/api/v1/snapshot", headers={"Origin": "http://localhost:5173"})
            assert status == 200 and headers["Access-Control-Allow-Origin"] == "http://localhost:5173"
            assert request("/api/v1/snapshot", "OPTIONS", {"Origin": "http://localhost:5173", "Access-Control-Request-Method": "GET"})[0] == 204
            assert request("/api/v1/snapshot", "OPTIONS", {"Origin": "http://localhost:5173", "Access-Control-Request-Method": "POST"})[0] == 501
            # 静态文件与 SPA 回退可用，路径穿越和越界符号链接不可用。
            assert request("/", headers={"Accept": "text/html"})[0] == 200
            assert request("/sensors/sensor-1", headers={"Accept": "text/html"})[0] == 200
            assert request("/assets/app.js")[0] == 200
            assert request("/escape.txt")[0] == 404
            assert request("/../outside.txt")[0] == 404
            assert request("/.hidden")[0] == 404
            assert request("/assets/missing.js")[0] == 404
            assert before == {str(path): path.read_bytes() for path in (root / "physical").rglob("*") if path.is_file()}, "service mutated IIO attributes"

            # 声音状态独立校验：坏文本不能成为假零，也不能使正常温度读数丢失。
            write(sound / "sound_capture_status", "active=0 packets=64 error=not-an-integer")
            invalid_sound = wait_for(
                "/api/v1/sensors/sensor-1/telemetry",
                lambda _, value: value.get("sound", {}).get("status") is None and
                bool(value["attributes"]["sound/sound_capture_status"].get("error")),
            )
            assert invalid_sound["feature"]["values"]["temp"]["value"] == 25
            assert request("/api/v1/health/ready")[0] == 200
            write(sound / "sound_capture_status", sound_status)
            wait_for("/api/v1/sensors/sensor-1/telemetry",
                     lambda _, value: (value.get("sound", {}).get("status") or {}).get("id") == "2")

            # 节点消失与型号不支持不同；恢复后重新建立声音角色映射。
            sound_link = root / "iio" / sound.name
            sound_link.unlink()
            missing_sound = wait_for(
                "/api/v1/sensors/sensor-1/telemetry",
                lambda _, value: value["mapping"]["soundDevice"] is None,
            )
            assert missing_sound["deviceCapabilities"]["soundCapture"]["supported"] is True
            assert missing_sound["deviceCapabilities"]["soundCapture"]["available"] is False
            assert missing_sound["sound"]["status"] is None
            assert missing_sound["feature"]["values"]["temp"]["value"] == 25
            sound_link.symlink_to(sound, target_is_directory=True)
            wait_for("/api/v1/sensors/sensor-1/telemetry",
                     lambda _, value: value["mapping"]["soundDevice"] == str(sound))

            # 改变第一只设备的输入，检查坏值、零值、过期和另一只设备隔离。
            write(first / "in_temp_raw", "broken")
            wait_for("/api/v1/snapshot", lambda _, value: value["sensors"][0]["feature"]["values"]["temp"]["value"] is None)
            write(first / "in_temp_raw", 0)
            wait_for("/api/v1/snapshot", lambda _, value: value["sensors"][0]["feature"]["values"]["temp"]["value"] == 0)
            write(first / "sensor_sample_age_ms", 60000)
            stale = wait_for("/api/v1/snapshot", lambda _, value: value["sensors"][0]["feature"]["values"]["temp"]["value"] is None)
            assert stale["sensors"][1]["feature"]["values"]["temp"]["value"] == -5
            assert request("/api/v1/health/ready")[0] == 503
            assert request("/api/v1/health/live")[0] == 200
            write(first / "sensor_sample_age_ms", 0)
            # 移除后以新 IIO 编号重连，稳定 sensorId 和父设备映射保持对应。
            (root / "iio" / first.name).unlink()
            wait_for("/api/v1/sensors/sensor-1/telemetry", lambda _, value: (value.get("error") or {}).get("code") == "missing_feature_device")
            replacement = create_iio_device(root, "serial0-0", 77)
            rebound = wait_for("/api/v1/sensors/sensor-1/telemetry", lambda _, value: str(replacement) == (value.get("mapping") or {}).get("featureDevice"))
            assert rebound["id"] == "sensor-1"
            assert request("/api/v1/snapshot")[1]["sensors"][1]["feature"]["values"]["temp"]["value"] == -5
            # 检查正常信号退出；finally 保证断言失败时也不会遗留服务进程。
            process.send_signal(signal.SIGTERM)
            out, err = process.communicate(timeout=5)
            assert process.returncode == 0, err
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate(timeout=5)

        # 重复传感器配置必须在启动阶段失败。
        invalid = dict(config)
        invalid["sensors"] = [config["sensors"][0], config["sensors"][0]]
        write(config_path, json.dumps(invalid))
        result = subprocess.run([str(binary), "--config", str(config_path), "--once"],
                                capture_output=True, timeout=5)
        assert result.returncode != 0, "duplicate configuration accepted"
        invalid["sensors"] = [{**config["sensors"][0], "sampleRate": 5333.4}]
        write(config_path, json.dumps(invalid))
        result = subprocess.run([str(binary), "--config", str(config_path), "--once"],
                                capture_output=True, text=True, timeout=5)
        assert result.returncode == 1 and "sampleRate" in result.stderr, "ignored hardware setting accepted"
        print("HTTP/CLI, units, read-only, stale/null, parent mapping, reconnect, CORS, static boundaries, shutdown: PASS (host fixture only)")


if __name__ == "__main__":
    main()
