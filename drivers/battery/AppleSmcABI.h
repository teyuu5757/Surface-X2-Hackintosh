// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The two classes of com.apple.driver.AppleSMC that stand between IOService and our own (SurfaceSMC.h): the names and the order of their functions and the size of an object, as the
// symbols and the table of macOS 27.3's (26C60) collection have them. Declarations only. The number behind a function is its place; kernel/collection.py has the table compared.
#pragma once
#include <IOKit/IOService.h>

struct SMCParamStruct;
struct SMCKeyInfoData;
struct SMCVersion;

class AppleSMCFamily : public IOService {
    OSDeclareAbstractStructors(AppleSMCFamily)
public:
    virtual IOReturn smcReadKey(unsigned int, unsigned long long, void *);                                                  // 272
    virtual IOReturn smcReadPKey(unsigned int, unsigned long long, void *, unsigned long long, void *);
    virtual IOReturn smcReadKeyHostEndian(unsigned int, unsigned long long, void *);
    virtual IOReturn smcWriteKey(unsigned int, unsigned long long, void *);
    virtual IOReturn smcWriteKeyHostEndian(unsigned int, unsigned long long, void *);                                       // 276
    virtual IOReturn smcReadKeyWithSMC(unsigned int, unsigned char, unsigned long long, void *) = 0;
    virtual IOReturn smcReadPKeyWithSMC(unsigned int, unsigned char, unsigned long long, void *, unsigned long long, void *);
    virtual IOReturn smcWriteKeyWithSMC(unsigned int, unsigned char, unsigned long long, void *) = 0;
    virtual IOReturn smcGetKeyCount(unsigned int *);                                                                        // 280
    virtual IOReturn smcGetKeyFromIndex(unsigned int, unsigned int *) = 0;
    virtual IOReturn smcGetKeyInfo(unsigned int, SMCKeyInfoData *) = 0;
    virtual IOReturn smcRegisterNotificationController(OSSymbol const *, int (*)(OSObject *, OSSymbol const *, OSObject *, unsigned long), OSObject *, unsigned long, OSObject **) = 0;
    virtual IOReturn smcUnregisterNotificationController(OSObject *) = 0;
    virtual IOReturn smcGetVers(SMCVersion *);                                                                              // 285
    virtual IOReturn smcGetVersWithSMC(unsigned char, SMCVersion *);
    virtual IOReturn smcHandleYPCEvent(SMCParamStruct *, SMCParamStruct *, unsigned int, unsigned long long *);
    virtual OSObject *copyProperty(char const *);
    using IOService::copyProperty;
    virtual IOReturn changePowerState(unsigned long, void *);
    virtual void _RESERVEDAppleSMCFamily10();                                                                               // 290
    virtual IOReturn sensorHubDirectWriteSensorExchKey(unsigned int, void *);
    virtual IOReturn smcPublishVersion();
    virtual IOReturn smcHandleYPCEventAction(OSObject *, SMCParamStruct *, SMCParamStruct *, void *) = 0;
    virtual IOReturn smcTryReadKeyWithSMC(unsigned int, unsigned char, unsigned long long, void *);
    virtual IOReturn smcTryReadPKeyWithSMC(unsigned int, unsigned char, unsigned long long, void *, unsigned long long, void *);      // 295
    virtual IOReturn smcTryWriteKeyWithSMC(unsigned int, unsigned char, unsigned long long, void *);
    virtual IOReturn smcTryGetKeyInfo(unsigned int, SMCKeyInfoData *);
    virtual void _RESERVEDAppleSMCFamily4();
    virtual void _RESERVEDAppleSMCFamily5();
    virtual void _RESERVEDAppleSMCFamily6();                                                                                // 300
    virtual void _RESERVEDAppleSMCFamily7();
    virtual void _RESERVEDAppleSMCFamily8();
    virtual void _RESERVEDAppleSMCFamily9();                                                                                // 303
};
class AppleSMC : public AppleSMCFamily {
    OSDeclareAbstractStructors(AppleSMC)
public:
    virtual IOReturn smcReadKeyWithSMCAfterPanic(unsigned int, unsigned char, unsigned long long, void *) = 0;              // 304
    virtual IOReturn smcWriteKeyWithSMCAfterPanic(unsigned int, unsigned char, unsigned long long, void *) = 0;
    virtual IOReturn smcGetKeyInfoAfterPanic(unsigned int, SMCKeyInfoData *) = 0;
    virtual IOReturn _sendNotify(unsigned char, unsigned char, unsigned char, unsigned char) = 0;
    virtual IOReturn _sendNotifyDirect(unsigned char, unsigned char, unsigned char, unsigned char) = 0;
    virtual IOReturn _initKeyEndpoint() = 0;
    virtual IOReturn smcInitKeyInterface() = 0;                                                                             // 310
private:
    uint8_t itsOwn[0x600 - sizeof(IOService)];
};
static_assert(sizeof(AppleSMC) == 0x600, "the size that AppleSMC's own class says");
enum : unsigned { AppleSMCSlots = 311 };
