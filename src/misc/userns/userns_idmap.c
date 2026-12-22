// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 *
 * idmapped bind mounts on a kernel built without CONFIG_USER_NS.
 *
 * mount_setattr() turns the userns fd into kattr->mnt_userns through
 * get_user_ns(), which this kernel compiles to an unconditional
 * &init_user_ns because CONFIG_USER_NS is off.  build_mount_idmapped() then
 * stores the initial namespace, and can_idmap_mount() rejects it because it
 * equals the filesystem's s_user_ns.  The syscall can therefore never create
 * an idmapped mount.
 *
 * The wrapper below keeps the kernel's own work for every other attribute:
 * it strips MOUNT_ATTR_IDMAP from the user's mount_attr, lets the real
 * mount_setattr() validate and commit the rest, then attaches the fake
 * namespace to the vfsmount.  cleanup_mnt() returns the reference when the
 * mount is finally freed, since the kernel's put_user_ns() is also a stub.
 */

#include <linux/atomic.h>
#include <linux/capability.h>
#include <linux/cred.h>
#include <linux/err.h>
#include <linux/fcntl.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/mount.h>
#include <linux/namei.h>
#include <linux/nsproxy.h>
#include <linux/ns_common.h>
#include <linux/proc_ns.h>
#include <linux/ptrace.h>
#include <linux/sched.h>
#include <linux/security.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <asm/barrier.h>

#include <uapi/linux/mount.h>

#include "misc.h"
#include "misc_layout.h"
#include "misc_proc.h"
#include "userns.h"
#include "ds_hook.h"

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 12, 0) && \
    LINUX_VERSION_CODE < KERNEL_VERSION(6, 3, 0)

#define DROID_LKM_USERNS_IDMAP_BUILT 1

struct mount;

typedef bool (*droid_lkm_userns_proc_ns_file_t)(const struct file *file);
typedef int (*droid_lkm_userns_user_path_at_t)(int dfd, const char __user *name,
		unsigned flags, struct path *path, int *empty);

static struct ds_hook droid_lkm_userns_mountsetattr_hook;
static struct ds_hook droid_lkm_userns_cleanupmnt_hook;

static long (*droid_lkm_userns_mountsetattr_orig)(const struct pt_regs *regs);
static void (*droid_lkm_userns_cleanupmnt_orig)(struct mount *mnt);
static droid_lkm_userns_proc_ns_file_t droid_lkm_userns_proc_ns_file;
static droid_lkm_userns_user_path_at_t droid_lkm_userns_user_path_at;

static bool droid_lkm_userns_idmap_ready;

static inline struct user_namespace **droid_lkm_userns_vm_userns_slot(
		struct vfsmount *vfsmnt)
{
	return (struct user_namespace **)((char *)vfsmnt +
					  droid_lkm_misc_vfsmount_mnt_userns_off);
}

static inline struct user_namespace *droid_lkm_userns_vm_userns(
		const struct vfsmount *vfsmnt)
{
	return *(struct user_namespace * const *)((const char *)vfsmnt +
						  droid_lkm_misc_vfsmount_mnt_userns_off);
}

static inline struct dentry *droid_lkm_userns_vm_root(
		const struct vfsmount *vfsmnt)
{
	return *(struct dentry * const *)((const char *)vfsmnt +
					  droid_lkm_misc_vfsmount_mnt_root_off);
}

static inline struct super_block *droid_lkm_userns_vm_sb(
		const struct vfsmount *vfsmnt)
{
	return *(struct super_block * const *)((const char *)vfsmnt +
					       droid_lkm_misc_vfsmount_mnt_sb_off);
}

static inline struct mnt_namespace *droid_lkm_userns_mount_ns(
		const struct mount *mnt)
{
	return *(struct mnt_namespace * const *)((const char *)mnt +
						 droid_lkm_misc_mount_mnt_ns_off);
}

static inline struct mount *droid_lkm_userns_real_mount(
		struct vfsmount *vfsmnt)
{
	return (struct mount *)((char *)vfsmnt - droid_lkm_misc_mount_mnt_off);
}

static bool droid_lkm_userns_mnt_is_anon(const struct mount *mnt)
{
	struct mnt_namespace *ns = droid_lkm_userns_mount_ns(mnt);
	u64 seq;

	if (IS_ERR_OR_NULL(ns))
		return false;
	seq = READ_ONCE(*(u64 *)((char *)ns + droid_lkm_misc_mntns_seq_off));
	return seq == 0;
}

/*
 * release the namespace reference carried by a mount whose idmap we set.
 * The kernel's own free_vfsmnt() calls put_user_ns(), which is a no-op when
 * CONFIG_USER_NS is off, so nothing else would drop it.
 */
static void droid_lkm_userns_mount_release(struct mount *mnt)
{
	struct vfsmount *vfsmnt;
	struct user_namespace **slot;
	struct user_namespace *uns;
	struct droid_lkm_userns *u;

	if (!mnt || !droid_lkm_userns_idmap_ready || !droid_lkm_misc_vfsmount_ok)
		return;

	vfsmnt = (struct vfsmount *)((char *)mnt + droid_lkm_misc_mount_mnt_off);
	slot = droid_lkm_userns_vm_userns_slot(vfsmnt);
	uns = READ_ONCE(*slot);
	if (!uns || uns == droid_lkm_userns_init_uns)
		return;

	u = droid_lkm_userns_from_ns(uns);
	if (!u)
		return;

	WRITE_ONCE(*slot, droid_lkm_userns_init_uns);
	droid_lkm_userns_put(u);
}

DROID_LKM_ENTRY __nocfi noinline void
droid_lkm_userns_cleanupmnt_wrap(struct mount *mnt)
{
	typeof(droid_lkm_userns_cleanupmnt_orig) orig = ds_hook_call_orig(
		&droid_lkm_userns_cleanupmnt_hook,
		droid_lkm_userns_cleanupmnt_orig);

	if (!orig) {
		ds_hook_leave(&droid_lkm_userns_cleanupmnt_hook);
		return;
	}

	droid_lkm_userns_mount_release(mnt);
	orig(mnt);
	ds_hook_leave(&droid_lkm_userns_cleanupmnt_hook);
}

static int droid_lkm_userns_may_mount(const struct cred *cred)
{
	struct nsproxy *nsp;
	struct mnt_namespace *mnt_ns;
	struct user_namespace *ns;

	if (!cred || !droid_lkm_misc_mntns_user_ns_ok)
		return -EPERM;

	nsp = droid_lkm_misc_task_nsproxy(current);
	if (!nsp || !nsp->mnt_ns)
		return -EPERM;
	mnt_ns = nsp->mnt_ns;
	ns = *(struct user_namespace **)((char *)mnt_ns +
					 droid_lkm_misc_mntns_user_ns_off);
	if (droid_lkm_userns_capable(cred, ns, CAP_SYS_ADMIN, CAP_OPT_NONE))
		return -EPERM;
	return 0;
}

static __nocfi noinline int droid_lkm_userns_mount_idmap(struct pt_regs *regs,
						     const struct mount_attr *attr)
{
	const struct cred *cred;
	struct file *userns_file = NULL;
	struct ns_common *ns;
	struct user_namespace *mnt_userns;
	struct droid_lkm_userns *u;
	struct path target;
	struct vfsmount *vfsmnt;
	struct mount *mnt;
	struct super_block *sb;
	struct user_namespace *fs_userns;
	struct user_namespace *old_userns;
	unsigned int lookup_flags;
	struct mount_attr modified, saved;
	bool need_real = false;
	int ret;

	cred = droid_lkm_misc_task_cred(current);
	if (!cred)
		return -EPERM;

	if (attr->attr_clr & MOUNT_ATTR_IDMAP)
		return -EINVAL;

	ret = droid_lkm_userns_may_mount(cred);
	if (ret)
		return ret;

	if (attr->userns_fd > INT_MAX)
		return -EINVAL;

	userns_file = fget((unsigned int)attr->userns_fd);
	if (!userns_file)
		return -EBADF;

	if (!droid_lkm_userns_proc_ns_file(userns_file)) {
		ret = -EINVAL;
		goto out_file;
	}

	ns = get_proc_ns(file_inode(userns_file));
	if (!ns || !ns->ops || ns->ops != droid_lkm_userns_ops()) {
		/* another kind of namespace, or a namespace the kernel owns:
		 * leave its status to the original call
		 */
		ret = -EINVAL;
		goto out_file;
	}

	mnt_userns = container_of(ns, struct user_namespace, ns);
	u = droid_lkm_userns_from_ns(mnt_userns);
	if (!u || mnt_userns == droid_lkm_userns_init_uns) {
		ret = -EINVAL;
		goto out_file;
	}

	if (droid_lkm_userns_capable(cred, mnt_userns, CAP_SYS_ADMIN,
				     CAP_OPT_NONE)) {
		ret = -EPERM;
		goto out_file;
	}

	lookup_flags = LOOKUP_FOLLOW | LOOKUP_AUTOMOUNT;
	if (regs->regs[2] & AT_SYMLINK_NOFOLLOW)
		lookup_flags &= ~LOOKUP_FOLLOW;
	if (regs->regs[2] & AT_NO_AUTOMOUNT)
		lookup_flags &= ~LOOKUP_AUTOMOUNT;
	if (regs->regs[2] & AT_EMPTY_PATH)
		lookup_flags |= LOOKUP_EMPTY;

	ret = droid_lkm_userns_user_path_at((int)regs->regs[0],
			(const char __user *)regs->regs[1],
			lookup_flags, &target, NULL);
	if (ret)
		goto out_file;

	vfsmnt = target.mnt;
	if (target.dentry != droid_lkm_userns_vm_root(vfsmnt)) {
		ret = -EINVAL;
		goto out_path;
	}

	mnt = droid_lkm_userns_real_mount(vfsmnt);
	sb = droid_lkm_userns_vm_sb(vfsmnt);
	if (!sb || !sb->s_type) {
		ret = -EINVAL;
		goto out_path;
	}

	if (!droid_lkm_userns_mnt_is_anon(mnt)) {
		ret = -EINVAL;
		goto out_path;
	}

	if (!(sb->s_type->fs_flags & FS_ALLOW_IDMAP)) {
		ret = -EINVAL;
		goto out_path;
	}

	fs_userns = sb->s_user_ns;
	if (mnt_userns == fs_userns) {
		ret = -EINVAL;
		goto out_path;
	}

	old_userns = droid_lkm_userns_vm_userns(vfsmnt);
	if (old_userns != fs_userns) {
		ret = -EPERM;
		goto out_path;
	}

	if (droid_lkm_userns_capable(cred, fs_userns, CAP_SYS_ADMIN,
				     CAP_OPT_NONE)) {
		ret = -EPERM;
		goto out_path;
	}

	if (!droid_lkm_userns_get(u)) {
		ret = -EINVAL;
		goto out_path;
	}

	/*
	 * Let the kernel validate and apply every attribute except IDMAP.
	 * The user's struct is restored right after, so the syscall's visible
	 * state is unchanged outside the mount itself.
	 */
	saved = *attr;
	modified = *attr;
	modified.attr_set &= ~MOUNT_ATTR_IDMAP;
	modified.userns_fd = 0;
	need_real = modified.attr_set || modified.attr_clr || modified.propagation;

	if (need_real) {
		if (copy_to_user((void __user *)regs->regs[3], &modified,
				 sizeof(modified))) {
			ret = -EFAULT;
			droid_lkm_userns_put(u);
			goto out_path;
		}
		ret = droid_lkm_userns_mountsetattr_orig(regs);
		if (copy_to_user((void __user *)regs->regs[3], &saved,
				 sizeof(saved)) && !ret)
			ret = -EFAULT;
		if (ret) {
			droid_lkm_userns_put(u);
			goto out_path;
		}
	}

	smp_store_release(droid_lkm_userns_vm_userns_slot(vfsmnt), &u->uns);
	/* the mount now owns the reference taken above */
	ret = 0;

out_path:
	path_put(&target);
out_file:
	fput(userns_file);
	return ret;
}

DROID_LKM_ENTRY __nocfi noinline long
droid_lkm_userns_mountsetattr_wrap(const struct pt_regs *regs)
{
	typeof(droid_lkm_userns_mountsetattr_orig) orig = ds_hook_call_orig(
		&droid_lkm_userns_mountsetattr_hook,
		droid_lkm_userns_mountsetattr_orig);
	struct mount_attr attr;
	unsigned int flags;
	size_t usize;
	int ret;

	if (!orig) {
		ds_hook_leave(&droid_lkm_userns_mountsetattr_hook);
		return -EINVAL;
	}

	if (!regs || !droid_lkm_userns_idmap_ready ||
	    !droid_lkm_misc_vfsmount_ok || !droid_lkm_misc_mount_ok) {
		ret = orig(regs);
		ds_hook_leave(&droid_lkm_userns_mountsetattr_hook);
		return ret;
	}

	flags = (unsigned int)regs->regs[2];
	usize = regs->regs[4];

	if (flags & ~(AT_EMPTY_PATH | AT_RECURSIVE |
		      AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT)) {
		ret = -EINVAL;
		goto out;
	}
	if (usize < MOUNT_ATTR_SIZE_VER0) {
		ret = -EINVAL;
		goto out;
	}
	if (usize > PAGE_SIZE) {
		ret = -E2BIG;
		goto out;
	}

	ret = copy_struct_from_user(&attr, sizeof(attr),
			(const void __user *)regs->regs[3], usize);
	if (ret)
		goto out;

	if (!((attr.attr_set | attr.attr_clr) & MOUNT_ATTR_IDMAP)) {
		ret = orig(regs);
		goto out;
	}

	ret = droid_lkm_userns_mount_idmap((struct pt_regs *)regs, &attr);

out:
	ds_hook_leave(&droid_lkm_userns_mountsetattr_hook);
	return ret;
}

static void droid_lkm_userns_idmap_unhook(void)
{
	if (droid_lkm_userns_cleanupmnt_hook.live &&
	    !ds_hook_remove(&droid_lkm_userns_cleanupmnt_hook))
		WRITE_ONCE(droid_lkm_userns_cleanupmnt_orig, NULL);
	if (droid_lkm_userns_mountsetattr_hook.live &&
	    !ds_hook_remove(&droid_lkm_userns_mountsetattr_hook))
		WRITE_ONCE(droid_lkm_userns_mountsetattr_orig, NULL);
}

int droid_lkm_userns_idmap_init(void)
{
	int ret;

	if (!droid_lkm_misc_vfsmount_ok || !droid_lkm_misc_mount_ok ||
	    !droid_lkm_misc_mntns_user_ns_ok || !droid_lkm_misc_mntns_seq_ok) {
		droid_lkm_misc_report("userns idmap", "unsupported",
				      "mount layout not verified");
		return -EOPNOTSUPP;
	}

	droid_lkm_userns_proc_ns_file =
		(droid_lkm_userns_proc_ns_file_t)droid_lkm_misc_sym("proc_ns_file");
	droid_lkm_userns_user_path_at =
		(droid_lkm_userns_user_path_at_t)droid_lkm_misc_sym("user_path_at_empty");
	if (!droid_lkm_userns_proc_ns_file || !droid_lkm_userns_user_path_at) {
		droid_lkm_misc_report("userns idmap", "unsupported",
				      "path or nsfs helper missing");
		return -ENOENT;
	}

	ret = ds_hook_install_guard(&droid_lkm_userns_cleanupmnt_hook,
			"cleanup_mnt", "droid_lkm_userns_cleanupmnt_wrap",
			DS_HOOK_GUARD_CALLER,
			(void **)&droid_lkm_userns_cleanupmnt_orig);
	if (ret) {
		droid_lkm_misc_warn("hook cleanup_mnt failed: %d\n", ret);
		droid_lkm_misc_report("userns idmap", "unsupported",
				      "cleanup_mnt hook failed");
		return ret;
	}

	ret = ds_hook_install_guard(&droid_lkm_userns_mountsetattr_hook,
			"__arm64_sys_mount_setattr",
			"droid_lkm_userns_mountsetattr_wrap",
			DS_HOOK_GUARD_CALLER,
			(void **)&droid_lkm_userns_mountsetattr_orig);
	if (ret) {
		droid_lkm_misc_warn("hook __arm64_sys_mount_setattr failed: %d\n",
				    ret);
		WRITE_ONCE(droid_lkm_userns_cleanupmnt_orig, NULL);
		(void)ds_hook_remove(&droid_lkm_userns_cleanupmnt_hook);
		droid_lkm_misc_report("userns idmap", "unsupported",
				      "mount_setattr hook failed");
		return ret;
	}

	droid_lkm_userns_idmap_ready = true;
	droid_lkm_misc_report("userns idmap", "ready",
			      "mount_setattr IDMAP via fake userns");
	return 0;
}

void droid_lkm_userns_idmap_exit(void)
{
	droid_lkm_userns_idmap_ready = false;
	smp_wmb();
	droid_lkm_userns_idmap_unhook();
}

#else

#define DROID_LKM_USERNS_IDMAP_BUILT 0

int droid_lkm_userns_idmap_init(void)
{
	return 0;
}

void droid_lkm_userns_idmap_exit(void)
{
}

#endif
