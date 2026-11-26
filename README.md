# EdgeSense

面向 RK3588 的边缘监测项目：设备触屏与局域网电脑共用网页界面，计划由 C++ 服务接入传感器、训练和诊断。

前端默认提供独立模拟演示，也可连接 C++ 服务。设备模式支持 IIO 实时波形与频谱、Replay 历史回放，以及可选的规则告警、工况记录和操作审计。构建和设备映射见 [后端说明](backend/README.md)，现场规则与网页配置见 [监测开发报告](docs/MONITORING_DEVELOPMENT_REPORT.md)。

## 目录

```text
EdgeSense/
├── .git/          原有 Git 仓库，统一管理整个项目
├── frontend/      Vue + TypeScript 前端、依赖、资源、测试和构建配置
├── backend/       C++ 后端开发目录
├── docs/          前后端共享接口、传感器与驱动参考，以及本地 PDF 手册
├── .gitignore     整个仓库的忽略规则
└── start.sh       前端启动入口（兼容原用法）
```

前端界面、玻璃效果和评审记录位于 `frontend/docs/`。传感器 PDF 手册、依赖及编译中间文件继续忽略，不会因目录迁移而纳入 Git。

## 启动前端

在仓库根目录执行：

```bash
./start.sh
```

停止服务按 `Ctrl+C`。如果迁移前已经启动开发服务器，请先停止旧服务，再用此命令启动。

新环境安装依赖、测试和构建时进入前端目录（需安装 Node.js 22.12+）：

```bash
cd frontend
npm ci
npm run dev
# 检查与生产构建
npm test
npm run build
```

构建产物在 `frontend/dist/`，可通过后端配置的 `webRoot` 托管。环境变量、部署和浏览器测试说明见 [前端说明](frontend/README.md)。

## 后端开发参考

- [开发技术指导与阶段验收](docs/BACKEND_DEVELOPMENT_GUIDE.md)
- [后端当前实现与运行方法](backend/README.md)
- [IIO 标准单位与后端换算](backend/docs/UNITS.md)
- [API 契约草案](docs/API.md)
- [多传感器与 IIO 工作空间](docs/SENSOR_WORKSPACE.md)
- [驱动接口参考](docs/IIO_DRIVER_REFERENCE.md)
- [诊断类型与界面约定](docs/DIAGNOSTICS.md)
- [终端远程协助方案](docs/REMOTE_ASSISTANCE.md)

前端 HTTP 模式由 `frontend/.env.example` 配置，类型与适配器位于 `frontend/src/api/`。模拟数据仍由浏览器生成，不代表真实硬件或算法输出。
