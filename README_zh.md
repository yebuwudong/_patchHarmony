# droid_lkm

[English](README.md) | 中文

面向原生 GKI 内核的树外内核模块，用于补全缺失的命名空间与 IPC 特性
（`CONFIG_SYSVIPC`、`CONFIG_POSIX_MQUEUE`、`CONFIG_PID_NS`、`CONFIG_IPC_NS`）。
无需重新编译内核或修改结构体布局，即可支持 Droidspaces 等容器运行时，同时保持与厂商模块的兼容性。

## 支持矩阵

| 内核版本 | Android 版本 | 目标 |
| :--- | :--- | :--- |
| **5.10** | Android 12 | `android12-5.10` |
| **5.10** | Android 13 | `android13-5.10` |
| **5.15** | Android 13 | `android13-5.15` |
| **5.15** | Android 14 | `android14-5.15` |
| **6.1** | Android 14 | `android14-6.1` |
| **6.6** | Android 15 | `android15-6.6` |
| **6.12** | Android 16 | `android16-6.12` |
| **6.18** | Android 17 | `android17-6.18` |

5.15 至 6.18 额外构建 `droid_lkm_misc.ko`（提供 `devtmpfs`、`xt_addrtype`、
面向部分沙盒场景的模拟用户命名空间，**不支持 Rootless 容器**）。在 5.15 / 6.18 上
它还补齐 Droidspaces 缺少的容器能力：IPv6 NAT `nat` 表（配合内核自带的 IPv6
MASQUERADE target）、macvlan、cgroup pids/cpu 限额仿真（内核已启用时自动跳过仿真）
以及 uart 属性读取保护。

在 `CONFIG_PID_NS=n` 的内核上，内核仍可能持有未计数的引用，因此 `main` 后端将已发布的
PID 命名空间保留到重启。每次启动全局累计上限为 4096 个，达到上限后新建返回 `ENOSPC`。
长期运行时可查看 `/proc/droid_lkm/features` 中的 `pidns objects`。

## 5.15 独立模块

`android13-5.15` 构建同时作为 Android 13、5.15 GKI 内核的独立模块发布。
在未启用 `CONFIG_USER_NS` 的内核上，misc 模块提供模拟用户命名空间、
`projid_map` 与 idmapped mount（`mount_setattr` + `MOUNT_ATTR_IDMAP`），
因此 **Droidspaces `check` 全部通过（全绿）**，包括 *Owner-mapped bind mounts*。
同时内置 **ntsync** 驱动（`/dev/ntsync`），内核未启用 `CONFIG_NTSYNC` 时
提供 NT 同步原语支持，并由模块自动配置 SELinux 标签。

## 容器启动前必须打开「限制进程数」

在 5.15 独立模块上启动容器前，请先在 Droidspaces 的容器编辑页面进入
**资源限制**，打开 **限制进程数**（Limit PIDs）开关。该开关必须保持开启，
否则容器可能无法启动：模块通过仿真的 pids 控制器提供 `pids.max`，
Droidspaces 只有在启用该选项时才会写入 `pids_limit` / 启用对应的 cgroup 配置。

![Droidspaces 限制进程数设置](docs/images/droidspaces-pids-limit.png)

**限制进程数是什么？** 它对应 cgroup v2 的 `pids.max`，限制容器 cgroup 内
**同时存在的任务（进程 + 线程）总数**。每个线程也占用一个任务名额；达到上限后，
新的 `fork()` / `clone()` / 创建线程会失败并返回 `EAGAIN`，已有进程不受影响。
它限制的是“同时存在数量”，不是累计创建总数，也不是 CPU 或内存配额。

**数值怎么设置？**
- 开关必须保持开启；Droidspaces **不能留空保存**。
- 想要“不限制”效果：填写一个远大于内核可能任务总数的正数，例如
  `2147483647`（若输入框限制位数可填 `4194304`）。本机 `kernel.pid_max` 为
  32768、`kernel.threads-max` 为 114737，64 位 Linux 的 `PID_MAX_LIMIT` 为
  4194304，上述数值永远不会触发上限，等效于关闭限制。
- 需要真正限制时：先观察容器实际峰值任务数（容器内可查看
  `/sys/fs/cgroup/pids.current`，宿主机可查看该容器 cgroup 目录下的
  `pids.current`），再把上限设为峰值的约 1.5～2 倍，留出余量。
- 数值过小会导致容器启动失败或应用无法创建线程；数值过大只会削弱防止 fork 炸弹的效果。
- 截图中的 `10240` 只是示例值，不是固定要求。

## 贡献者

见 [CONTRIBUTORS.md](CONTRIBUTORS.md)。

## 致谢

见 [CREDITS.md](CREDITS.md)。

## 许可证

[GPL-2.0](LICENSE)
