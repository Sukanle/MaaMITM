# MaaMITM

MaaFramework 第三方扩展控制器集合。

本仓库提供不进入 MaaFramework Core 的控制器实现，通过 ProjectInterface V2 的 `Custom` 控制器动态加载。每个控制器以独立动态库发布，由 UI / MaaPiCli 在运行时加载。

## 控制器

| 控制器                             | 平台                     | 说明                                                |
| ---------------------------------- | ------------------------ | --------------------------------------------------- |
| [WCAS](controllers/wcas/README.md) | Linux Wayland / XWayland | 通过 WCAS 的私有 Wayland 代理截取目标窗口并注入输入 |

## 构建

需要 MaaFramework 6.0+ SDK（>= `v6.0.0-beta.4`，包含 #1655 的 `MaaCustomControllerCreateFromLibrary`）。

```sh
cmake -S . -B build \
  -DMaaFramework_DIR=/path/to/MaaFramework/share/cmake/MaaFramework
cmake --build build
```

产物：

```text
build/bin/libwcas_maa_controller.so   # Custom 控制器插件
build/bin/wcas_maa_adapter            # CLI 诊断工具
```

安装到项目目录：

```sh
cmake --install build --prefix /path/to/project
```

会将插件放到 `controllers/libwcas_maa_controller.so`。

## 发布包（薄包）

`packaging/assemble.sh` 会把 MaaMITM 插件和 WCAS 薄运行时组装成可解压即用的发布包：

```sh
# 需要先构建 MaaMITM，并准备好 WCAS 的 build/Release
./packaging/assemble.sh
```

产物：

```text
dist/MaaMITM-WCAS/                 # 解压目录
dist/MaaMITM-WCAS-<version>.tar.gz
```

详细安装、WCAS 启动、控制器配置和验收步骤见 [docs/INSTALL.md](docs/INSTALL.md)，打包边界与已知阻塞项见 [docs/PACKAGING.md](docs/PACKAGING.md)。

## 在 ProjectInterface 中使用

把插件放到项目根目录下的 `controllers/`，然后在入口 `interface.json` 中声明：

```json
{
  "name": "WCAS",
  "type": "Custom",
  "custom": {
    "library": "controllers/libwcas_maa_controller.so",
    "config": {
      "socket": "",
      "window_title": "My Game",
      "frames_fps": 0
    }
  }
}
```

`library` 相对入口 `interface.json` 所在目录，必须包含文件名和平台扩展名。`config` 由具体控制器解释。

`frames_fps` 保持 `0`：MaaFramework 按截图请求驱动，插件只在 `screencap` 时执行一次 `capture_sdm`。把它设为 30/60 会显式订阅 WCAS 连续帧流，空闲时也会持续采集并拷贝像素，只应在确实需要视频流时使用。

WCAS 的配置字段、生命周期和限制见 [controllers/wcas/README.md](controllers/wcas/README.md)。

## 背景文档

- [WCAS 与 MAA Linux 控制器对比](docs/MAA-COMPARISON.md)
- [WCAS Proton/Wine 集成指南](docs/PROTON.md)
- [MaaFramework 兼容性](docs/COMPATIBILITY.md)
- [安装与测试](docs/INSTALL.md)
- [发布打包](docs/PACKAGING.md)

## 安全

加载动态库等同于以 UI 进程权限执行项目代码。Client 应只加载受信任项目提供的控制器库，并按自身策略确认来源。WCAS 的 IPC 安全模型（同 UID、`0600` socket、`0700` 目录）见 [WCAS 安全文档](https://github.com/Sukanle/WCAS/blob/main/docs/SECURITY.md)。

## 兼容性

见 [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md)。

## 许可

本项目使用 [Apache-2.0](LICENSE)。第三方依赖与 WCAS 的声明见 [NOTICE](NOTICE)。

本项目不包含 MaaFramework 本体；MaaFramework 由宿主 UI 提供，按 LGPL-3.0 分发。
