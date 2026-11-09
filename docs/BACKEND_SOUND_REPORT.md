# 声音触发与 IIO buffer 收流开发记录

本文件记录 2026-10-30/31 的旧版驱动适配。2026-11-06 已移除临时切换模式和等待振动空闲的绕行，当前实现及验证见 [新版驱动适配记录](../backend/tests/sound/DRIVER_COMPATIBILITY_2026-11-06.md)。以下原始验收结果不作为新版驱动的实机证据。

实施日期：2026-10-30；最终主机验证：2026-10-31。依据 [后续开发计划](BACKEND_NEXT_STAGE_PLAN.md) 阶段 2～4，本轮实现 XYZS 的单次声音触发、缓冲读取、校验和前端展示。本记录在实施前建立，以下区分代码交付、主机验证和仍未执行的板端验收。

## 实施范围

- 解析 IIO `scan_elements` 的 `_en`、`_index`、`_type`，按实际布局解码整数扫描记录，不依赖声音记录的固定偏移。
- 使用受控的声音会话保存/恢复模式、扫描开关、buffer length/watermark/enable；先检查外部 buffer 占用，持有同一物理设备的协作锁。
- 核对 sysfs 身份和字符设备主次设备号，使用非阻塞读取与有限等待；同步触发写和持续收流并行，触发不因超时或 EINTR 自动重发。
- 每只设备独立串行任务；校验配置修订和设备代次，有限排队，同一请求标识返回原任务。
- 仅开放 `feature/sensor_sound_capture=1`。普通配置、原始振动触发、固件升级、训练和远程操作继续关闭。
- 声音批次必须满足 4096 点、16000 Hz、逐点包号/包内位置、s32 值、非递减正时间戳和驱动质量状态；数据与恢复均成功后才发布。
- 前端提供单次采集、任务查询、声音计数波形/幅值谱和完整数据导出，声音批次独立于特征的新鲜度。

声音数据是未标定计数，不能当作 Pa 或 dB SPL。没有新增连续录音、声音自动循环、振动批次或特征历史。

扫描解码基础支持标量整数及不同端序、存储位和移位，拒绝不支持的重复类型；实际字符设备消费者本轮仅接入 sound，feature/raw 消费仍留在后续阶段。

主要入口：[扫描解码](../backend/sensor/iio_scan.cpp)、[声音会话](../backend/sensor/sound_capture.cpp)、[任务队列](../backend/collector/sound_operations.cpp)、[Collector](../backend/collector/collector.cpp)、[HTTP](../backend/api/server.cpp)、[声音面板](../frontend/src/components/SoundCapturePanel.vue)。具体字段见 [API](API.md#xyzs-声音单批任务)。

## 启用与数据边界

配置顶层 `enableSoundCapture` 默认 `false`，原只读配置保持有效。在本机配置设为 `true` 并重启服务后，服务只开放 `feature/sensor_sound_capture=1`，前端还需满足型号和实例能力。服务返回 `readOnly=false` 不表示配置、振动或固件写入已开放。

请求携带当前配置修订、设备代次与稳定的 `clientRequestId`。每设备最多一项执行、一项等待；终态记录在本进程中最多 1024 项，达到预算后拒绝新任务，不通过淘汰幂等记录导致旧触发再次执行。服务仅缓存最近一批完整声音，快照不携带样本数组，旧任务查询不会借用另一批作为自己的结果。

只有恢复成功后才发布不可变声音批次；完成时间与 IIO 纳秒时间戳分别保存，纳秒使用 JSON 字符串。声音可显示性与特征新鲜度独立；健康检查分别识别新鲜特征、有效期内的声音任务和新鲜完整声音，超时收尾或恢复未确认则不能就绪。前端支持冻结、波形/幅值谱以及保留全样本的 JSON/CSV 导出，修订或设备代次变化后清理不兼容的冻结数据。

## 失败与生命周期约定

设备被替换后不向替代实例恢复旧配置。恢复失败单独记录并阻止冲突操作；损坏数据不补零、不截断凑成成功批次。网页取消和 HTTP 超时不会重发采集。进程停止等待在途触发返回及必要收流和恢复，不承诺能够用线程标志取消阻塞的内核调用。

## 验证记录

| 检查 | 状态 |
| --- | --- |
| 后端 Debug 构建与 CTest | `/tmp/edgesense-sound-build` 最终构建通过；6/6 通过（6.44 秒） |
| 扫描布局与声音会话主机注入测试 | `backend_sound_capture` 通过，61 项检查；包含恢复失败、未知时钟、前后布局变化和伪字符设备拒绝 |
| 任务队列与 HTTP 边界主机测试 | `backend_sound_operations` 2086 项检查；`backend_sound_http` 通过，覆盖独立声音健康路线与生产设备入口拒绝仿真文件 |
| 原有只读基线 | `backend_iio` 106 项、`backend_attributes` 997 项及 `backend_http` 均通过 |
| 前端类型、单元、构建 | 单元测试 181/181 通过；TypeScript 与 Vite 生产构建通过 |
| Chromium 页面检查 | 声音专项 4/4 与默认只读回归 2/2 通过，共 6/6；覆盖波形/幅值谱/完整 CSV、POST 响应丢失不自动重发、原请求恢复查询、冻结/设备切换和 409 明确未受理 |
| 后端实际声音 JSON 的前端校验 | 后端主机测试生成的 snapshot 与三份 telemetry 均通过前端校验；4096 个样本保留 s32 极值，纳秒字符串 `900000000000000001` 未丢失精度 |
| ASan/UBSan | 空目录 `/tmp/edgesense-sound-asan-final` 构建通过；启用 `detect_leaks=1:halt_on_error=1` 与 `UBSAN_OPTIONS=halt_on_error=1`，CTest 6/6 通过，无诊断输出 |
| 文本/文档检查 | `git diff --check` 通过；7 份修改文档中的 96 个本地链接存在性检查通过 |
| ARM64 交叉构建 | 未执行 |
| RK3588 单只/多只实机采集 | 未执行 |
| 真实通信稳定性 | 未执行 |

主机夹具验证用户态逻辑，不证明真实 IIO 节点行为、驱动部署版本或物理通信稳定性。后续板端验收应保留每批原始扫描、解码值、同步触发结果、前后驱动状态及恢复结果。

验证期间曾在头文件修改尚未结束时进行增量构建，导致目标文件混用 752/760 字节的 `Observation` 布局。最终停止源码修改，从空目录重新构建并完成上述 sanitizer 检查；后续修改公共结构后应完整结束构建再检查。

浏览器专项使用 `VITE_DATA_SOURCE=http`，由 Playwright 返回后端基线夹具和合成任务/声音批次，验证页面契约而非实际设备。测试临时使用 `/tmp` 中校验过官方摘要的 Node 22.23.4；未改系统运行时。声音 HTTP 测试另生成 `sound-contract-fixture.json`，供前端直接校验新后端响应字段。

复现主机检查：

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 2
ctest --test-dir backend/build --output-on-failure
npm --prefix frontend test
npm --prefix frontend run build
```

地址/未定义行为检查使用独立构建目录并加 `-DEDGESENSE_SANITIZERS=ON`。声音 API 测试另建 `edgesense_sound_test_server` 注入合成执行器，生产程序没有仿真执行开关；同一测试也检查生产程序拒绝普通文件构造的虚假 IIO 设备。

浏览器专项在 `frontend/` 中执行（先停止已运行的 mock 开发服务器）：

```bash
VITE_DATA_SOURCE=http EDGESENSE_SOUND_CONTRACT=../backend/build/sound-contract-fixture.json EDGESENSE_STAGE1_CONTRACT=../backend/build/contract-fixture.json npm run test:e2e -- tests/e2e/sound-capture.spec.ts tests/e2e/backend-readonly.spec.ts
```

先运行后端 CTest 生成这两份夹具，换用其他构建目录时调整路径。本轮生产构建和浏览器回归结束后没有保留测试服务器。
