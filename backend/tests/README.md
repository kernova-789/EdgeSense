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
| backend_sound_capture | 完整声音单批、碎片/多余/缺失记录、序号/时间戳/质量、超时/停止、清理失败及设备替换 |
| backend_sound_operations | 串行、跨设备独立、有限排队、幂等、代次、异常及停止回收 |
| backend_acquisition | 实时快照绕过缓存、拒绝临时 Profile、属性支持/未观察/缺失/I/O 失败、设备身份变化、三端点资源会话及路线隔离 |
| backend_architecture | 公共层直接/间接头文件依赖、业务模块相互隔离、无声音 Evidence、未实现 raw 触发 |
| backend_http | 当前 CLI/HTTP 契约、缓存、坏值/过期/重连、只读拒绝、CORS、静态文件边界及退出 |
| backend_sound_http | 单批请求、队列/去重/代次、公共报告、并列状态、健康检查及生产入口拒绝虚假字符设备 |

全部输入为主机合成夹具，不访问真实采集硬件。声流测试注入 IIO 流或设备接口；HTTP 的合成执行器仅链接测试服务，生产程序没有普通文件仿真采集入口。测试生成的 JSON 样例只写入忽略的构建目录。

公共资源测试使用 feature/raw/sound 三个角色的模拟 Buffer；它没有触发或解码振动采集，不表示 raw 消费者已实现。

内存/未定义行为检查可在独立目录配置 `-DEDGESENSE_SANITIZERS=ON`。本轮结构与验证结果见 [采集架构记录](../docs/ACQUISITION_ARCHITECTURE_2026-11-09.md)。
