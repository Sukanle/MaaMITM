# WCAS 控制器

该控制器通过 ProjectInterface `Custom` 控制器（`controller.custom`）把 MaaFramework 与正在运行的 WCAS 会话连接起来。它**不会**将 WCAS、ABIX、MICS 或 SKL 集成到 MaaFramework 中；适配器仅内置了小型 UDS JSON-RPC 和 SDM 共享内存协议客户端。

## 架构拓扑

```text
UI / MaaFramework主机
  └─ libwcas_maa_controller.so（Custom 控制器插件）
       └─ MaaCustomControllerCallbacks
            ├─ UDS JSON-RPC：用于控制
            └─ SDM共享内存：用于传输帧数据

wcas_maa_adapter（CLI）
  └─ 直接复用同一 WCASController，用于 probe / 诊断

WCAS进程
  └─ 私有的Wayland代理 / XWayland / Proton / 目标应用程序
```

WCAS进程仍负责管理目标应用程序的生命周期。适配器仅连接到会话中，不会自行启动任意的Wayland应用程序。

## 构建

在 MaaMITM 仓库根目录构建，使用安装后的 MaaFramework SDK：

```sh
cmake -S . -B build \
  -DMaaFramework_DIR=/path/to/MaaFramework/share/cmake/MaaFramework
cmake --build build
```

构建产物：

```text
build/bin/libwcas_maa_controller.so   # ProjectInterface Custom 控制器动态库
build/bin/wcas_maa_adapter            # CLI 诊断 / 参考
```

安装到项目目录：

```sh
cmake --install build --prefix /path/to/project
```

插件会安装到 `controllers/libwcas_maa_controller.so`；项目需要在入口 `interface.json` 中按相对路径引用它。

## 使用方法

首先在WCAS环境下启动目标应用程序：

```sh
# 在 WCAS 仓库目录下
./scripts/wcas/wcasrun.sh \
  --config config/games/hypergryph.toml \
  --profile arknights \
  --serve
```

查看WCAS会话及其窗口列表：

```sh
wcas_maa_adapter --list-windows
```

打印通过`MaaControllerGetInfo`暴露的控制器信息：

```sh
wcas_maa_adapter --info
```

探测某帧数据：

```sh
wcas_maa_adapter --probe /tmp/wcas.png
```

运行MaaFramework处理流程：

```sh
wcas_maa_adapter \
  --resource /path/to/resource \
  --entry MyTask
```

默认情况下，适配器会自动检测`$XDG_RUNTIME_DIR/wcas/latest`路径。若`latest`指向已失效的死 socket，适配器会按修改时间尝试同目录其他`.sock`，直到连接成功；显式传入`--socket /path/to/session.sock`时不会回退。

### 窗口选择

连接后，适配器会列出WCAS窗口并选择目标窗口：

- `--window INDEX`：按WCAS窗口索引选择。
- `--window-title TEXT`：选择标题包含`TEXT`字符串的最大窗口。
- `--window-app-id TEXT`：选择`app_id`包含`TEXT`字符串的最大窗口。
- 若未指定选项，适配器会保留当前非空的WCAS选择；否则选择最大的窗口。大小为零的辅助表面将被忽略。
- `--no-select-window`：不修改WCAS的窗口选择状态。

如果明确指定的`--window`、`--window-title`或`--window-app-id`与现有窗口不匹配，连接将会失败，而不会默默选择错误的窗口。

### 帧数据传输

默认情况下，每次执行 `screencap` 操作时，适配器才发送一次 `capture_sdm` 控制指令，然后读取最新的 SDM 数据。MaaFramework 是截图驱动而不是视频流驱动，因此 `frames_fps` 默认是 `0`：没有截图请求时，WCAS 不做像素采集，CPU 占用应保持空闲。

只有确实需要连续视频流时才显式订阅 WCAS 帧通道：

```sh
wcas_maa_adapter --frames 30 --resource ... --entry ...
```

使用 `--frames FPS` 参数时，WCAS 会持续在后台向 SDM 环写入数据，而适配器仅映射相应通道并读取最新的可用数据。这会持续产生采集、GPU 回读和共享内存拷贝成本；普通 MaaFramework pipeline 不应开启。适配器大约每秒查询一次 `frames.status`，以便在 WCAS 因窗口大小变化而重建 SDM 环时及时调整。当适配器断开连接时，该订阅关系也会自动解除。

### 坐标系统

MaaFramework通常会将截图缩放到目标窗口大小，并将输入坐标转换回原始像素坐标。如果处理流程与WCAS使用的坐标系统一致，可使用`--raw-size`参数设置`MaaCtrlOption_ScreenshotUseRawSize`。

### 键盘操作

如果处理流程需要使用Win32虚拟键码，请使用`--win32-vk`参数。否则，键码将被解释为Linux evdev键码。键名由WCAS根据目标应用程序的键盘布局进行解析。

## 控制器映射关系

| MaaFramework接口                         | WCAS对应操作                                                                                               |
| ---------------------------------------- | ---------------------------------------------------------------------------------------------------------- |
| `connect` / `connected`                  | `hello` / 本地会话状态查询                                                                                 |
| `screencap`                              | `capture_sdm` + SDM `read_latest`，或 `frames.subscribe` + SDM数据读取                                     |
| `click`                                  | `pointer.click`（通常不使用；此时会启用触摸功能）                                                          |
| `swipe`                                  | `pointer.drag`（通常不使用；此时会启用触摸功能）                                                           |
| `touch_down` / `touch_move` / `touch_up` | `touch.down` / `touch.move` / `touch.up`；若WCAS不支持`wl_touch`，则回退为鼠标操作                         |
| `scroll`                                 | 在上次已知光标位置执行`pointer.scroll`操作                                                                 |
| `relative_move`                          | `pointer.relative`（模式为`relative`，支持`x11`或`absolute_fallback`回退方式）                             |
| `click_key`                              | `key`                                                                                                      |
| `key_down` / `key_up`                    | `key.down` / `key.up`                                                                                      |
| `input_text`                             | `type`                                                                                                     |
| `start_app`                              | 该操作是幂等的：只要WCAS目标已运行，操作即成功                                                             |
| `stop_app`                               | 调用WCAS的`stop`命令；使用`--stop-app-detach`参数可使其变为无操作                                          |
| `get_info`                               | 返回适配器状态以及缓存的WCAS `status`快照（核心固定`type: custom`，`adapter: wcas`标识这是 WCAS provider） |
| `shell`                                  | 不支持                                                                                                     |

适配器会同时设置两种控制器功能标志，因此MaaFramework可以通过`touch_down` / `touch_move` / `touch_up`模拟点击和滑动操作，通过`key_down` / `key_up`模拟按键操作。这种方式能够保留长按和拖动操作的语义。当WCAS报告触摸事件时，适配器会直接使用WCAS的触摸注入功能；否则则回退为鼠标操作，其中`0`表示左键，`1`表示右键，`2`表示中键。

## 生命周期管理

- 断开MaaFramework连接不会停止WCAS会话或目标应用程序的运行。
- `StopApp`命令会调用WCAS的`stop`命令，除非使用了`--stop-app-detach`参数。
- 当WCAS目标应用程序退出时，系统会通过`get_info`接口通知，同时输入操作和截图操作也会失败。此时需要再次调用`MaaControllerPostConnection`来重新建立连接。
- 任务结束时MaaFramework会调用`inactive`，适配器借此发送`frames.unsubscribe`，避免WCAS在空闲时继续写共享内存；后续截图会自动回退为按需`capture_sdm`，并在设置了`frames_fps`时重新订阅。
- 适配器对象被销毁时同样会退订并关闭UDS连接。注意`MaaControllerDestroy`只销毁MaaFramework侧的控制器，不会析构宿主持有的适配器对象。

## 真实环境验证（2026-11-27）

已在明日方舟 CN `79.0.0` 上完成真实 WCAS 会话验证：

- 会话：`native_wayland`，`touch=false`，`relative_pointer=true`
- 窗口：`0x0` helper + 有效窗口（`3838x2158`）；适配器自动跳过 `0x0`
- 截图：`wcasctl capture` 与 `wcas_maa_adapter --raw-size --probe` 均成功
- 输入：点击、`pointer.move` / `pointer.relative`、水平拖拽翻页均成功
- 宿主：`window_index=1`、`frames_fps=0`，`-d` 模式跑通真实 pipeline
- 退出：手动关闭、`wcasctl stop`、MaaFW `StopApp`、`SIGTERM` 均无 Proton/Wine/游戏进程残留
- 宿主正常退出时按设计保留游戏；随后 `wcasctl stop` 可完整清理
- `SIGKILL` 后进程全部退出，但会残留 dead socket / `latest`；SDM 段由 WCAS 启动时 `Channel::cleanup_stale()` 回收
- `latest` dead socket 回退：dead `latest` + 同目录 live `.sock` 可成功连接；显式传入 dead `--socket` 按预期失败
- 2026-12-02 新版 WCAS（`wcasrun` / `config/games/hypergryph.toml`）：IPC 版本 1 与 SDM 布局未变；`--probe`、按需 `capture_sdm`、`--list-windows` 均正常，`wcasctl stop` 无残留

## 当前限制

- `start_app`命令无法启动新的目标应用程序；启动任务由WCAS负责。该命令仅用于检测现有目标是否已运行。
- 不支持`shell`操作。
- 当WCAS回退到绝对坐标移动模式时，`relative_move`操作仍然会返回成功结果。适配器会记录该情况并通过`get_info`接口反馈移动模式，但MaaFramework无法根据该信息调整自身行为。
- 适配器不支持游戏手柄和多触点触控的合成处理。
- WCAS会话必须支持`sdm`和`input`功能。

## 主机集成（用户界面）

`MaaCustomControlUnit`是一个固定名称的适配器库，而非通用的外部控制单元加载器。集成 WCAS 的宿主通过 ProjectInterface 的通用 `Custom` 控制器声明动态库与配置：

```json
{
  "name": "WCAS",
  "type": "Custom",
  "custom": {
    "library": "controllers/libwcas_maa_controller.so",
    "config": {
      "socket": "/run/user/1000/wcas/1234.sock",
      "window_title": "My Game",
      "frames_fps": 0
    }
  }
}
```

`config` 支持的字段：

| 字段                 | 类型   | 说明                                                                                           |
| -------------------- | ------ | ---------------------------------------------------------------------------------------------- |
| `socket`             | string | WCAS UDS socket；留空时使用 `$XDG_RUNTIME_DIR/wcas/latest`                                     |
| `window_index`       | number | 目标窗口索引；`-1` 表示自动选择                                                                |
| `window_title`       | string | 按标题子串选择窗口                                                                             |
| `window_app_id`      | string | 按 `app_id` 子串选择窗口                                                                       |
| `auto_select_window` | bool   | 为 `false` 时保留 WCAS 当前窗口选择；默认 `true`                                               |
| `frames_fps`         | number | 默认 `0`，每次截图请求执行一次 `capture_sdm`；大于 0 时才会订阅连续帧（0–240），仅供视频流场景 |
| `use_win32_vk_code`  | bool   | 为 `true` 时按键使用 Win32 VK 码；否则使用 Linux evdev 码                                      |
| `stop_app_detach`    | bool   | 为 `true` 时 `StopApp` 仅 detach；默认映射到 WCAS `stop`                                       |
| `verbose`            | bool   | 输出连接与窗口选择日志                                                                         |

UI 负责解析 `library` 的绝对路径，并调用 `MaaCustomControllerCreateFromLibrary(library_path, config_json)` 创建控制器。动态库需定义 `MAA_PLUGIN_EXPORTS`、包含 `<MaaPlugin/MaaCustomControllerPlugin.h>`、链接 `MaaFramework::MaaFramework`，并导出：

```c
MAA_PLUGIN_API uint32_t GetApiVersion(void);
MAA_PLUGIN_API MaaBool
    CreateCustomController(const char* config_json, MaaCustomControllerPluginInstance* instance);
MAA_PLUGIN_API void ReleaseCustomController(void* controller_arg);
```

`GetApiVersion` 返回 `MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION`；`CreateCustomController` 在零初始化的 `instance` 中填入 `WCASController` 的回调表、`callbacks_size` 和实例指针，返回真后由宿主复制回调表并管理控制器；`ReleaseCustomController` 在最后一次使用结束后删除 `WCASController`。配置字符串只在 `CreateCustomController` 调用期间有效。

## 保持独立于 MaaFramework Core

该适配器有意独立于 MaaFramework 核心库存在，通过 ProjectInterface 的 `Custom` 控制器动态加载，不新增 `MaaMITMControlUnit` 之类的内置控制单元。WCAS/SKL 仍与 MaaFramework 解耦。
