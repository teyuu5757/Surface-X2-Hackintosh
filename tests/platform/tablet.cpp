// SPDX-License-Identifier: MIT
#include "../../drivers/display/Panel.h"
#include "../../drivers/touch/Touch.h"
#include "../../drivers/touch/TouchPower.h"
#include "../../drivers/sensors/Rotation.h"
#include "../../drivers/touch/i2c-hid/touch-native.h"
#include "../../drivers/wifi/Radio.h"
#include "../../drivers/bluetooth/Bluetooth.h"
#include "../../drivers/sensors/Sensor.h"
#include "../../drivers/sensors/Motion.h"
#define M6_TABLET 1
#include "../../drivers/display/SurfaceScanout.h"
#include <cassert>
#include <cstring>
#include <vector>
using namespace surface6;
struct Aux {
    uint8_t settings[3] = {2, 3, 0x21};
    bool lost = false, deaf = false;
    unsigned writes = 0;
    bool read(unsigned off, uint8_t *b, unsigned n) {
        if (deaf) return false;
        assert((off == 0x721 || off == 0x722) && n <= 3);
        memcpy(b, settings + (off - 0x721), n);
        return true;
    }
    bool writeLevel(const uint8_t *b, unsigned n) {
        assert(n == 1 || n == 2);
        ++writes;
        if (!lost) memcpy(settings + 1, b, n);
        return true;
    }
};
static void panel()
{
    {
        uint8_t oled[] = {3,0x9b,0xa6}, initial[] = {1,2,4,0xa4,12};
        Panel p{};
        Aux a;
        a.settings[1] = 4; a.settings[2] = 0xa4;
        assert(p.accept(oled,initial) && p.level==1188 && p.maxRaw==4095);
        assert(p.change(a,768) && p.change(a,1188) && p.writes==2);
        // Out and on again. Between them lies nothing: 1 to 19 are no levels.
        p.stage = Published;
        assert(p.change(a,0) && !p.level && !a.settings[1] && !a.settings[2] && !p.change(a,1) && !p.change(a,19) && p.change(a,1188) && p.level==1188);
        // Any fault is over with the next request: no answer, a level that does not arrive, one that somebody else has set.
        a.deaf = true;
        assert(!p.change(a,900) && p.stage==Verify && p.faults==1);
        a.deaf = false; a.lost = true;
        assert(!p.change(a,900) && p.stage==Verify && p.faults==2 && p.level==1188);
        a.lost = false;
        assert(p.change(a,900) && p.stage==Published && p.level==900 && p.faults==2);
        a.settings[1] = 0; a.settings[2] = 0;
        const unsigned writes = a.writes;
        assert(p.change(a,901) && p.level==901 && a.writes==writes+1);
        a.deaf = true;
        assert(!p.change(a,0));
        a.deaf = false;
        assert(p.change(a,901) && p.stage==Published && a.writes==writes+1);     // it never went out: nothing to write
        a.settings[0] = 1;                              // another mode of control: hands off, for as long as it lasts
        assert(!p.change(a,1000) && a.writes==writes+1);
        a.settings[0] = 2;
        assert(p.change(a,1000));
    }
    uint8_t cap[] = {3,5,6}, cfg[] = {1,2,3,0x21,11};
    Panel p{};
    Aux bus;
    assert(!p.change(bus,100) && p.accept(cap,cfg));
    assert(p.maxRaw == 2047 && p.level == 0x321);
    assert(!p.change(bus,19) && !p.change(bus,2048) && !bus.writes);
    assert(p.change(bus,256) && p.level == 256 && p.writes == 1);
    bus.lost = true;
    assert(!p.change(bus,80) && p.level == 256 && p.stage == Verify);
    assert(!p.change(bus,200) && bus.writes == 3 && p.faults == 2);
    cfg[1] = 1;
    assert(!p.accept(cap,cfg) && p.stage == Mode);
    cfg[1] = 2; cfg[4] = 0;
    assert(!p.accept(cap,cfg) && p.stage == Width);
    cap[2] = 1;
    assert(!p.accept(cap,cfg) && p.stage == Caps);
    cap[2] = 2; cfg[2] = 144;
    assert(p.accept(cap,cfg) && p.maxRaw == 255);
    bus.lost = false; bus.settings[1] = 144;
    assert(p.change(bus,88) && p.level == 88);
    bus.settings[0] = 0;
    assert(!p.change(bus,100) && bus.writes == 4);
}

static void power()
{
    struct GPIO {
        unsigned registers[17][2]{};
        std::vector<unsigned> writes;
        unsigned get(unsigned off) {
            assert(off / 4096 < 17 && (off % 4096 == 0 || off % 4096 == 4));
            return registers[off / 4096][(off & 4) >> 2];
        }
        void set(unsigned off, unsigned value) {
            assert(off / 4096 == 6 || off / 4096 == 16);
            writes.push_back(off / 4096);
            registers[off / 4096][(off & 4) >> 2] = value;
        }
    } g;
    std::vector<unsigned> waits;
    auto delay = [&](unsigned ms) { waits.push_back(ms); };
    TouchPower t;
    assert(t.inspect(g));
    assert(!t.wake(g,false,delay) && g.writes.empty());
    assert(t.wake(g,true,delay) && t.raised==3);
    assert((g.writes==std::vector<unsigned>{6,6,16,16}));
    assert((waits==std::vector<unsigned>{5,150}));
    TouchPower hot;
    assert(hot.inspect(g) && hot.before==3 && hot.wake(g,false,delay) && !hot.raised);
    t.undo(g,delay);
    assert(waits.back()==50 && !g.registers[6][0] && !g.registers[16][1]);
    g.registers[16][0]=4;
    TouchPower other;
    assert(!other.inspect(g) && !other.wake(g,true,delay));
}
static void surfaceContact()
{
    // Observed ID, bit offsets, maxima and transport length. Different
    // synthetic layouts deliberately yield the same old log summary.
    for (unsigned mode=0;mode<6;++mode) {
        std::vector<uint8_t> d{5,13,9,4,0xa1,1,0x85,1,9,0x22,0xa1,2,0x15,0,0x25,1,0x75,1,0x95,1};
        if (mode==1) d.insert(d.end(),{0x19,0x42,0x29,0x42});
        else if (mode==2) d.insert(d.end(),{0x25,127,9,0x42});
        else if (mode==4 || mode==5) d.insert(d.end(),{9,0x47});
        else d.insert(d.end(),{9,0x42});
        d.insert(d.end(),{0x81,2,0x75,23,0x81,3,5,1,0x75,16,0x95,2,0x26,0xb4,15,9,0x30,0x81,2,
                           0x26,0x8c,10,9,0x31,0x81,2,0xc0});
        if (mode==3) d.insert(d.end(),{0xfe,1,0x80,0});
        if (mode==4) d.insert(d.end(),{5,13,9,0x54,0x25,10,0x75,8,0x95,1,0x81,2});
        d.insert(d.end(),{0x75,8,0x95,uint8_t(mode==4?52:53),0x81,3,0xc0});
        Finger f{};
        if (mode==5) { assert(!f.parse(d.data(),d.size(),67) && f.reason==Finger::NoTip); continue; }
        assert(!f.parse(d.data(),d.size(),66) && f.reason==Finger::ReportLength);
        assert(f.parse(d.data(),d.size(),67) && f.inputBytes==65 && f.id==1 &&
               f.x.offset==24 && f.y.offset==56 && f.x.maximum==4020 && f.y.maximum==2700);
        uint8_t r[65]={1,1,0,0,0xb4,15,0,0,0x8c,10,0,0,1};
        unsigned x=0,y=0; bool down=false;
        assert(f.point(r,sizeof(r),down,x,y) && down && x==32767 && y==32767);
        r[1]=r[12]=0;
        assert(f.point(r,sizeof(r),down,x,y) && !down);
    }
    EdgeSlider edge;
    unsigned pct;
    assert(!edge.feed(true,200,15000,pct));
    assert(!edge.feed(true,32767,15000,pct));
    assert(!edge.feed(false,0,0,pct));
    assert(edge.feed(true,32760,16000,pct) && !pct);
    assert(edge.feed(true,32600,16500,pct) && !pct);
    assert(edge.feed(true,32600,0,pct) && pct==90);
    assert(edge.feed(true,32600,32767,pct) && pct==15);
    assert(edge.feed(false,0,0,pct) && !pct);
}
static void motion()
{
    const uint8_t d[]={5,32,9,0x73,0xa1,1,0x85,2,0x16,0,0x80,0x26,255,127,0x75,16,0x95,3,
                       10,0x53,4,10,0x54,4,10,0x55,4,0x81,2,0xc0};
    Acceleration accel{};
    for (unsigned i=0;i<sizeof(d);++i) assert(!accel.parse(d,i));
    assert(accel.parse(d,sizeof(d)) && accel.bytes==7);
    auto turn=[&](int x,int y,int z) {
        uint8_t r[]={2,uint8_t(x),uint8_t(x>>8),uint8_t(y),uint8_t(y>>8),uint8_t(z),uint8_t(z>>8)};
        assert(accel.orientation(r,6)==4);
        return accel.orientation(r,7);
    };
    assert(turn(0,100,0)==0 && turn(100,0,0)==1 && turn(0,-100,0)==2 && turn(-100,0,0)==3);
    assert(turn(0,0,100)==4 && turn(10,11,3)==4 && turn(0,0,0)==4 && turn(32767,0,0)==4);
    std::vector<uint8_t> gravity(d,d+sizeof(d));
    gravity[3]=0x7b;
    assert(accel.parse(gravity.data(),gravity.size()) && accel.kind==2 && turn(100,0,0)==1);
    const uint8_t orientation[]={5,32,9,1,0xa1,1,9,0x8f,0xa1,0,0x85,5,0x15,1,0x25,6,
        0x75,8,0x95,1,10,0x89,4,0xa1,2,0x1a,0xf0,8,0x2a,0xf5,8,0x81,0,0xc0,0xc0,0xc0};
    for (unsigned n=0;n<sizeof(orientation);++n) assert(!accel.parse(orientation,n));
    assert(accel.parse(orientation,sizeof(orientation)) && accel.kind==3 && accel.id==5);
    for (unsigned i=0;i<256;++i) {
        uint8_t data[]={5,uint8_t(i)};
        assert(accel.orientation(data,2)==(i && i<5 ? i-1 : 4));
        data[0]=4;
        assert(accel.orientation(data,2)==4);
    }
    Attitude a{};
    for (unsigned t=0;t<4;++t) {
        for (int i=0;i<3;++i) assert(!a.observe(t));
        assert(!a.observe(4));
        for (int i=0;i<4;++i) assert(!a.observe(t));
        assert(a.observe(t) && !a.observe(t));
    }
}
static void digitizer()
{
    const uint8_t d[] = {5,13,9,4,0xa1,1, 0x85,5,9,0x22,0xa1,2,9,0x42,0x15,0,0x25,1,
                         0x75,1,0x95,1,0x81,2,0x75,7,0x81,3,5,1,0x75,16,0x95,2,
                         0x26,0xff,0x0f,9,0x30,9,0x31,0x81,2,0xc0,0xc0};
    Finger f{};
    for (unsigned i = 0; i < sizeof(d); ++i) assert(!f.parse(d,i));
    assert(f.parse(d,sizeof(d)) && f.id == 5);
    unsigned x = 0, y = 0;
    bool down = false;
    uint8_t r[] = {5,1,0xff,0xf,0,0};
    for (unsigned n = 0; n < sizeof(r); ++n) assert(!f.point(r,n,down,x,y));
    assert(f.point(r,sizeof(r),down,x,y) && down && x == 32767 && !y);
    r[0] = 4;
    assert(!f.point(r,sizeof(r),down,x,y));
    r[0] = 5; r[3] = 16;
    assert(!f.point(r,sizeof(r),down,x,y));
    r[1] = 0;
    assert(f.point(r,sizeof(r),down,x,y) && !down);
    for (unsigned i = 0; i < sizeof(d); ++i) {
        uint8_t altered[sizeof(d)];
        for (unsigned v = 0; v < 256; ++v) {
            memcpy(altered,d,sizeof(d)); altered[i] = v;
            if (f.parse(altered,sizeof(altered))) f.point(r,sizeof(r),down,x,y);
        }
    }
    Rotation g{};
    assert(g.gesture(true,0,0,0)==Rotation::Ignore && g.gesture(false,0,0,9)==Rotation::Ignore);
    assert(g.gesture(true,2000,0,0)==Rotation::Pointer && g.gesture(false,0,0,2)==Rotation::Pointer);
    for (unsigned t = 1; t <= 4; ++t) {
        assert(g.gesture(true,100,100,100)==Rotation::Ignore);
        assert(g.gesture(false,0,0,4000100)==Rotation::Rotate && g.turn == t%4);
    }
    x = 0; y = 1;
    assert(!Rotation::inverse(1,x,y));
    x = 7282; y = 32767;
    assert(Rotation::inverse(1,x,y) && x == 32767 && y == 32767);
    assert(Rotation::inverse(2,x,y) && !x && !y);
    x = 25485;
    assert(Rotation::inverse(3,x,y) && x == 32767 && y == 32767);
}

// 27.3-0.0.8: a panel as the Surface's (its report: 61 bytes, X at bit 24 and Y at bit 56 of a finger's place, the number of
// contacts at bit 472), with five places of eleven bytes. Contacts to places, and places to what macOS reads.
static void fingers()
{
    std::vector<uint8_t> d{5,13,9,4,0xa1,1,0x85,1};
    for (unsigned i=0;i<5;++i) d.insert(d.end(),{5,13,9,0x22,0xa1,2,9,0x42,0x15,0,0x25,1,0x75,1,0x95,1,0x81,2,0x95,7,0x81,3,
        9,0x51,0x75,8,0x95,1,0x26,0xff,0,0x81,2,0x81,3,5,1,0x75,16,0x95,2,0x26,0xb4,15,9,0x30,0x81,2,0x26,0x8c,10,9,0x31,0x81,2,0xc0});
    d.insert(d.end(),{5,13,0x75,16,0x95,2,0x81,3,9,0x54,0x25,10,0x75,8,0x95,1,0x81,2,0xc0});
    Finger f{};
    assert(f.parse(d.data(),d.size(),67) && f.fingers==5 && f.inputBytes==61 && f.contacts.offset==472 && f.contactReport==1 &&
           f.x.offset==24 && f.y.offset==56 && f.every[4].tip.offset==4*88 && f.every[4].number.offset==4*88+8 && f.every[4].x.offset==4*88+24);
    struct C {unsigned id,x,y;bool tip;};
    const auto report=[](std::vector<C> c,unsigned count) {
        std::vector<uint8_t> r(61);r[0]=1;r[60]=uint8_t(count);
        for (unsigned i=0;i<c.size();++i) {
            uint8_t *p=&r[1+i*11];
            p[0]=c[i].tip;p[1]=uint8_t(c[i].id);p[3]=p[5]=uint8_t(c[i].x);p[4]=p[6]=uint8_t(c[i].x>>8);p[7]=p[9]=uint8_t(c[i].y);p[8]=p[10]=uint8_t(c[i].y>>8);
        }
        return r;
    };
    constexpr x1etouch::Axes axes{32767,32767,2743,1829};
    static_assert(x1etouch::makeDescriptor(axes).length<1024);
    Touches t{};x1etouch::Router router{};x1etouch::Out out{};
    const auto send=[&](const std::vector<uint8_t> &r) {
        const auto got=t.feed(f,r.data(),unsigned(r.size()));
        out={};
        if (got!=Touches::Whole) return got;
        uint8_t s[60];
        for (unsigned i=0;i<t.count;++i) {
            uint8_t *p=s+i*6;
            p[0]=1;p[1]=uint8_t(t.point[i].number);p[2]=uint8_t(t.point[i].x);p[3]=uint8_t(t.point[i].x>>8);p[4]=uint8_t(t.point[i].y);p[5]=uint8_t(t.point[i].y>>8);
        }
        assert(x1etouch::updateSlots(router,s,t.count,axes,out));
        return got;
    };
    const auto place=[&](unsigned i) {return out.report[0]+1+i*6;};
    // A tap: down in one place of the report, then lifted there with the last position.
    assert(send(report({{7,4020,0,true}},1))==Touches::Whole && out.count==1 && place(0)[0]==7 && place(0)[1]==1 && place(0)[2]==0xff && place(0)[3]==0x7f);
    assert(send(report({{7,4020,0,false}},1))==Touches::Whole && out.count==1 && place(0)[0]==4 && place(0)[2]==0xff && router.ups==1);
    assert(send(report({},0))==Touches::Whole && !out.count);
    // Two fingers move apart, each keeps its place although the panel changes their order; one goes, the other stays.
    send(report({{3,1000,1000,true},{4,2000,1000,true}},2));
    assert(router.maxFingers==2 && place(0)[1]==1 && place(1)[1]==2);
    send(report({{4,2500,1000,true},{3,500,1000,true}},2));
    assert((place(0)[2]|place(0)[3]<<8)==(500*32767+2010)/4020 && (place(1)[2]|place(1)[3]<<8)==(2500*32767+2010)/4020);
    send(report({{4,2500,1000,true},{3,500,1000,false}},2));
    assert(place(0)[0]==4 && place(1)[0]==7);
    send(report({},0));
    assert(place(1)[0]==4 && !x1etouch::anyTouching(router));
    // Seven fingers come in two reports: the second says 0, and only then is it told.
    assert(send(report({{0,100,9,true},{1,200,9,true},{2,300,9,true},{3,400,9,true},{4,500,9,true}},7))==Touches::More && !out.count);
    assert(send(report({{5,600,9,true},{6,700,9,true}},0))==Touches::Whole && t.count==7 && router.maxFingers==7);
    // Frames lost: every finger is taken back, then released.
    x1etouch::cancelAll(router,out);
    assert(out.count==2 && place(6)[0]==15 && !x1etouch::anyTouching(router));
    // Nothing broken is told: another report, one too short, a place beyond the panel, too many.
    auto r=report({{1,9,9,true}},1);
    r[0]=2;assert(send(r)==Touches::Bad);r[0]=1;
    r.pop_back();assert(send(r)==Touches::Bad);
    assert(send(report({{1,4021,9,true}},1))==Touches::Bad && send(report({{1,9,9,true}},11))==Touches::Bad);
    for (unsigned i=0;i<61;++i) for (unsigned v=0;v<256;++v) {r=report({{1,9,9,true},{2,9,9,true}},2);r[i]=uint8_t(v);send(r);assert(t.count<=10);}
    // Every cut of the descriptor, and every byte of it changed.
    for (unsigned i=0;i<d.size();++i) {Finger g{};assert(!g.parse(d.data(),i,67));}
    for (unsigned i=0;i<d.size();++i) for (unsigned v=0;v<256;++v) {
        auto e=d;e[i]=uint8_t(v);Finger g{};Touches u{};
        if (g.parse(e.data(),e.size(),67)) {assert(g.fingers<=10);r=report({{1,9,9,true}},1);u.feed(g,r.data(),61);assert(u.count<=10);}
    }
    // Whose finger it is.
    Gestures g{};unsigned pct;
    assert(g.take(1,9000,9000,0,pct)==Gestures::System && g.take(2,9000,9000,1,pct)==Gestures::System && g.take(1,32760,16000,2,pct)==Gestures::System);
    assert(g.take(0,0,0,3,pct)==Gestures::System);
    assert(g.take(1,32760,16000,4,pct)==Gestures::Kept && g.take(1,32600,0,5,pct)==Gestures::Bright && pct==90);
    assert(g.take(2,32600,32767,6,pct)==Gestures::Bright && pct==15 && g.take(0,0,0,7,pct)==Gestures::Kept);
    assert(g.take(1,100,100,1000,pct)==Gestures::Kept && g.take(0,0,0,4001000,pct)==Gestures::Turn);
    assert(g.take(1,100,100,5000000,pct)==Gestures::Kept && g.take(1,2000,100,5000001,pct)==Gestures::System && g.take(0,0,0,5000002,pct)==Gestures::System);
    assert(g.take(2,100,100,6000000,pct)==Gestures::System && g.take(0,0,0,6000001,pct)==Gestures::System);
}

static void scanout()
{
    const unsigned w = 2880, h = 1920;
    std::vector<uint32_t> desktop(w*h), target(w*h+2,0xaabbccdd);
    for (unsigned j = 0; j < w*h; ++j) desktop[j]=j+1;
    SurfaceScanout s{};
    s.width=w; s.height=h; s.row=w*4;
    s.output=reinterpret_cast<uint8_t *>(&target[1]);
    s.desktop=reinterpret_cast<uint8_t *>(desktop.data());
    assert(!s.rotate(1)); s.ready=true;
    assert(!s.rotate(4));
    uint8_t cursor[] = {1,2,3,255};
    s.cursor=cursor; s.cw=s.ch=1;
    for (unsigned t = 1; t <= 4; ++t) {
        assert(s.rotate(t%4));
        unsigned i = t==1 ? 2079 : t==2 ? w*h-1 : t==3 ? w*(h-1)+800 : 0;
        assert(target[1+i]==0xff030201);
        s.moveCursor(-1,-1,false);
        assert(target[1+i]==1);
        if (t%2) {
            assert(!target[1] && !target[w*h]);
            assert(target[801]!=0 && target[2080]!=0);
        }
        s.moveCursor(0,0,true);
        assert(target.front()==0xaabbccdd && target.back()==0xaabbccdd);
    }
    s.moveCursor(0,0,false);
    assert(!memcmp(&target[1],desktop.data(),desktop.size()*4));
}

struct Pci {
    unsigned words[1024]{}, opened = 0;
    uint64_t address = 0;
    bool open(uint64_t a, unsigned size) { assert(size==4096); ++opened; address=a; return true; }
    unsigned get(unsigned off) { assert(!(off&3) && off<4096); return words[off/4]; }
};
struct Hci {
    uint64_t time = 0;
    unsigned index = 0;
    bool silent = false;
    uint8_t reply[15] = {4,14,12,1,1,16,0,12};
    bool send(const uint8_t *p, unsigned n) { return n==4 && !memcmp(p,"\x01\x01\x10\x00",4); }
    int read(uint8_t &v) { if (silent) return 0; v=reply[index++]; return 1; }
    uint64_t us() { return time; }
    void wait(uint64_t) { time+=1000; }
};
struct Edl : Hci {
    std::vector<uint8_t> frame;
    unsigned calls = 0, len = 18;
    bool reject = false, empty = false, notification = false, nocredit = false;
    bool send(const uint8_t *p, unsigned n) {
        assert(n==5 && !memcmp(p,"\x01\x00\xfc\x01",4));
        assert(p[4]==(calls++ ? 0x23 : 0x19));
        index=0;
        frame={4,14,8,1,0,252,0,p[4],0,1,15};
        if (p[4]==0x19) {
            frame[2]=len;
            frame.resize(len+3);
            if (len>=17) {
                unsigned o=len==17?8:9;
                frame[o+4]=7; frame[o+7]=2;
            }
        } else if (reject) frame[6]=1;
        else if (empty) frame[9]=frame[10]=0;
        if (notification) frame.insert(frame.begin(),{4,255,2,1,8});
        if (nocredit) frame[3]=0;
        return true;
    }
    int read(uint8_t &v) { if (silent) return 0; v=frame.at(index++); return 1; }
};
struct Standard : Hci {
    std::vector<uint8_t> packet;
    bool send(const uint8_t *cmd, unsigned count) {
        assert(count==4 && cmd[0]==1 && cmd[2]==16 && cmd[3]==0);
        uint8_t op=cmd[1];
        assert(op==1 || op==3 || op==5);
        index=0;
        packet={4,14,12,1,op,16,0};
        packet.resize(15);
        if (op==1) packet[7]=12;
        if (op==3) packet[11]=0x40;
        if (op==5) {
            packet.resize(14); packet[2]=11;
            packet[7]=0xfd; packet[8]=3; packet[10]=8;
        }
        return true;
    }
    int read(uint8_t &v) { v=packet.at(index++); return 1; }
};
struct Directory {
    std::vector<unsigned> words = std::vector<unsigned>(0x200000/4);
    bool open(unsigned a, unsigned n) { return a==0xffe00000 && n==0x200000; }
    unsigned get(unsigned off) { assert(!(off&3)); return words.at(off/4); }
};
static void shared()
{
    using namespace x1e_adsp_survey;
    Directory d;
    Sensor s;
    s.survey(d); assert(s.stage==2);
    unsigned *toc=&d.words[0x1ff000/4];
    toc[0]=kTocMagic; toc[1]=1; toc[2]=1;
    toc[8]=0xfffff000; toc[9]=8192; toc[11]=2<<16;
    s={}; s.survey(d); assert(s.stage==3);
    toc[8]=4096;
    unsigned *part=&d.words[1024];
    part[0]=kPartMagic; part[2]=8192; part[3]=8196;
    s={}; s.survey(d); assert(s.stage==4);
    part[3]=32+5*32;
    unsigned keys[]={443,429,478,479,480};
    for (unsigned i=1;i<=5;++i) {
        part[i*8]=(keys[i-1]<<16)|kCanary; part[i*8+1]=16;
    }
    s={}; s.survey(d); assert(s.stage==6 && s.items==31);
    part[4]=8192;
    part[29]=8; part[31]=32;
    s.survey(d); assert(s.valid==1 && s.pending[0]==8 && !s.pending[1]);
    part[31]=8;
    s.survey(d); assert(s.valid==3 && s.pending[1]==8);
    toc[12]=64; part[4]=8192-80;
    part[3]=32+4*32;
    part[(8192-64)/4]=(480<<16)|kCanary;
    part[(8192-64)/4+1]=16;
    s={}; s.survey(d); assert(s.items==31 && s.cached==16 && s.cacheState==3);
    part[(8192-64)/4+1]=0xfffffff0;
    s={}; s.survey(d); assert(s.items==15 && !s.cached && s.cacheState==2);
    part[3]=32+5*32;
    part[41]=0xfffffff0;
    s={}; s.survey(d); assert(s.stage==5 && !s.items);
    part[41]=16; part[40]=part[8];
    s={}; s.survey(d); assert(s.stage==5 && !s.items);
}
static void radios()
{
    Pci g, c, r, a, e;
    Wifi w{};
    w.read(g,c,r,a,e);
    assert(w.stage==2 && !r.opened && !e.opened);
    g.words[1]=0xfa22f001; c.words[0x4fc/4]=0x80000000;
    for (unsigned cfg: {0u,0x8000u,0x18000u,0xffffffffu}) {
        g.words[2]=cfg;
        w={}; w.read(g,c,r,a,e);
        assert(w.stage==2 && !r.opened);
    }
    g.words[2]=0x10000;
    w={}; w.read(g,c,r,a,e);
    assert(w.stage==3 && !r.opened);
    c.words[0x4fc/4]=0; r.words[2]=0x06040000; r.words[6]=0x100;
    r.words[1]=1<<20; r.words[13]=0x40; r.words[16]=0x4001;
    w={}; w.read(g,c,r,a,e);
    assert(w.stage==4 && !a.opened);
    r.words[16]=16; r.words[20]=0x20110000;
    w={}; w.read(g,c,r,a,e);
    assert(w.stage==6 && !e.opened);
    a.words[0]=4; a.words[1]=0x80000000; a.words[2]=0x78005000; a.words[4]=0x78005fff;
    a.words[5]=0x01000000;
    w={}; w.read(g,c,r,a,e);
    assert(w.stage==7 && !w.match);
    e.words[0]=0x110717cb; e.words[2]=0x02800000;
    w={}; w.read(g,c,r,a,e);
    assert(w.stage==8 && w.match);
    Pci parf;
    r.words[0]=0x011017cb; r.words[3]=1u<<16; r.words[6]=0x10100;
    parf.words[0x350/4]=parf.words[0x380/4]=0x80000000;
    parf.words[0x354/4]=parf.words[0x384/4]=7;
    parf.words[0x1b0/4]=0x100;
    auto probe=[&](unsigned f) {
        e.opened=0; r.opened=0; w={}; w.read(g,c,r,a,e,&parf,0x46b3804,f);
    };
    probe(15); assert(!r.opened && !e.opened && w.reject==2);
    e.words[4]=0x78400004;
    probe(31); assert(w.match && w.route==2 && w.barSlot==2 && e.address==0x780100000ULL);
    r.words[6]=0x10200;
    probe(31); assert(!e.opened && w.reject==7);
    r.words[6]=0x10100; r.words[20]=0x28110000;
    probe(31); assert(!e.opened && w.reject==9);
    r.words[20]=0x20110000;
    parf.words[0x350/4]=0x78000000; parf.words[0x354/4]=0;
    parf.words[0x634/4]=0x78001000;
    a.words[2]=0x78100000; a.words[4]=0x78100fff;
    probe(31); assert(w.match && w.route==1 && e.address==0x78100000);
    a.words[5]=0x02000000;
    probe(31); assert(!e.opened && w.reject==12);
    Hci port;
    LocalVersion v{};
    v.probe(port);
    assert(v.result==5 && v.version==12);
    v={}; port.index=0; port.reply[5]=0; v.probe(port);
    assert(v.result==4 && !v.version);
    v={}; port.silent=true; v.probe(port);
    assert(v.result==2 && !v.rx && port.time==150000);
    for (unsigned len=0;len<=255;++len) {
        Edl h;
        h.len=len;
        QcaVersion q;
        bool ok=q.probe(h);
        if (len<17) assert(!ok && q.ver==4 && !q.id && !q.bid && h.calls==1);
        else assert(ok && q.rom==512 && q.patch==7 && q.bid==0x10f && h.calls==2);
    }
    Edl h;
    QcaVersion q;
    h.reject=true;
    assert(q.probe(h) && q.ver==5 && q.id==6 && !q.bid);
    h={}; q={}; h.empty=true;
    assert(q.probe(h) && q.credit && q.id==4 && q.why==8 && !q.bid);
    Standard standard;
    v={}; v.probe(standard); v.capabilities(standard);
    assert(v.result==5 && v.version==12 && v.features==5 && v.buffers==5 && v.le &&
           v.mtu==1021 && v.packets==8);
    h={}; q={}; h.notification=true;
    assert(q.probe(h) && q.frames==4 && q.bid==0x10f);
    h={}; q={}; h.nocredit=true;
    assert(!q.probe(h) && q.why==4 && !q.credit && h.calls==1);
    h={}; q={}; h.silent=true;
    assert(!q.probe(h) && q.ver==2 && !q.id && h.calls==1);
}
struct Passive : Hci {
    std::vector<uint8_t> reply;
    unsigned bad=0, calls=0;
    bool disabled=false, restored=false;
    bool send(const uint8_t *p,unsigned n) {
        assert(n>=4 && p[0]==1 && p[3]+4u==n);
        ++calls;
        const unsigned op=p[1]+256*p[2];
        index=0;
        reply={4,14,4,1,p[1],p[2],0};
        if (op==0x1009) {
            reply.resize(13); reply[2]=10; reply[7]=bad==1 ? 0 : 42;
        } else if (op==0x2041) {
            assert(n==12 && p[6]==1 && p[7]==0);
            if (bad==2) reply[6]=1;
        } else if (op==0x2042 && p[4]) {
            assert(n==10 && p[6]==150 && !p[7] && !p[8] && !p[9]);
            reply.insert(reply.end(),{4,0x3e,26,13,1});
            reply.resize(36);
            if (bad==3) reply.back()=250;
            reply.insert(reply.end(),{4,0x3e,1,0x11});
        } else if (op==0x2042) disabled=true;
        else if (op==0x0c03) { restored=true; if (bad==4) reply[6]=0x0c; }
        else assert(op==0x0c01 || op==0x2001);
        return true;
    }
    int read(uint8_t &v) {
        if (index>=reply.size()) return 0;
        v=reply[index++]; return 1;
    }
};
static void receive()
{
    QcaVersion q{};
    LocalVersion v{};
    assert(!Bluetooth::eligible(q,v));
    q.ver=5; q.id=4; q.why=8; q.rom=0x200; q.patch=0x43fb; q.credit=true;
    v.result=v.features=v.buffers=5; v.version=12; v.le=1; v.mtu=1024; v.packets=8;
    assert(Bluetooth::eligible(q,v));
    q.credit=false;
    assert(!Bluetooth::eligible(q,v));
    for (unsigned i=0;i<=4;++i) {
        Bluetooth test{};
        Passive p;
        p.bad=i;
        bool ok=test.prepare(p);
        assert(ok==(i!=1 && i!=4));
        assert(p.restored==(i!=1) && p.disabled==(i!=1 && i!=2));
        assert(test.advertisements==(i==0 || i==4));
        if (i==1) assert(p.calls==1 && test.address==2);
    }
}
int main()
{
    receive();
    panel(); power(); digitizer();fingers(); surfaceContact(); scanout(); radios(); shared(); motion();
}
