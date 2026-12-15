# EdgeSense 玻璃效果与 LiquidGL 集成

> 目录约定：本文中的 `src/`、`public/`、`scripts/`、`tests/` 等路径相对于 `frontend/`；共享接口与硬件文档位于仓库根目录 `docs/`。


EdgeSense 使用官方 npm 包 [`liquid-gl@3.0.0`](https://www.npmjs.com/package/liquid-gl/v/3.0.0)。项目固定依赖版本，并提交 `package-lock.json`。上游项目与参数说明见 [NaughtyDuk/liquidGL](https://github.com/naughtyduk/liquidGL)。本文件描述当前前端实现，不表示已在 RK3588 真机上完成性能验证。

## 资源与离线部署

`useLiquidGlass.ts` 动态导入 npm 模块；Vite 将其构建为本地 JavaScript 资源。liquidGL 3 内置快照栅格化实现，本项目没有使用 CDN 脚本、远程字体或外部截图服务。浅深背景位于 `public/wallpaper-light.svg` 和 `public/wallpaper-dark.svg`。

新增完整配色的本地背景位于 `public/themes/`。切换配色时，玻璃“跟随主题”会使用相应材质色；独立选择的命名色调继续保留。界面动效以有限 CSS 动画更新内容层，详情见 [主题与界面动效](APPEARANCE.md)。

开发环境通过 `npm ci` 安装依赖后，可用 `npm run build` 生成完整的 `dist/`。部署时应提供整个目录，让拆分出的脚本和背景图都能访问。生产页面的玻璃效果无需互联网连接，也不依赖 C++ 后端。实际传感器采集和 AI 功能仍是独立的后端接入事项。

## 材质层与页面布局

顶部工具栏和侧栏标有 `data-liquid-glass`。1280×800 面板只有顶栏，1920×1080 桌面另有可收起的侧栏。文字、焦点与触摸目标保留为原生 DOM。选中胶囊、点击高光和弹窗动效只在交互时运行，系统减少动态效果或应用简洁动效会跳过这些动画。

**边缘折射**由 `src/liquid-glass/edgeRefraction.ts` 为每个导航表面生成一张圆角位移贴图。红绿通道控制水平和垂直取样，中心固定为中性值。浏览器在背景模糊后用 SVG 的 `feDisplacementMap` 改变边缘取样位置。调整透光度只更新位移强度，尺寸稳定 100 ms 后才重建贴图。这个模式无需加载 LiquidGL。

**自适应遮挡**由 `useBackdrop.ts` 判断。壁纸、主题或视口改变时按实际裁切区域取样到 40×24 像素，分别判断顶栏和侧栏下方的明暗。滚动时按顶栏下方的元素类型区分页首、普通内容、图表或表格，对应 `.topbar[data-overlap]` 的 `clear`、`content` 和 `dense`。滚动检查不读取图表像素。材质样式在 `src/styles/optics.css`。

**通透玻璃**由 `useLiquidGlass.ts` 创建与导航位置、尺寸和圆角匹配的透镜代理，共用一张 GPU 画布。正文使用 `data-liquid-compositor` 和 `data-liquid-ignore`，浏览器直接合成实时曲线。LiquidGL 只折射壁纸。传感器工作台临时关闭连续高光和流体交互，离开后恢复。

`interactionFrames.ts` 约束流体指针对帧调度的影响。LiquidGL 3.0.0 在 SPA 切换后保留全局指针，即使透镜已设为 `interaction: none` 仍可能因指针变化绘制。适配器仅在指针位于启用流体的透镜内时，让该指针参与绘制签名；其他画面变化、流体余波和用户主动启用的动态高光仍由上游正常处理。不修改 `node_modules`，销毁时恢复原方法，也不改变滚动时的玻璃材质。

导航和工具栏的背景模糊、染色由 `src/liquid-theme.css` 持续合成；设置页预览同样保留原生柔化与染色。数据卡片、图表容器及弹窗继续使用 CSS 材质。固定表面不随滚动改为实心背景，GPU 装饰延迟也不会阻止其后的真实内容更新。

## 通透玻璃的快照和生命周期

静态快照默认采样 `body`，正文通过 `data-liquid-ignore` 排除。应用外壳固定为视口高度，`.workspace` 独立滚动，`body` 与壁纸位置保持固定。路由切换让工作区回到顶部。自定义图片的像素处理在独立背景 Canvas 完成后，通知适配器合并一次静态快照；没有持续的整屏图片滤镜、视频元素或 `captureStream()`。

- 首次挂载建立透镜；目标集合增减时重建，普通路由切换复用画布并更新交互策略。
- 主题和壁纸变更更新原生样式、透镜染色及静态快照；快照等待图片解码，合并到动画帧，同一时间只保留一个任务。
- 滚动时复用固定侧栏和顶栏的几何，工具栏收放时同步尺寸。设置中的示意预览使用 CSS。
- 窗口缩放、阅读偏好变化及 `ResizeObserver` 重新测量表面。几何先批量读取再写入，跳过相同坐标与裁剪，避免交错读写造成反复布局。
- 正文 Canvas 绘制、焦点、悬停、短动画及嵌套滚动直接由浏览器更新，不为正文重拍快照或上传纹理。适配器跳过原生合成模式的内容动画扫描。
- 页面进入后台释放 GPU 资源并使用 CSS，回到前台按偏好初始化。重建和卸载清理观察器、事件、计时器、RAF 和透镜；最后一个透镜由上游释放共享 GPU 资源。

光学背景绘图比例最高 0.5，GPU 画布不超过约 52 万像素；720p 对应 640×360，DPR=2 时也不重复放大。静态壁纸、GPU 坐标、圆角及模糊保持相同比例，真实控件、文字和信号图使用各自的原生精度。页面不创建正文光学缓存；适配器可选内容模式仍保留约 210 万像素预算供维护测试和其他调用使用。

上游 `resolution` 只控制静态快照。`scripts/liquidGlassBudget.ts` 因此在开发和生产构建时，对固定版本的十一处 DPR 计算和一处内容面积计算统一适配，不修改 `node_modules`。`renderBudget.ts` 集中管理预算并直接读取窗口视口，避免高频调用 `clientWidth/clientHeight` 强制布局。构建适配器严格检查版本及替换数量；Vite 依赖预打包排除 `liquid-gl`，保证开发和生产采用相同规则。

## 自定义玻璃效果

在「系统与设置 → 外观与个性化 → 液态玻璃质感」调整透光度和色调。透光度范围为 0% 至 100%，默认 65%。色调支持跟随主题、中性、海盐青和淡紫。页面会根据透光度联动调整模糊、折射、边缘高光等参数。拖动滑块不会重建渲染器或重拍静态快照。

外观保存在当前浏览器的 `edgesense-glass-appearance-v2` 中，兼容读取旧版设置。恢复默认只重置透光度和色调，保留显示方式。背景和阅读设置见[外观说明](APPEARANCE.md)。

## 显示偏好和回退

首次使用时，宽度不超过 1300 CSS 像素或主指针为粗指针的设备使用边缘折射，其他设备使用通透玻璃。未保存选择时，改变窗口宽度会自动切换模式。

| 选项 | 存储值 | 行为 |
| --- | --- | --- |
| 通透玻璃 | `auto` | 尝试 WebGPU、WebGL2 或 WebGL |
| 边缘折射 | `edge` | 只对导航表面使用 SVG 位移贴图 |
| 柔和显示 | `reduced` | 使用 CSS 染色、模糊和高光 |

偏好保存在当前浏览器的 `edgesense-glass-quality` localStorage 项中。它属于显示设备的本地设置，不随导出的传感器配置同步到其他电脑。如果浏览器禁止持久化，本次页面会话内仍可切换。

缺少 SVG 背景滤镜支持、无法生成贴图、GPU 初始化失败或设备丢失时回退到 CSS。系统减少动态效果会停用两种折射。系统减少透明度、不透明背景或纯色主题会使用实色表面。

从无 GPU 或 GPU 丢失状态恢复时，可以在图形环境修复后切换“柔和显示 → 通透玻璃”，或重新加载页面；应用不进行无限初始化重试。

## 排查与维护

开发者工具中查看 `<html>` 的以下属性，可区分真实渲染结果和用户偏好：

| 属性                      | 含义                                                                              |
| ------------------------- | --------------------------------------------------------------------------------- |
| `data-glass-renderer`     | `pending`、`edge`、`webgpu`、`webgl2`、`webgl` 或 `css`                                   |
| `data-glass-content`      | 应用在 GPU 模式下始终为 `compositor`（原生正文合成）                              |
| `data-glass-ready`        | 初始化是否结束；`true` 也可能表示 CSS 已就绪，需结合 renderer 判断                |
| `data-glass-quality`      | 当前显示方式 `auto`、`edge` 或 `reduced`                                                    |
| `data-glass-motion`       | 系统动态效果偏好，`full` 或 `reduced`                                             |
| `data-glass-transparency` | 系统透明度偏好，`full` 或 `reduced`                                               |
| `data-glass-fallback`     | CSS 回退原因，例如 `user-preference`、`gpu-unavailable` 或 `snapshot-unavailable` |

GPU 就绪后，应只有一个 `canvas[data-liquid-glass-renderer]`；已激活的真实表面带有 `data-liquid-active="true"`。CSS 模式不保留这张 GPU 画布。光学层选择器为 `[data-liquid-glass-layer]`，透镜代理为 `[data-liquid-lens]`。

liquidGL 3.0.0 没有稳定公开的 SPA 快照刷新接口。本项目把 `captureSnapshot()`、`_backendReady`、`_contentLayers[].invalidate()`、运行时 `lens.options` 更新和后端状态访问集中隔离在 `src/liquid-glass/useLiquidGlass.ts`；`liveContent.ts` 仅包装 `_prepareContentLayers()`，为新层补上已经开始的动画，不包装或阻断 `render()`／内容层 `update()`。对应局部类型放在 `types.ts`。包装方法、事件、计时器和 RAF 均在重建／卸载时还原清理；不修改 node_modules。升级库时必须重新核对这些适配点，避免只修改依赖版本。

边缘折射模式应有与导航表面数量相同的 `filter[id^="edge-rim-"]`，无需 LiquidGL 画布。若浏览器只支持滤镜语法而没有实际绘制 SVG 位移，可用条纹壁纸和高透光度检查圆角处是否有弯曲。

`tests/e2e/glass.spec.ts` 验证视口切换、弹窗焦点、导航连续反向点按、滚动遮挡、壁纸裁切、贴图失败和阅读偏好。`tests/unit/optics.test.ts` 检查位移方向与亮度判断。`tests/unit/glass-appearance.test.ts` 和 `tests/unit/render-budget.test.ts` 检查透光度和像素预算。

遥测的 `reuseSignals.ts` 对连续响应中的特征时间戳、通道值及原始批次的实际样本、采样率、完成状态和质量计数做比较，仅复用完全相同的不可变信号。新的状态、错误、版本和接收时间仍立即交给页面；同 ID 批次的修正或迟到 CRC 错误不会被忽略。详情页按独立的信号引用缓存特征数组及 FFT，时间提示不会重新创建频谱曲线。特征卡片的 Vue 更新也只依赖真实绘图输入。

SignalChart 在离开视口外 120 px 预绘制范围后释放 Canvas 位图，保留 DOM、CSS 尺寸和历史数据；滚回范围时以原设备像素密度绘制最新样本。图例和筛选仍正常工作，滚动高度不因位图释放改变。新增浏览器回归检查重复 JSON 响应零绘图且状态照常更新、历史修正后恢复绘图，以及浏览全部特征后位图回收和回滚恢复。一次 1280×720、DPR=2 的同脚本对比中，重复响应测试窗口内的绘图从 16 次变为 0；浏览 29 图后的驻留 Canvas 像素由 8,465,680 减至 875,786，约减少 90%。这描述 Canvas 像素预算，不代表浏览器总内存减少 90%；该次滚动帧时间中位数约 35 ms，前后没有明显差异。

RK3588 最终验收应使用实际系统镜像、浏览器和显示分辨率，检查滚动、触屏输入、浅深切换、多个曲线更新及长时间运行时的响应。桌面浏览器验证不能代替板端 GPU 驱动与资源占用验证。

## 浏览器下载浮条

项目没有创建视频元素或使用 `captureStream()`。若某台电脑出现“从该页面下载视频”浮条，需检查浏览器的下载扩展；网页不能可靠禁止扩展插入界面。如果来自 IDM，可在 **IDM → 选项 → 常规 → 自定义浏览器下载浮动条旁的“编辑” → 例外** 中加入实际服务器 IP（不带 `http://`），只对此站点关闭浮条。参见 [IDM 官方说明](https://www.internetdownloadmanager.com/register/new_faq/video18.html)。
