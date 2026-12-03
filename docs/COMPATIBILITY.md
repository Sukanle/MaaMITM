# 兼容性

## MaaFramework

- 需要包含 `MaaCustomControllerCreateFromLibrary` 的 MaaFramework 版本（#1655 之后）。
- 插件 ABI：`MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION == 1`。
- 插件只使用公开的 `MaaFramework` SDK 头文件和 `MaaPlugin/MaaCustomControllerPlugin.h`。
- 插件不链接 WCAS、ABIX、MICS 或 SKL；这些依赖只存在于 WCAS 进程中。

## 平台

- 当前仅支持 Linux Wayland / XWayland。
- 动态库为 `libwcas_maa_controller.so`；发布包需要与宿主进程的架构一致。
- WCAS 会话必须由 WCAS 启动；本插件只 attach，不负责启动任意已有 Wayland 应用。

## WCAS IPC

- 使用 WCAS UDS JSON-RPC 控制面和 SDM 共享内存取帧。
- 当前适配 WCAS IPC 协议版本 1。
