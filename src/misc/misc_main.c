// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#include <linux/module.h>
#include <linux/init.h>

#include "core.h"
#include "ds_hook.h"
#include "hk_api.h"
#include "misc.h"
#include "misc_layout.h"
#include "misc_ksym.h"
#include "misc_proc.h"
#include "xt_reg.h"
#include "devtmpfs/devtmpfs.h"
#include "ntsync/ntsync.h"
#include "userns/userns.h"
#ifdef DROID_MISC_DS
#include "cgrouplimits/common.h"
#endif

#ifdef DROID_MISC_DS
int droid_pids_component_init(void);
void droid_pids_component_set_enforce(bool enforce);
void droid_pids_component_exit(void);
int droid_cpu_component_init(void);
void droid_cpu_component_exit(void);
int droid_uart_guard_component_init(void);
void droid_uart_guard_component_exit(void);
int droid_ip6nat_component_init(void);
void droid_ip6nat_component_exit(void);
int droid_macvlan_component_init(void);
void droid_macvlan_component_exit(void);
#endif

bool droid_lkm_misc_verbose;

static unsigned long __nocfi droid_lkm_misc_hk_resolve(const char *name)
{
	return droid_lkm_misc_sym(name);
}


static const struct hk_env droid_lkm_misc_hk_env = {
	.resolve = droid_lkm_misc_hk_resolve,
	.write = hk_write_kernel,
};

static bool droid_lkm_misc_xt_enable = true;
static bool droid_lkm_misc_userns_enable = true;
static bool droid_lkm_misc_devtmpfs_enable = true;
static bool droid_lkm_misc_ntsync_enable = true;
#ifdef DROID_MISC_DS
static bool droid_lkm_misc_pids_enable = true;
static bool droid_lkm_misc_cpu_enable = true;
static bool droid_lkm_misc_uart_guard_enable = true;
static bool droid_lkm_misc_ip6nat_enable = true;
static bool droid_lkm_misc_macvlan_enable = true;
#endif

module_param_named(verbose, droid_lkm_misc_verbose, bool, 0444);
MODULE_PARM_DESC(verbose, "log symbol probes and every registered item");

module_param_named(xt, droid_lkm_misc_xt_enable, bool, 0444);
MODULE_PARM_DESC(xt, "register the ported xt matches and targets");

module_param_named(userns, droid_lkm_misc_userns_enable, bool, 0444);
MODULE_PARM_DESC(userns, "offer the /proc/<pid>/ns/user entry and the fake user namespace");

module_param_named(devtmpfs, droid_lkm_misc_devtmpfs_enable, bool, 0444);
MODULE_PARM_DESC(devtmpfs, "offer the devtmpfs filesystem the kernel was built without");

module_param_named(ntsync, droid_lkm_misc_ntsync_enable, bool, 0444);
MODULE_PARM_DESC(ntsync, "register /dev/ntsync for NT synchronization primitives");

#ifdef DROID_MISC_DS
module_param_named(pids, droid_lkm_misc_pids_enable, bool, 0444);
MODULE_PARM_DESC(pids, "enforce pids.max while keeping the controller available when disabled");

module_param_named(cpu, droid_lkm_misc_cpu_enable, bool, 0444);
MODULE_PARM_DESC(cpu, "emulate the cpu cgroup controller (cpu.max)");

module_param_named(uart_guard, droid_lkm_misc_uart_guard_enable, bool, 0444);
MODULE_PARM_DESC(uart_guard, "guard uart_get_info/console_show against a corrupt tty_port");

module_param_named(ip6nat, droid_lkm_misc_ip6nat_enable, bool, 0444);
MODULE_PARM_DESC(ip6nat, "register the IPv6 nat table (IP6_NF_NAT)");

module_param_named(macvlan, droid_lkm_misc_macvlan_enable, bool, 0444);
MODULE_PARM_DESC(macvlan, "register the macvlan netdevice driver (CONFIG_MACVLAN)");
#endif

module_param_named(captrace, droid_lkm_userns_captrace_on, bool, 0444);
MODULE_PARM_DESC(captrace, "log every capability decision refused for a container task");

static bool droid_lkm_misc_userns_up;
static bool droid_lkm_misc_ntsync_up;
static bool droid_lkm_misc_hk_up;
#ifdef DROID_MISC_DS
static bool droid_lkm_misc_pids_up;
static bool droid_lkm_misc_cpu_up;
static bool droid_lkm_misc_uart_guard_up;
static bool droid_lkm_misc_ip6nat_up;
static bool droid_lkm_misc_macvlan_up;
#endif

/*
 * write 1 to drop devtmpfs' internal mount, which is what keeps a module reference alive
 * and rmmod refused
 */
static int droid_lkm_misc_release_set(const char *val, const struct kernel_param *kp)
{
	bool on;

	if (kstrtobool(val, &on) || !on)
		return -EINVAL;

	return droid_lkm_misc_devtmpfs_release();
}

static const struct kernel_param_ops droid_lkm_misc_release_ops = {
	.set	= droid_lkm_misc_release_set,
};

module_param_cb(release, &droid_lkm_misc_release_ops, NULL, 0200);
MODULE_PARM_DESC(release, "write 1 to drop the devtmpfs internal mount before unloading");

static int __init droid_lkm_misc_init(void)
{
	bool trusted;
	int ret;

	/* the shared prefix check is what keeps a shim from resolving to itself */
	ret = ds_compat_init("droid_lkm_misc", "droid_lkm_");
	if (ret) {
		droid_lkm_misc_err("kallsyms recovery failed: %d\n", ret);
		return ret;
	}

	droid_lkm_misc_info("loaded\n");
	droid_lkm_misc_ksym_probe();

	ret = droid_lkm_misc_ksym_init();
	if (ret) {
		droid_lkm_misc_err("thunk table incomplete: %d\n", ret);
		return ret;
	}

	ret = hk_env_init(&droid_lkm_misc_hk_env);
	if (ret) {
		droid_lkm_misc_err("hk_env_init failed: %d\n", ret);
		return ret;
	}
	droid_lkm_misc_hk_up = true;
	ds_hook_policy_apply();

	/* an offset this build cannot vouch for is not dereferenced: userns stays off */
	droid_lkm_misc_layout_init();
	trusted = droid_lkm_misc_layout_trusted();
	droid_lkm_misc_layout_report();

	ret = droid_lkm_misc_proc_init();
	if (ret)
		droid_lkm_misc_warn("control plane unavailable: %d\n", ret);

	if (droid_lkm_misc_xt_enable) {
		ret = droid_lkm_misc_xt_init();
		if (ret)
			goto err_proc;
	} else {
		droid_lkm_misc_report("xt", "off", "xt=0");
	}

	if (droid_lkm_misc_devtmpfs_enable) {
		ret = droid_lkm_misc_devtmpfs_init();
		if (ret)
			droid_lkm_misc_warn("devtmpfs unavailable: %d\n", ret);
	} else {
		droid_lkm_misc_report("devtmpfs", "off", "devtmpfs=0");
	}

	if (droid_lkm_misc_userns_enable) {
		if (!trusted) {
			droid_lkm_misc_report("userns", "off",
					      "kernel layout not verified");
		} else if (droid_lkm_userns_init()) {
			droid_lkm_misc_warn("userns unavailable\n");
		} else {
			droid_lkm_misc_userns_up = true;
		}
	} else {
		droid_lkm_misc_report("userns", "off", "userns=0");
	}

	if (droid_lkm_misc_ntsync_enable) {
		ret = droid_lkm_ntsync_init();
		if (ret) {
			if (ret == -EEXIST) {
				droid_lkm_misc_report("ntsync", "kernel",
						      "CONFIG_NTSYNC=y");
			} else {
				droid_lkm_misc_warn("ntsync unavailable: %d\n", ret);
				droid_lkm_misc_report("ntsync", "unsupported",
						      "init failed");
			}
		} else {
			droid_lkm_misc_ntsync_up = true;
			droid_lkm_misc_report("ntsync", "ready",
					      "/dev/ntsync registered");
		}
	} else {
		droid_lkm_misc_report("ntsync", "off", "ntsync=0");
	}

#ifdef DROID_MISC_DS
	if (droid_lkm_misc_sym("pids_cgrp_subsys")) {
		droid_lkm_misc_report("pids", "kernel",
				      "CONFIG_CGROUP_PIDS=y");
	} else {
		droid_pids_component_set_enforce(droid_lkm_misc_pids_enable);
		ret = droid_pids_component_init();
		if (ret) {
			droid_lkm_misc_warn("pids unavailable: %d\n", ret);
			droid_lkm_misc_report("pids", "unsupported", "init failed");
		} else {
			droid_lkm_misc_pids_up = true;
			droid_lkm_misc_report("pids", "ready",
					droid_lkm_misc_pids_enable ?
					"pids.max enforced" :
					"pids.max available, enforcement disabled");
		}
	}

	if (droid_lkm_misc_cpu_enable) {
		if (droid_lkm_misc_sym("cpu_max_write")) {
			droid_lkm_misc_report("cpu", "kernel",
					      "CONFIG_CFS_BANDWIDTH=y");
		} else {
			ret = droid_cpu_component_init();
			if (ret) {
				droid_lkm_misc_warn("cpu unavailable: %d\n", ret);
				droid_lkm_misc_report("cpu", "unsupported", "init failed");
			} else {
				droid_lkm_misc_cpu_up = true;
				droid_lkm_misc_report("cpu", "ready", "cpu.max emulated");
			}
		}
	} else {
		droid_lkm_misc_report("cpu", "off", "cpu=0");
	}

	if (droid_lkm_misc_ip6nat_enable) {
		ret = droid_ip6nat_component_init();
		if (ret) {
			droid_lkm_misc_warn("ip6nat unavailable: %d\n", ret);
			droid_lkm_misc_report("ip6nat", "unsupported", "init failed");
		} else {
			droid_lkm_misc_ip6nat_up = true;
			droid_lkm_misc_report("ip6nat", "ready", "IPv6 nat table registered");
		}
	} else {
		droid_lkm_misc_report("ip6nat", "off", "ip6nat=0");
	}

	if (droid_lkm_misc_macvlan_enable) {
		ret = droid_macvlan_component_init();
		if (ret) {
			droid_lkm_misc_warn("macvlan unavailable: %d\n", ret);
			droid_lkm_misc_report("macvlan", "unsupported", "init failed");
		} else {
			droid_lkm_misc_macvlan_up = true;
			droid_lkm_misc_report("macvlan", "ready", "macvlan driver registered");
		}
	} else {
		droid_lkm_misc_report("macvlan", "off", "macvlan=0");
	}

	if (droid_lkm_misc_uart_guard_enable) {
		ret = droid_uart_guard_component_init();
		if (ret) {
			droid_lkm_misc_warn("uart_guard unavailable: %d\n", ret);
			droid_lkm_misc_report("uart_guard", "unsupported", "init failed");
		} else {
			droid_lkm_misc_uart_guard_up = true;
			droid_lkm_misc_report("uart_guard", "ready", "uart guards installed");
		}
	} else {
		droid_lkm_misc_report("uart_guard", "off", "uart_guard=0");
	}

	ret = ctl_extra_init();
	if (ret)
		droid_lkm_misc_warn("cgroup hybrid fallback unavailable: %d\n",
				    ret);
#endif

	ds_hook_report();
	return 0;

err_proc:
	droid_lkm_misc_proc_exit();
	if (droid_lkm_misc_hk_up) {
		ds_hook_exit();
		hk_env_exit();
		droid_lkm_misc_hk_up = false;
	}
	droid_lkm_misc_layout_exit();
	return ret;
}

static void __exit droid_lkm_misc_exit(void)
{
	if (droid_lkm_misc_ntsync_up) {
		droid_lkm_ntsync_exit();
		droid_lkm_misc_ntsync_up = false;
	}
#ifdef DROID_MISC_DS
	ctl_extra_exit();
	if (droid_lkm_misc_uart_guard_up) {
		droid_uart_guard_component_exit();
		droid_lkm_misc_uart_guard_up = false;
	}
	if (droid_lkm_misc_macvlan_up) {
		droid_macvlan_component_exit();
		droid_lkm_misc_macvlan_up = false;
	}
	if (droid_lkm_misc_ip6nat_up) {
		droid_ip6nat_component_exit();
		droid_lkm_misc_ip6nat_up = false;
	}
	if (droid_lkm_misc_cpu_up) {
		droid_cpu_component_exit();
		droid_lkm_misc_cpu_up = false;
	}
	if (droid_lkm_misc_pids_up) {
		droid_pids_component_exit();
		droid_lkm_misc_pids_up = false;
	}
#endif
	if (droid_lkm_misc_userns_up) {
		droid_lkm_userns_exit();
		droid_lkm_misc_userns_up = false;
	}
	droid_lkm_misc_devtmpfs_exit();
	droid_lkm_misc_xt_exit();
	droid_lkm_misc_proc_exit();
	if (droid_lkm_misc_hk_up) {
		ds_hook_exit();
		hk_env_exit();
		droid_lkm_misc_hk_up = false;
	}
	droid_lkm_misc_layout_exit();
	droid_lkm_misc_info("unloaded\n");
}

module_init(droid_lkm_misc_init);
module_exit(droid_lkm_misc_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("container scoped kernel features missing on the stock GKI build");
