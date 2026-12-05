# 兼容性

## MaaFramework

- 需要 `MaaFramework >= v6.0.0-beta.4`（首个包含 #1655 `MaaCustomControllerCreateFromLibrary` 的发布），推荐 6.0 正式版或更新的 main。
- 插件 ABI：`MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION == 1`。
- 6.0 的 #1668 冻结了 `MaaCustomControllerCallbacks` 布局，并新增 `MaaCustomControllerCreateV2`。动态库插件仍通过 `callbacks_size` 按长度复制回调表，`GetApiVersion` / `CreateCustomController` / `ReleaseCustomController` 三个导出未变，**本仓库无需改代码**；建议用 6.0 SDK 重新编译并回归。
- 插件只使用公开的 `MaaFramework` SDK 头文件和 `MaaPlugin/MaaCustomControllerPlugin.h`。
- 插件不链接 WCAS、ABIX、MICS 或 SKL；这些依赖只存在于 WCAS 进程中。

### 6.0 相关 PR 影响

| PR            | 影响                                                               |
| ------------- | ------------------------------------------------------------------ |
| #1655         | 已采用；MaaMITM 依赖 `MaaCustomControllerCreateFromLibrary`        |
| #1668         | 回调表布局不变；插件按 `callbacks_size` 兼容，无需改代码，建议重建 |
| #1662 / #1667 | Pipeline 默认值与文档修正，不影响控制器插件                        |
| #1649 / #1652 | MaaFramework 内置 Linux 截图模式，不影响 WCAS                      |
| #1660 / #1666 | Tasker 终态与 PI 快捷键文档，不影响控制器插件                      |

## 平台

- 当前仅支持 Linux Wayland / XWayland。
- 动态库为 `libwcas_maa_controller.so`；发布包需要与宿主进程的架构一致。
- WCAS 会话必须由 WCAS 启动；本插件只 attach，不负责启动任意已有 Wayland 应用。

## WCAS IPC

- 使用 WCAS UDS JSON-RPC 控制面和 SDM 共享内存取帧。
- 当前适配 WCAS IPC 协议版本 1。
