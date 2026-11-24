# 采集架构重构

初稿日期为 2026-11-09。当前接口以工作区内的 mems_driver 源码为依据。

## 2026-11-24 振动与声音单批

当前接口以相邻 `mems_driver` 的 `58f67b0` 源码为依据。驱动新增了特征缓存有效标记，以及波形扫描中的批次 ID 和来源字段。

- `edgesense_core` 承担基础类型、IIO、型号表、采集及每设备运行状态。`edgesense_api` 处理配置文件和 HTTP。
- `sensor/sensor.hpp` 提供设备操作接口，`sensor/catalog.hpp` 提供静态型号查询。驱动访问、属性观察和 `IioSession` 分别管理 I/O 原语、读回策略和端点采集顺序。
- 每台设备的周期线程只访问内核状态和缓存。任务线程串行执行波形任务及实际发串口请求的控制属性读回。控制属性在设备上线后立即刷新，整轮失败时保留上次快照和本轮错误。Collector 管理任务、设备代次和缓存，计算两条波形路线的受理能力与服务就绪。
- 特征观察使用驱动 `feature_valid` 和样本年龄。波形批次使用 64 位驱动 ID，且要求所有扫描记录的 `source` 为手动采集。`off` 配置模式允许符合条件的手动波形任务。
- 同一个波形引擎处理振动和声音的状态解析、手动准入、同步触发与并发收流、包序及完成验收。型号目录管理驱动节点和扫描布局，参数模块管理三轴比例、点数、速率和各路线的超时。
- 同一设备的串行任务队列管理两条路线，清理状态和最新批次按路线独立保存。振动和声音共用波形元数据，载荷分别是三轴 int16 计数与 scale、单声道 int32 计数。以后的 Replay 适配可从完整批次取得样本、速率与来源时钟。

以下为 11 月 9 日的实现与验证记录。

## 实施目标

- 特征观察与声音单批采集是并列业务模块。设备发现、属性访问、驱动状态、IIO 布局和资源所有权进入公共层。
- 通用属性读取器仅依赖属性快照与型号描述，不持有业务 Observation，不解释声音状态。
- 删除 SoundCaptureEvidence。公共 OperationReport/OperationContext 记录实际操作阶段、驱动状态快照和错误；路线专有计数、样本和质量留在各自模块。
- 底层 IIO 访问以 feature/raw/sound 端点选择资源，未来振动消费者可以复用；本次不实现其业务逻辑。
- 服务输出直接表达设备、驱动状态及并列路线结果，移除为旧前端保留的模式限制和未实现业务占位。

## 验收

检查公共层没有声音业务依赖；特征失败不使声音状态失效；声音采集不修改其他路线配置；驱动状态支持实际四种模式和 none 路线；缓存与实时快照读取边界明确；操作记录按设备/操作独立持有。

源码冻结后重新执行了 Debug 和 ASan/UBSan 的完整构建，两套环境的八项 CTest 均通过；本次不部署、不进行板端采集验收。

## 最终模块与依赖

```text
domain/types.hpp                 Error/Result、配置、端点、属性读回等公共类型
domain/acquisition.hpp           完整驱动状态及带读回时间的快照
domain/operation.hpp             公共阶段、前后快照、主错误和清理报告
domain/feature.hpp               特征测量与观察结果
domain/sound.hpp                 声音状态、完整批次与路线状态
domain/observation.hpp           设备组合边界，并列聚合各路线
sensor/iio/                     文本/属性/缓存、状态解析、布局、端点 I/O 和 RAII 资源
sensor/feature/                 特征缓存观察、通道和单位换算
sensor/sound/                   声音状态解析、准入、定长采集和收流
sensor/models/                  型号驱动接口描述
sensor/sensor.cpp               发现/选择设备，组合公共状态与选择的路线观察
collector/                      串行设备操作、周期观察、声音任务队列及缓存发布
api/                            只序列化缓存与受理任务
```

公共层不包含业务头文件，特征与声音模块不互相引用。架构检查递归遍历头文件依赖，避免通过聚合头间接引入声音业务。通用属性读取器接收生命周期稳定的不可变 Profile，记录独立 AttributeObservations；它不解释声音状态、不持有 DeviceObservation，也不依赖某个固定型号表。

属性 role=feature 仍是驱动实际控制节点位置：公共状态以及声音/振动命令就位于该节点。物理属性位置不代表特征业务管理其他路线。

## 公共记录的语义

特征观察和声音批次通过同一个 OperationContext 记录阶段、起止时间和真实驱动 beforeState/afterState；这是本次用户态操作的驱动上下文，不能解释为硬件采样窗口的开始/结束。快照读取显式绕过属性缓存；读取器在阶段边界核对设备身份，配置版本变化会使旧特征结果失去新鲜资格。

公共报告没有声音包数、触发标志或样本计数。声音初始 captures、布局和源时钟为会话私有校验数据；最终声音质量只存入 SoundBatch。清理通过公共 IioSession 执行，主错误和清理错误分开保留。

特征目前读取驱动缓存单值，coherent=false；没有增加特征 Buffer 消费、历史或假同步帧。声音只提交一次同步触发，持续收流，超时/停止后等待在途写自然完成并回收线程，再清理端点，不重发命令。

IioDeviceIo 按 DeviceRole 选择 feature/raw/sound 字符设备，资源协作锁按物理父路径与端点划分；写入锚定 acquire 固定的原目录 fd。驱动仍负责唯一的总线/路线仲裁。后台设备互斥量仅串行本进程的设备访问。

## 路线隔离

声音操作前后的状态刷新只观察公共/声音节点，复用 Collector 的角色选择与合并逻辑；它不执行特征观察。其他路线保留原始读回时间、配置版本与新鲜度，不因声音任务刷新而续期。设备代次变化时不继承旧路线数据。

特征无新鲜值不会阻止符合驱动条件的声音任务；坏声音状态也不会抹除有效特征。Buffer 关闭失败使对应端点的任务受保护，其他有效路线仍按自身质量判断。物理身份或公共驱动配置失效则影响依赖同一来源的结果。

## 直接面向驱动的输出

- snapshot.sensors 和 telemetry 提供 id/model/真实端点、desiredConfiguration、acquisition、feature、sound 及能力。
- acquisition 完整保存 connection、实际 route、busy/manual 标志、idleReason、请求/生效模式和版本，接受驱动四种模式与 none 路线。
- feature.values/feature.report 与 sound.status/sound.batch/sound 的任务状态并列。快照批次为摘要，遥测批次包含样本。
- 声音任务返回公共 report；旧 evidence、SoundCaptureEvidence、beforeStatus/afterStatus、触发标志等不保留。
- 移除旧页面专用的模式限制和 machines/tasks/models/诊断结果等占位，不提供兼容别名。普通设置、振动触发等未实现操作仍拒绝。

## 后续振动接入边界

未来振动模块应在独立业务目录定义自己的参数、批次和质量规则，复用 IioDeviceIo(DeviceRole::raw)、IioSession、IIO 布局解码和 OperationContext，再接入设备组合/任务/序列化边界。其采样率、长度和序号位宽来自实际驱动属性，不能复用 SoundHardwareContract 的固定参数。本次仅用模拟 Buffer 验证三端点公共资源管理，没有新增振动触发、振动解码器或振动批次业务。

## 主机验证范围

八项测试覆盖属性缓存/实时读、Profile 生命周期、属性状态区分、身份变化、配置版本、三端点资源守卫、报告独立性、路线失败隔离、单批完整性、停止/超时/清理、幂等/代次/重连、当前 CLI/HTTP 契约和依赖边界。生产入口继续拒绝普通文件伪造的 IIO 字符设备；合成执行器仅在测试服务中。

最终验证结果：

- Debug：`cmake --build backend/build/acquisition-refactor --clean-first --parallel 3` 完成，`ctest --test-dir backend/build/acquisition-refactor --output-on-failure` 为 8/8 通过。
- ASan/UBSan：启用 `EDGESENSE_SANITIZERS=ON` 的独立目录完整重建，`ctest --test-dir backend/build/acquisition-refactor-asan --output-on-failure` 为 8/8 通过。
- `git diff --check` 通过；按修改前文件哈希与 Git 文件清单检查，修改范围仅为 backend。

这些结果属于主机模拟与接口回归，不包含真实 IIO 设备、RK3588 板端或 RS485 长时间通信验收。

## 数据模型收敛

在保持上述模块边界的前提下，进一步简化数据存储：

- 移除 AttributeCapability；Attribute 统一保存 text/read_at/error/present。AttributeObservations 为单张键值表，消除两张动态表之间的同步。
- AttributeProfile 为静态规范索引，型号表仅建立一次，读取器借用不可变表，不逐轮复制规范。构造接口拒绝临时 Profile；自定义组合层须确保表的生命周期覆盖读取器。重复型号属性定义在建表时明确失败。
- 型号是否支持、访问方式、刷新策略和 required 在序列化时从静态表取得。HTTP 只输出统一 attributes，不提供旧 attributeCapabilities 别名，也不重复保存属性 reason；动态失败由 error 表达。
- 动态表缺少记录表示尚未观察，型号支持由静态表单独决定；节点缺失是 present=false，其他未确认存在性的 I/O 失败为 present=null 并保留 errno。命令探测不产生 value 或 read_at。Collector 的路线局部刷新直接合并动态记录，保留其他路线原始时间。
- 删除无生产消费者的 DeviceObservation::observed_at、SoundSamples::received_bytes；任务 key/value 只保留在 request 中。
- 删除 SoundBatch::complete 与 expected_samples。批次只有在校验、清理成功后才发布；HTTP 不再输出 complete，expectedSamples 由声音合约生成。波形解释所需的采样率、时钟、设备代次及质量继续随批次保留。
- config_pending 改为由两个配置版本计算；解析器仍严格校验驱动读回字段，不掩盖接口不一致。

公共操作报告、前后驱动快照、路线结果和资源守卫继续保留。没有把声音合约放入公共层，也没有为振动创建新的业务类型或增加采集功能。

收敛后的 Debug 与 ASan/UBSan 构建均成功，两套 CTest 各 8/8 通过，包含新增的动态属性状态区分和临时 Profile 拒绝检查。`git diff --check` 通过；本轮未新增代码文件，修改范围仍仅为 backend，未进行硬件验证。

