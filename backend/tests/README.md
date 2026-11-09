# 后端测试

在项目根目录：

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 2
ctest --test-dir backend/build --output-on-failure
```

`iio/unit.cpp` 覆盖 IIO 标准单位到显示单位、offset 顺序、符号/溢出/缺值、同型号父设备配对、歧义、重编号和停止，也验证 XYZ 位移通道与 XYZS 高低频/运行标志通道互不混入、遥测通道时间保持一致。`api/integration.py` 使用临时 sysfs 符号链接目录和回环 HTTP 验证缓存接口、离线/过期/坏值、只读拒绝、跨域、静态路径边界和 SIGTERM 退出；阶段 1 增加声音映射/状态/能力、缺失与重连、坏声音状态不影响温度和只读请求不改变夹具。

`iio/attributes.cpp` 对应 CTest 的 `backend_attributes`：检查型号属性表互斥、只写入口与未知入口零读取、声音状态严格解析、可选 offset 缺失、会话缓存、30 秒慢速缓存、失败重试、修订变化和同路径设备替换。只写与未知入口使用 FIFO 及 inotify 检查，测试不会向其发送命令。

声音任务测试使用显式注入的设备 I/O 或执行器，与生产设备入口分开：

- `sound/capture.cpp` / `backend_sound_capture`：扫描布局、端序/符号/移位、短读、完整声音批次、坏序号/质量/时间戳、超时/停止、设备更换和停流失败；新版驱动调度状态、振动忙时提交、其他 Buffer 共存、自动声音冲突和配置版本变化。验证固定基准配置保留、连续两次独立单批任务、配置/启用/消费/清理异常下的 RAII 收尾，以及只依赖 IioStream 的独立消费者。
- `sound/operations.cpp` / `backend_sound_operations`：每设备串行与设备间独立、有限排队、请求幂等、旧代次、异常、恢复保护、停止 join，以及任务记录预算不淘汰原请求。
- `api/sound_operations.py` / `backend_sound_http`：声音白名单、修订与代次、跨设备查询隔离、CORS、异步任务、重复请求、完整批次 JSON 和声音健康路线。`api/sound_server.cpp` 仅链接成测试服务注入合成批次；生产服务没有此执行器或普通文件仿真开关，另有用例确认它拒绝虚假的 IIO 字符设备。

声音 HTTP 测试将契约样例输出为构建目录的 `sound-contract-fixture.json`，其中数据为主机合成输入。前端可以校验此输出，不能将它标记为实际声音采集。

整数和浮点数均使用 `std::from_chars` 解析完整文本。浮点测试覆盖普通小数、负数、零和科学计数法；拒绝开头正号、首尾空白、尾随字符、逗号小数、NaN/无穷大、溢出和下溢为零。指数部分的正号（如 `1.25e+3`）仍接受。

测试不会访问或修改真实驱动参数。生成的契约样例位于构建目录 `contract-fixture.json`，是主机合成输入，只用于验证前端结构，不能作为板端实测数据。

可使用 `-DEDGESENSE_SANITIZERS=ON` 在单独构建目录运行地址/未定义行为检查。实际板端映射、串口、低温精度、持续负载、真实中断和掉电恢复仍需另行验证。

阶段 1 的当前执行结果、前端检查和未执行的板端项目见 [交付记录](../../docs/BACKEND_STAGE1_REPORT.md)。
声音触发与收流本轮记录见 [声音开发记录](../../docs/BACKEND_SOUND_REPORT.md)。
新版驱动适配范围与验证见 [2026-11-06 适配记录](sound/DRIVER_COMPATIBILITY_2026-11-06.md)。
后续移除快照回滚、拆分阶段及 RAII 收尾的验证见 [声音会话重构记录](sound/SOUND_CAPTURE_REFACTOR_2026-11-06.md)。
