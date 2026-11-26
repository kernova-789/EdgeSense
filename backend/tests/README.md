# 后端测试

在项目根目录：

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 4
ctest --test-dir backend/build --output-on-failure
```

当前共有九项 CTest：

| 测试 | 范围 |
| --- | --- |
| backend_iio | 型号发现/配对、严格数值解析、单位/范围/缺值、逐项特征观察及新鲜度 |
| backend_attributes | 静态 Profile 与统一属性输出、只写/未知入口零读取、缓存和重连、声音解析失败与特征隔离 |
| backend_waveform_capture | 声音与振动单批、连续自动波形流与同流手动复用、波形历史解析、单次特征刷新、19 项驱动配置顺序约束与波特率重连、坏批次与清理失败 |
| backend_waveform_operations | 五种模式运行状态、自动双流启停与时钟修改暂停恢复、手动采集叠加、组合配置幂等、路线清理隔离与停止回收 |
| backend_acquisition | 实时快照绕过缓存、拒绝临时 Profile、属性支持/未观察/缺失/I/O 失败、设备身份变化、三端点资源会话及路线隔离 |
| backend_storage | Replay 标量与三轴/声音波形映射、`SignalView` 解码与工程标定、特征去重入库、多通道抽稀绘图、事件生命周期、v3 切片离线打开与在线备份验证 |
| backend_architecture | `sensor/` 五子目录分类约束、`sensor`/`storage`/`collector`/`api` 单向依赖边界、平级子模块隔离、第三方头边界与 OTA 留白守卫 |
| backend_http | 当前 CLI/HTTP 契约、缓存、坏值/过期/重连、只读拒绝、CORS、静态文件边界及退出 |
| backend_waveform_http | 五种采集模式与三种手动采集、组合 `settings` 配置、自动收流与手动刷新、Replay `/api/v1/history/*` 全链路接口、OTA 501 拒绝及生产入口拒绝虚假字符设备 |

全部输入为主机合成夹具，不访问真实采集硬件。内存/未定义行为检查可在独立目录配置 `-DEDGESENSE_SANITIZERS=ON`（自动向子工程 `EdgeSense Replay` 传递 Sanitizer 选项）。结构与验证记录见 [采集架构记录](../docs/ACQUISITION_ARCHITECTURE_2026-11-09.md)。
