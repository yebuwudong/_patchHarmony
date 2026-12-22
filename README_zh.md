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

## 限制进程数（资源限制 → 限制进程数）

Droidspaces 容器编辑页面中的 **资源限制 → 限制进程数**（Limit PIDs）是可选设置，
不必为了启动容器而强制打开。2.1.5 及更早版本存在模块缺陷：仿真的 `pids.max`
在未设置限制时读出来是 `0`，systemd 读取后会触发断言
`Assertion 't > 0' failed at src/basic/limits-util.c` 导致容器退出；
**2.1.6 已修复**，未设置/无限制时与上游 cgroup 一致返回 `max`。

![Droidspaces 限制进程数设置](docs/images/droidspaces-pids-limit.png)

**它是什么意思？** 它对应 cgroup v2 的 `pids.max`，限制容器 cgroup 内
**同时存在的任务（进程 + 线程）总数**。每个线程也占用一个任务名额；达到上限后，
新的 `fork()` / `clone()` / 创建线程会失败并返回 `EAGAIN`，已有进程不受影响。
它限制的是“同时存在数量”，不是累计创建总数，也不是 CPU/内存配额。

**如何设置？**
- 不需要限制：关闭该开关即可（2.1.6 及以上版本可正常启动容器）。
- 需要限制：打开开关并填写数值。可先在容器内观察 `/sys/fs/cgroup/pids.current`
  的峰值（进程 + 线程），再把上限设为峰值的约 1.5～2 倍留出余量。
- Droidspaces App 输入框最多 7 位并自动封顶为 `4194304`（64 位 Linux 的
  `PID_MAX_LIMIT`）；该值远大于本机 `kernel.pid_max` / `kernel.threads-max`，
  等效于不限制。仍在使用 2.1.5 时可临时开启开关并填 `4194304` 规避启动问题。
- 数值过小（接口最小值为 16）会导致容器启动失败或应用无法创建线程。

## 贡献者

见 [CONTRIBUTORS.md](CONTRIBUTORS.md)。

## 致谢

见 [CREDITS.md](CREDITS.md)。

## 许可证

[GPL-2.0](LICENSE)
