// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Desktop foreground discovery. The OS owns trust, keys and pairing.
#import <Cocoa/Cocoa.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <IOBluetooth/IOBluetooth.h>
#import <os/log.h>
#import <fcntl.h>
#import <unistd.h>

// One bounded, private numeric session per launch, also usable when logd
// has not yet persisted this process. Never read back peripheral payloads.
static int journal=-1;
static unsigned lines;
static void openJournal(void) {
    NSString *folder=[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Logs"];
    for (unsigned i=0;i<64;i++) {
        NSString *file=[folder stringByAppendingPathComponent:
            [NSString stringWithFormat:@"SurfaceBluetooth-r6-%02u.log",i]];
        journal=open(file.fileSystemRepresentation,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW_ANY|O_CLOEXEC,0600);
        if (journal>=0 || errno!=EEXIST) break;
    }
}

static os_log_t finderLog;
static void record(unsigned event, int result, unsigned count) {
    // Never include peripheral identifiers, advertisement bytes, codes or names.
    os_log_with_type(finderLog,OS_LOG_TYPE_DEFAULT,
                     "Surface M65 finder event=%{public}u result=%{public}d count=%{public}u",
                     event,result,count);
    if (journal>=0 && lines<2048) {
        char text[96];
        int n=snprintf(text,sizeof(text),"Surface M65 finder event=%u result=%d count=%u\n",event,result,count);
        if (n<=0 || (size_t)n>=sizeof(text) || write(journal,text,n)!=n) {
            close(journal); journal=-1; return;
        }
        ++lines;
        if (event!=4 && event!=6 && event!=15) fsync(journal);
    }
}
static NSString *titleFor(NSString *name) {
    NSString *text=[[name componentsSeparatedByCharactersInSet:NSCharacterSet.controlCharacterSet]
                    componentsJoinedByString:@" "];
    return text.length ? text : @"未命名设备";
}

@interface Entry : NSObject
@property(strong) IOBluetoothDevice *classic;
@property(strong) CBPeripheral *peripheral;
@property(copy) NSString *name;
@property BOOL connectable,advertisedName;
@property NSInteger signal;
@end
@implementation Entry
// A later scan response may supply a name omitted by the first ADV.
// A response without a connectable bit must not demote an earlier ADV.
- (BOOL)merge:(NSDictionary *)adv fallback:(NSString *)fallback signal:(NSInteger)rssi {
    NSString *local=adv[CBAdvertisementDataLocalNameKey];
    BOOL fresh=local.length && (!_advertisedName || ![_name isEqual:titleFor(local)]);
    if (!local.length && !_advertisedName && fallback.length && ![_name isEqual:titleFor(fallback)]) fresh=YES;
    BOOL upgrade=[adv[CBAdvertisementDataIsConnectable] boolValue] && !_connectable;
    if (local.length) { _name=titleFor(local); _advertisedName=YES; }
    else if (!_advertisedName && (!_name || fallback.length)) _name=titleFor(fallback);
    _connectable|=upgrade;
    _signal=rssi;
    return fresh || upgrade;
}
@end

@interface Finder : NSObject <NSApplicationDelegate, NSTableViewDataSource, NSTableViewDelegate,
    CBCentralManagerDelegate, CBPeripheralDelegate, IOBluetoothDeviceInquiryDelegate, IOBluetoothDevicePairDelegate>
@property(strong) NSWindow *window;
@property(strong) NSTableView *list;
@property(strong) NSTextField *note,*count;
@property(strong) NSButton *action,*scan;
@property(strong) NSMutableArray<Entry *> *entries;
@property(strong) CBCentralManager *central;
@property(strong) IOBluetoothDeviceInquiry *inquiry;
@property(strong) IOBluetoothDevicePair *pair;
@property(strong) CBPeripheral *attempt,*connected;
@property(strong) NSTimer *timer,*connectionTimer;
@property BOOL looking, retried;
@property(strong) NSTimer *pairTimer,*probeTimer,*phaseTimer;
@property(strong) CBCharacteristic *reading;
@property(strong) NSMutableArray<CBService *> *services;
@property(strong) CBService *inspecting;
@property(copy) NSArray<CBUUID *> *characteristics;
@end

@implementation Finder
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    openJournal();
    record(13,6,0);
    [self layout];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activate];
    self.central=[[CBCentralManager alloc] initWithDelegate:self queue:dispatch_get_main_queue()];
}
- (void)applicationWillTerminate:(NSNotification *)note {
    [self stop];
    [_pairTimer invalidate]; [_probeTimer invalidate]; [_connectionTimer invalidate];
    _pair.delegate=nil;
    [_pair stop];
    if (_attempt) [_central cancelPeripheralConnection:_attempt];
    if (_connected) [_central cancelPeripheralConnection:_connected];
    record(25,0,(unsigned)_entries.count);
    if (journal>=0) { close(journal); journal=-1; }
}
- (void)layout {
    self.entries=[NSMutableArray array];
    self.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,604,416)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:NO];
    _window.releasedWhenClosed=NO;
    _window.title=@"Surface Bluetooth";
    NSView *root=_window.contentView;
    NSTextField *heading=[NSTextField labelWithString:@"附近的蓝牙设备"];
    heading.font=[NSFont systemFontOfSize:21 weight:NSFontWeightSemibold];
    heading.frame=NSMakeRect(24,357,340,32);
    [root addSubview:heading];
    self.count=[NSTextField labelWithString:@"等待系统授权"];
    _count.textColor=NSColor.secondaryLabelColor;
    _count.frame=NSMakeRect(25,331,426,22);
    [root addSubview:_count];
    self.scan=[NSButton buttonWithTitle:@"重新搜索" target:self action:@selector(search:)];
    _scan.frame=NSMakeRect(465,346,117,36);
    [root addSubview:_scan];
    NSScrollView *scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(24,89,556,231)];
    scroll.borderType=NSBezelBorder;
    scroll.hasVerticalScroller=YES;
    self.list=[[NSTableView alloc] initWithFrame:scroll.bounds];
    _list.style=NSTableViewStyleFullWidth;
    _list.rowHeight=32;
    _list.allowsMultipleSelection=NO;
    _list.allowsEmptySelection=YES;
    _list.allowsColumnReordering=NO;
    _list.usesAlternatingRowBackgroundColors=YES;
    for (NSString *key in @[@"设备名称",@"类型",@"状态"]) {
        NSTableColumn *col=[[NSTableColumn alloc] initWithIdentifier:key];
        col.title=key;
        col.width=[@[@260,@112,@141][_list.numberOfColumns] doubleValue];
        col.resizingMask=NSTableColumnNoResizing;
        [_list addTableColumn:col];
    }
    _list.dataSource=self; _list.delegate=self;
    scroll.documentView=_list;
    [root addSubview:scroll];
    self.note=[NSTextField wrappingLabelWithString:@"请先让耳机、键盘或鼠标进入配对模式。"];
    _note.frame=NSMakeRect(25,20,400,52);
    [root addSubview:_note];
    self.action=[NSButton buttonWithTitle:@"配对" target:self action:@selector(connect:)];
    _action.frame=NSMakeRect(440,28,142,36);
    _action.bezelColor=NSColor.controlAccentColor;
    [root addSubview:_action];
    [self update];
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)list { return _entries.count; }
- (id)tableView:(NSTableView *)list objectValueForTableColumn:(NSTableColumn *)col row:(NSInteger)i {
    Entry *e=_entries[i];
    if (col==list.tableColumns[0]) return e.name;
    if (col==list.tableColumns[1]) return e.classic ? @"经典蓝牙" : @"低功耗";
    if (e.classic) return e.classic.isPaired ? @"已配对" : @"可尝试配对";
    if (e.peripheral && e.peripheral==_connected) return @"已连接";
    if (!e.connectable) return @"仅广播";
    if (e.signal>0 || e.signal < -127) return @"可连接";
    return [NSString stringWithFormat:@"可连接  %ld dBm",(long)e.signal];
}
- (Entry *)choice {
    NSInteger i=_list.selectedRow;
    return i>=0 && (NSUInteger)i<_entries.count ? _entries[i] : nil;
}
- (void)update {
    Entry *e=self.choice;
    BOOL busy=_pair || _attempt;
    _action.title=e.classic ? @"配对" : e.peripheral && e.peripheral==_connected ? @"断开连接" : @"连接";
    _action.enabled=!busy && _central.state==CBManagerStatePoweredOn && (e.classic ? !_connected && !e.classic.isPaired :
        e.peripheral && e.connectable && (!_connected || e.peripheral==_connected));
    _scan.enabled=!busy && !_connected && _central.state==CBManagerStatePoweredOn;
    _scan.title=_looking ? @"停止搜索" : @"重新搜索";
    _count.stringValue=[NSString stringWithFormat:@"%@   ·   %lu 台设备",_looking ? @"正在搜索" : @"搜索已停止",
                        (unsigned long)_entries.count];
}
- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    [self update];
    Entry *e=self.choice;
    if (_pair || _attempt || _connected || !e) return;
    _note.stringValue=e.classic ? @"请只选择你认识的设备，核对配对码后再确认。" :
        e.connectable ? @"连接后会读取标准设备信息或电量。需要配对时，请按系统提示确认。" :
                        @"此设备只发送广播，当前无法连接。";
}
- (void)refresh:(Entry *)e {
    NSUInteger i=e ? [_entries indexOfObjectIdenticalTo:e] : NSNotFound;
    if (i!=NSNotFound)
        [_list reloadDataForRowIndexes:[NSIndexSet indexSetWithIndex:i]
            columnIndexes:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(0,3)]];
    [self update];
}
- (void)addEntry:(Entry *)e {
    if (_entries.count>=256) return;
    [_list beginUpdates];
    [_entries addObject:e];
    [_list insertRowsAtIndexes:[NSIndexSet indexSetWithIndex:_entries.count-1]
                  withAnimation:NSTableViewAnimationEffectNone];
    [_list endUpdates];
    [_list setNeedsDisplay:YES];
    [self update];
}
- (void)stop {
    BOOL wasLooking=_looking;
    _looking=NO;
    [_phaseTimer invalidate]; self.phaseTimer=nil;
    [_timer invalidate]; self.timer=nil;
    if (_central.isScanning) [_central stopScan];
    if (_inquiry) {
        _inquiry.delegate=nil;
        record(22,[_inquiry stop],(unsigned)_entries.count);
        self.inquiry=nil;
    }
    if (wasLooking) record(3,0,(unsigned)_entries.count);
    [self update];
}
- (void)centralManagerDidUpdateState:(CBCentralManager *)manager {
    record(1,manager.state,0);
    if (manager.state==CBManagerStatePoweredOn) {
        if (!_looking && !_pair && !_attempt && !_connected) [self search:nil];
        return;
    }
    [self stop];
    [_connectionTimer invalidate]; [_probeTimer invalidate]; [_pairTimer invalidate];
    _connected.delegate=nil; self.connected=nil; self.attempt=nil;
    _pair.delegate=nil; [_pair stop]; self.pair=nil;
    [self update];
    _note.stringValue=manager.state==CBManagerStateUnauthorized ?
        @"请在系统设置的“隐私与安全性”中允许蓝牙访问。" : @"等待蓝牙开启。";
}
- (void)search:(id)sender {
    if (_looking) { [self stop]; return; }
    if (_pair || _attempt || _connected) return;
    if (_central.state!=CBManagerStatePoweredOn) { [self centralManagerDidUpdateState:_central]; return; }
    [_list deselectAll:nil];
    [_entries removeAllObjects];
    [_list reloadData];
    _looking=YES;
    [self update];
    _note.stringValue=@"先搜索经典蓝牙，随后搜索低功耗设备。请让目标设备保持配对模式。";
    _retried=NO;
    // Separate the initial inquiry from the broad LE scan. A controller
    // may time-slice the two poorly. Never restart an inquiry during pairing.
    [self classicScan];
    __weak Finder *weak=self;
    self.phaseTimer=[NSTimer scheduledTimerWithTimeInterval:_inquiry ? 14 : 0.1 repeats:NO block:^(NSTimer *t) {
        Finder *owner=weak;
        if (!owner.looking) return;
        [owner.central scanForPeripheralsWithServices:nil
                    options:@{CBCentralManagerScanOptionAllowDuplicatesKey:@YES}];
        record(24,owner.central.state,(unsigned)owner.entries.count);
        if (!owner.choice) owner.note.stringValue=@"正在搜索低功耗设备。只连接自己认识的设备。";
        if (!owner.inquiry && !owner.retried) {
            owner.retried=YES;
            // Retry a failed or empty classic inquiry after the LE-only period.
            owner.phaseTimer=[NSTimer scheduledTimerWithTimeInterval:19 repeats:NO block:^(NSTimer *timer) {
                Finder *w=weak;
                if (!w.looking || w.inquiry) return;
                for (Entry *e in w.entries) if (e.classic) return;
                record(29,0,(unsigned)w.entries.count);
                [w classicScan];
            }];
        }
    }];
    self.timer=[NSTimer scheduledTimerWithTimeInterval:50 repeats:NO block:^(NSTimer *t) {
        Finder *owner=weak;
        if (!owner) return;
        [owner stop];
        if (!owner.entries.count) owner.note.stringValue=@"未发现设备。请确认目标设备已进入配对模式。";
    }];
}
- (void)classicScan {
    if (!_looking || _pair || _attempt || _inquiry) return;
    self.inquiry=[IOBluetoothDeviceInquiry inquiryWithDelegate:self];
    _inquiry.inquiryLength=10;
    _inquiry.searchType=kIOBluetoothDeviceSearchClassic;
    [_inquiry setSearchCriteria:kBluetoothServiceClassMajorAny
              majorDeviceClass:kBluetoothDeviceClassMajorAny minorDeviceClass:kBluetoothDeviceClassMinorAny];
    _inquiry.updateNewDeviceNames=YES;
    IOReturn rc=_inquiry ? [_inquiry start] : kIOReturnNotReady;
    if (rc) {
        _inquiry.delegate=nil; self.inquiry=nil;
        _note.stringValue=@"经典蓝牙查询暂不可用，继续搜索低功耗设备。";
    }
    record(2,rc,0);
}
- (void)deviceInquiryStarted:(IOBluetoothDeviceInquiry *)sender {
    if (sender==_inquiry) record(14,0,0);
}
- (void)deviceInquiryDeviceFound:(IOBluetoothDeviceInquiry *)sender device:(IOBluetoothDevice *)device {
    if (sender!=_inquiry || !_looking || !device) return;
    for (Entry *e in _entries) if (e.classic && [e.classic isEqual:device]) {
        e.name=titleFor(device.name); [self refresh:e]; return;
    }
    if (_entries.count>=256) return;
    Entry *e=[Entry new]; e.classic=device; e.name=titleFor(device.name);
    [self addEntry:e]; record(4,0,(unsigned)_entries.count);
}
- (void)deviceInquiryDeviceNameUpdated:(IOBluetoothDeviceInquiry *)s device:(IOBluetoothDevice *)d
                     devicesRemaining:(uint32_t)left { [self deviceInquiryDeviceFound:s device:d]; }
- (void)deviceInquiryComplete:(IOBluetoothDeviceInquiry *)s error:(IOReturn)rc aborted:(BOOL)aborted {
    if (s==_inquiry) { s.delegate=nil; self.inquiry=nil; record(5,rc,(unsigned)_entries.count); }
}
- (void)centralManager:(CBCentralManager *)m didDiscoverPeripheral:(CBPeripheral *)p
     advertisementData:(NSDictionary *)adv RSSI:(NSNumber *)rssi {
    if (!_looking) return;
    for (Entry *e in _entries) if ([e.peripheral.identifier isEqual:p.identifier]) {
        BOOL was=e.connectable;
        if ([e merge:adv fallback:p.name signal:rssi.integerValue]) {
            record(15,e.connectable && !was,(unsigned)_entries.count);
            [self refresh:e];
        }
        return;
    }
    if (_entries.count>=256) return;
    Entry *e=[Entry new]; e.peripheral=p;
    [e merge:adv fallback:p.name signal:rssi.integerValue];
    [self addEntry:e]; record(6,e.connectable,(unsigned)_entries.count);
}
- (void)connect:(id)sender {
    Entry *e=self.choice;
    if (!e || !_action.enabled) return;
    [self stop];
    if (e.classic) {
        if (e.classic.isPaired) return;
        self.pair=[IOBluetoothDevicePair pairWithDevice:e.classic];
        _pair.delegate=self;
        [self update];
        _note.stringValue=@"正在请求配对，请留意两台设备上的确认提示。";
        if (!_pair) { [self devicePairingFinished:nil error:kIOReturnNotReady]; return; }
        [self beginPair:_pair retry:YES];
    } else if (e.peripheral && _connected==e.peripheral) {
        [_central cancelPeripheralConnection:e.peripheral];
    } else if (e.connectable && e.peripheral) {
        self.attempt=e.peripheral;
        _note.stringValue=@"正在连接低功耗设备。";
        [self update];
        [_central connectPeripheral:e.peripheral options:nil];
        record(8,0,0);
        __weak Finder *weak=self;
        self.connectionTimer=[NSTimer scheduledTimerWithTimeInterval:25 repeats:NO block:^(NSTimer *t) {
            Finder *owner=weak;
            if (!owner.attempt) return;
            [owner.central cancelPeripheralConnection:owner.attempt];
            owner.attempt=nil;
            owner.note.stringValue=@"连接超时。";
            record(9,-1,0); [owner update];
        }];
    }
}
- (void)beginPair:(IOBluetoothDevicePair *)pair retry:(BOOL)retry {
    // Let the controller acknowledge Inquiry Cancel before initiating ACL.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(retry ? 600 : 1500)*NSEC_PER_MSEC),
                   dispatch_get_main_queue(),^{
        if (pair!=self.pair) return;
        IOReturn rc=[pair start];
        record(7,rc,0);
        if (self.pair!=pair) return;
        if (retry && rc==kIOReturnBusy) { [self beginPair:pair retry:NO]; return; }
        if (rc) { [self devicePairingFinished:pair error:rc]; return; }
        __weak Finder *weak=self;
        self.pairTimer=[NSTimer scheduledTimerWithTimeInterval:70 repeats:NO block:^(NSTimer *timer) {
            Finder *owner=weak;
            if (owner.pair!=pair) return;
            pair.delegate=nil; [pair stop];
            record(23,kIOReturnTimeout,0);
            [owner devicePairingFinished:pair error:kIOReturnTimeout];
        }];
    });
}
- (void)devicePairingStarted:(id)sender { if (sender==_pair) record(16,1,0); }
- (void)devicePairingConnecting:(id)sender { if (sender==_pair) record(16,2,0); }
- (void)devicePairingConnected:(id)sender { if (sender==_pair) record(16,3,0); }
- (void)deviceSimplePairingComplete:(id)sender status:(BluetoothHCIEventStatus)status {
    if (sender==_pair) record(17,status,0);
}
- (void)devicePairingUserConfirmationRequest:(id)sender numericValue:(BluetoothNumericValue)code {
    if (sender!=_pair) return;
    NSAlert *alert=[NSAlert new];
    record(26,1,0);
    alert.messageText=@"确认蓝牙配对";
    alert.informativeText=[NSString stringWithFormat:@"请检查设备上显示的数字是否为 %06u。",code];
    [alert addButtonWithTitle:@"取消"];
    [alert addButtonWithTitle:@"数字相同，配对"];
    BOOL ok=[alert runModal]==NSAlertSecondButtonReturn;
    if (sender==_pair) { record(27,ok,0); [_pair replyUserConfirmation:ok]; }
}
- (void)devicePairingPINCodeRequest:(id)sender {
    if (sender!=_pair) return;
    NSAlert *alert=[NSAlert new];
    record(26,2,0);
    alert.messageText=@"输入设备的蓝牙 PIN 码";
    NSSecureTextField *field=[[NSSecureTextField alloc] initWithFrame:NSMakeRect(0,0,230,26)];
    alert.accessoryView=field; alert.window.initialFirstResponder=field;
    [alert addButtonWithTitle:@"配对"];
    [alert addButtonWithTitle:@"取消"];
    BluetoothPINCode pin={0};
    BOOL ok=[alert runModal]==NSAlertFirstButtonReturn;
    const char *value=field.stringValue.UTF8String;
    size_t length=value ? strlen(value) : 0;
    if (sender!=_pair) return;
    if (ok && length && length<=sizeof(pin.data)) {
        memcpy(pin.data,value,length);
        [_pair replyPINCode:length PINCode:&pin];
        memset_s(&pin,sizeof(pin),0,sizeof(pin));
    } else {
        [_pairTimer invalidate]; _pair.delegate=nil; [_pair stop]; self.pair=nil;
        record(27,0,0);
        _note.stringValue=@"已取消配对。PIN 码最多为 16 字节。"; [self update];
    }
    field.stringValue=@"";
}
- (void)devicePairingUserPasskeyNotification:(id)sender passkey:(BluetoothPasskey)key {
    if (sender!=_pair) return;
    record(26,3,0);
    _note.stringValue=[NSString stringWithFormat:@"请在目标设备上输入 %06u 并确认。",key];
}
- (void)devicePairingFinished:(id)sender error:(IOReturn)rc {
    if (sender!=_pair) return;
    [_pairTimer invalidate]; self.pairTimer=nil;
    BOOL paired=!rc && _pair.device.isPaired;
    record(10,rc,paired);
    _pair.delegate=nil;
    self.pair=nil;
    _note.stringValue=paired ? @"设备已配对。" :
        (rc ? [NSString stringWithFormat:@"配对失败，返回码 0x%08x。",rc] : @"请求已结束，请在系统设置中核对配对状态。");
    [_list reloadData]; [self update];
}
- (void)centralManager:(CBCentralManager *)m didConnectPeripheral:(CBPeripheral *)p {
    if (p!=_attempt) { [m cancelPeripheralConnection:p]; return; }
    [_connectionTimer invalidate]; self.attempt=nil; self.connected=p;
    _note.stringValue=@"已连接。正在查询标准服务，需要配对时请按系统提示确认。";
    record(11,0,1); [_list reloadData]; [self update];
    // Public CoreBluetooth has no generic pair() API. A protected read on
    // the chosen peripheral lets macOS negotiate security. Never subscribe
    // to input reports, write attributes or save characteristic data.
    p.delegate=self;
    self.services=[NSMutableArray array];
    self.characteristics=@[[CBUUID UUIDWithString:@"2A4A"],[CBUUID UUIDWithString:@"2A50"],
                           [CBUUID UUIDWithString:@"2A19"]];
    __weak Finder *weak=self;
    self.probeTimer=[NSTimer scheduledTimerWithTimeInterval:45 repeats:NO block:^(NSTimer *t) {
        Finder *owner=weak;
        if (owner.connected!=p) return;
        record(28,kIOReturnTimeout,0);
        [owner finishProbe:@"已连接，服务查询超时。配对状态请在系统设置中核对。"];
    }];
    [p discoverServices:@[[CBUUID UUIDWithString:@"1812"],[CBUUID UUIDWithString:@"180A"],
                          [CBUUID UUIDWithString:@"180F"]]];
}
- (void)finishProbe:(NSString *)note {
    [_probeTimer invalidate]; self.probeTimer=nil;
    self.reading=nil; self.inspecting=nil; self.services=nil;
    _connected.delegate=nil;
    _note.stringValue=note;
}
- (void)nextService {
    self.reading=nil;
    self.inspecting=_services.firstObject;
    if (!_inspecting) {
        [self finishProbe:@"已连接。低功耗设备按需配对，可在系统设置中核对。"];
        return;
    }
    [_services removeObjectAtIndex:0];
    [_connected discoverCharacteristics:_characteristics forService:_inspecting];
}
- (void)peripheral:(CBPeripheral *)p didDiscoverServices:(NSError *)error {
    if (p!=_connected || !_probeTimer) return;
    record(18,(int)error.code,(unsigned)MIN(256,p.services.count));
    if (error) { [self finishProbe:@"已连接，系统未能列出服务。"]; return; }
    for (NSString *uuid in @[@"1812",@"180A",@"180F"])
        for (CBService *service in p.services)
            if ([service.UUID isEqual:[CBUUID UUIDWithString:uuid]]) { [_services addObject:service]; break; }
    [self nextService];
}
- (void)peripheral:(CBPeripheral *)p didDiscoverCharacteristicsForService:(CBService *)service
             error:(NSError *)error {
    if (p!=_connected || !_probeTimer || _inspecting!=service) return;
    record(19,(int)error.code,(unsigned)MIN(256,service.characteristics.count));
    if (!error) for (CBCharacteristic *c in service.characteristics) {
        if (!(c.properties&CBCharacteristicPropertyRead) || ![_characteristics containsObject:c.UUID]) continue;
        self.reading=c;
        record(20,0,0);
        [p readValueForCharacteristic:c];
        return;
    }
    [self nextService];
}
- (void)peripheral:(CBPeripheral *)p didUpdateValueForCharacteristic:(CBCharacteristic *)c
             error:(NSError *)error {
    if (p!=_connected || !_probeTimer || c!=_reading) return;
    record(21,(int)error.code,0);
    if (error) { [self finishProbe:@"已连接。系统拒绝或中止了服务读取，请核对配对提示。"]; return; }
    [self nextService];
}
- (void)centralManager:(CBCentralManager *)m didFailToConnectPeripheral:(CBPeripheral *)p error:(NSError *)err {
    if (p!=_attempt) return;
    [_connectionTimer invalidate]; self.attempt=nil;
    _note.stringValue=@"低功耗连接失败。";
    record(11,(int)err.code,0); [self update];
}
- (void)centralManager:(CBCentralManager *)m didDisconnectPeripheral:(CBPeripheral *)p error:(NSError *)err {
    if (p!=_connected && p!=_attempt) return;
    [self finishProbe:@""];
    [_connectionTimer invalidate]; self.attempt=nil; self.connected=nil;
    _note.stringValue=@"低功耗连接已断开。";
    record(12,(int)err.code,0); [_list reloadData]; [self update];
}
@end

int main(int argc,const char **argv) {
    @autoreleasepool {
        finderLog=os_log_create("org.surfacedarwin.bluetooth","discovery");
        NSApplication *app=NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) Finder *finder=[Finder new];
        if (argc==2 && !strcmp(argv[1],"--check-layout")) {
            [app setActivationPolicy:NSApplicationActivationPolicyProhibited];
            [finder layout];
            if (finder.action.enabled || ![titleFor(nil) isEqual:@"未命名设备"]) return 1;
            Entry *test=[Entry new]; test.name=titleFor(@"演示\n设备");
            [finder addEntry:test];
            [finder.list selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
            if (finder.choice!=test || finder.action.enabled || finder.central || finder.inquiry ||
                ![test.name isEqual:@"演示 设备"]) return 2;
            [finder.window.contentView layoutSubtreeIfNeeded];
            for (NSView *v in finder.window.contentView.subviews)
                if (!NSContainsRect(finder.window.contentView.bounds,v.frame)) return 3;
            Entry *le=[Entry new];
            if ([le merge:@{} fallback:nil signal:-80] || le.connectable || ![le.name isEqual:@"未命名设备"]) return 4;
            if (![le merge:@{CBAdvertisementDataIsConnectable:@YES} fallback:nil signal:-60]) return 5;
            NSDictionary *response=@{CBAdvertisementDataLocalNameKey:@"键盘",CBAdvertisementDataIsConnectable:@NO};
            if (![le merge:response fallback:nil signal:-59] || !le.connectable || ![le.name isEqual:@"键盘"]) return 6;
            if ([le merge:@{} fallback:@"旧名称" signal:-70] || ![le.name isEqual:@"键盘"]) return 7;
            return 0;
        }
        app.delegate=finder;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
    }
    return 0;
}
