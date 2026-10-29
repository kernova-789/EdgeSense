# 固定版本依赖

以下上游文件原样随源码提供，构建时不联网，不使用浮动分支。许可证在各目录内。

| 依赖 | 版本与来源 | SHA-256（主头文件） |
| --- | --- | --- |
| cpp-httplib | [v0.63.0](https://github.com/yhirose/cpp-httplib/releases/tag/v0.63.0) | `9021001a719768893a8a6e4051c56107690e8b8e49b41e5f903534fa19ae9afb` |
| nlohmann/json | [v3.12.0](https://github.com/nlohmann/json/releases/tag/v3.12.0) | `aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63` |

下载地址分别为对应 tag 下的 `httplib.h`、`single_include/nlohmann/json.hpp`，许可证为 `LICENSE`、`LICENSE.MIT`。当前未开启 TLS、压缩或其他可选依赖；服务默认监听回环地址，生产 TLS 与认证另行交付。
