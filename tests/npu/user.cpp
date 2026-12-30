// SPDX-License-Identifier: MIT
// From a program down to the NPU: npu-check with upstream's library as they are, compiled with other names for the few functions of the system that
// they call; the driver's door (NpuDoor.h) as it is, with the least of IOKit around it; and an NPU that calculates (Programs.h).
//
//   user FOLDER      which has fastrpc_shell_unsigned_3 and libx1e_npu_skel.so in it
#include "Run.h"
#include <cerrno>
#include <shared_mutex>
#include <mach/mach.h>

// ---- as much of the kernel as NpuDoor.h uses
typedef int IOReturn;
typedef uint32_t UInt32;
typedef uint64_t user_addr_t;
enum : int { kIOReturnSuccess = 0, kIOReturnError = 0x2bc, kIOReturnNoMemory, kIOReturnNoResources, kIOReturnNotPrivileged, kIOReturnBadArgument, kIOReturnUnsupported, kIOReturnBusy, kIOReturnTimeout,
             kIOReturnNotReady, kIOReturnNotPermitted, kIOReturnAborted, kIOReturnVMError, kIOReturnNotOpen };
#define kIOClientPrivilegeAdministrator "root"
#define OSDeclareDefaultStructors(c)
#define OSDefineMetaClassAndStructors(c, s)
#define OSTypeAlloc(c) new c
#define OSDynamicCast(c, o) dynamic_cast<c *>(o)
#define OSSafeReleaseNULL(o) do { if (o) (o)->release(); (o) = nullptr; } while (0)
struct OSObject { void *operator new(size_t n) { return calloc(1, n); } void operator delete(void *p) { ::free(p); } int count = 1; virtual ~OSObject() {} virtual void free() {} void release() { if (!--count) { free(); delete this; } } };
struct OSBoolean : OSObject { bool v = true; bool isTrue() const { return v; } };
static OSBoolean no, *const kOSBooleanFalse = &no;
struct OSDictionary : OSObject { OSBoolean yes; std::string key; OSObject *getObject(const char *k) { return key == k ? &yes : nullptr; } };
struct IOUserClient;
struct IOService : OSObject {
    virtual bool start(IOService *) { return true; } virtual void stop(IOService *) {} bool attach(IOService *) { return true; } void detach(IOService *) {}
    virtual IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) { return 0; }
};
struct IOExternalMethodArguments { const void *structureInput; uint32_t structureInputSize; void *structureOutput; uint32_t structureOutputSize; };
struct IOExternalMethodDispatch;
struct IOUserClient : IOService {
    static inline bool root = true;
    bool gone = false;
    // The system's own lock, if a driver does not say that it wants none (IOUserClient.cpp): calls share it, and to close and to set properties one has to
    // be alone. Whoever has a call that stays open can never be closed then (measured, 27.3-0.4.2).
    bool locks = true;
    std::shared_mutex lock;
    bool setProperty(const char *key, OSObject *v) { if (!strcmp(key, "IOUserClientDefaultLocking")) locks = v != kOSBooleanFalse; return true; }
    static IOReturn clientHasPrivilege(void *, const char *) { return root ? kIOReturnSuccess : kIOReturnNotPrivileged; }
    virtual bool initWithTask(task_t, void *, UInt32, OSDictionary *) { return true; }
    virtual IOReturn clientClose() { return 0; }
    virtual IOReturn setProperties(OSObject *) { return 0; }
    virtual IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) { return 0; }
    bool isInactive() const { return gone; }
    void terminate() { gone = true; stop(nullptr); }
};
static std::atomic<int> pieces{0};
static void *IOMallocZero(size_t n) { ++pieces; return calloc(1, n); }
static void IOFree(void *p, size_t) { --pieces; ::free(p); }
static bool lies;                               // a program that gives addresses of nothing
static int copyin(user_addr_t from, void *to, size_t n) { if (lies) return EFAULT; memcpy(to, reinterpret_cast<const void *>(from), n); return 0; }
static int copyout(const void *from, user_addr_t to, size_t n) { memcpy(reinterpret_cast<void *>(to), from, n); return 0; }
namespace surface12 { using NpuBoard = Machine; }
#include "../../drivers/npu/NpuDoor.h"
surface12::NpuHost surface12::npuHost;

// ---- the functions of the system that the program calls, by the names that it is compiled with
extern "C" {
#include "../../third_party/snapdragon-hackintosh/cdsp-npu/x1e_npu.h"
int npu_check_main(void);
static X1ECdspNpu door;
static std::map<uint32_t, X1ECdspUserClient *> connections;
static std::mutex table;
static X1ECdspUserClient *found(uint32_t c) { std::lock_guard<std::mutex> l(table); const auto i = connections.find(c); return i == connections.end() ? nullptr : i->second; }
uint32_t fake_matching(uint32_t, const void *) { return 7; }
int fake_open(uint32_t s, uint32_t, uint32_t type, uint32_t *c)
{
    assert(s == 7);
    IOUserClient *u = nullptr;
    const int rc = door.newUserClient(0, nullptr, type, nullptr, &u);
    std::lock_guard<std::mutex> l(table);
    static uint32_t next = 100;
    if (!rc) connections[*c = ++next] = static_cast<X1ECdspUserClient *>(u);
    return rc;
}
int fake_close(uint32_t c)
{
    auto *u = found(c);
    assert(u);
    { std::unique_lock<std::shared_mutex> l(u->lock, std::defer_lock); if (u->locks) l.lock(); (void)u->clientClose(); }
    { std::lock_guard<std::mutex> l(table); connections.erase(c); }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));     // calls that are on their way out hold it for a moment
    u->release();
    return 0;
}
int fake_release(uint32_t) { return 0; }
int fake_call(uint32_t c, uint32_t selector, const void *in, size_t inBytes, void *out, size_t *outBytes)
{
    auto *u = found(c);
    if (!u) return 0x10000003;
    // The system hands over copies.
    std::vector<uint8_t> i(static_cast<const uint8_t *>(in), static_cast<const uint8_t *>(in) + inBytes), o(outBytes ? *outBytes : 0, 0xee);
    IOExternalMethodArguments a{inBytes ? i.data() : nullptr, uint32_t(inBytes), o.empty() ? nullptr : o.data(), uint32_t(o.size())};
    std::shared_lock<std::shared_mutex> l(u->lock, std::defer_lock);
    if (u->locks) l.lock();
    const int rc = u->externalMethod(selector, &a, nullptr, nullptr, nullptr);
    if (!rc && outBytes) { assert(a.structureOutputSize <= o.size()); memcpy(out, o.data(), a.structureOutputSize); *outBytes = a.structureOutputSize; }
    return rc == kIOReturnTimeout ? int(0xe00002d6) : rc;
}
int fake_properties(uint32_t c, const void *)
{
    OSDictionary d;
    d.key = "Coherent";
    { Machine::Lock l(Machine::core); Machine::Gate::machine->snoops = true; }
    return found(c)->setProperties(&d);
}
unsigned fake_root(void) { return 0; }
}

struct Files { static constexpr unsigned count = 1; int open(const char *) { return -1; } uint64_t size(int) const { return 0; } int read(int, uint64_t, void *, uint32_t) const { return -1; } void close(int) {} };
using Listener = NpuListener<Machine, Files>;

// A row at a time, by the processor's vector units: the test is about the way there and back.
__attribute__((no_sanitize("address", "undefined"))) static void product(const __fp16 *a, const __fp16 *b, float *c, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i) for (uint32_t j = 0; j < n; ++j) {
        const float x = a[i * n + j];
        const __fp16 *from = b + j * n;
        float *to = c + i * n;
#pragma clang loop vectorize(enable)
        for (uint32_t k = 0; k < n; ++k) to[k] += x * float(from[k]);
    }
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    const std::string folder = argv[1];
    static Machine m(npu);
    images(m);
    static Run r(m);
    m.shell = whole((folder + "/fastrpc_shell_unsigned_3").c_str());
    m.library = "libx1e_npu_skel.so";
    m.expected[m.library] = whole((folder + "/libx1e_npu_skel.so").c_str());
    setenv("X1E_NPU_SHELL", (folder + "/fastrpc_shell_unsigned_3").c_str(), 1);
    setenv("DSP_LIBRARY_PATH", folder.c_str(), 1);
    assert(!r.go());
    static Files files;
    static Listener listener(r.calls, files);
    std::atomic<bool> stop{false}, ready{false};
    std::thread looks([&] { while (!stop) { (void)r.calls.look(); m.pause(100); std::this_thread::sleep_for(std::chrono::microseconds(20)); } });
    std::thread listens([&] { listener.run(r.memory.data, r.memoryAt, [](void *s) { *static_cast<std::atomic<bool> *>(s) = true; }, &ready); });
    while (!ready) std::this_thread::sleep_for(std::chrono::microseconds(100));
    unsigned calls[12] = {}, wrong = 0, misheard = 0, badWeight = 0;
    bool matrixUnit = true;
    // The module's functions, as far as npu-check wants them: echo, what it finds, and a product of matrices.
    m.functions = [&](const X1ECdspMsg &, const Machine::Message &x) {
        ++calls[x.method % 12];
        if (x.method == 0) { const uint32_t v[4] = {m.number(x.in[0], 0) ^ 0x5a5a1234 ^ uint32_t(misheard && !--misheard), 4, 0, 0}; m.put(x.out[0], v, 16); return true; }
        if (x.method == 6) { const uint32_t v[10] = {0x73, 4, 40000, 0, 8192, matrixUnit ? 3u : 1u, matrixUnit ? 0u : 2u, 1900, 0, 0}; assert(x.out[0].bytes == 40); m.put(x.out[0], v, 40); return true; }
        if (x.method == 3) { const auto v = m.bytes(x.in[0]); m.put(x.out[0], v.data(), v.size()); return true; }
        if (x.method == 2) {                    // by weights of four bits: a scale and 32 of them in 18 bytes
            const uint32_t rows = m.number(x.in[0], 0), N = m.number(x.in[0], 1), K = m.number(x.in[0], 2);
            const auto a = m.bytes(x.in[1]), b = m.bytes(x.in[2]);
            assert(a.size() == size_t(rows) * K * 4 && b.size() == size_t(N) * (K / 32) * 18);
            std::vector<float> c(size_t(rows) * N);
            for (size_t i = 0; i < c.size(); ++i) for (uint32_t k = 0; k < K; ++k) {
                const uint8_t *w = b.data() + (i % N * (K / 32) + k / 32) * 18, two = w[2 + (k & 15)];
                __fp16 scale; float by;
                memcpy(&scale, w, 2); memcpy(&by, a.data() + (i / N * K + k) * 4, 4);
                c[i] += by * float((k & 16 ? two >> 4 : two & 15) - 8) * float(scale);
            }
            if (badWeight && !--badWeight) c[c.size() - 1] += 0x1p106f;         // as it was (floats.h)
            m.put(x.out[0], c.data(), c.size() * 4);
            return true;
        }
        if (x.method != 1) return false;
        const uint32_t n = m.number(x.in[0], 0);
        const auto a = m.bytes(x.in[1]), b = m.bytes(x.in[2]);
        const auto *A = reinterpret_cast<const __fp16 *>(a.data()), *B = reinterpret_cast<const __fp16 *>(b.data());
        std::vector<float> c(size_t(n) * n);
        std::vector<__fp16> C(size_t(n) * n);
        product(A, B, c.data(), n);
        for (size_t i = 0; i < c.size(); ++i) C[i] = __fp16(c[i]);
        if (wrong && !--wrong) C[C.size() / 2] = __fp16(float(C[C.size() / 2]) + 5);
        m.put(x.out[0], C.data(), C.size() * 2);
        return true;
    };
    static unsigned votes[2];
    auto &h = surface12::npuHost;
    h.calls = &r.calls;
    h.next = 100;
    h.speed = [](void *, bool on) { ++votes[on]; };
    // Nobody comes in before the NPU is ready, and nobody but root.
    assert(npu_check_main() == 1);
    h.ready = true;
    IOUserClient::root = false;
    assert(npu_check_main() == 1 && !h.open && !pieces);
    IOUserClient::root = true;
    const size_t before = Machine::taken;
    const auto clean = [&] { assert(connections.empty() && !h.open && !h.numbers && !h.hungry && !pieces && Machine::taken == before && m.others.empty() && votes[0] == votes[1]); };
    assert(npu_check_main() == 0);
    clean();
    assert(calls[0] == 2000 && calls[6] == 1 && calls[1] == 444 && calls[2] == 2 && votes[1] == 1 && m.endedCount == 1);
    m.snoops = false;
    // One wrong number in one result is found.
    wrong = 150;
    assert(npu_check_main() == 1 && !wrong);
    clean();
    misheard = 700;
    assert(npu_check_main() == 1 && !misheard);
    clean();
    badWeight = 2;
    assert(npu_check_main() == 1 && !badWeight);
    clean();
    // The module without the matrix unit calculates all the same, by the others (27.3-0.4.3).
    matrixUnit = false;
    assert(npu_check_main() == 1);
    matrixUnit = true;
    clean();
    // By the library: parts of lent memory, and a program that goes without having taken back its wish for speed.
    {
        x1e_npu_session_t *s = nullptr;
        uint32_t module = 0;
        char error[64] = {};
        assert(!x1e_npu_open(&s, 1) && !x1e_npu_module_open(s, "file:///libx1e_npu_skel.so?x1e_npu_skel_handle_invoke", &module, error, sizeof error));
        x1e_npu_buf_t a, b;
        assert(!x1e_npu_alloc(s, 100000, 0, &a) && !x1e_npu_alloc(s, 100000, 0, &b));
        for (unsigned i = 0; i < 100000; ++i) static_cast<uint8_t *>(a.cpu_ptr)[i] = uint8_t(i * 7 + (i >> 8));
        const x1e_npu_arg_t copy[2] = {{nullptr, 5000, a.buf_id, 33333}, {nullptr, 5000, b.buf_id, 70001}};
        assert(!x1e_npu_invoke(s, module, X1E_NPU_SCALARS_MAKE(3, 1, 1), copy, 5000));
        for (unsigned i = 0; i < 100000; ++i) assert(static_cast<uint8_t *>(b.cpu_ptr)[i] == (i >= 70001 && i < 75001 ? static_cast<uint8_t *>(a.cpu_ptr)[i - 70001 + 33333] : 0));
        assert(!x1e_npu_perf_vote(s, 1, 0) && votes[1] == votes[0] + 1);
        x1e_npu_close(s);
        free(a.cpu_ptr);
        free(b.cpu_ptr);
        clean();
        // The NPU does not answer.
        m.broken = "program silent";
        assert(x1e_npu_open(&s, 1) && !s);
        uint32_t c = 0;
        assert(!fake_open(7, 0, 0, &c));
        X1ECdspCreateArgs shell{};
        alignas(4096) static uint8_t memory[204800];
        memcpy(memory, m.shell.data(), std::min(m.shell.size(), sizeof memory));
        shell.shellUserVa = uint64_t(memory);
        shell.shellLen = uint32_t(m.shell.size());
        shell.attrs = X1E_CDSP_ATTR_UNSIGNED_MODULE;
        shell.comm[0] = 'x';
        size_t n = sizeof(shell);
        if (m.shell.size() <= sizeof memory) assert(fake_call(c, X1ECdspMethodInitCreate, &shell, sizeof(shell), &shell, &n) == int(0xe00002d6));
        fake_close(c);
        m.broken = "";
        clean();
    }
    // Programs that ask for nonsense.
    {
        uint32_t c = 0;
        assert(!fake_open(7, 0, 0, &c));
        X1ECdspInfo info;
        size_t n = sizeof(info);
        assert(!fake_call(c, X1ECdspMethodGetInfo, nullptr, 0, &info, &n) && n == sizeof(info) && info.cdspReady && info.cbReg == 2 && !info.clientId && info.mappedBytes == 0);
        uint8_t more_[sizeof(info) + 40];
        n = sizeof(more_);
        assert(!fake_call(c, X1ECdspMethodGetInfo, nullptr, 0, more_, &n) && n == sizeof(info));
        n = sizeof(info) - 1;
        assert(fake_call(c, X1ECdspMethodGetInfo, nullptr, 0, &info, &n) == kIOReturnBadArgument);
        for (uint32_t s : {1u, 3u, 8u, 9u, 10u, 11u, 77u}) { n = sizeof(info); assert(fake_call(c, s, nullptr, 0, &info, &n) == kIOReturnUnsupported); }
        X1ECdspInvokeIn in{};
        X1ECdspInvokeOut out;
        n = sizeof(out);
        assert(fake_call(c, X1ECdspMethodInvoke, &in, sizeof(in), &out, &n) == kIOReturnNotReady);
        in.sc = 0x00ff0000;
        assert(fake_call(c, X1ECdspMethodInvoke, &in, sizeof(in), &out, &n) == kIOReturnBadArgument);
        in.sc = 0x00020000;
        for (const uint64_t length : {uint64_t(121 * 1024), uint64_t(61 * 1024), ~0ull, ~0ull - 6}) { in.args[0].length = in.args[1].length = length; assert(fake_call(c, X1ECdspMethodInvoke, &in, sizeof(in), &out, &n) == kIOReturnBadArgument); }
        in.args[0].length = in.args[1].length = 100;
        lies = true;
        assert(fake_call(c, X1ECdspMethodInvoke, &in, sizeof(in), &out, &n) == kIOReturnVMError);
        lies = false;
        X1ECdspBufImportOut made;
        n = sizeof(made);
        for (const X1ECdspBufImportIn bad : {X1ECdspBufImportIn{0, 4096, 0, 0}, {4097, 4096, 0, 0}, {4096, 0, 0, 0}, {4096, (1u << 30) + 1, 0, 0}}) assert(fake_call(c, X1ECdspMethodBufImport, &bad, sizeof(bad), &made, &n) == kIOReturnBadArgument);
        const X1ECdspBufImportIn picture{5, 4096, X1E_CDSP_IMPORT_IOSURFACE, 0};
        assert(fake_call(c, X1ECdspMethodBufImport, &picture, sizeof(picture), &made, &n) == kIOReturnUnsupported);
        const X1ECdspBufFreeIn nothing{9, 0};
        assert(fake_call(c, X1ECdspMethodBufFree, &nothing, sizeof(nothing), nullptr, nullptr) == kIOReturnBadArgument);
        X1ECdspCreateArgs shell{};
        shell.shellLen = 9u << 20;
        shell.shellUserVa = 4096;
        n = sizeof(shell);
        assert(fake_call(c, X1ECdspMethodInitCreate, &shell, sizeof(shell), &shell, &n) == kIOReturnBadArgument);
        // As many programs as there are sessions, and not one more.
        std::vector<uint32_t> more;
        for (;;) { uint32_t d = 0; if (fake_open(7, 0, 0, &d)) break; more.push_back(d); }
        assert(more.size() == 9);
        for (const auto d : more) fake_close(d);
        fake_close(c);
        clean();
    }
    r.calls.stop();
    listens.join();
    stop = true;
    looks.join();
    printf("PASS: npu-check ran through the door\n");
}
