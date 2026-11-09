# 声音单批会话重构记录

当前架构和契约以 [2026-11-09 采集架构记录](../../docs/ACQUISITION_ARCHITECTURE_2026-11-09.md) 为准；本文保留原阶段方案或验收记录。

依据 [优化方案](../../docs/SOUND_CAPTURE_OPTIMIZATION_PROPOSAL.md)，本次将现有声音单批流程从旧配置快照回滚改为固定基准配置，并一并完成阶段拆分、接口隔离和 RAII 资源管理。修改限定在 backend；采集模式、业务 API、队列容量与自动采集能力均未扩展。

## 配置与资源所有权

前置条件仍为声音 Buffer 未被其他消费者启用。会话写入完整声音布局、length=8192、watermark=1；任务结束后仅停止并确认声音 Buffer，保留这些配置。失败可能留下部分基准配置，下一次会话仍会完整配置，不读取旧值或回滚。

移除七个设置的旧值读取，以及七组恢复写入和回读，共消除原有 21 次设置 I/O。身份、布局、采样参数及驱动质量校验保留；本记录不将系统调用减少换算为未经测量的 RK3588 毫秒收益。

身份在阶段边界复核，配置写入始终锚定 acquire 固定的原目录 fd，避免每个设置写入都重复枚举身份。通道合约使用静态数组，布局核对无需为固定四通道反复构造集合。

资源释放顺序为：触发线程结束并回收 → 写声音 buffer/enable=0 并确认 → 关闭流 → 释放固定目录及协作锁。所有早退和异常路径都由 RAII 执行此顺序。设备被替换时不向替换节点写入；关闭或身份核对失败时保留清理证据，使用 cleanup_required 阻止后续任务。RAII 保证尝试清理并报告失败，不承诺硬件写入必定成功。

## 模块边界

| 文件 | 职责 |
| --- | --- |
| sensor/sound_capture.cpp | 短流程入口；会话准入、固定配置、调度版本复核、质量审计及 RAII 清理 |
| sensor/sound_stream.cpp | 单次触发线程、非阻塞消费、扫描解码、点数/序号/时间戳校验及超时收尾 |
| sensor/sound_device_io.hpp/.cpp | 属性、IIO 流和设备访问三个接口；Linux 实现及 fd 所有权 |
| domain/sound_contract.hpp | 当前 16000 Hz、4096 点、64 包及 Buffer/通道常量 |
| collector/ | 保持每设备队列、幂等、代次及结果发布职责 |

阶段通过 Result/optional<Error> 早退，不再用 CaptureFailure 传播预期错误。异常捕获仅处理意外 I/O/系统异常及 RAII 清理；首个采集错误与清理错误分别保留。

## 当前契约与采集边界

内部删除 saved_settings，将 restore_errors 和 recovery_required 分别改为 cleanup_errors、cleanup_required。JSON 删除 savedSettings，将 restoreErrors/recoveryRequired 分别改为 cleanupErrors/cleanupRequired，清理门禁错误码为 cleanup_required。不保留旧字段、空占位或别名；调用方按当前契约适配。没有新增业务端点或采集功能。

仍要求一批恰好 4096 个 s32 计数、16000 Hz、64 包顺序、正且非递减的 IIO 时间戳、无驱动质量错误、captures 恰好增加一次及确认停流。自动声音与手动单批共享流的冲突检查保留；不临时修改驱动模式、路线开关或振动窗口。

## 验证

使用独立构建目录 backend/build/sound-refactor。测试覆盖原有六项主机回归，并补充：固定基准保留与无回滚写入、两次独立单批、部分 acquire 失败、配置异常、启用时 EINTR、收流异常、清理异常、主错误与清理错误共存、触发中停止、独立流接口、当前 JSON 字段及旧字段缺席检查。

Debug 构建及 CTest 六项全部通过；独立 backend/build/sound-refactor-asan 构建启用 ASan/UBSan，六项 CTest 也全部通过。旧命名/字段扫描与修改范围检查通过，本轮没有改变 backend 以外的既有文件。没有部署或访问真实采集硬件，不能据此声称板端性能或通信稳定性已经验收。

最终声音采集回归连续重复 20 次全部通过，覆盖异常收尾和空读/触发完成的并发用例。git diff --check 及新增文件格式检查通过。
