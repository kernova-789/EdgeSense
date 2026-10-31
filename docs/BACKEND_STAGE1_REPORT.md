# 后端阶段 1 交付记录

日期：2026-10-30。对应 [后续计划阶段 1](BACKEND_NEXT_STAGE_PLAN.md#6-阶段-1型号属性描述和能力协商)。范围为属性、只读声音状态与前端能力门禁，后续 IIO buffer、设备任务和采集触发尚未实施。

## 完成范围

- 增加 `AttributeSpec` 和按型号组织的属性表。复用公共规则，XYZ/XYZS 的专有属性分开，通道描述继续使用 `Channel`。
- `AttributeReader` 只读取有限清单，单轮去重。状态和测量每轮读取；静态能力与扫描类型按设备身份缓存；可能访问串口的成功读回每 30 秒刷新。失败下一轮重试，缓存不刷新原读取时间。
- Collector 为每只传感器持有独立属性缓存。型号、父路径、角色路径/目录身份、配置修订变化，以及发现或选择失败使旧缓存失效。
- 只写采集/固件入口只检查存在性，不打开或读取。支持但缺失、型号不支持、读回失败分别保存在属性能力中。
- XYZS 增加声音映射、采样率、固定点数和八字段声音状态。格式错误保留原文与局部错误；温度等独立观察继续。XYZ 明确不支持声音，XYZS 缺少声音角色保留型号支持并报告设备缺失。
- 快照/遥测新增服务能力和实例能力。前端类型、校验器、调用入口和按钮按能力限制尚未开放的操作；演示模式保留原行为。最新单值单独展示，不拼成特征历史。

主要代码入口：[`attributes.cpp`](../backend/sensor/attributes.cpp)、[`attribute_reader.cpp`](../backend/sensor/attribute_reader.cpp)、[`sensor.cpp`](../backend/sensor/sensor.cpp)、[`collector.cpp`](../backend/collector/collector.cpp)、[`serialization.cpp`](../backend/api/serialization.cpp)、[`capabilities.ts`](../frontend/src/capabilities.ts)、[`SoundStatusPanel.vue`](../frontend/src/components/SoundStatusPanel.vue)。字段说明见 [API.md](API.md)。

## 当前接口边界

`serviceCapabilities.readOnly=true`，配置、学习、历史、远程协助、IIO 写入、声音/振动采集、固件升级与监测操作均未开放。修改请求继续返回 501，不新增成功任务。

遥测保留 `attributes`、`latestValues`、`coherent:false`、`features:[]` 和 `rawBatch:null`，新增 `attributeCapabilities`、`deviceCapabilities`、`serviceCapabilities`、`mapping.soundDevice/soundName` 与可空 `soundStatus`。没有声音批次数组，没有打开字符设备或修改 sysfs，也没有修改驱动。

声音原始数据仍是未标定计数，状态计数不证明某批完整；总览 `sound` 保持 null。配置期望值与属性读回分开，`configurationConfirmed` 保持 false。

## 验证记录

在项目根目录执行：

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 2
ctest --test-dir backend/build --output-on-failure
npm --prefix frontend test
npm --prefix frontend run build
git diff --check
```

| 项目 | 当前记录 |
| --- | --- |
| 修改前主机只读回归 | `backend_iio`、`backend_http` 2/2 通过 |
| 阶段 1 后端构建/CTest | GCC 13.3 Debug 构建通过；`/tmp/edgesense-stage1-build` 中 `backend_iio`、`backend_attributes`、`backend_http` 3/3 通过（1.53 秒） |
| ASan/UBSan | `/tmp/edgesense-stage1-asan` Debug 构建通过；开启泄漏与错误即停检查，CTest 3/3 通过（5.90 秒），无诊断输出 |
| 前端单元测试/构建 | 单元测试 159/159 通过；TypeScript 检查与 Vite 构建通过 |
| 实际后端响应校验 | 主机夹具服务生成的 snapshot 与两份 telemetry 通过前端校验，包括最新值和声音状态 |
| Chromium HTTP 页面检查 | 只读专项 2/2 通过：声音 16000 Hz/4096 点状态、当前值、操作禁用与零写请求 |
| 演示触屏回归 | 既有 mock 触屏冒烟 1/1 通过，测试连接入口仍可使用 |
| 文本差异检查 | `git diff --check` 通过；修改文档的 84 个本地链接存在性检查通过 |
| ARM64 交叉构建 | 未执行 |
| RK3588 实机只读验收 | 未执行 |
| 真实声音触发/收流/通信稳定性 | 未执行，本阶段未开放 |

前端检查使用下载到 `/tmp` 的官方 Node 22.23.4（校验和已验证），未修改系统运行时。HTTP 模式页面检查使用 `VITE_DATA_SOURCE=http`，由 Playwright 拦截 API 请求并返回后端主机夹具生成的 JSON，验证页面与接口契约，不代表板端联调。Playwright 配置允许复用已有开发服务器，运行前需停止旧的 mock 服务器，确保服务器使用本次环境。

专项页面检查可在 `frontend/` 目录运行：

```bash
VITE_DATA_SOURCE=http EDGESENSE_STAGE1_CONTRACT=/tmp/edgesense-stage1-build/contract-fixture.json npm run test:e2e -- tests/e2e/backend-readonly.spec.ts
```

其中 fixture 路径为本次后端测试产物；换用其他构建目录时一并调整。

基础测试完成 106 项检查，阶段 1 属性测试完成 997 项检查。主机属性测试使用临时 sysfs 夹具，覆盖型号清单、只写与未知入口零读取、状态坏值隔离、可选 offset、读取频率、失败恢复、修订与设备替换。HTTP 集成覆盖声音映射和能力、坏声音状态、移除/重新发现，以及只读拒绝不改变夹具。合成读数与回环 HTTP 仅作为用户态验证。

## 下一步

本轮到阶段 1 为止。阶段 2 从独立扫描布局解析开始，使用合成字节验证端序、符号、移位、对齐和短读；尚不开放采集命令。开发板应另行补充 `--discover`、`--once`、双设备配对、真实属性支持与只读声音状态的验收记录。
