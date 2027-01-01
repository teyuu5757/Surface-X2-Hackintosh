// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// x1e-bluetool: Clean-room com.apple.BlueTool Mach XPC service for WCN7850 on macOS 27.

#include <dispatch/dispatch.h>
#include <errno.h>
#include <libproc.h>
#include <os/log.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <xpc/xpc.h>

extern char **environ;

static os_log_t g_log;
static volatile int g_handled_scripts = 0;
static volatile int g_asked = 0;       // messages of any kind, when they arrive

// The Surface profile starts before the boot volume has settled. Record
// numeric events only and allow the desktop driver to finish its H4 survey.
#ifdef SURFACE_2076
#define READY_TIMEOUT 180000
static void service_event(unsigned event)
{
    (void)sysctlbyname("debug.surface_bt_event", NULL, NULL, &event, sizeof(event));
}
#else
#define READY_TIMEOUT 20000
static void service_event(unsigned event) { (void)event; }
#endif

static bool query_bt_ready_once(char *fw_out, size_t fw_sz)
{
    char stats[2048];
    size_t len = sizeof(stats) - 1u;
    if (sysctlbyname("debug.x1e_bt_stats", stats, &len, NULL, 0) != 0 || len == 0)
        return false;
    stats[len] = '\0';

    int status = 0;
    int err = -1;
    const char *st_p = strstr(stats, "status=");
    const char *er_p = strstr(stats, "err=");
    if (st_p)
        status = atoi(st_p + 7);
    if (er_p)
        err = atoi(er_p + 4);

    if (fw_out && fw_sz > 0) {
        const char *bd_p = strstr(stats, "build=");
        if (bd_p) {
            bd_p += 6;
            size_t i = 0;
            while (bd_p[i] && bd_p[i] != '\n' && bd_p[i] != ' ' && i + 1 < fw_sz) {
                fw_out[i] = bd_p[i];
                i++;
            }
            fw_out[i] = '\0';
        }
        if (fw_out[0] == '\0' || strcmp(fw_out, "-") == 0)
            snprintf(fw_out, fw_sz, "BTFW.HAMILTON.2.0.1");
    }

    return (status == 2 && err == 0);
}

static bool wait_bt_ready(char *fw_out, size_t fw_sz, int max_wait_ms)
{
    for (int waited = 0; waited <= max_wait_ms; waited += 100) {
        if (query_bt_ready_once(fw_out, fw_sz))
            return true;
        usleep(100 * 1000);
    }
    return false;
}

static bool query_tty_open(void)
{
    char stats[2048];
    size_t len = sizeof(stats) - 1u;
    if (sysctlbyname("debug.x1e_bt_stats", stats, &len, NULL, 0) != 0 || len == 0)
        return false;
    stats[len] = '\0';
    const char *tty_p = strstr(stats, "tty:");
    if (!tty_p)
        return false;
    const char *open_p = strstr(tty_p, "open=");
    if (!open_p)
        return false;
    return atoi(open_p + 5) != 0;
}

// How many seconds ago bluetoothd began; less than 0 if it does not run or nobody can say.
static double bluetoothd_age(void)
{
    static pid_t pids[4096];
    const int n = proc_listallpids(pids, sizeof(pids));
    for (int i = 0; i < n && i < (int)(sizeof(pids) / sizeof(*pids)); ++i) {
        char path[PROC_PIDPATHINFO_MAXSIZE];
        int name[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, pids[i]};
        struct kinfo_proc info;
        size_t len = sizeof(info);
        struct timeval now;
        if (proc_pidpath(pids[i], path, sizeof(path)) <= 0 || strcmp(path, "/usr/sbin/bluetoothd"))
            continue;
        if (sysctl(name, 4, &info, &len, NULL, 0) || len != sizeof(info) || gettimeofday(&now, NULL))
            return -1;
        return (double)now.tv_sec - (double)info.kp_proc.p_starttime.tv_sec + (double)(now.tv_usec - info.kp_proc.p_starttime.tv_usec) / 1e6;
    }
    return -1;
}

// bluetoothd asks for this service 0.3 s after it has begun, and only then (27.3-1.1.3, measured). In a start of the machine it is 0.5 s too early, for the system's own services are
// there before ours. It is known to have missed this one if it began before, is old enough to have asked, and nothing has come in half a second: a question that waited would be here.
static bool missed(double listening, double age)
{
    return listening >= 0.5 && age >= 1.5 && age > listening;
}

static void kick_bluetoothd_if_missed(void)
{
    const uint64_t began = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    char fw[96] = "BTFW.HAMILTON.2.0.1";
    if (!wait_bt_ready(fw, sizeof(fw), READY_TIMEOUT)) {
        os_log_error(g_log, "boot watchdog: kernel BT readiness timed out");
        return;
    }

    service_event(1);
    // Three seconds for whatever is not clear, as before.
    for (unsigned waited = 0; waited < 3000; waited += 100) {
        if (__atomic_load_n(&g_handled_scripts, __ATOMIC_ACQUIRE) > 0)
            return;
        if (!__atomic_load_n(&g_asked, __ATOMIC_ACQUIRE) && missed((double)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - began) / 1e9, bluetoothd_age()))
            break;
        usleep(100 * 1000);
    }
    if (__atomic_load_n(&g_handled_scripts, __ATOMIC_ACQUIRE) > 0 || query_tty_open())
        return;

    pid_t pid = -1;
    char *const argv[] = {"/bin/launchctl", "kickstart", "-k", "system/com.apple.bluetoothd", NULL};
    int rc = posix_spawn(&pid, "/bin/launchctl", NULL, NULL, argv, environ);
    if (rc == 0 && pid > 0) {
        int st = 0;
        pid_t waited = waitpid(pid, &st, 0);
        service_event(waited == pid && WIFEXITED(st) && WEXITSTATUS(st)==0 ? 5 : 6);
        os_log(g_log, "boot watchdog: kicked system/com.apple.bluetoothd (pid=%d status=%d)", pid, st);
    } else {
        service_event(6);
        os_log_error(g_log, "boot watchdog: posix_spawn launchctl failed rc=%d", rc);
    }
}

static void handle_message(xpc_object_t msg)
{
    if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY)
        return;
    __atomic_add_fetch(&g_asked, 1, __ATOMIC_RELEASE);

    xpc_object_t reply = xpc_dictionary_create_reply(msg);
    if (!reply)
        return;

    const char *msg_id = xpc_dictionary_get_string(msg, "kMsgId");
    char fw[96] = "BTFW.HAMILTON.2.0.1";
    int res_code = 0;

    if (msg_id && strcmp(msg_id, "RunBuiltinScript") == 0) {
        service_event(2);
        xpc_object_t args = xpc_dictionary_get_value(msg, "kMsgArgs");
        const char *script = NULL;
        if (args && xpc_get_type(args) == XPC_TYPE_DICTIONARY)
            script = xpc_dictionary_get_string(args, "script");

        bool ready = wait_bt_ready(fw, sizeof(fw), 15000);
        if (ready) __atomic_add_fetch(&g_handled_scripts, 1, __ATOMIC_RELEASE);
        service_event(ready ? 3 : 4);
        res_code = ready ? 0 : 1;
        os_log(g_log, "RunBuiltinScript script=%{public}s ready=%d fw=%{public}s -> result=%d",
               script ? script : "(null)", ready ? 1 : 0, fw, res_code);

        xpc_dictionary_set_int64(reply, "result", res_code);
        if (ready) {
            xpc_dictionary_set_int64(reply, "manufacturer", 29);
            xpc_dictionary_set_string(reply, "firmware", fw);
        }
    } else if (msg_id && strcmp(msg_id, "RunCommand") == 0) {
        os_log(g_log, "RunCommand -> result=0");
        xpc_dictionary_set_int64(reply, "result", 0);
        xpc_dictionary_set_string(reply, "output", "");
    } else {
        os_log(g_log, "Unknown kMsgId=%{public}s -> result=0", msg_id ? msg_id : "(null)");
        xpc_dictionary_set_int64(reply, "result", 0);
    }

    xpc_connection_t remote = xpc_dictionary_get_remote_connection(msg);
    if (remote)
        xpc_connection_send_message(remote, reply);
    xpc_release(reply);
}

int main(void)
{
    g_log = os_log_create("org.x1e.bluetooth", "BlueTool");
    dispatch_queue_t queue = dispatch_queue_create("org.x1e.bluetool.xpc", DISPATCH_QUEUE_SERIAL);
    xpc_connection_t listener = xpc_connection_create_mach_service(
        "com.apple.BlueTool", queue, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (!listener) {
        os_log_error(g_log, "failed to create com.apple.BlueTool mach listener");
        return 1;
    }

    xpc_connection_set_event_handler(listener, ^(xpc_object_t peer) {
        if (xpc_get_type(peer) != XPC_TYPE_CONNECTION)
            return;
        xpc_connection_set_target_queue((xpc_connection_t)peer, queue);
        xpc_connection_set_event_handler((xpc_connection_t)peer, ^(xpc_object_t event) {
            handle_message(event);
        });
        xpc_connection_resume((xpc_connection_t)peer);
    });
    xpc_connection_resume(listener);
    os_log(g_log, "x1e-bluetool listening on com.apple.BlueTool");
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        kick_bluetoothd_if_missed();
    });
    dispatch_main();
    return 0;
}
