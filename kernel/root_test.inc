// SPDX-License-Identifier: BSD-2-Clause-Patent
// Read-only M2/M3 mount diagnostics. No access to raw disk memory.
volatile unsigned int surface_m2_root_stage;
volatile int surface_m2_root_error;
volatile uint64_t surface_m2_root_sample;

static void
surface_m2_check_root(void)
{
	const uint64_t flags = MNT_ROOTFS | MNT_RDONLY;
	vnode_t file = NULLVP;
	mount_t mp;
	char name[MFSTYPENAMELEN] = {0};
	uint64_t sample = 0;
	int error, resid = sizeof(sample);

	if (surface_m2_root_stage != 2 || !rootvnode || !vnode_isvroot(rootvnode) ||
	    strcmp(rootdevice, "md0") || !(mp = vnode_mount(rootvnode)) ||
	    (vfs_flags(mp) & flags) != flags) {
		surface_m2_root_error = ENODEV;
		return;
	}
	vfs_name(mp, name);
	if (strcmp(name, "mockfs")) {
		surface_m2_root_error = EINVAL;
		return;
	}
	surface_m2_root_stage = 3;
	error = vnode_lookup("/probe.bin", 0, &file, vfs_context_kernel());
	if (error == 0) {
		if (!vnode_isreg(file) || vnode_mount(file) != mp) {
			error = EINVAL;
		} else {
			// Cross a 4 KiB boundary within the second N4KROOT file.
			error = vn_rdwr(UIO_READ, file, (caddr_t)&sample, sizeof(sample),
			    4092, UIO_SYSSPACE, 0, vfs_context_ucred(vfs_context_kernel()),
			    &resid, kernproc);
		}
		vnode_put(file);
	}
	if (error || resid) {
		surface_m2_root_error = error ? error : EIO;
		return;
	}
	surface_m2_root_sample = sample;
	surface_m2_root_stage = 4;
}
