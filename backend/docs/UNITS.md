# IIO 单位与后端换算

核对日期：2026-10-27。优先级：**IIO 官方 ABI 的量纲/单位 → 实际通道类型与 scale/offset → 后端目标单位**。手册或变量名不能覆盖 IIO 标准单位；若驱动缩放本身不符合 ABI，应在驱动侧修复并验证，不能在后端藏一个抵消错误的系数。

计算顺序为 `(raw + offset) × scale` 得到 IIO 单位，再做同量纲换算。`calibbias` 不重复当作用户态 offset。当前驱动没有 offset，属性缺失时按零；其他读取错误仍拒绝换算。

| 通道 | IIO 单位 | 后端值与单位 | 固定输入验算 |
| --- | --- | --- | --- |
| `in_temp` | 毫摄氏度 | ÷1000，°C | raw=2500、scale=10 → 25000 m°C → 25 °C |
| `in_accel_*` | m/s² | 保留 m/s²；显式需要 g 时 ÷9.80665 | raw=100、scale=0.0980665 → 9.80665 m/s² → 1 g |
| `in_velocity_*` | m/s | ×1000，mm/s | raw=25、scale=0.00001 → 0.00025 m/s → 0.25 mm/s |
| `in_distance_*` | m | ×1000000，µm | raw=3、scale=0.000001 → 0.000003 m → 3 µm |
| 峭度、运行标志 | 设备定义的无量纲指标/位字段 | 保留相应定义，不套用加速度或声压单位 | 位字段无 scale 时直接保留数值 |
| 自定义声音/频谱 `in_count*` | 通用 count 类型不能保证 Pa、dB、Hz 等物理单位 | 当前保留 raw/scale，物理值 null、`unit_unconfirmed` | 不做没有校准依据的 Pa↔dB 转换 |

通用单位来源：[IIO ABI 温度/加速度及 scale/offset](https://www.kernel.org/doc/Documentation/ABI/testing/sysfs-bus-iio)、[内核 ABI 索引中的 distance 与 velocity](https://docs.kernel.org/admin-guide/abi-testing.html)。原始振动 scale 与特征加速度 scale 独立，不能互用。

## 当前冲突及处置

已核对[本地使用说明书](../../docs/三轴MEMS温振声传感器（SSF-MEMS-XYZS）使用说明书20260114.pdf)20260114 版 PDF 第14、15页：高频加速度行标为速度单位，声音特征表与当前驱动 `_db` 命名不一致；过零率、频谱通量也存在定义/比例差异。不能通过通用 `IIO_COUNT` 类型自动裁定这些声学语义。

对于 `IIO_ACCEL` 等标准物理通道，后端按官方量纲解释真实 scale，不按手册速度标签重新解释加速度。对于尚未确认的声音/频谱自定义通道，raw、scale、offset 与错误均保留，不填入总览 `sound` 或有效训练数据。后续需以经过确认的固件接口/标定及实测证据建立版本化通道元数据，确认后再开放。

实现位于 `sensor/units.cpp` 与 `sensor/sensor.cpp`，每项结果保留 `iioValue/iioUnit` 和 `value/unit`。这能验证换算链条，不能仅靠数值合理就证明传感器标定正确。

本次只在 EdgeSense 后端实现规则，不修改相邻驱动、工具或手册。单位测试覆盖负温度、offset 顺序、速度/位移换算、加速度两种比例、非有限数、溢出、跨量纲拒绝和未知声音单位拒绝。
