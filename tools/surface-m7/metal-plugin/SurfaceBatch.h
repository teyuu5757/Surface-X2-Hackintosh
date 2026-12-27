// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. Draws of one encoder wait here until something needs their
// pixels. Consecutive ones then share a request: the rows they reach cross to
// the kernel once and back once, and an image they sample is sent once.
#pragma once

static S32Image *newImage(id device,size_t size) {
    Xm2vBuffer *h=nullptr;
    {
        auto &pool=imagePool();
        std::lock_guard guard(pool.lock);
        size_t best=SIZE_MAX,at=0;
        for (size_t i=0;i<pool.idle.size();i++) {
            const size_t n=xm2v_buffer_length(pool.idle[i]);
            if (n>=size && n<=2*size && n<best) {best=n;at=i;}
        }
        if (best!=SIZE_MAX) {
            h=pool.idle[at];pool.bytes-=best;
            pool.idle.erase(pool.idle.begin()+at);
        }
    }
    if (!h) h=xm2v_buffer_new(xcmDeviceHandle(),size,MTLResourceStorageModeShared,nullptr);
    return h ? [[S32Image alloc] initWithHandle:h device:device options:MTLResourceStorageModeShared]:nil;
}

inline bool Canvas::charge(const MTLScissorRect &r) {
    // Published pixels are smaller, but the memory they arrived in is not.
    const size_t n=r.width*r.height*pixel;
    if (n>commandImages || owner->_s32Images>commandImages-n) return false;
    if (imageBytes.fetch_add(n)+n>processImages) {imageBytes-=n;return false;}
    buffer->_s32Charged+=n;owner->_s32Images+=n;
    return true;
}
inline bool Canvas::open(XcmCommandBuffer *cb) {
    owner=cb;
    pitch=(width*pixel+255)&~size_t(255);
    // Room for the least request the kernel takes, whatever row it starts at.
    // XCM aligns a buffer to 256 bytes. The kernel maps whole pages.
    buffer=newImage(cb->_device,pitch*height+Wire::least+4095);
    auto *start=buffer ? (uint8_t *)xm2v_buffer_contents(buffer->_handle):nullptr;
    if (!start) {track(OutStat::Alloc);return false;}
    origin=-(uintptr_t)start&4095;
    data=start+origin;
    return true;
}
// The pass has queued its own store, but nothing of this command has run. The
// attachment still holds what the pass found, unless somebody else wrote it.
inline bool Canvas::untouched() const {
    if (!loads || prior) return loads;
    if (!owner->_s29Draining || owner->_s29Blocked || owner->_s29UnknownWrites ||
        (ordered && pending.load()!=1)) return false;
    IOSurfaceRef s=target->_iosurface;
    return !s || (IOSurfaceGetSeed(s)==seed && writersDone(IOSurfaceGetID(s),owner));
}
inline bool Canvas::fill(const MTLScissorRect &r) {
    if (!charge(r)) {
        owner->_s30Cost.lost(Cost::UploadBudget);track(OutStat::Cap);
        return false;
    }
    if (!emptyRect(cleared) && !apartRect(r,cleared)) {
        if (packed || !insideRect(r,cleared)) return false;
        for (size_t y=r.y;y<r.y+r.height;y++) {
            if (pixel==4) std::fill_n((uint32_t *)at(r.x,y),r.width,color[0]);
            else for (size_t x=0;x<r.width;x++) memcpy(at(r.x+x,y),color,8);
        }
        return true;
    }
    if (!loads || (packed && !untouched())) return false;
    Timed timer{owner->_s30Cost,Cost::Read};
    return textureRead(target,(unsigned *)at(r.x,r.y),pitch,false,prior,level,slice,
                       ordered ? owner:nil,r,packed);
}

inline Queue *Batch::waiting() {
    if (!queue) {
        queue=std::make_unique<Queue>();
        if (!queue->arena.open()) {queue.reset();track(OutStat::Alloc);}
    }
    return queue.get();
}
// Room for WORDS texels. The rest of the last row a program declares is zero.
inline uint32_t *Batch::reserve(size_t words,size_t &at) {
    if (!waiting()) return nullptr;
    auto &q=*queue;
    at=q.arena.take(Wire::head,4*words);
    if (at==SIZE_MAX) {
        // Requests that wait still need their images.
        if (!flush()) return nullptr;
        q.sources.clear();q.arena.used=0;q.blank=0;
        at=q.arena.take(Wire::head,4*words);
        if (at==SIZE_MAX) return nullptr;
    }
    return (uint32_t *)(q.arena.data+at);
}
inline Sampled *Batch::known(unsigned kind,const std::vector<XcmTexture *> &textures) {
    if (queue) for (auto &s:queue->sources) if (s.kind==kind && s.textures==textures) return &s;
    return nullptr;
}
inline unsigned Batch::writeMask() const {
    if (slot && !pipeline->_s31Traced) return fp16 ? unsigned(MTLColorWriteMaskAll):~0u;
    return pipeline->_s29Write;
}
inline Step *Batch::plan(const MTLScissorRect &area,unsigned mode) {
    if (jobs>=1024) {refused(BadShape);return nullptr;}
    ++jobs;
    steps->push_back(std::make_unique<Step>());
    auto *s=steps->back().get();
    s->to=this;s->area=area;s->mode=mode;s->mask=writeMask();
    return s;
}
// The pass will not be refused for one of its draws any more.
inline bool Batch::begin() {
    if (!canvas->open(owner)) return refused(Readback);
    Placement::Place own{};
    direct=placing.load(std::memory_order_relaxed) && !planes && colors==1 && !fp16 && !level && !slice &&
        placeOf(*canvas,own);
    for (auto &s:*steps) direct=direct && !s->fetched && s->mask==~0u;
    if (emptyRect(canvas->valid) || canvas->charge(canvas->valid)) return true;
    owner->_s30Cost.lost(Cost::UploadBudget);track(OutStat::Cap);
    return refused(Readback);
}
// All images of a draw, packed the way its program reads them.
inline bool Batch::pack(const Step &s,uint32_t *to,size_t total) {
    Timed timer{owner->_s30Cost,Cost::Read};
    for (auto &k:s.images) {
        auto *t=k.texture;
        const size_t row=(wideFormat(t->_pixelFormat) ? 8:4)*t->_width;
        if (!(s.kind&Step::Border)) {
            if (!textureRead(t,to+k.at,row,true,k.prior,0,0,ordered ? owner:nil)) return refused(Readback);
            continue;
        }
        const size_t sw=s.sw,sh=s.sh;
        if (!textureRead(t,to+sw+1,sw*4,true,k.prior,0,0,ordered ? owner:nil)) return refused(Readback);
        memset(to,0,sw*4);
        memset(to+(sh-1)*sw,0,sw*4);
        for (size_t y=1;y<sh-1;y++) to[y*sw]=to[y*sw+sw-1]=0;
    }
    if (s.kind&Step::RedAlpha) {
        // Repack once during upload. Layer.fs still filters the
        // source mask and executes blending at destination pixels.
        audit(Audit::Convert);
        const unsigned shift=redFirst(s.images[0].texture->_pixelFormat) ? 0:16;
        for (size_t i=0;i<s.texels;i++) to[i]=(to[i]>>shift)<<24;
    }
    std::fill(to+s.texels,to+total,0);
    return true;
}
inline bool Batch::run(Step &s) {
    if (s.fetched) return fetch(s);
    size_t at=0;
    const bool live=alive(s);
    if (!live && !s.images.empty()) {
        std::vector<XcmTexture *> used;
        for (auto &k:s.images) used.push_back(k.texture);
        if (auto *old=known(s.kind,used)) at=old->at;
        else {
            const size_t total=std::max(s.texels,size_t(s.sw)*s.sh);
            auto *to=reserve(total,at);
            if (!to) return refused(Readback);
            if (!pack(s,to,total)) return false;
            queue->sources.push_back({s.kind,std::move(used),at,s.texels});
        }
    }
    auto *job=next(s.area);
    if (!job) return false;
    memcpy(job->page,s.page,sizeof(s.page));
    job->mode=s.mode;job->sw=s.sw;job->sh=s.sh;job->at=at;
    if (live) {
        auto &k=s.images[0];
        job->live=k.texture;job->prior=k.prior;job->kind=s.kind;job->texels=s.texels;
    }
    return accept(*job,s.mask);
}
// The kernel can map this image instead of taking a copy. The shaders address
// it as one array of texels, so its rows have to be adjacent.
inline bool Batch::alive(const Step &s) const {
    if (!direct || s.images.size()!=1 || (s.kind&~unsigned(Step::Program))) return false;
    auto &k=s.images[0];
    auto *t=k.texture;
    const size_t texel=texelBytes(t->_pixelFormat),row=texel*t->_width;
    if (k.at || row*t->_height<leastImage || (texel!=4 && t->_pixelFormat!=MTLPixelFormatRGBA16Float)) return false;
    if (k.prior) {
        auto *p=k.prior;
        return texel==4 && p->target==t && !p->region.width && p->canvas && p->canvas->packed &&
            p->canvas->pitch==row && insideRect({0,0,t->_width,t->_height},p->canvas->valid);
    }
    Placement::Place at{};
    return placeOf(t,at) && at.pitch==row;
}
// The copy after all, for a request that goes through selector 36. Every
// waiting job keeps its place, so this never makes room by sending them.
inline bool Batch::settle(Job &j) {
    if (!j.live || j.at) return true;
    auto &q=*queue;
    size_t at=0;
    if (auto *old=known(j.kind,{j.live})) at=old->at;
    else {
        const size_t total=std::max(j.texels,size_t(j.sw)*j.sh);
        at=q.arena.take(Wire::head,4*total);
        if (at==SIZE_MAX) return false;
        Step s;
        s.kind=j.kind;s.sw=j.sw;s.sh=j.sh;s.texels=j.texels;
        s.images.push_back({j.live,j.prior,0,j.texels});
        if (!pack(s,(uint32_t *)(q.arena.data+at),total)) return false;
        q.sources.push_back({j.kind,{j.live},at,j.texels});
    }
    j.at=at;
    return true;
}
// Accept a draw. Its page has the viewport of the whole attachment, which
// send() moves to the rows of each request.
inline Job *Batch::next(const MTLScissorRect &area) {
    if (!waiting()) {refused(BadShape);return nullptr;}
    auto &q=*queue;
    // Far apart, two requests are cheaper than the pixels between them.
    const auto all=uniteRect(q.reach,area);
    const size_t apart=all.width*all.height,both=q.reach.width*q.reach.height+area.width*area.height;
    // Not once a large part stays in place. Each request returns all of it.
    const bool large=direct && 4*canvas->valid.width*canvas->valid.height>=leastPlaced;
    const bool far=apart>both+131072 && !large;
    if (q.count==q.jobs.size() || (q.count && far)) if (!flush()) return nullptr;
    auto &j=q.jobs[q.count];
    j.area=area;j.at=0;j.sw=j.sh=1;j.mode=0;j.local=false;
    j.live=nil;j.prior=nullptr;j.kind=0;j.texels=0;
    memset(j.page,0,sizeof(j.page));
    return &j;
}
inline bool Batch::accept(Job &j,unsigned mask) {
    auto &q=*queue;
    const bool whole=mask==(fp16 ? unsigned(MTLColorWriteMaskAll):~0u);
    if (j.mode&4) ++routeCounts[Source];
    if (!whole && q.count) {
        // Only this draw keeps channels of what is below it.
        const Job last=j;
        if (!flush()) return false;
        q.jobs[0]=last;
    }
    q.reach=uniteRect(q.reach,j.area);
    ++q.count;
    return whole || flush(mask);
}
inline bool Batch::flush(unsigned mask) {
    if (!queue || !queue->count) return true;
    auto &q=*queue;
    const auto r=q.reach;
    if (!direct && !canvas->ensure(r)) return refused(Readback);
    damage=uniteRect(damage,r);
    const size_t words=canvas->pixel/4*r.width;
    std::vector<uint32_t> before;
    if (mask!=~0u) {
        before.resize(words*r.height);
        for (size_t y=0;y<r.height;y++) memcpy(before.data()+y*words,canvas->at(r.x,r.y+y),4*words);
    }
    // Derivatives compare the pixels of a 2 x 2 group. Start every request on
    // an even row, to keep the groups of the attachment. The row above is
    // returned as it was sent.
    const size_t band=bandRows(),bottom=r.y+r.height;
    for (size_t top=r.y&~size_t(1);top<bottom;top+=band)
        if (!send(top,std::min(band,bottom-top))) return false;
    for (unsigned i=0;i<q.count;i++) q.jobs[i].live=nil;
    q.count=0;q.reach={};
    if (mask==~0u) return true;
    uint32_t keep[2]={mask,mask};
    if (fp16) {
        keep[0]=((mask&MTLColorWriteMaskRed) ? 65535:0)|((mask&MTLColorWriteMaskGreen) ? 0xffff0000u:0);
        keep[1]=((mask&MTLColorWriteMaskBlue) ? 65535:0)|((mask&MTLColorWriteMaskAlpha) ? 0xffff0000u:0);
    }
    for (size_t y=0;y<r.height;y++) {
        auto *row=(uint32_t *)canvas->at(r.x,r.y+y);
        const auto *old=before.data()+y*words;
        for (size_t i=0;i<words;i++) row[i]=(row[i]&keep[i&1])|(old[i]&~keep[i&1]);
    }
    ++pipeCounts[Partial];
    return true;
}
// Page::viewport, scissor and origin are the same words for both fixed
// programs. Move them to rows that start at TOP, for one copy of the page.
static void movePage(Job &j,uint8_t *to,size_t top,size_t from,size_t end,double target) {
    float keep[4]={j.word(17),j.word(19),j.word(21),j.word(23)};
    const double height=keep[0],origin=keep[1];
    j.word(17)=float(height/target);
    j.word(19)=float(1-(2*(origin-double(top))+height)/target);
    j.word(21)=from-top;j.word(23)=end-top;
    if (j.mode&8) j.word(trace::Page::origin+1)=float(double(top)-(j.local ? double(j.area.y):0));
    memcpy(to,j.page,4096);
    const unsigned slots[]={17,19,21,23};
    for (unsigned k=0;k<4;k++) j.word(slots[k])=keep[k];
}
// Up to COUNT draws with their background, images and result in place.
// Refused if nothing was done, and the caller sends the same draws with their
// pixels. Lost if the GPU is.
inline Batch::Sent Batch::place(const Part *parts,unsigned count,unsigned &finished) {
    auto &q=*queue;
    auto &c=*canvas;
    const bool last=final && parts[count-1].job==&q.jobs[q.count-1] &&
        parts[count-1].to==q.jobs[q.count-1].area.y+q.jobs[q.count-1].area.height;
    // One rectangle that includes all finished pixels, so that it is valid as
    // a whole afterwards. It starts where prepare() will want it to.
    auto w=uniteRect(uniteRect(c.valid,q.reach),last ? region:MTLScissorRect{});
    const size_t left=w.x&~size_t(63),top=w.y&~size_t(1),right=std::min((w.x+w.width+15)&~size_t(15),size_t(c.width));
    w={left,top,right-left,w.y+w.height-top};
    // What the CPU would move for these draws instead: the rows of selector 36
    // both ways, pixels they still need, images, and the copy to the target.
    const auto area=[](const MTLScissorRect &r) {return r.width*r.height;};
    size_t moved=2*area(q.reach)+area(uniteRect(c.valid,q.reach))-area(c.valid)+(last ? area(region):0);
    const XcmTexture *before=nil;
    for (unsigned i=0;i<count;i++) if (auto *t=parts[i].job->at ? nil:parts[i].job->live) {
        if (t!=before) moved+=parts[i].job->texels;
        before=t;
    }
    if (4*moved<leastPlaced || 2*moved<area(w) || !placing.load(std::memory_order_relaxed)) return Refused;
    Placed p(ordered);
    if (!p.under(c,w) || !placeOf(c,p.plan.stage)) return Refused;
    if (last) {
        if (!placeOf(target,p.plan.target) || p.plan.target.pitch%64 || p.plan.target.pitch>11520 ||
            p.plan.target.height>1920 || !p.lock(target)) return Refused;
        p.plan.store=1;
    }
    p.plan.top=uint32_t(w.y);
    uint32_t entries[Wire::jobs][4];
    size_t first=SIZE_MAX,end=0;
    for (unsigned i=0;i<count;i++) {
        auto &j=*parts[i].job;
        auto *e=entries[i];
        e[0]=j.mode;
        if (j.live && !j.at) {
            Placement::Place from{};
            if (j.prior ? !placeOf(*j.prior->canvas,from):!placeOf(j.live,from) || !p.lock(j.live)) return Refused;
            // Exactly the texels of the image, however a program counts them.
            const auto *t=j.live;
            e[1]=uint32_t(t->_width);e[2]=from.height*uint32_t(j.mode&8 ? texelBytes(t->_pixelFormat)/4:1);
            if (e[2]<=4096 && (e[3]=p.image(from))) continue;
            // More images than one request can have. The rest are copied.
            if (!settle(j)) return Refused;
        }
        e[1]=j.sw;e[2]=j.sh;e[3]=0;
        if (!j.at) continue;
        first=std::min(first,j.at);
        end=std::max(end,j.at+size_t(j.sw)*j.sh*(j.mode&4 ? 8:4));
    }
    if (first==SIZE_MAX) {
        if (!q.blank) q.blank=q.arena.take(Wire::head,4);
        if (q.blank==SIZE_MAX) {q.blank=0;return Refused;}
        first=q.blank;end=first+4;
    }
    auto *packet=q.arena.data+first-Wire::head;
    for (unsigned i=0;i<count;i++) {
        auto &part=parts[i];
        auto &j=*part.job;
        if (entries[i][3]<Placement::imported && j.at) entries[i][3]=uint32_t((j.at-first)/4);
        memcpy(packet+16*i,entries[i],16);
        movePage(j,packet+4096*(i+1),w.y,part.from,part.to,bandRows());
    }
    memcpy(packet+4*Placement::word,&p.plan,sizeof(p.plan));
    if (!last && !insideRect(w,c.valid) &&
        !c.charge({0,0,w.width*w.height-c.valid.width*c.valid.height,1})) return Refused;
    const uint64_t input[]={count,w.height,w.x,w.width,11520,0};
    uint64_t done=0;
    uint32_t outputs=1;
    const auto submitted=Cost::now();
    const auto rc=IOConnectCallMethod(channel.load(),37,input,6,packet,end-first+Wire::head,&done,&outputs,nullptr,nullptr);
    owner->_s30Cost.add(Cost::Gpu,Cost::now()-submitted);
    if (rc==kIOReturnUnsupported) placing.store(false);
    // The GPU is gone. Do not read a display for the next request to fail.
    if (rc==kIOReturnIOError) return Lost;
    if (rc!=KERN_SUCCESS || !done || done>count) return Refused;
    finished=unsigned(done);
    if (last && done==count) shown=true;
    else c.valid=w;
    return Done;
}
// All waiting draws, inside rows TOP to TOP+ROWS.
inline bool Batch::send(size_t top,size_t rows) {
    auto &q=*queue;
    std::vector<Part> parts;
    for (unsigned i=0;i<q.count;i++) {
        auto &j=q.jobs[i];
        const size_t from=std::max<size_t>(j.area.y,top),to=std::min(j.area.y+j.area.height,top+rows);
        // One job of a traced shader has bounded work, checked by the kernel.
        const size_t step=j.mode&8 ? workRows(&j.word(0),j.area.width):rows;
        for (size_t y=from;y<to;) {
            const size_t end=j.mode&8 ? std::min(to,(y&~size_t(1))+step):to;
            parts.push_back({&j,y,end});
            y=end;
        }
    }
    const double target=bandRows();
    // An empty arena, if every image that waits in it can be copied again.
    const auto restart=[&](size_t from) {
        for (size_t k=from;k<parts.size();k++) if (parts[k].job->at && !parts[k].job->live) return false;
        for (size_t k=from;k<parts.size();k++) parts[k].job->at=0;
        q.sources.clear();q.arena.used=0;q.blank=0;
        return true;
    };
    for (size_t done=0;done<parts.size();) {
        unsigned count=unsigned(std::min<size_t>(Wire::jobs,parts.size()-done));
        unsigned placed=0;
        const auto sent=direct ? place(parts.data()+done,count,placed):Refused;
        if (sent==Lost) {++airCounts[5];lastRefusal=Cost::Submission;return false;}
        if (sent==Done) {
            done+=placed;issued+=placed;
            continue;
        }
        // Not possible, or not worth it. Now the pixels have to come here.
        if (direct && !canvas->ensure(q.reach)) return refused(Readback);
        for (unsigned i=0;i<count;i++) {
            if (settle(*parts[done+i].job)) continue;
            // The arena is full. Send what is ready first.
            if ((count=i)) break;
            if (!restart(done) || !settle(*parts[done].job)) return refused(Readback);
            count=1;
        }
        size_t first=SIZE_MAX,last=0;
        for (unsigned i=0;i<count;i++) {
            const auto &j=*parts[done+i].job;
            if (!j.at) continue;
            first=std::min(first,j.at);
            last=std::max(last,j.at+size_t(j.sw)*j.sh*(j.mode&4 ? 8:4));
        }
        if (first==SIZE_MAX) {
            // No image at all. One texel satisfies the request.
            if (!q.blank) {
                q.blank=q.arena.take(Wire::head,4);
                if (q.blank==SIZE_MAX) {
                    if (!restart(done)) return refused(Readback);
                    q.blank=q.arena.take(Wire::head,4);
                }
            }
            first=q.blank;last=first+4;
        }
        auto *packet=q.arena.data+first-Wire::head;
        auto *table=(uint32_t *)packet;
        for (unsigned i=0;i<count;i++) {
            auto &p=parts[done+i];
            auto &j=*p.job;
            const uint32_t entry[]={j.mode,j.sw,j.sh,uint32_t(j.at ? (j.at-first)/4:0)};
            memcpy(table+4*i,entry,sizeof(entry));
            // No band becomes visible before the last fence.
            movePage(j,packet+4096*(i+1),top,p.from,p.to,target);
        }
        const auto r=q.reach;
        const uint64_t input[]={count,rows,r.x,r.width,canvas->pitch,fp16};
        auto *result=canvas->data+top*canvas->pitch;
        const size_t bytes=std::max<size_t>(rows*canvas->pitch,Wire::least);
        size_t received=bytes;
        uint64_t finished=0;
        uint32_t outputs=1;
        const auto submitted=Cost::now();
        auto rc=IOConnectCallMethod(channel.load(),36,input,6,packet,last-first+Wire::head,
                                    &finished,&outputs,result,&received);
        owner->_s30Cost.add(Cost::Gpu,Cost::now()-submitted);
        if (rc!=KERN_SUCCESS || received!=bytes || !finished || finished>count) {
            ++airCounts[5];lastRefusal=Cost::Submission;return false;
        }
        // Fewer when the display was waiting for the GPU. Send the rest again.
        done+=finished;issued+=unsigned(finished);
    }
    return true;
}
