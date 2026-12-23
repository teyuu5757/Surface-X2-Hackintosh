// SPDX-License-Identifier: MIT
// After the normal root selection and authentication.
// M4's CPU-work test requires mockfs and cannot validate the APFS root.
volatile unsigned int surface_m5_apfs_stage;
volatile unsigned int surface_m5_mounts;

static bool
surface_m5_check_apfs(void)
{
    unsigned int mode = 0;
    const uint64_t expected = MNT_RDONLY | MNT_ROOTFS;
    mount_t mp;
    char name[MFSTYPENAMELEN] = {0};

    if (!PE_parse_boot_argn("surface-m5", &mode, sizeof(mode)) || mode != 5) {
        return false;
    }
    surface_m5_apfs_stage = 1;
    if (rootvnode && vnode_isvroot(rootvnode) && (mp = vnode_mount(rootvnode))) {
        vfs_name(mp, name);
        if (!strcmp(name, "apfs") && !strncmp(rootdevice, "disk", 4) &&
            (vfs_flags(mp) & expected) == expected) {
            surface_m5_apfs_stage = 2;
        }
    }
    printf("Surface M5 APFS read-only root stage=%u\n", surface_m5_apfs_stage);
    return true;
}

// Use the filesystem's volume-group lookup. No disk units, local volume
// identifiers or paths taken from boot arguments are accepted here.
static mount_t
surface_m5_mount_role(const char *path, uint32_t role, mount_t origin)
{
    vfs_context_t ctx = vfs_context_kernel();
    mount_t mp = NULL;
    vnode_t vp = NULLVP;
    char name[MFSTYPENAMELEN] = {0};
    int error = kernel_mount("apfs", NULLVP, NULLVP, path, origin, 0,
        MNT_RDONLY | MNT_NOFOLLOW, role, ctx);
    if (!error) {
        error = vnode_lookup(path, 0, &vp, ctx);
    }
    if (!error) {
        mp = vnode_mount(vp);
        if (mp) {
            vfs_name(mp, name);
        }
        if (!mp || mp == origin || !vnode_isvroot(vp) || strcmp(name, "apfs") ||
            (vfs_flags(mp) & (MNT_ROOTFS | MNT_RDONLY)) != MNT_RDONLY) {
            mp = NULL;
            error = EINVAL;
        }
        vnode_put(vp);
    }
    printf("Surface M5 APFS %s read-only error=%d\n", path, error);
    return mp;
}

static void
surface_m5_mount_group(void)
{
    if (surface_m5_apfs_stage != 2) {
        return;
    }
    mount_t origin = vnode_mount(rootvnode);
    mount_t preboot = surface_m5_mount_role("/System/Volumes/Preboot",
        KERNEL_MOUNT_PREBOOTVOL, origin);
    if (preboot) {
        surface_m5_mounts |= 1;
    }
    mount_t data = surface_m5_mount_role("/System/Volumes/Data",
        KERNEL_MOUNT_DATAVOL, origin);
    if (data && data != preboot) {
        surface_m5_mounts |= 2;
    }
    printf("Surface M5 APFS volume roles=%u\n", surface_m5_mounts);
}
