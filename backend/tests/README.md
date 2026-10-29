# 后端测试

在项目根目录：

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 2
ctest --test-dir backend/build --output-on-failure
```

`iio/unit.cpp` 覆盖 IIO 标准单位到显示单位、offset 顺序、符号/溢出/缺值、同型号父设备配对、歧义、重编号和停止，也验证 XYZ 位移通道与 XYZS 高低频/运行标志通道互不混入、遥测通道时间保持一致。`api/integration.py` 使用临时 sysfs 符号链接目录和回环 HTTP 验证缓存接口、离线/过期/坏值、只读拒绝、跨域、静态路径边界和 SIGTERM 退出。

测试不会访问或修改真实驱动参数。生成的契约样例位于构建目录 `contract-fixture.json`，是主机合成输入，只用于验证前端结构，不能作为板端实测数据。

可使用 `-DEDGESENSE_SANITIZERS=ON` 在单独构建目录运行地址/未定义行为检查。实际板端映射、串口、低温精度、持续负载、真实中断和掉电恢复仍需另行验证。
