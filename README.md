# droid_lkm

English | [中文](README_zh.md)

Out-of-tree kernel modules that provide missing namespace and IPC features
(`CONFIG_SYSVIPC`, `CONFIG_POSIX_MQUEUE`, `CONFIG_PID_NS`, `CONFIG_IPC_NS`)
for stock GKI kernels. It enables container runtimes like Droidspaces without
kernel recompilation or struct layout modifications, preserving vendor module
compatibility.

## Support Matrix

| Kernel Version | Android Version | Target |
| :--- | :--- | :--- |
| **5.10** | Android 12 | `android12-5.10` |
| **5.10** | Android 13 | `android13-5.10` |
| **5.15** | Android 13 | `android13-5.15` |
| **5.15** | Android 14 | `android14-5.15` |
| **6.1** | Android 14 | `android14-6.1` |
| **6.6** | Android 15 | `android15-6.6` |
| **6.12** | Android 16 | `android16-6.12` |
| **6.18** | Android 17 | `android17-6.18` |

The optional `droid_lkm_misc.ko` is built for 5.15 through 6.18 (`devtmpfs`,
`xt_addrtype`, and fake user namespaces for selected sandbox workloads;
rootless containers are unsupported). On 5.15 / 6.18 it also supplies the
missing Droidspaces container features: the IPv6 NAT `nat` table (using the
kernel's IPv6 MASQUERADE target), macvlan, cgroup pids/cpu limit emulation
(automatically skipped when the kernel has the real controllers), and the
uart attribute read guard.

With `CONFIG_PID_NS=n`, the `main` backend retains published PID namespaces
until reboot because the kernel can still hold uncounted references. The
system-wide limit is 4096 per boot; further creation fails with `ENOSPC`.
Check `pidns objects` in `/proc/droid_lkm/features` before long runs.

## 5.15 Standalone Module

The `android13-5.15` build is also published as a standalone module for
Android 13 devices running a 5.15 GKI kernel. On kernels built without
`CONFIG_USER_NS`, the misc module supplies fake user namespaces, `projid_map`
and idmapped mounts (`mount_setattr` with `MOUNT_ATTR_IDMAP`), so **Droidspaces
`check` passes every item (all green)**, including *Owner-mapped bind mounts*.
It also provides the **ntsync** driver (`/dev/ntsync`) for NT synchronization
primitives when the kernel lacks `CONFIG_NTSYNC`, with SELinux labeling handled
by the module.

## Required Droidspaces Setting: Limit PIDs

Before starting a container with the 5.15 standalone module, open the container
edit page in Droidspaces, go to **Resource Limits**, and enable **Limit PIDs**.
The switch must stay enabled; otherwise container startup may fail: the module
emulates the pids controller and exposes `pids.max`, and Droidspaces only writes
`pids_limit` / enables that cgroup configuration when the option is on.

![Droidspaces Limit PIDs setting](docs/images/droidspaces-pids-limit.png)

**What does this limit mean?** It is the cgroup v2 `pids.max` cap: the maximum
number of tasks (processes **and** threads) that may exist at the same time
inside the container's cgroup. Every thread counts as one task. Once the cap is
reached, new `fork()` / `clone()` / thread creation calls fail with `EAGAIN`;
running tasks are unaffected. It limits the concurrent count, not the total
number ever created, and it is not a CPU or memory quota.

**How should the value be chosen?**
- Keep the switch enabled; Droidspaces **cannot save an empty value**.
- To get an effectively unlimited setup: enter a positive number far above any
  task count the kernel can reach, for example `2147483647` (or `4194304` if the
  input has a digit limit). On this kernel `kernel.pid_max` is 32768,
  `kernel.threads-max` is 114737, and 64-bit Linux `PID_MAX_LIMIT` is 4194304;
  such values can never be reached, so the limit is effectively disabled.
- If you want a real cap: observe the container's actual peak task count (inside
  the container check `/sys/fs/cgroup/pids.current`; on the host check
  `pids.current` in the container's cgroup directory), then set the limit to
  roughly 1.5–2× that peak to leave headroom.
- Too small a value can make container startup fail or applications fail to
  create threads; a very large value only weakens fork-bomb protection.
- The `10240` in the screenshot is only an example, not a fixed requirement.

## Contributors

See [CONTRIBUTORS.md](CONTRIBUTORS.md).

## Credits

See [CREDITS.md](CREDITS.md).

## License

[GPL-2.0](LICENSE)
