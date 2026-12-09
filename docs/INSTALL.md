# 安装与测试（薄包）

本包提供：

- MaaMITM(WCAS) Custom Controller 动态库
- WCAS 运行时（薄包：仅 WCAS 自有库，系统依赖由发行版提供）
- ProjectInterface 控制器片段与示例
- 依赖检查脚本和启动包装脚本

不包含：

- MaaFramework core（由宿主 UI 提供）
- MAA / 终末地资源包与 OCR 模型
- 游戏、Wine/Proton 前缀
- 系统图形库（Vulkan、Mesa、Wayland、X11、EGL 等）

## 1. 系统要求

- Linux x86_64
- Wayland 会话（`WAYLAND_DISPLAY`、`XDG_RUNTIME_DIR` 可用）
- `umu-launcher`（Proton / `.exe` profile 需要）
- 发行版提供 WCAS 所需的系统库

先运行：

```sh
./check-deps.sh
```

如果提示缺失库，按发行版安装对应包。

薄包已携带 WCAS 使用的 Boost 1.92 运行库，但 OpenCV、tomlplusplus、fmt 等仍需系统提供。

## 2. 解压与放置

把压缩包解压到 MaaFramework 项目根目录（与 `interface.json` 同级）：

```text
<ProjectRoot>/
├─ interface.json
├─ controllers/
│  ├─ libwcas_maa_controller.so
│  └─ wcas.controller.json
├─ interface.example.json
├─ wcas/
│  ├─ bin/wcasrun
│  ├─ bin/wcasctl
│  ├─ lib/...
│  ├─ scripts/wcas/...
│  ├─ config/games/hypergryph.toml.example
│  └─ run-wcas.sh
├─ check-deps.sh
└─ LICENSES/
```

### 新项目

```sh
cp interface.example.json interface.json
```

然后在 `interface.json` 中补充你自己的 `resource` 和 `task`。

### 已有项目

不要覆盖现有 `interface.json`。把 `controllers/wcas.controller.json` 里的对象合并进现有 `controller` 数组，例如：

```json
{
  "controller": [
    {
      "name": "ExistingController",
      "type": "Adb"
    },
    {
      "name": "WCAS",
      "label": "WCAS (Wayland)",
      "type": "Custom",
      "custom": {
        "library": "controllers/libwcas_maa_controller.so",
        "config": {
          "socket": "",
          "window_index": -1,
          "window_title": "",
          "window_app_id": "",
          "frames_fps": 0,
          "use_win32_vk_code": true,
          "stop_app_detach": true
        }
      }
    }
  ]
}
```

## 3. 配置 WCAS 启动 profile

```sh
cp wcas/config/games/hypergryph.toml.example wcas/config/games/hypergryph.toml
```

编辑其中的：

```toml
WINEPREFIX = '~/Games/hypergryph'
PROTONPATH = '~/.local/share/Steam/compatibilitytools.d/DW-Proton Latest'
command = '.../Arknights.exe'
```

这些路径因用户环境而异，发布包只提供示例。

## 4. 启动 WCAS

```sh
./wcas/run-wcas.sh \
  --config config/games/hypergryph.toml \
  --profile arknights \
  --serve --detach
```

`run-wcas.sh` 会：

- 设置 `WCAS_TEST_BINARY` 指向包内 `wcasrun`
- 设置 `WCAS_LAUNCH_HELPER`（如果包内存在）
- 切换到 `wcas/` 后调用 `scripts/wcas/wcasrun.sh`

验证会话：

```sh
./wcas/bin/wcasctl status
./wcas/bin/wcasctl windows
./wcas/bin/wcasctl capture --out /tmp/wcas-shot.png
```

正常时应看到 `alive=true`、目标窗口和截图。

## 5. 配置控制器

在 `interface.json` 的 WCAS `config` 中：

| 字段                | 说明                                                    |
| ------------------- | ------------------------------------------------------- |
| `socket`            | 留空使用 `$XDG_RUNTIME_DIR/wcas/latest`                 |
| `window_index`      | 明确窗口索引；`-1` 自动                                 |
| `window_title`      | 按标题选择，推荐用于避免选到公告/启动器窗口             |
| `window_app_id`     | 按 app_id 选择                                          |
| `frames_fps`        | 默认 `0`：按 MAA 截图请求取帧；仅连续视频流才设为 30/60 |
| `use_win32_vk_code` | MAA 资源若使用 Win32 VK，设为 `true`                    |
| `stop_app_detach`   | `true` 时 StopApp 不结束 WCAS 会话                      |

注意：

- **不要设置 `display_raw: true`**（除非使用原始分辨率模板）。MAA 资源通常按 720 短边缩放，交给 MaaFramework 默认缩放即可。
- 明日方舟可能出现 `UIPlatform` 公告窗口（比游戏窗口大 1px）。自动选择可能选错，建议显式设置 `window_title` 或 `window_index`。
- 插件 `start_app` 不能启动游戏。请先运行 `wcasrun`，再连接控制器。

## 6. 在 MaaFramework UI 中测试

1. 启动 MaaFramework UI / MaaPiCli 所在项目。
2. 选择 `WCAS (Wayland)` 控制器。
3. 连接设备。
4. 确认截图正常（不是公告层、不是黑屏）。
5. 运行一个简单任务，确认点击/滑动生效。
6. 运行完整资源任务（需要自行放入 `resource/`）。

### 最小验收

- [ ] `check-deps.sh` 通过
- [ ] `wcasctl status` 显示 `alive=true`
- [ ] `wcasctl capture` 能生成 PNG
- [ ] MaaFramework 能连接 WCAS 并截图
- [ ] 一次点击能在游戏中产生可见变化
- [ ] 一次任务可以正常结束
- [ ] MaaFramework 退出后 WCAS/游戏按预期保留或停止

## 7. 常见问题

### `libMaaFramework.so` 找不到

插件必须由 MaaFramework 宿主进程加载，不要单独运行插件。  
`check-deps.sh` 对插件报 `libMaaFramework.so` 缺失是正常的，宿主会提供。

### 截图模糊或选到公告层

说明选到了 `UIPlatform`。设置：

```json
"window_title": "明日方舟"
```

或关闭公告后重新连接。

### `latest` 指向失效 socket

```sh
./wcas/bin/wcasctl list
```

选择新的 socket，或删除 `$XDG_RUNTIME_DIR/wcas/latest` 后重启 WCAS。

### `wcasrun.sh` 找不到二进制

不要直接调用 `wcas/scripts/wcas/wcasrun.sh`，使用：

```sh
./wcas/run-wcas.sh ...
```

它会设置 `WCAS_TEST_BINARY`。

### 启动后没有窗口

检查：

- `WAYLAND_DISPLAY` 是否正确
- `wcasrun` 日志（默认 `/tmp/WCAS-logs/wcasrun.log`）
- 游戏是否已更新、是否能正常启动
- `window_title` / `window_index` 是否匹配

## 8. 卸载

删除包内的 `controllers/libwcas_maa_controller.so`、`wcas/`、`check-deps.sh`、`interface.example.json`，并从 `interface.json` 移除 WCAS 控制器条目即可。不要删除用户自己的 `resource/` 和游戏前缀。
