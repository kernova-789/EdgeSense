# 后端测试

在项目根目录：

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 2
ctest --test-dir backend/build --output-on-failure
```

当前共有八项 CTest：

| 测试 | 范围 |
| --- | --- |
| backend_iio | 型号发现/配对、严格数值解析、单位/范围/缺值、逐项特征观察及新鲜度 |
| backend_attributes | 静态 Profile 与统一属性输出、只写/未知入口零读取、缓存和重连、声音解析失败与特征隔离 |
| backend_waveform_capture | 完整声音单批、XYZ 与 XYZS 振动点数、最大振动布局、比例和动态超时、坏批次与清理失败 |
| backend_waveform_operations | 两路线共用队列、路线清理隔离、跨设备并发、幂等、重连及停止回收 |
| backend_acquisition | 实时快照绕过缓存、拒绝临时 Profile、属性支持/未观察/缺失/I/O 失败、设备身份变化、三端点资源会话及路线隔离 |
| backend_architecture | 公共层与型号表的依赖方向、各路线的直接与传递依赖、传感器门面、第三方依赖边界、波形触发与特征只读边界 |
| backend_http | 当前 CLI/HTTP 契约、缓存、坏值/过期/重连、只读拒绝、CORS、静态文件边界及退出 |
| backend_waveform_http | 两路线单批请求、三轴与单声道结果、去重、健康检查及生产入口拒绝虚假字符设备 |

全部输入为主机合成夹具，不访问真实采集硬件。波形测试注入 IIO 设备接口；HTTP 的合成执行器仅链接测试服务，生产程序没有普通文件仿真采集入口。测试生成的 JSON 样例只写入忽略的构建目录。

内存/未定义行为检查可在独立目录配置 `-DEDGESENSE_SANITIZERS=ON`。本轮结构与验证结果见 [采集架构记录](../docs/ACQUISITION_ARCHITECTURE_2026-11-09.md)。
