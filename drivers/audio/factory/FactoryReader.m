// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Reads how the maker has tuned the built-in speakers, in the Windows of this very machine, and writes the values for FactorySound.h: the driver takes them as /private/var/db/surface-2076/factory.dat, or from root
// (userspace/soundcheck/voice.sh read). It runs on the machine and for its owner: none of the maker's
// values or files are in this repository, and what this writes belongs to nobody else either.
//
//   surface-factory-sound read OUT [WINDOWS]     writes the tuning for this machine to the file OUT, or nothing at all
//   surface-factory-sound show FILE              whether such a file is whole, and what it does, in a few words
//
// WINDOWS: a "Windows" folder; without it those of all mounted disks are looked at. Nothing else of Windows is opened than the two logs of what it has set up (INF/setupapi.setup.log and setupapi.dev.log) and the
// packages dax3_ext_qc.inf_* of its DriverStore, and nothing is written there.
//
// WHICH MACHINE. Windows has the tunings of several machines with this chip in one package and tells them by the name and the revision of the sound device (_SUB and _HRV in the firmware's tables), which macOS does
// not get to see. Its logs say which of them it set up, the first with "Configure Device - QCASD\VEN_QCOM&DEV_0FCD&SUBSYS_MSHW....&REV_.." in a part that ends with SUCCESS, the second with "Configured [...] and
// started". Nothing else of them is kept or shown. This never chooses: with no such device, or with two in both logs together, it stops.
//
// THE FORM of the file (XML) was read from the machine's own. What its entries mean follows their names, and antoinecellerier/speaker-tuning-to-easyeffects (docs/reference.md, MIT), which does the same for Linux
// and has compared it with Windows on other machines; no line of it is used here.
#import <Foundation/Foundation.h>
#include "../hal/FactorySound.h"

// INFERRED, and here alone: the bands' entries are sixteenths of a dB. Measured on another maker's machine by that project; on ours only the range of the user's own equalizer speaks for it. The filters' gains are written in dB.
static const double kStep = 1.0 / 16;
static NSString *const kPackage = @"dax3_ext_qc.inf_arm64_", *const kTuning = @"^QCASD_DEV_0FCD_SUBSYS_MSHW%@_REV_%@_[A-Z0-9_]*\\.xml$";

static int stop(NSString *why) { fprintf(stderr, "STOP: %s\n", why.UTF8String); return 1; }

@interface Tuning : NSObject
@property NSString *path, *machine;
@property NSDate *date;
@property NSXMLDocument *whole;       // the root knows its document only as long as somebody holds it
@property (readonly) NSXMLElement *root;
@end
@implementation Tuning
- (NSXMLElement *)root { return self.whole.rootElement; }
@end

static NSString *value(NSXMLElement *from, NSString *path)
{
    NSArray *found = [from nodesForXPath:path error:NULL];
    return found.count == 1 ? [found[0] stringValue] : nil;
}
static bool number(NSString *text, double least, double most, double *out)
{
    NSScanner *scan = text ? [NSScanner scannerWithString:text] : nil;
    return [scan scanDouble:out] && scan.atEnd && *out >= least && *out <= most;
}
// Twenty whole numbers, written out or by the name of a row among the constants.
static bool row(Tuning *t, NSXMLElement *profile, NSString *path, double step, float *out)
{
    NSString *text = value(profile, [path stringByAppendingString:@"/@value"]), *name = value(profile, [path stringByAppendingString:@"/@preset"]);
    if (!text && [name rangeOfString:@"^[A-Za-z0-9_]+$" options:NSRegularExpressionSearch].length) text = value(t.root, [NSString stringWithFormat:@"/device_data/constant/%@/@target", name]);
    NSArray *parts = [text componentsSeparatedByString:@","];
    if (parts.count != kFactoryBands) return false;
    for (unsigned i = 0; i < kFactoryBands; ++i) {
        double v;
        if (!number(parts[i], -4096, 32767, &v)) return false;
        out[i] = (float)(v * step);
    }
    return true;
}
static bool on(NSXMLElement *profile, NSString *path) { return [value(profile, [path stringByAppendingString:@"/@value"]) isEqual:@"1"]; }

static Tuning *open_tuning(NSString *path, NSString *machine)
{
    NSData *data = [NSData dataWithContentsOfFile:path options:0 error:NULL];
    if (!data.length || data.length > 1 << 20) return nil;
    NSXMLDocument *doc = [[NSXMLDocument alloc] initWithData:data options:NSXMLNodeLoadExternalEntitiesNever error:NULL];
    if (![doc.rootElement.name isEqual:@"device_data"]) return nil;
    NSDateFormatter *form = [NSDateFormatter new];
    form.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    form.timeZone = [NSTimeZone timeZoneForSecondsFromGMT:0];
    form.dateFormat = @"MM/dd/yyyy HH:mm:ss";
    Tuning *t = [Tuning new];
    t.path = path; t.machine = machine; t.whole = doc;
    t.date = [form dateFromString:value(t.root, @"/device_data/tuning_date/@value") ?: @""] ?: NSDate.distantPast;
    return t;
}
// The sound device that AT names, as 0123-0A, or nil.
static NSString *device(const char *at)
{
    char name[5], revision[3];
    int end = 0;
    if (!at || sscanf(at, "QCASD\\VEN_QCOM&DEV_0FCD&SUBSYS_MSHW%4[0-9A-Fa-f]&REV_%2[0-9A-Fa-f]%n", name, revision, &end) != 2 || strlen(name) != 4 || strlen(revision) != 2 || !strchr("&\\},", at[end])) return nil;
    return [NSString stringWithFormat:@"%s-%s", name, revision].uppercaseString;
}
// The sound devices that one of the logs of the Windows in this folder says it has set up. As a rule one.
static void machines(NSString *windows, NSString *of, NSMutableSet<NSString *> *found)
{
    FILE *log = fopen([[windows stringByAppendingPathComponent:@"INF"] stringByAppendingPathComponent:of].fileSystemRepresentation, "r");
    if (!log) return;
    NSMutableSet *part = [NSMutableSet new];        // of this part of the log: it counts once the part has ended well
    char *line = NULL;
    size_t room = 0;
    while (getline(&line, &room, log) > 0) {
        static const char begins[] = "{Configure Device - ", has[] = " -> Configured [";
        const char *at = strstr(line, begins), *done = strstr(line, has);
        if (!strncmp(line, ">>>", 3)) [part removeAllObjects];
        else if (!strncmp(line, "<<<  [Exit status: SUCCESS]", 27)) { [found unionSet:part]; [part removeAllObjects]; }
        else if (at) { NSString *is = device(at + strlen(begins)); if (is) [part addObject:is]; }
        else if (done && strstr(done, "] and started ") && (done = strchr(done, ':'))) { NSString *is = device(done + 1); if (is) [found addObject:is]; }
    }
    free(line);
    fclose(log);
}
// The newest tuning for this machine, or null and WHY.
static Tuning *look(NSString *folder, NSString **why)
{
    NSFileManager *files = NSFileManager.defaultManager;
    NSMutableArray<NSString *> *all = [NSMutableArray new];
    if (folder) [all addObject:folder];
    else for (NSString *disk in [files contentsOfDirectoryAtPath:@"/Volumes" error:NULL]) [all addObject:[NSString stringWithFormat:@"/Volumes/%@/Windows", disk]];
    NSMutableSet<NSString *> *is = [NSMutableSet new];
    for (NSString *one in all) for (NSString *log in @[@"setupapi.setup.log", @"setupapi.dev.log"]) machines(one, log, is);
    if (is.count != 1) { *why = is.count ? @"Windows has set up more than one sound device of this kind, so it is not known which is this machine's" : @"no Windows says which sound device this machine has. Is its disk mounted?"; return nil; }
    NSString *machine = is.anyObject;
    NSRegularExpression *name = [NSRegularExpression regularExpressionWithPattern:[NSString stringWithFormat:kTuning, [machine substringToIndex:4], [machine substringFromIndex:5]] options:0 error:NULL];
    Tuning *best = nil;
    for (NSString *one in all) {
        NSString *store = [one stringByAppendingPathComponent:@"System32/DriverStore/FileRepository"];
        for (NSString *package in [files contentsOfDirectoryAtPath:store error:NULL]) {
            if (![package hasPrefix:kPackage]) continue;
            NSString *in = [store stringByAppendingPathComponent:package];
            for (NSString *file in [files contentsOfDirectoryAtPath:in error:NULL]) {
                if (![name firstMatchInString:file options:0 range:NSMakeRange(0, file.length)]) continue;
                Tuning *t = open_tuning([in stringByAppendingPathComponent:file], machine);
                if (t && (!best || [t.date compare:best.date] == NSOrderedDescending)) best = t;
            }
        }
    }
    if (!best) *why = [NSString stringWithFormat:@"Windows has no tuning for this machine, %@", machine];
    return best;
}
// The compressor. Each group has six numbers. What they are is that project's reading; what our machine's file shows of it: the third makes round ratios, and the first of the last group is the number of bands.
// So, INFERRED: the band where the next group begins; the threshold and last the group's own gain, in sixteenths of a dB; what is left of each dB above the threshold, of 32768; down and up in
// milliseconds. In another maker's older files these two are something else, and far larger, which is not taken.
static NSString *groups(NSXMLElement *p, FactoryValues *v)
{
    NSString *const from = @"tuning-vlldp/mb-compressor-tuning";
    double count;
    if (!number(value(p, [from stringByAppendingString:@"/group_count/@value"]), 1, kFactoryGroups, &count) || count != floor(count)) return @"the compressor's groups are not counted";
    if (on(p, @"tuning-vlldp/mb-compressor-agc-enable")) return @"the compressor sets its gain by itself, which is not known";
    v->groups = (uint32_t)count;
    for (unsigned i = 0; i < v->groups; ++i) {
        NSArray *six = [value(p, [NSString stringWithFormat:@"%@/band_group_%u/@value", from, i]) componentsSeparatedByString:@","];
        double n[6];
        for (unsigned k = 0; k < 6; ++k) if (six.count != 6 || !number(six[k], -4096, 32768, &n[k])) return @"a group of the compressor is written in another way";
        const bool last = i + 1 == v->groups;
        if (n[0] != floor(n[0]) || (last ? n[0] != kFactoryBands : n[0] < 1 || n[0] >= kFactoryBands)) return @"the compressor's groups end elsewhere";
        if (n[3] > 2000 || n[4] > 2000) return @"the compressor's times are written in another way";
        v->group[i] = (FactoryGroup){last ? 0 : v->hz[(unsigned)n[0]], (float)(n[1] * kStep), (float)(n[2] / 32768), (float)n[3], (float)n[4], (float)(n[5] * kStep)};
    }
    return nil;
}
// Null, or what this does not understand: then nothing is written, for half a tuning is none.
static NSString *convert(Tuning *t, FactoryValues *v)
{
    memset(v, 0, sizeof(*v));
    memcpy(v->mark, FACTORY_MARK, sizeof(v->mark));
    v->bytes = sizeof(*v);
    strlcpy(v->machine, t.machine.UTF8String, sizeof(v->machine));
    // For music, which is what Windows has on by itself for these speakers.
    NSArray *profiles = [t.root nodesForXPath:@"/device_data/endpoint[@type='internal_speaker' and @operating_mode='normal' and @fs='48000']/profile[@type='music']" error:NULL];
    if (profiles.count != 1) return @"there is no profile for music on the built-in speakers";
    NSXMLElement *p = profiles[0];
    NSArray *hz = [value(t.root, @"/device_data/constant/band_20_freq/@fs_48000") componentsSeparatedByString:@","];
    if (hz.count != kFactoryBands) return @"the bands are not twenty";
    for (unsigned i = 0; i < kFactoryBands; ++i) { double f; if (!number(hz[i], 20, 22000, &f)) return @"a band has no place"; v->hz[i] = (float)f; }
    if (on(p, @"tuning-vlldp/audio-optimizer-enable"))
        for (unsigned s = 0; s < 2; ++s) if (!row(t, p, [NSString stringWithFormat:@"tuning-vlldp/audio-optimizer-bands/ch_%02u", s], kStep, v->curve[s])) return @"the equalizer is written in another way";
    if (!row(t, p, @"tuning-vlldp/regulator-tuning/threshold_high", kStep, v->limit)) return @"the limits are written in another way";
    NSString *wrong = on(p, @"tuning-vlldp/mb-compressor-enable") ? groups(p, v) : nil;
    if (wrong) return wrong;
    double boost;
    if (!number(value(p, @"tuning-cp/volmax-boost/@value"), 0, 4096, &boost)) return @"the loudness is written in another way";
    v->boost = (float)(boost * kStep);
    if (on(p, @"tuning-vlldp/speaker-peq-enable")) for (NSXMLElement *f in [p nodesForXPath:@"tuning-vlldp/speaker-peq-filters/filter[@enabled='1']" error:NULL]) {
        double side, at, db, q;
        // Only the bell is known for sure. Another kind may be a low cut that the speakers need.
        if (![value(f, @"@type") isEqual:@"1"]) return @"there is a filter of a kind that is not known";
        if (!number(value(f, @"@speaker"), 0, 1, &side) || side != floor(side) || !number(value(f, @"@f0"), 20, 20000, &at) || !number(value(f, @"@gain"), -18, 18, &db) || !number(value(f, @"@q"), 0.1, 20, &q)) return @"a filter is out of range";
        uint32_t *n = &v->filters[(unsigned)side];
        if (*n == kFactoryFilters) return @"there are too many filters";
        v->filter[(unsigned)side][(*n)++] = (FactoryFilter){(float)at, (float)db, (float)q};
    }
    v->sum = factory_sum(v);
    const unsigned why = factory_check(v, sizeof(*v));
    return why ? @(factoryWords[why]) : nil;
}
int main(int argc, char **argv)
{
    @autoreleasepool {
        NSArray<NSString *> *words = [NSProcessInfo.processInfo.arguments subarrayWithRange:NSMakeRange(1, (NSUInteger)argc - 1)];
        NSString *what = words.firstObject;
        (void)argv;
        if ([what isEqual:@"read"] && (words.count == 2 || words.count == 3)) {
            FactoryValues v;
            NSString *why = nil;
            Tuning *t = look(words.count == 3 ? words[2] : nil, &why);
            if (!t || (why = convert(t, &v))) return stop(why);
            if (![[NSData dataWithBytes:&v length:sizeof(v)] writeToFile:words[1] options:NSDataWritingAtomic error:NULL]) return stop(@"the file could not be written");
            printf("written: %s\n", v.machine);
            return 0;
        }
        if ([what isEqual:@"show"] && words.count == 2) {
            NSData *data = [NSData dataWithContentsOfFile:words[1]];
            const unsigned why = factory_check(data.bytes, data.length);
            if (why) return stop(@(factoryWords[why]));
            FactoryValues v;
            memcpy(&v, data.bytes, sizeof(v));
            FactorySound *f = malloc(sizeof(*f));
            if (!f) return stop(@"no memory");
            factory_prepare(f, &v);
            printf("%.7s, %u and %u filters, %u groups in the compressor, %u bands with a limit. The highest point of it all is taken down by %.1f dB; the maker's loudness of %.1f dB is not added\n", v.machine,
                   v.filters[0], v.filters[1], v.groups, f->bands, -20 * log10(f->level), v.boost);
            free(f);
            return 0;
        }
        fprintf(stderr, "surface-factory-sound read OUT [WINDOWS] | show FILE\n");
        return 2;
    }
}
