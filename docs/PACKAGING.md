# 发布打包审阅

本文记录把 MaaMITM(WCAS) 做成“解压后放进 MaaFramework 项目目录即可使用”的发布包时，需要包含什么、当前有哪些阻塞项，以及推荐的目录布局。

> 结论：**可行，但不能直接把开发构建目录压进包里。** 需要重新组装 WCAS 运行时、修正 RPATH、补齐完整 `interface.json`，并明确系统依赖。

## 1. 推荐目录布局

解压到 `interface.json` 所在项目根目录：

```text
<ProjectRoot>/
├─ interface.json
├─ controllers/
│  └─ libwcas_maa_controller.so
├─ wcas/
│  ├─ bin/
│  │  ├─ wcasrun
│  │  └─ wcasctl                 # 可选，诊断用
│  ├─ lib/
│  │  ├─ libwcas-core.so
│  │  ├─ libwcas-ipc.so
│  │  ├─ libwcas-sdm.so
│  │  ├─ libabix-runtime-pool.so.2
│  │  ├─ libabix-runtime-rcu.so.2
│  │  └─ libdrmtap.so.0
│  ├─ libexec/
│  │  └─ drmtap-helper           # 可选，KMS 回退用
│  ├─ scripts/wcas/
│  │  ├─ wcasrun.sh
│  │  ├─ wcas-proton-per-exe-wrapper.sh    # 可选
│  │  └─ wcas-launcher-dll-overrides.sh    # 可选
│  ├─ config/games/
│  │  └─ hypergryph.toml.example
│  ├─ share/
│  │  └─ wcas-launch-helper.exe  # 终末地直接启动时需要
│  ├─ run-wcas.sh                # 新增：设置 WCAS_TEST_BINARY 后调用 wcasrun.sh
│  ├─ LICENSE
│  └─ NOTICE
└─ resource/                     # 用户自备的 MAA / 终末地资源包
```

## 2. 必须打包的文件

### MaaMITM

- `controllers/libwcas_maa_controller.so`
    - **必须使用 `cmake --install` 的产物**，不要用 `build/bin/`。
    - 已验证：install 后的插件没有开发机绝对 RPATH。
- `controllers/interface.wcas.example.json`
    - 目前只是控制器条目，不是完整 PI V2 `interface.json`，需要修正或改为合并说明。
- `wcas_maa_adapter` 可选，仅用于诊断；普通 UI 用户不需要。

### WCAS 运行时

- `wcasrun`、`wcasctl`
- `libwcas-core.so`、`libwcas-ipc.so`、`libwcas-sdm.so`
- `libabix-runtime-pool.so.2`、`libabix-runtime-rcu.so.2`
- `libdrmtap.so.0`
- Boost 1.92 运行库：`program_options`、`json`、`container`、`filesystem`
    - MaaFramework 的 Boost 是静态链接进 `libMaaUtils.so`，没有可共享的 `libboost_*.so`；
      WCAS 是独立进程，因此 Boost 只能随 WCAS 一起发布或由系统提供。
- `drmtap-helper`（可选，KMS 回退）
- `wcasrun.sh` 及可选的 Proton / DLL override 脚本
- `config/games/*.toml.example`
- `wcas-launch-helper.exe`（终末地 `parent-spoof` 直接启动需要）
- 许可证：WCAS、ABIX、libdrmtap、Boost、OpenCV 等

## 3. 不能一起打包的内容

- **MaaFramework core**（`libMaaFramework.so` 等）：由宿主 UI 提供，不要重复打包。
- **系统图形库**：glibc、libstdc++、Vulkan ICD、Mesa、Wayland、X11、EGL/GLES、DRM 等，建议依赖发行版。
- **用户 Wine/Proton 前缀、游戏文件、资源包**：由用户自行准备。
- **MaaMITM 的 `wcas_maa_adapter`**：普通用户不需要，包含它会额外依赖 MaaFramework SDK。

## 4. 当前阻塞项

### 4.1 WCAS 二进制的绝对 RPATH

当前构建产物：

```text
wcasrun RUNPATH = /home/sukanle/Code/WCAS/build/Release/lib:...libdrmtap-build
wcasctl RUNPATH = /home/sukanle/Code/WCAS/build/Release/lib
libwcas-core.so RUNPATH = ...libdrmtap-build:...lib
```

换机器或换目录后找不到库。发布前必须改为相对 RPATH：

```sh
patchelf --set-rpath '$ORIGIN/../lib' bin/wcasrun bin/wcasctl
patchelf --set-rpath '$ORIGIN' lib/libwcas-core.so lib/libwcas-ipc.so lib/libwcas-sdm.so \
    lib/libabix-runtime-*.so.* lib/libdrmtap.so.*
```

已用临时目录验证：修正 RPATH 后，在无关 cwd 下 `wcasrun --help`、`wcasctl --help` 均正常。

不建议用 `LD_LIBRARY_PATH` 作为长期方案：WCAS 启动的 Proton/Wine/游戏子进程会继承该变量，可能加载错误的系统库。

### 4.2 `interface.wcas.example.json` 不是完整接口

`MaaFramework` 的 PI V2 要求至少包含：

```json
{
    "interface_version": 2,
    "name": "MaaMITM-WCAS",
    "controller": [ ... ],
    "resource": []
}
```

当前文件只是单个控制器对象。需要：

- 提供完整 `interface.json` 示例，或
- 提供明确的“把该对象合并进现有 `controller` 数组”的说明。

### 4.3 自动窗口选择可能选到公告层

实测明日方舟有：

```text
index 1: 明日方舟   3838×2158
index 3: UIPlatform 3839×2159
```

`window_index = -1` 会按最大窗口自动选择，可能选到公告覆盖层。发布配置建议：

- 显式设置 `window_title` 或 `window_app_id`；或
- 修改插件自动选择逻辑，跳过 `UIPlatform` / 空标题 / 与主窗口尺寸接近的覆盖层。

### 4.4 `wcasrun.sh` 仍假设开发目录

脚本会查找：

```text
<project>/build/Release/tools/wcasrun
```

打包后需要新增包装脚本：

```sh
#!/bin/sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export WCAS_TEST_BINARY="$HERE/bin/wcasrun"
export WCAS_LAUNCH_HELPER="$HERE/share/wcas-launch-helper.exe"
cd "$HERE"
exec "$HERE/scripts/wcas/wcasrun.sh" "$@"
```

### 4.5 系统依赖较重

薄包已补带 WCAS 使用的 Boost：

- Boost 1.92（program_options、json、container、filesystem）

仍需用户发行版提供：

- tomlplusplus 3
- OpenCV 5.1（core、imgproc、imgcodecs、geometry、flann）
- fmt 12
- liburing、pcre2
- Wayland client/server、xkbcommon、xcb、xcb-composite
- Vulkan loader、X11、Xtst、EGL、GLESv2、GBM、DRM

这些版本比常见发行版新。发布策略二选一：

1. **薄包**：补带 Boost，其余要求用户安装匹配的系统依赖，提供 `check-deps.sh`。
2. **厚包**：把 OpenCV 等非系统图形库也放进 `wcas/lib`，修正 RPATH，并在干净容器/发行版验证。

不建议把 Vulkan ICD、Mesa、X11/Wayland、glibc 一起打包。

### 4.6 `start_app` 不能启动游戏

插件的 `start_app` 只检查 WCAS 目标是否已运行，不能启动新游戏。  
MAA 资源中如果包含 StartUp / StartApp 节点，用户必须先运行 `wcasrun` 启动游戏，再让 MAA 连接控制器。

### 4.7 配置模板包含用户路径

`hypergryph.toml` 中有：

```toml
WINEPREFIX = '~/Games/hypergryph'
PROTONPATH = '~/.local/share/Steam/compatibilitytools.d/DW-Proton Latest'
```

发布时应改为 `.example`，并提示用户修改。

### 4.8 3D / 终末地相关

- `relative_move` 已有实现，但尚未在 pointer-lock 3D 游戏实测。
- WCAS 支持 Vulkan 捕获、`parent-spoof` 启动 helper；终末地直接启动需要 `wcas-launch-helper.exe`。
- MAA 本体没有终末地资源，需要 MaaEnd 或自建资源。
- 游戏手柄、多点触控未实现。

## 5. 接口配置建议

```json
{
    "interface_version": 2,
    "name": "MaaMITM-WCAS",
    "label": "WCAS (Wayland)",
    "version": "0.1.0",
    "controller": [
        {
            "name": "WCAS",
            "label": "WCAS (Wayland)",
            "type": "Custom",
            "custom": {
                "library": "controllers/libwcas_maa_controller.so",
                "config": {
                    "socket": "",
                    "window_title": "",
                    "window_index": -1,
                    "frames_fps": 30,
                    "use_win32_vk_code": true,
                    "stop_app_detach": true
                }
            }
        }
    ],
    "resource": []
}
```

说明：

- 使用 MAA 资源时**不要**设置 `display_raw`，让 MaaFramework 缩放到 720 短边，匹配 MAA 模板。
- `use_win32_vk_code` 是否开启取决于资源包的键码语义。
- `stop_app_detach: true` 可避免 MAA 的 StopApp 直接结束 WCAS 会话；按项目需求选择。
- `window_title` 必须按目标游戏填写，避免选到公告/启动器窗口。

## 6. 发布前检查清单

- [ ] 用 `cmake --install` 生成插件，确认无 `/tmp`、`/home` 绝对 RPATH。
- [ ] 用 `patchelf --print-rpath` 检查所有 WCAS 二进制和库。
- [ ] 在干净用户目录解压，`wcasrun --help`、`wcasctl --help` 正常。
- [ ] 用 `ldd -r` 检查无缺失符号/库。
- [ ] 在干净机器或容器中验证 `MaaCustomControllerCreateFromLibrary`。
- [ ] 提供完整 `interface.json` 或合并说明。
- [ ] 明确先启动 `wcasrun`，再连接 MAA。
- [ ] 附带所有许可证。
- [ ] 在真实游戏上回归：截图、点击、滑动、键盘、连续帧、退出清理。
- [ ] 3D 游戏额外回归：relative_move、按键保持、帧率、窗口选择。

## 7. 已实现的薄包入口

```text
packaging/assemble.sh       # 组装 dist/MaaMITM-WCAS 与 tar.gz
packaging/check-deps.sh     # 运行时依赖检查
packaging/run-wcas.sh       # 设置 WCAS_TEST_BINARY 后启动 WCAS
packaging/interface.example.json
packaging/wcas.controller.json
docs/INSTALL.md             # 安装、启动、验收、故障排查
```

组装命令：

```sh
./packaging/assemble.sh
```

已验证：

- install 后的插件无开发机 RPATH；
- WCAS 二进制与库的 RPATH 已改为 `$ORIGIN` / `$ORIGIN/../lib`；
- 在无关 cwd、无 `LD_LIBRARY_PATH` 下 `wcasrun --help`、`wcasctl --help`、`run-wcas.sh --help` 正常；
- 解压后的发布包启动 WCAS demo，打包后的插件可以连接并成功截图（960×640）。

