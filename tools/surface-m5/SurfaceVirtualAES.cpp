// SPDX-License-Identifier: MIT
// Software AES-CBC for the disposable QEMU APFS profile. No device keys.
#if !defined(M5_PORT) || M5_PORT != 2
#error "Virtual AES is for QEMU only"
#endif
#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <mach/kmod.h>
#include <kern/task.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wextern-c-compat"
#include <libkern/crypto/crypto_internal.h>
#include <libkern/crypto/aes.h>
#pragma clang diagnostic pop
#include "../stage1-kc/native-aes/IOAESAcceleratorABI.h"

class SurfaceVirtualAES : public IOAESAccelerator {
    OSDeclareDefaultStructors(SurfaceVirtualAES)
public:
    bool start(IOService *) override;
    IOWorkLoop *getWorkLoop() const override { return IOService::getWorkLoop(); }
    IOReturn callPlatformFunction(const OSSymbol *name, bool wait, void *a, void *b,
                                  void *c, void *d) override
    {
        return IOService::callPlatformFunction(name, wait, a, b, c, d);
    }
    const char *getAlgorithmName() override { return "AES-CBC"; }
    unsigned getSupportedOptions() override { return 1U; }
    bool isKeySupported(unsigned selector) override { return selector == 0; }
    IOReturn performAES(void *, void *, task_t, uint64_t, IOAESIV *, IOAESOperation,
                        IOAESKeyData *, IOAESCompletion, void *) override;
    IOReturn performAES(IOMemoryDescriptor *, IOMemoryDescriptor *, uint64_t, IOAESIV *,
                        IOAESOperation, IOAESKeyData *, uint64_t, uint64_t,
                        IOAESCompletion, void *) override;
private:
    bool selfTest();
};
OSDefineMetaClassAndStructors(SurfaceVirtualAES, IOAESAccelerator)

namespace {
struct Scratch {
    aes_ctx ctx;
    IOAESIV chain;
    uint8_t input[4096], output[4096];
};

IOReturn transform(IOMemoryDescriptor *src, IOMemoryDescriptor *dst, uint64_t n,
                   const IOAESIV *iv, IOAESOperation op, const IOAESKeyData *key,
                   uint64_t from, uint64_t to)
{
    if (!src || !dst || !iv || !key || !n || n % AES_BLOCK_SIZE ||
        (op != kX1EAESEncrypt && op != kX1EAESDecrypt)) return kIOReturnBadArgument;
    if (key->selector) {
        static bool reported;
        if (!__atomic_exchange_n(&reported, true, __ATOMIC_RELAXED))
            IOLog("Surface M5 AES hardware-key request unsupported\n");
        return kIOReturnUnsupported;
    }
    if (key->bits != 128 && key->bits != 192 && key->bits != 256) return kIOReturnBadArgument;
    if (from > src->getLength() || n > src->getLength() - from ||
        to > dst->getLength() || n > dst->getLength() - to ||
        (src == dst && from != to && (from < to ? to - from : from - to) < n))
        return kIOReturnBadArgument;

    const bool enc = op == kX1EAESEncrypt;
    IOReturn status = src->prepare(src == dst ? kIODirectionInOut : kIODirectionOut);
    if (status) return status;
    if (src != dst && (status = dst->prepare(kIODirectionIn))) {
        src->complete();
        return status;
    }
    auto *s = static_cast<Scratch *>(IOMalloc(sizeof(Scratch)));
    if (!s) {
        status = kIOReturnNoMemory;
    } else {
        s->chain = *iv;
        const int bytes = key->bits / 8;
        if (enc ? aes_encrypt_key(key->bytes, bytes, &s->ctx.encrypt) :
                  aes_decrypt_key(key->bytes, bytes, &s->ctx.decrypt)) status = kIOReturnError;
        while (!status && n) {
            const unsigned len = n < sizeof(s->input) ? n : sizeof(s->input);
            const unsigned blocks = len / AES_BLOCK_SIZE;
            if (src->readBytes(from, s->input, len) != len ||
                (enc ? aes_encrypt_cbc(s->input, s->chain.bytes, blocks, s->output, &s->ctx.encrypt)
                     : aes_decrypt_cbc(s->input, s->chain.bytes, blocks, s->output, &s->ctx.decrypt)) ||
                dst->writeBytes(to, s->output, len) != len) {
                status = kIOReturnIOError;
                break;
            }
            // XNU takes an input-only IV. Use the last ciphertext block for the next chunk.
            memcpy(s->chain.bytes, (enc ? s->output : s->input) + len - AES_BLOCK_SIZE, AES_BLOCK_SIZE);
            from += len;
            to += len;
            n -= len;
        }
        auto *p = reinterpret_cast<volatile uint8_t *>(s);
        for (size_t i = 0; i < sizeof(*s); ++i) p[i] = 0;
        IOFree(s, sizeof(*s));
    }
    if (src != dst && dst->complete() && !status) status = kIOReturnIOError;
    if (src->complete() && !status) status = kIOReturnIOError;
    return status;
}
} // namespace

IOReturn SurfaceVirtualAES::performAES(IOMemoryDescriptor *src, IOMemoryDescriptor *dst,
    uint64_t n, IOAESIV *iv, IOAESOperation op, IOAESKeyData *key,
    uint64_t from, uint64_t to, IOAESCompletion done, void *ref)
{
    IOReturn status = transform(src, dst, n, iv, op, key, from, to);
    if (done) done(ref, status);
    return status;
}

IOReturn SurfaceVirtualAES::performAES(void *input, void *output, task_t task,
    uint64_t n, IOAESIV *iv, IOAESOperation op, IOAESKeyData *key, IOAESCompletion done, void *ref)
{
    const auto a = reinterpret_cast<mach_vm_address_t>(input);
    const auto b = reinterpret_cast<mach_vm_address_t>(output);
    IOReturn status = kIOReturnBadArgument;
    if (task && a && b && n && n <= UINT64_MAX - a && n <= UINT64_MAX - b &&
        (a == b || (a < b ? b - a : a - b) >= n)) {
        auto *src = IOMemoryDescriptor::withAddressRange(a, n,
            a == b ? kIODirectionInOut : kIODirectionOut, task);
        auto *dst = a == b ? src : IOMemoryDescriptor::withAddressRange(b, n, kIODirectionIn, task);
        status = src && dst ? transform(src, dst, n, iv, op, key, 0, 0) : kIOReturnNoMemory;
        if (dst && dst != src) dst->release();
        if (src) src->release();
    }
    if (done) done(ref, status);
    return status;
}

bool SurfaceVirtualAES::selfTest()
{
    // Last block of 257 zero blocks, zero IV and test input, independently
    // computed with OpenSSL. This crosses the 4 KiB scratch buffer boundary.
    static const uint8_t expected[3][AES_BLOCK_SIZE] = {
        {0x5a,0xed,0xc7,0x7f,0x29,0x20,0x76,0x91,0xaf,0x0a,0x0c,0xe1,0xee,0xf6,0x2d,0x59},
        {0xc1,0x2e,0x9e,0x00,0x62,0x61,0xc4,0xa8,0xb0,0x11,0xa9,0x5a,0x1a,0x98,0x2b,0x38},
        {0x68,0x75,0xe7,0x64,0x6b,0x51,0x1d,0x82,0x5f,0x74,0x1e,0x97,0xe8,0x67,0xaa,0x45},
    };
    constexpr size_t length = 257 * AES_BLOCK_SIZE;
    auto *buf = IOBufferMemoryDescriptor::withCapacity(length, kIODirectionInOut);
    if (!buf) return false;
    auto *data = static_cast<uint8_t *>(buf->getBytesNoCopy());
    IOAESIV iv = {};
    IOAESKeyData key = {};
    bool ok = data && buf->getLength() == length;
    for (unsigned i = 0; i < 3 && ok; ++i) {
        key.bits = 128 + 64 * i;
        bzero(data, length);
        ok = !performAES(buf, buf, length, &iv, kX1EAESEncrypt, &key, 0, 0, nullptr, nullptr) &&
             !memcmp(data + length - AES_BLOCK_SIZE, expected[i], AES_BLOCK_SIZE) &&
             !performAES(buf, buf, length, &iv, kX1EAESDecrypt, &key, 0, 0, nullptr, nullptr);
        for (size_t j = 0; j < length && ok; ++j) ok = !data[j];
    }
    buf->release();
    return ok;
}

bool SurfaceVirtualAES::start(IOService *provider)
{
    if (!IOService::start(provider) || !g_crypto_funcs || !g_crypto_funcs->ccaes_cbc_encrypt ||
        !g_crypto_funcs->ccaes_cbc_decrypt || !selfTest()) {
        IOLog("Surface M5 AES-CBC unavailable or self-test failed\n");
        return false;
    }
    setProperty("SoftwareKeysOnly", true);
    IOLog("Surface M5 AES-CBC 128/192/256 self-test passed\n");
    registerService();
    return true;
}

extern "C" kern_return_t surface_aes_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_aes_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
