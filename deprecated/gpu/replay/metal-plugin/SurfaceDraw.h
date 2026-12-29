// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. One draw through Program.metal: trace both stages with the
// live bindings, gather the textures and submit data. Every refusal returns to
// the same whole-encoder replay as a refused Layer.metal draw.
#pragma once

// Why a draw was not traced or packed, as Cost::Traced plus the index here.
// drag_report.py holds the same list. Only these fixed words, nothing from a
// shader or its library.
constexpr const char *traceReasons[]={
    "address","aggregate","attribute","binding","bitcast","bounds","branch","budget","buffer","builtin",
    "call","cast","computed address","coordinate","depth","discard","divide","dynamic index",
    "early return","fell through","float compare","float operation","fold","integer",
    "integer attribute","integer cast","integer compare","integer conversion","integer operation",
    "integer range","join","load","logic","memory","mip","nodes","operand","phi","pointer","read form",
    "return","round","sample form","sampler","sampler state","store","switch","texel offset","texture",
    "textures","trunc","undefined branch","pack constant","pack constants","pack curve","pack depth",
    "pack interpolants","pack length","pack operation","pack position","pack registers","pack result"};
static bool untraced(const std::string &why,bool fragment) {
    refused(fragment ? Fragment:Vertex);
    for (unsigned i=0;i<std::size(traceReasons);i++) if (why==traceReasons[i])
        lastRefusal=(fragment ? Cost::Traced:Cost::TracedVertex)+i;
    return false;
}

// The bindings of a draw as the tracer sees them. Fragment inputs are logged,
// so an identical draw can reuse the program.
struct Batch::Values:trace::Source {
    using U=trace::U;
    Batch &b;
    const bool fragment;
    std::vector<Traced::Input> log;
    Values(Batch &batch,bool fs):b(batch),fragment(fs) {}
    bool fetch(U slot,uint64_t offset,void *out,U bytes) {
        if (slot>=31) return false;
        const auto &binding=(fragment ? b.fragment:b.vertex)[slot];
        if (b.externalBlocked(binding.buffer)) {why(Why::Buffer);return hazard();}
        if ((b.target->_buffer && binding.buffer==b.target->_buffer) || !binding.read(offset,out,bytes)) {
            mark(fragment ? 13:12,slot);return false;
        }
        return true;
    }
    bool read(U slot,uint64_t offset,void *out,U bytes) override {
        if (bytes>8 || !fetch(slot,offset,out,bytes)) return false;
        if (fragment) {
            uint64_t v=0;memcpy(&v,out,bytes);
            log.push_back({Traced::Input::Bytes,uint8_t(bytes),slot,offset,v});
        }
        return true;
    }
    bool attribute(U slot,float (&out)[4]) override {
        if (fragment || slot>=31) return false;
        for (U i=0;i<4;i++) if (!b.read({air::Attr,slot,4*i},false,vertexID,out[i],true)) return false;
        return true;
    }
    bool state(U slot,trace::SamplerState &out) const {
        auto *sam=slot<31 ? b.samplers[slot]:nil;
        if (![sam isKindOfClass:XcmSampler.class]) return false;
        out=sam->_s31Sampler;
        return true;
    }
    bool sampler(U slot,trace::SamplerState &out) override {
        if (!fragment || !state(slot,out)) return false;
        log.push_back({Traced::Input::Sampler,0,slot,0,out.word()});
        return true;
    }
    bool size(U slot,U &w,U &h) const {
        auto *tex=slot<31 ? b.textures[slot]:nil;
        if (!usable(tex)) return false;
        w=U(tex->_width);h=U(tex->_height);
        return true;
    }
    bool texture(U slot,U &w,U &h) override {
        if (!fragment || !size(slot,w,h)) return false;
        log.push_back({Traced::Input::Size,0,slot,0,w|uint64_t(h)<<32});
        return true;
    }
    // Every logged value again, from the current bindings.
    bool same(const std::vector<Traced::Input> &inputs) {
        for (auto &i:inputs) {
            uint64_t v=0;
            trace::SamplerState s;
            U w=0,h=0;
            switch (i.kind) {
                case Traced::Input::Bytes:if (!fetch(i.slot,i.offset,&v,i.bytes)) return false;break;
                case Traced::Input::Sampler:if (!state(i.slot,s)) return false;v=s.word();break;
                case Traced::Input::Size:if (!size(i.slot,w,h)) return false;v=w|uint64_t(h)<<32;break;
            }
            if (v!=i.value) return false;
        }
        return true;
    }
};

inline std::shared_ptr<const Traced::Entry> Batch::fragmentProgram(Traced &work) {
    Values values(*this,true);
    std::vector<std::shared_ptr<const Traced::Entry>> known;
    {
        std::lock_guard guard(work.lock);
        known=work.entries;
    }
    for (auto &e:known) if (values.same(e->inputs)) return e;
    trace::Tracer tracer(work.stage[1],values);
    std::vector<trace::U> out;
    if (!tracer.run(out)) {untraced(tracer.g.why,true);return nullptr;}
    const auto first=work.stage[1].color;
    if (first+4>out.size()) {refused(Fragment);return nullptr;} // Metal fills missing channels, never seen on a BGRA target
    std::array<trace::U,4> color{out[first],out[first+1],out[first+2],out[first+3]};
    for (auto &n:color) if (tracer.g.whole(n)) n=tracer.g.number(float(tracer.g[n].i)); // an integer literal
    Traced::Entry entry;
    entry.program.varyings=tracer.varyings;
    trace::Packer packer(tracer.g,entry.program);
    if (!packer.run(color)) {untraced(std::string("pack ")+packer.why,true);return nullptr;}
    entry.program.units=tracer.g.units;
    entry.inputs=std::move(values.log);
    return work.keep(std::move(entry));
}

// The kernel checks width * height words of input, not the images in it.
static bool sourceShape(size_t words,unsigned &sw,unsigned &sh) {
    sw=!words ? 1:words<=262144 ? 64:words<=4194304 ? 1024:2048;
    sh=unsigned(std::max<size_t>(1,(words+sw-1)/sw));
    return size_t(sw)*sh<=2880*1920;
}
constexpr size_t fetchRoom=4194304;
static_assert(fetchRoom<=2880*1920-2048);
// A draw that reads an attachment, as the draws so far left it. Copy the
// pixels below it. They are addressed by position, so move the origin to
// them unless the shader uses it for more.
inline bool Batch::fetch(Step &s) {
    using trace::Page;
    auto *from=s.fetched;
    const bool local=s.local,wide=from->fp16;
    const size_t lanes=wide ? 2:1,texels=s.texels;
    const MTLScissorRect whole=s.area;
    const size_t columns=local ? whole.width:whole.x+whole.width;
    const size_t most=(fetchRoom-texels)/(columns*lanes)&~size_t(1);
    const auto word=[&](unsigned i,float v) {memcpy(s.page+i,&v,4);};
    for (size_t y=whole.y,bottom=whole.y+whole.height;y<bottom;) {
        const size_t start=local ? y&~size_t(1):0;
        const size_t end=std::min(bottom,start+most);
        if (end<=y) return refused(Texture);
        const MTLScissorRect part={whole.x,y,whole.width,end-y};
        const MTLScissorRect below={local ? whole.x:0,local ? y:0,columns,end-(local ? y:0)};
        if (!from->flush() || !from->canvas->ensure(below)) return refused(Readback);
        const size_t words=texels+columns*below.height*lanes;
        size_t at=0;
        unsigned sw,sh;
        if (!sourceShape(words,sw,sh)) return refused(Texture);
        auto *to=reserve(size_t(sw)*sh,at);
        if (!to || !pack(s,to,size_t(sw)*sh)) return refused(Readback);
        for (size_t k=0;k<below.height;k++)
            memcpy(to+texels+k*columns*lanes,from->canvas->at(below.x,below.y+k),4*columns*lanes);
        const auto &units=s.entry->program.units;
        for (size_t i=0;i<units.size();i++) if (units[i].pixel) {
            auto *unit=s.page+4*i;
            unit[0]=uint32_t(texels);
            unit[1]=uint32_t(columns|below.height<<16);
            unit[2]=(wide ? 1:0)|(redFirst(from->target->_pixelFormat) ? 2:0);
            unit[3]=1u<<1|1u<<3|32;
        }
        word(20,part.x);word(22,part.x+part.width);
        word(Page::origin,local ? -float(part.x):0);
        auto *job=next(part);
        if (!job) return false;
        memcpy(job->page,s.page,sizeof(s.page));
        job->mode=s.mode;job->sw=sw;job->sh=sh;job->at=at;job->local=local;
        if (!accept(*job,s.mask)) return false;
        y=end;
    }
    return true;
}

inline bool Batch::traced(MTLPrimitiveType type,NSUInteger first,NSUInteger count,XcmBuffer *idx,
                          MTLIndexType indexType,NSUInteger offset,NSInteger base) {
    using trace::Page;
    using trace::U;
    auto &work=*pipeline->_s31Traced;
    const auto entry=fragmentProgram(work);
    if (!entry) return false;
    const auto &program=entry->program;
    if (priorTarget && !replacement.width && program.units.empty()) priorTarget=false;
    // Clip positions go through an identity matrix, so that the geometry and
    // depth checks shared with Layer.metal see the values of this draw.
    float shape[116]{},page[1024]{};
    shape[0]=shape[5]=shape[10]=shape[15]=1;
    shape[16]=page[16]=vp.width/2880.;
    shape[18]=page[18]=(2*vp.originX+vp.width)/2880.-1;
    page[20]=clip.x;page[22]=clip.x+clip.width;
    Values values(*this,false);
    const auto &vs=work.stage[0];
    float w=0;
    for (U i=0;i<6;i++) {
        unsigned id;
        if (!vertexIndex(type,first,count,idx,indexType,offset,base,i,id)) return false;
        values.vertexID=id;
        trace::Tracer tracer(vs,values);
        std::vector<U> out;
        if (!tracer.run(out)) return untraced(tracer.g.why,false);
        if (out.size()<4) return refused(Vertex);
        float *v=page+Page::vertices+16*i;
        auto value=[&](U n,float &x) {
            if (!tracer.g.fixed(n)) return false;
            x=tracer.g[n].f;
            return bool(std::abs(x)<=16777216);
        };
        for (U k=0;k<4;k++) if (!value(out[k],v[k])) return refused(Vertex);
        memcpy(shape+32+8*i,v,16);
        if (!i) w=v[3];
        for (U k=0;k<Page::interpolants;k++) if (program.inputs[k]!=trace::none) {
            const auto &in=program.varyings[program.inputs[k]];
            // A value interpolated without perspective needs one common W.
            if (in.flatW && v[3]!=w) return refused(Vertex);
            U at=trace::none;
            for (auto &o:vs.outputs) if (o.first==in.label) at=o.second+in.lane;
            if (at>=out.size() || !value(out[at],v[4+k])) return refused(Vertex);
        }
    }
    bool visible=true;
    if (!tests(shape,visible)) {++pipeCounts[DepthActive];return false;}
    if (!visible) {inactive=true;return true;}
    // Pack each image once, whatever samplers it is read with. One of them
    // can be an attachment of this pass, as the draws so far left it.
    std::vector<Step::Image> images;
    size_t texels=0;
    std::array<uint32_t,16> units{};
    Batch *fetched=nullptr;
    for (U i=0;i<program.units.size();i++) {
        const auto &u=program.units[i];
        if (u.pixel) {
            auto *from=u.slot==slot ? this:u.slot<3 && planes ? planes[u.slot]:nullptr;
            if (!from || (fetched && fetched!=from)) return refused(Texture);
            fetched=from;
            continue;
        }
        auto *tex=u.slot<31 ? textures[u.slot]:nil;
        if (!admissible(tex)) return false;
        if (!u.sampler.valid || (u.sampler.mips && tex->_mipLevels!=1)) return refused(Sampler);
        const bool wide=wideFormat(tex->_pixelFormat);
        auto it=std::find_if(images.begin(),images.end(),[&](auto &k) {return k.texture==tex;});
        if (it==images.end()) {
            const PendingImage *prior=nullptr;
            if (ordered) {
                if (!dependency(tex,0,0,MTLTextureUsageShaderRead,prior)) {why(Why::Untracked);return hazard();}
                observe(ExecStat::Sample);
            }
            const size_t words=tex->_width*tex->_height*(wide ? 2:1);
            images.push_back({tex,prior,texels,words});
            it=images.end()-1;
            texels+=words;
        }
        units[4*i]=uint32_t(it->at);
        units[4*i+1]=uint32_t(tex->_width|tex->_height<<16);
        units[4*i+2]=(wide ? 1:0)|(redFirst(tex->_pixelFormat) ? 2:0);
        units[4*i+3]=(u.sampler.linear ? 1:0)|u.sampler.s<<1|u.sampler.t<<3|(u.sampler.pixel ? 32:0);
    }
    auto area=clip;
    if (!covers(shape,area)) return false;
    // The budget counts the pixels of the scissor, so fit it to the shape.
    fit(shape,area);
    if (emptyRect(area)) {inactive=true;return true;}
    page[20]=area.x;page[22]=area.x+area.width;
    ++diagCounts[Fetch];
    if (idx) ++diagCounts[Indexed];
    memcpy(page,units.data(),sizeof(units));
    const uint32_t head[]={uint32_t(program.code.size()),redFirst(target->_pixelFormat),program.result};
    memcpy(page+Page::count,head,sizeof(head));
    memcpy(page+Page::constants+4*Page::firstConstant,program.constants.data(),16*program.constants.size());
    memcpy(page+Page::code,program.code.data(),8*program.code.size());
    const unsigned mode=8|(fp16 ? 2:0)|(pipeline->_s32Blend ? 1:0);
    page[17]=vp.height;page[19]=vp.originY;
    unsigned sw=1,sh=1;
    if (!sourceShape(texels,sw,sh) || (fetched && texels>=fetchRoom)) return refused(Texture);
    auto *step=plan(area,mode);
    if (!step) return false;
    step->kind=Step::Program;step->sw=sw;step->sh=sh;
    step->images=std::move(images);step->texels=texels;
    step->fetched=fetched;step->local=!program.position;step->entry=entry;
    memcpy(step->page,page,sizeof(page));
    kinds|=idx ? (count==6 && type==MTLPrimitiveTypeTriangle ? 6:2):1;
    return true;
}
