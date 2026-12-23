// SPDX-License-Identifier: BSD-2-Clause-Patent
// Test the two USB boot interfaces on the standalone TCG fixture before
// userspace HID matching. This client exists only in the diagnostic VM.
#include <IOKit/usb/IOUSBHostInterface.h>
#include <IOKit/usb/IOUSBHostPipe.h>
#include <IOKit/IOBufferMemoryDescriptor.h>

class SurfaceInput : public IOService {
    OSDeclareDefaultStructors(SurfaceInput)
    IOUSBHostInterface *source = nullptr;
    IOUSBHostPipe *pipe = nullptr;
    IOBufferMemoryDescriptor *buffer = nullptr;
    unsigned protocol = 0;
    unsigned stopping = 0;

    static void readTest(void *context, wait_result_t)
    {
        auto *self = static_cast<SurfaceInput *>(context);
        for (unsigned i=0; i<64 && !__atomic_load_n(&self->stopping,__ATOMIC_ACQUIRE); i++) {
            uint32_t n=0;
            IOReturn rc=self->pipe->io(self->buffer,8,n,0);
            if (rc!=kIOReturnSuccess || n<3 || n>8) {
                IOLog("Surface M5 interrupt input rc=%x n=%u\n",rc,n);
                break;
            }
            uint8_t b[8]={};
            if (self->buffer->readBytes(0,b,n)!=n) break;
            // Accept only the deterministic QMP test events. Do not record reports.
            if (self->protocol==1 && n==8 && b[2]==0x45) {
                __atomic_store_n(&keyEvent,1u,__ATOMIC_RELEASE);
                break;
            }
            if (self->protocol==2 && b[1]==7) {
                __atomic_store_n(&pointerEvent,1u,__ATOMIC_RELEASE);
                break;
            }
        }
        self->release();
        thread_terminate(current_thread());
    }

public:
    bool start(IOService *p) override
    {
        auto *usb=OSDynamicCast(IOUSBHostInterface,p);
        if (!usb || property(p,"bInterfaceClass",0)!=3 ||
            property(p,"bInterfaceSubClass",0)!=1) return false;
        protocol=property(p,"bInterfaceProtocol",0);
        if ((protocol!=1 && protocol!=2) || !IOService::start(p) || !usb->open(this)) return false;
        source=usb;
        // QEMU usb-kbd and usb-mouse expose interrupt IN endpoint 1.
        pipe=usb->copyPipe(0x81);
        buffer=usb->createIOBuffer(kIODirectionIn,8);
        thread_t t;
        if (pipe && buffer) {
            retain();
            if (kernel_thread_start(readTest,this,&t)==KERN_SUCCESS) {
                thread_deallocate(t);
                IOLog("Surface M5 USB boot HID protocol=%u\n",protocol);
                return true;
            }
            release();
        }
        source->close(this);
        source=nullptr;
        return false;
    }
    void stop(IOService *p) override
    {
        __atomic_store_n(&stopping,1u,__ATOMIC_RELEASE);
        if (pipe) pipe->abort();
        if (source) source->close(this);
        source=nullptr;
        IOService::stop(p);
    }
    void free() override
    {
        if (pipe) pipe->release();
        if (buffer) buffer->release();
        IOService::free();
    }
};
OSDefineMetaClassAndStructors(SurfaceInput, IOService)
