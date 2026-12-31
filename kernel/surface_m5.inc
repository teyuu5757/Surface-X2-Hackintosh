// SPDX-License-Identifier: BSD-2-Clause-Patent
// After the normal root selection and authentication.
// M4's CPU-work test requires mockfs and cannot validate the APFS root.
volatile unsigned int surface_m5_apfs_stage;
volatile unsigned int surface_m5_mounts;
volatile unsigned int surface_m5_data_stage;
static bool surface_m5_clone;
static bool surface_m5_desktop;

// What the loader asks the firmware for (boot/SurfaceWindow.h, SURFACE_LARGE), or what it takes if there is no such piece.
static bool
surface_m5_window(uint64_t bytes)
{
    return bytes == (13248ULL << 20) || bytes == (12ULL << 30);
}

static bool
surface_m5_check_apfs(void)
{
    unsigned int mode = 0;
    const uint64_t expected = MNT_RDONLY | MNT_ROOTFS;
    mount_t mp;
    char name[MFSTYPENAMELEN] = {0};

    if (!PE_parse_boot_argn("surface-m5", &mode, sizeof(mode)) || (mode != 5 && mode != 6)) {
        return false;
    }
    // Only the dedicated virt-data loader requests mode 6. Its 12.9 GiB
    // window must fit entirely inside the QEMU virt 16 GiB RAM aperture.
    // The measured tablet allocation starts above the end of this range.
    surface_m5_clone = mode == 6 && gPhysBase >= 0x40000000ULL &&
        real_avail_end <= 0x440000000ULL && surface_m5_window(real_avail_end - gPhysBase);
    // Both desktop builds name the prepared APFS stores. On the tablet,
    // permit this only in the same measured window as the URS0 mapper.
    char store[37] = {0}, isc[37] = {0};
    surface_m5_desktop = mode == 6 &&
        (surface_m5_clone || (gPhysBase == 0x8c0004000ULL &&
        surface_m5_window(real_avail_end - gPhysBase))) &&
        PE_parse_boot_arg_str("surface-m5-root-media", store, sizeof(store)) &&
        PE_parse_boot_arg_str("surface-m5-isc-media", isc, sizeof(isc)) &&
        strnlen(store, sizeof(store)) == 36 && strnlen(isc, sizeof(isc)) == 36 &&
        strcmp(store, isc);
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
surface_m5_mount_role(const char *path, uint32_t role, mount_t origin, bool writable)
{
    vfs_context_t ctx = vfs_context_kernel();
    mount_t mp = NULL;
    vnode_t vp = NULLVP;
    char name[MFSTYPENAMELEN] = {0};
    if (writable &&
        !(role == KERNEL_MOUNT_DATAVOL && (surface_m5_clone || surface_m5_desktop)) &&
        !(role == KERNEL_MOUNT_PREBOOTVOL && surface_m5_desktop)) {
        return NULL;
    }
    const int flags = writable ? 0 : MNT_RDONLY;
    int error = kernel_mount("apfs", NULLVP, NULLVP, path, origin, 0,
        flags | MNT_NOFOLLOW, role, ctx);
    printf("Surface M5 APFS mount role=%x error=%d\n", role, error);
    if (!error) {
        error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW_ANY, &vp, ctx);
    }
    if (!error) {
        mp = vnode_mount(vp);
        if (mp) {
            vfs_name(mp, name);
        }
        if (!mp || mp == origin || !vnode_isvroot(vp) || strcmp(name, "apfs") ||
            (vfs_flags(mp) & MNT_ROOTFS) || strcmp(vfs_statfs(mp)->f_mntonname, path)) {
            mp = NULL;
            error = EINVAL;
        }
        vnode_put(vp);
    }
    if (mp && writable && vfs_isrdonly(mp) && !(vfs_flags(mp) & MNT_SNAPSHOT)) {
        // Mount-by-role may inherit the sealed root's read-only state.
        // Ask VFS to update the same volume through its normal mount path.
        const int keep = (int)vfs_flags(mp) & ~(MNT_RDONLY | MNT_CMDFLAGS);
        printf("Surface M5 APFS %s initial flags=%x\n", path, (int)vfs_flags(mp));
        error = kernel_mount("apfs", NULLVP, NULLVP, path, NULL, 0,
            keep | MNT_UPDATE | MNT_NOFOLLOW, 0, ctx);
        printf("Surface M5 APFS %s update error=%d flags=%x\n", path, error, (int)vfs_flags(mp));
    }
    if (mp && !error && (vfs_flags(mp) & (MNT_ROOTFS | MNT_RDONLY)) != flags) {
        error = EROFS;
    }
    printf("Surface M5 APFS %s %s error=%d\n", path,
        writable ? (surface_m5_clone ? "clone-rw" : "rw") : "read-only", error);
    return error ? NULL : mp;
}

// One new file at the root of the disposable Data volume. Refuse existing
// entries and symlinks. Close, flush and reopen to test the VFS path. The
// host independently verifies the file after QEMU exits, then drops the clone.
static int
surface_m5_clone_io(mount_t data, bool writing)
{
    static const char path[] = "/System/Volumes/Data/.surface-m5-clone-check";
    static unsigned char block[4096];
    vfs_context_t ctx = vfs_context_kernel();
    vnode_t vp = NULLVP;
    // VNODE_LOOKUP_NOFOLLOW_ANY covers the entire path. XNU rejects an
    // additional O_NOFOLLOW on the final component with EINVAL.
    const int flags = writing ? (FWRITE | O_CREAT | O_EXCL) : FREAD;
    int error = vnode_open(path, flags, 0644, VNODE_LOOKUP_NOFOLLOW_ANY, &vp, ctx);
    if (error) {
        printf("Surface M5 APFS clone open writing=%d error=%d\n", writing, error);
        return error;
    }
    if (vnode_mount(vp) != data || !vnode_isreg(vp)) {
        error = EINVAL;
    } else {
        int resid = 0;
        for (unsigned int i = 0; i < sizeof(block); i++) {
            block[i] = writing ? (unsigned char)(i * 37 + i / 256 + 11) : 0;
        }
        error = vn_rdwr(writing ? UIO_WRITE : UIO_READ, vp, (caddr_t)block, sizeof(block),
            0, UIO_SYSSPACE, writing ? IO_SYNC : 0, vfs_context_ucred(ctx), &resid,
            vfs_context_proc(ctx));
        if (!error && resid) {
            error = EIO;
        }
        if (!error && writing) {
            error = VNOP_FSYNC(vp, MNT_WAIT, ctx);
        } else if (!error) {
            for (unsigned int i = 0; i < sizeof(block); i++) {
                if (block[i] != (unsigned char)(i * 37 + i / 256 + 11)) {
                    error = EIO;
                    break;
                }
            }
        }
    }
    int close_error = vnode_close(vp, flags, ctx);
    return error ? error : close_error;
}

static void
surface_m5_mount_group(void)
{
    if (surface_m5_apfs_stage != 2) {
        return;
    }
    mount_t origin = vnode_mount(rootvnode);
    mount_t preboot = surface_m5_mount_role("/System/Volumes/Preboot",
        KERNEL_MOUNT_PREBOOTVOL, origin, surface_m5_desktop);
    if (preboot) {
        surface_m5_mounts |= 1;
    }
    if (!preboot) {
        return;
    }
    mount_t data = surface_m5_mount_role("/System/Volumes/Data",
        KERNEL_MOUNT_DATAVOL, origin, surface_m5_clone || surface_m5_desktop);
    if (data && data != preboot) {
        surface_m5_mounts |= 2;
    }
    printf("Surface M5 APFS volume roles=%u\n", surface_m5_mounts);
    if (surface_m5_clone && surface_m5_mounts == 3 &&
        (vfs_flags(origin) & MNT_RDONLY) &&
        (surface_m5_desktop || (vfs_flags(preboot) & MNT_RDONLY))) {
        surface_m5_data_stage = 1;
        int error = surface_m5_clone_io(data, true);
        if (!error) {
            surface_m5_data_stage = 2;
            error = VFS_SYNC(data, MNT_WAIT, vfs_context_kernel());
        }
        if (!error) {
            surface_m5_data_stage = 3;
            error = surface_m5_clone_io(data, false);
        }
        if (!error) {
            surface_m5_data_stage = 4;
        }
        printf("Surface M5 APFS clone I/O stage=%u error=%d\n", surface_m5_data_stage, error);
    }
}
