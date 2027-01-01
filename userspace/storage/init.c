// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Static PID 1 for the M5 diagnostic. There is no persistent write syscall
// in the test. The two route builds have no block I/O code at all.
#define DARWIN_SYSCALL_USE_SDK_TYPES
#include "../probe/common.h"
#include <sys/mount.h>
#include <stdbool.h>
#ifdef M5_URS1_TEST
#include <sys/syscall.h>
#endif
#include "../../drivers/usb/SurfaceUSB.h"
#ifndef M5_PORT
#error missing M5_PORT
#endif

static int tty;
static struct M5Report report;

static void hex(const char *name, unsigned n)
{
    static char buf[8];
    fd_puts(tty,name);
    for (int j=7;j>=0;--j) { buf[j]="0123456789abcdef"[n&15]; n>>=4; }
    sys_write(tty,buf,8);
}

static int query(const char *name, size_t n, void *out, size_t size)
{
    size_t actual = size;
    return !darwin_syscall6(274,(uint64_t)name,n,(uint64_t)out,(uint64_t)&actual,0,0,0) && actual==size;
}
#define QUERY(name,v) query(name,sizeof(name)-1,&(v),sizeof(v))

#if M5_PORT >= 2
#include "../../drivers/storage/Media.h"
static M5Reader reader;
#if M5_PORT == 3
static unsigned reads, lastSector, readErrors;
#endif
static int read_sector(void *ctx, unsigned lba, unsigned char *sector)
{
    int ok = darwin_syscall6(153,*(int *)ctx,(uint64_t)sector,512,(uint64_t)lba*512,0,0,0) == 512;
#if M5_PORT == 3
    ++reads;
    lastSector = lba;
    if (!ok) ++readErrors;
#endif
    return ok;
}

static int verify_media(void)
{
    if (!m5_disk_ready(&report)) return 0;
    static char path[16] = "/dev/rdisk";
    int i=10;
    if (report.disk >= 10) path[i++] = '0'+report.disk/10;
    path[i++] = '0'+report.disk%10;
    int fd = sys_open(path,O_RDONLY,0);
    if (fd < 0) return 0;
    reader.read = read_sector;
    reader.ctx = &fd;
#ifdef M5_URS1_TEST
    int ok = m5_primary_header(&reader);
#else
    int ok = m5verify(&reader);
#endif
    sys_close(fd);
    return ok;
}
#endif

#if M5_PORT == 2 || defined(M5_URS1_TEST)
static void wait_tick(void)
{
    struct darwin_timeval tick = { .tv_usec = 125000 };
    (void)darwin_syscall6(SYS_select,0,0,0,0,(uint64_t)&tick,0,0);
}
#endif

__attribute__((noreturn, used, noinline, aligned(16384), section("__TEXT,__result")))
void finish(int pass, unsigned stage, unsigned disks, unsigned data, unsigned kb, unsigned mouse, unsigned irq)
{
    __asm__ volatile("" :: "r"(pass), "r"(stage), "r"(disks), "r"(data),
                     "r"(kb), "r"(mouse), "r"(irq) : "memory");
    for (;;) sys_sleep_seconds(60);
}

#ifdef M5_URS1_TEST
static unsigned count_log(const char *log, size_t size, const char *pattern, size_t length)
{
    unsigned matches = 0;
    for (size_t i = 0; i + length <= size; ++i) {
        if (m5equal((const M5Byte *)log + i, pattern, length)) ++matches;
    }
    return matches;
}

static void report_hub_errors(void)
{
    static char log[64 * 1024];
    enum { kernmsgbuf = 4 }; // XNU PROC_INFO_CALL_KERNMSGBUF, as used by dmesg.
    const long size = darwin_syscall6(SYS_proc_info,kernmsgbuf,0,0,0,(uint64_t)log,sizeof(log),0);
    if (size <= 0 || (size_t)size > sizeof(log)) return;
    const char notHub[] = "is not a hub";
    const char failed[] = "failed to create device";
    hex("\nparentHubErrors=",count_log(log,size,notHub,sizeof(notHub)-1));
    hex(" createErrors=",count_log(log,size,failed,sizeof(failed)-1));
}

__attribute__((noreturn)) static void verify_urs1(int ok)
{
    struct M5Report input = {0};
    struct M5InputTest keyboard = {0}, mouse = {0};
    int data = 0, prompted = 0;
    fd_puts(tty,"\nSURFACE M5  URS1 INPUT / URS0 STORAGE  EL2 / md0\n");
    for (unsigned tick = 0; ok && tick < 720; ++tick) {
        if (QUERY("debug.surface_m5",report) && m5_disk_ready(&report) && !data && tick%8 == 0) {
            data = verify_media();
        }
        if (QUERY("debug.surface_m5_urs1",input) && input.version == M5_REPORT_VERSION) {
            if (input.errors || input.fault || input.rejects) break;
            if (!prompted && input.keyboards && input.pointers) {
                fd_puts(tty,"\nPress and release F12, then move the mouse RIGHT and LEFT.\n");
                prompted = 1;
            }
            m5_input_step(&keyboard, input.keyboards, &input.key);
            m5_input_step(&mouse, input.pointers, &input.motion);
            if (data && keyboard.progress == M5_COMPLETE && mouse.progress == M5_COMPLETE) break;
        }
        wait_tick();
    }
    ok &= data == 1 && m5_disk_ready(&report) && report.host == 0x0a600000 && report.step == 0x30 &&
          input.version == M5_REPORT_VERSION && !input.errors && !input.fault && !input.rejects &&
          input.host == 0x0a800000 && input.sid == 0x1460 && input.stage == 5 && input.step == 0x30 &&
          input.devices && input.interrupts && input.maps && input.bank && input.bank != report.bank &&
          input.vmid && input.vmid != report.vmid && input.liveRoute == (0x03000000u | input.bank) &&
          keyboard.progress == M5_COMPLETE && mouse.progress == M5_COMPLETE;
    hex("\nURS0 GPT=",data == 1); hex(" CB=",report.bank); hex(" maps=",report.maps);
    hex("\ndisks=",report.disks); hex(" unit=",report.disk); hex(" block=",report.block);
    hex("\nreads=",reads); hex(" readErrors=",readErrors); hex(" mapRejects=",report.rejects);
    hex("\nURS1 stage=",input.stage); hex(" step=",input.step); hex(" STS=",input.liveSts);
    hex("\nroute=",input.liveRoute); hex(" CB=",input.bank); hex(" FSR=",input.fault);
    hex("\nPORT1=",input.livePort1); hex(" PORT2=",input.livePort);
    hex("\nPLSmask=",input.links); hex(" wakes=",input.wakes); hex(" U0=",input.resumed);
    hex("\nUSB=",input.devices); hex(" maps=",input.maps); hex(" rejects=",input.rejects); hex(" IRQ=",input.interrupts);
    hex("\nhubs=",input.hubs); hex(" hubPorts=",input.hubPorts); hex(" hidInterfaces=",input.hidInterfaces);
    for (unsigned i = 0; i < input.devices && i < M5_USB_SAMPLES; ++i) {
        const struct M5USBDevice *dev = &input.usb[i];
        hex("\nVID=",dev->vendor); hex(" PID=",dev->product); hex(" class=",dev->deviceClass);
        hex(" proto=",dev->protocol); hex(" speed=",dev->speed);
    }
    report_hub_errors();
    hex("\nkeyboards=",input.keyboards); hex(" mice=",input.pointers);
    hex("\nF12=",keyboard.progress); hex(" mouse=",mouse.progress);
    fd_puts(tty,ok?"\nM5 URS1 INPUT + URS0 GPT PASS\n":"\nM5 URS1 INPUT INCOMPLETE\n");
    finish(ok,input.stage,report.disks,data == 1,keyboard.progress,mouse.progress,input.interrupts);
}
#endif

__attribute__((used,noreturn)) static void init(void)
{
    tty = sys_open("/dev/console",O_WRONLY,0);
    static struct statfs fs;
    uint32_t m4 = 0;
    int ok = tty>=0 && sys_getpid()==1 && hardware(HW_NCPU)==12 && hardware(HW_PAGESIZE)==4096 &&
        QUERY("kern.surface_m4",m4) && m4==3145740 &&
        !darwin_syscall6(345,(uint64_t)"/",(uint64_t)&fs,0,0,0,0,0) &&
        (fs.f_flags & (MNT_ROOTFS|MNT_RDONLY))==(MNT_ROOTFS|MNT_RDONLY);
#ifdef M5_URS1_TEST
    verify_urs1(ok);
#endif
    int received=0, data=0;
#if M5_PORT == 3
    fd_puts(tty,"\nSURFACE M5  URS0 STORAGE v3.5  EL2 / 12 CPU / md0\n");
#elif M5_PORT == 2
    fd_puts(tty,"\nSURFACE M5  QEMU USB + NATIVE HID  EL2 / 12 CPU / md0\n");
    struct M5InputTest keyboard = {0}, pointer = {0};
#else
    fd_puts(tty,"\nSURFACE M5  USB v2  EL2 / 12 CPU / md0\n");
#endif
    for (int retry=0; retry<(M5_PORT == 2 ? 128 : 30); ++retry) {
        received = QUERY("debug.surface_m5",report);
        if (received && (report.errors || report.stage==4 || report.fault || report.rejects)) break;
#if M5_PORT == 2
        if (received && report.version == M5_REPORT_VERSION) {
            m5_input_step(&keyboard, report.keyboards, &report.key);
            m5_input_step(&pointer, report.pointers, &report.motion);
            if (m5_disk_ready(&report) && keyboard.progress == M5_COMPLETE &&
                pointer.progress == M5_COMPLETE) break;
        }
        wait_tick();
#else
        if (received && m5_disk_ready(&report)) break;
        sys_sleep_seconds(1);
#endif
    }
    ok &= received && report.version==M5_REPORT_VERSION && report.errors==0;
    hex("host=",report.host); hex(" sid=",report.sid); hex(" cap=",report.cap);
    hex("\nports=",report.ports); hex(" attached=",report.connected); hex(" stage=",report.stage);
#if M5_PORT == 3
    if (ok && m5_disk_ready(&report)) {
        hex("\nReading USB media  unit=",report.disk); hex(" maps=",report.maps); hex(" IRQ=",report.interrupts);
    }
#endif
#if M5_PORT >= 2
    data = ok && verify_media();
#if M5_PORT == 3
    unsigned originalDisk = report.disk;
    ok &= QUERY("debug.surface_m5",report) && m5_disk_ready(&report) && report.disk==originalDisk &&
          report.host==0x0a600000 && report.sid==0x1420 && report.maps && report.bank &&
          report.bank!=3 && report.step==0x30 && report.liveRoute==(0x03000000u|report.bank) &&
          report.vmid && report.asid==128+report.bank && report.liveCtl==0x27 &&
          reads && !readErrors && data;
    hex("\nCB=",report.bank); hex(" maps=",report.maps); hex(" rejected=",report.rejects);
    hex("\nstep=",report.step); hex(" SCTLR=",report.ctl); hex(" inuse=",report.used);
    hex("\nenabled=",report.enabled); hex(" TTBR=",report.tables); hex(" faults=",report.faults);
    hex("\nwant=",report.expected); hex(" got=",report.observed); hex(" restored=",report.restored);
    hex("\nTCR2=",report.tcr2); hex(" route=",report.liveRoute); hex(" syn=",report.syndrome);
    hex("\nVMID=",report.vmid); hex(" ASID=",report.asid); hex(" live=",report.liveCtl);
    hex("\nCMD=",report.liveCmd); hex(" STS=",report.liveSts); hex(" PORT2=",report.livePort);
    hex("\nPLSmask=",report.links); hex(" wakes=",report.wakes); hex(" U0=",report.resumed);
    hex("\nifaces=",report.interfaces); hex(" mass=",report.storage); hex(" SCSI=",report.scsi);
    hex("\nblocks=",report.blocks); hex(" reads=",reads); hex(" lastLBA=",lastSector);
    hex("\nreadErrors=",readErrors); hex(" unit=",report.disk);
    hex("\nFSR=",report.fault); hex(" block=",report.block); hex(" file=",data);
    hex("\nUSB=",report.devices); hex(" IRQ=",report.interrupts); hex(" disks=",report.disks);
    fd_puts(tty,ok?"\nM5 T5 READ 8192 PASS\n":"\nM5 T5 READ INCOMPLETE\n");
#else
    hex("\nUSB=",report.devices); hex(" IRQ=",report.interrupts); hex(" disks=",report.disks);
    hex("\nkeyboard=",keyboard.progress); hex(" mouse=",pointer.progress); hex(" file=",data);
    ok &= data && report.devices>=3 && keyboard.progress==M5_COMPLETE && pointer.progress==M5_COMPLETE;
    fd_puts(tty,ok?"\nM5 VIRT USB + NATIVE HID + 8192 BYTES PASS\n":"\nM5 VIRT FAIL\n");
#endif
#else
    hex("\nHCS=",report.hcs); hex(" HCC=",report.hcc); hex(" page=",report.page);
    hex("\nCMD=",report.cmd); hex(" STS=",report.sts); hex(" runtime=",report.runtime);
    hex("\nPORT1=",report.portsc[0]); hex(" PORT2=",report.portsc[1]);
    hex("\nSMMU ID0=",report.id0); hex(" ID1=",report.id1); hex(" ID2=",report.id2);
    hex("\nCR0=",report.cr0); hex(" groups=",report.groups); hex(" valid=",report.valid);
    hex("\nfree=",report.freeSlots); hex(" first=",report.freeSlot); hex(" slot=",report.slot);
    hex("\nmatched=",report.matches); hex(" SMR=",report.smr); hex(" S2CR=",report.s2cr);
    hex("\nshared=",report.shared); hex(" type=",(report.s2cr>>16)&3);
    ok &= report.stage==4 && m5_found(&report) &&
        report.host==(M5_PORT?0xa800000:0xa600000) && report.sid==(M5_PORT?0x1460:0x1420);
    fd_puts(tty,"\nRead-only sample. No host reset or DMA setup.\n");
    fd_puts(tty,ok?"M5 ROUTE PASS\n":"M5 ROUTE INCOMPLETE\n");
#endif
#if M5_PORT == 2
    finish(ok,report.stage,report.disks,data,keyboard.progress,pointer.progress,report.interrupts);
#else
    finish(ok,report.stage,report.disks,data,report.keyboards,report.pointers,report.interrupts);
#endif
}
START(init);
