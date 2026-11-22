# IIO 单位与后端换算

后端根据驱动声明的通道类别、型号字段描述和实际读回的 `scale/offset` 进行换算。驱动源码见 [IIO 通道与属性](../../../mems_driver/iio/ssf_mems_iio.c) 和[字段缩放定义](../../../mems_driver/sensor/sensor_fields.h)。

计算顺序为 `(raw + offset) × scale` 得到 IIO 单位，再做同量纲换算。`calibbias` 不重复当作用户态 offset。当前驱动没有 offset，属性缺失时按零；其他读取错误仍拒绝换算。

| 通道 | IIO 单位 | 后端值与单位 | 固定输入验算 |
| --- | --- | --- | --- |
| `in_temp` | 毫摄氏度 | ÷1000，°C | raw=2500、scale=10 → 25000 m°C → 25 °C |
| `in_accel_*` | m/s² | 保留 m/s²；显式需要 g 时 ÷9.80665 | raw=100、scale=0.0980665 → 9.80665 m/s² → 1 g |
| `in_velocity_*` | m/s | ×1000，mm/s | raw=25、scale=0.00001 → 0.00025 m/s → 0.25 mm/s |
| `in_distance_*` | m | ×1000000，µm | raw=3、scale=0.000001 → 0.000003 m → 3 µm |
| 峭度、运行标志 | 设备定义的无量纲指标/位字段 | 保留相应定义，不套用加速度或声压单位 | 位字段无 scale 时直接保留数值 |
| 自定义声音/频谱 `in_count*` | 通用 count 类型不能保证 Pa、dB、Hz 等物理单位 | 当前保留 raw/scale，物理值 null、`unit_unconfirmed` | 不做没有校准依据的 Pa↔dB 转换 |

原始振动的比例来自 raw 端点，各轴的特征单值使用 feature 端点。声音批次保存未标定的 PCM 计数。自定义声音特征沿用现有服务输出策略，详细遥测保留节点读回和 `unit_unconfirmed`。

型号通道描述位于 `sensor/models/`，计算由 `sensor/feature/units.cpp` 执行，输出单位符号由 `domain/units.hpp` 提供。
