# Concept UrbanChain 概念都市链

Concept UrbanChain 是一个城市轨道交通线网规划沙盒：从空白地图开始绘制城市肌理，
在站点图上生成可达性高、可解释的线网，并提供多候选路线导航。

## v5 架构

- **C++17 核心**：地图/线网数据、规划算法、导航、场景协议、cuc5 城市包。
- **Vue 3 + TypeScript + Vite**：自定义工作台界面、Canvas 2D 渲染。
- **Tauri 2 + C++ sidecar**：桌面壳；前端通过 JSON lines 与长驻侧车通信。
- **数据格式**：`cuc5m` 背景地图、`cuc5s` 站点与近邻边、`cuc5n` 线网、
  `cuc5` 压缩加密城市包（MSZIP + AES-256-CTR）。

设计与规范文档见 `docs/v5/`：

- `v5-功能规格.md`
- `技术架构.md`
- `城市包格式.md`

## 版本记录

版本更新信息保存在 `web/public/version-history.json`，每条同时包含“对用户描述”和
“对开发描述”。维护流程与字段说明见 `specs/项目规范/版本记录规范.md`；发布前运行：

```bash
python tools/check_versions.py
```

设置界面后续只展示对用户描述；读取封装在 `web/src/api/versionHistory.ts`。

## 运行独立桌面

解压与系统匹配的发行包，直接运行 Concept-UrbanChain（Windows 为 .exe）。城市库默认位于当前用户的数据目录。在首页选择“选择城市库…”可打开已有库或启用空目录。可新建城市，也可在“导入城市包”中导入随包示例。系统运行库和使用既有数据目录的方法见[独立桌面说明](docs/独立桌面.md)。

## 构建

```bat
:: C++ 核心、工具与测试（需要 Visual Studio 2022 + Qt6 可选）
tools\build.bat

:: 单元测试
build\uc_tests.exe

build\uc_scene_tests.exe
build\uc_plan_tests.exe
build\uc_v5_tests.exe
build\uc_nav_tests.exe
```

> 旧 CMake 缓存与当前 VS 环境不兼容时，`tools\build.bat` 会在配置或构建失败后自动清理 `build/CMakeCache.txt` 与 `build/CMakeFiles` 并重试一次；源码与已生成的 exe 不受影响。

```bash
cd web
npm install
npm run typecheck
npm run build

# 桌面开发（自动启动 Vite 与 Tauri）
npm run tauri dev
```

> 开发环境缓存与工具统一放在 `F:\dev-tools`（npm cache、Cargo target、Qt 等），
> 不占用系统盘。

### 组装独立发行包

在同一提交中构建宿主和核心。Windows 可用上面的 tools\build.bat 生成 build\uc_sidecar.exe。Linux 可运行以下命令构建核心：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DUC_BUILD_GUI=OFF
cmake --build build --target uc_sidecar --config Release
```

在 web 目录执行 `npm ci` 和 `npm run build` 生成前端文件，再从仓库根目录执行：

```bash
cargo build --manifest-path web/src-tauri/Cargo.toml --release --locked --features tauri/custom-protocol
python3 tools/package_desktop.py web/src-tauri/target/release/concept-urbanchain-desktop build/uc_sidecar
```

Windows 使用对应的 .exe 路径。自定义 Cargo 目标目录或多配置 CMake 构建时，传入实际生成的 release 宿主及核心文件。Windows GNU 构建使用静态 C++ 运行库，并保留 Cargo 在宿主旁生成的 WebView2Loader.dll。打包工具核对平台与架构，生成 out 下带版本号的 ZIP 及 SHA-256。可加 `--no-example` 生成只含程序与说明的包。

### 构建 Windows 安装程序

```bat
tools\build_installer.bat
```

生成 `out\Concept UrbanChain 概念都市链 v5.23.1-setup.exe`（NSIS，当前用户安装，无需管理员）。安装器会：

- 安装主程序、`uc_sidecar.exe`、`README.md` 与示例城市；
- 创建开始菜单和桌面快捷方式，并提供卸载器；
- 首次安装把示例城市放入用户城市库（已存在则跳过）；
- 升级前结束正在运行的旧实例，卸载时也先结束进程再删除安装目录；
- 保留 `%LOCALAPPDATA%\com.concept.urbanchain` 下的用户城市库，不随卸载删除。

需要 Visual Studio 2022、Node、Rust，以及 NSIS（Tauri 缓存或系统安装均可）。

## 工作台

1. 首页城市库读取当前用户的城市目录，开发启动器沿用工程的 `data/cities`。可导入 `.cuc5` 城市包或旧格式
   `cuc4m + cuc3l`。
2. 创作模式绘制道路、河流、区域、地点，编辑图层/高程/顶点。
3. 规划模式创建站点（自动最近 X 站连边），自动规划或手工连线，保存 `cuc5n`。
4. 预览模式查询起终点，比较高亮候选路线，并按时间/换乘/步行偏好排序。
5. 支持中文/English、浅色/深色主题。

桌面首页打开“导入城市包”，选择“从计算机选择文件…”即可从下载目录等位置导入一份独立副本。交付当前编辑时，在工作台选择“另存为…”指定 .cuc5 目标。源城市的未保存修改仍可继续编辑；原有导出按钮会先保存城市，再将包放入城市目录。

每轮的软件评估、测试证据和版本合并记录可从[持续迭代索引](docs/持续迭代/README.md)查阅。

## 示例数据

**鹤汀兰都**是一座手工设计的河口城市，有 223 座中文站名的车站、1–27 号线、机场线、市域快线和滨水线。鹤汀老城与镜浦商务区隔江相望，锦岚卫星城有独立的生活圈和接驳线路，风梳镇和海涌镇各由一条线路服务。双溪水源保护地、杉坳村和海照村保留了轨道线网之外的道路与聚落。

开发工作区可在城市库直接打开鹤汀兰都，独立桌面可从导入列表选择示例。也可以导入 [单文件城市包](data/鹤汀兰都.cuc5)。浏览器版城市库提供只读地图。桌面导航可试查「风梳镇 → 临川东站」或「锦岚中心 → 鹤汀机场二号航站楼」。

`data/cities/` 只保留 `hetin-landu` 作为标准示例城市。旧示例 `city60`、`city96`、
`city_demo`、`demo` 及其 `.cuc4m` / `.cuc3l` 源文件已移至 `archive/legacy-cities/`，
程序不再读取；需要验证旧格式只读导入时，可从该归档目录手动选择文件。
