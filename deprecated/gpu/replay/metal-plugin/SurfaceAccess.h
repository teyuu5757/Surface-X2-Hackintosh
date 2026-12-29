// SPDX-License-Identifier: GPL-2.0-or-later
// Which buffer slots a stage may write. air2ir3 55865cc (MIT) reads the same
// argument records in src/air2ir3/abi_metadata.cpp: air.read, air.write or
// air.read_write behind the location of an air.buffer. It translates shaders
// and may stop at a surprise. Here a wrong "read only" would let the CPU read
// a buffer too early, so the declaration alone does not count: a stage that
// writes any device memory may write every device buffer it has, and whatever
// this file does not recognize leaves the stage unknown.
#pragma once
#include "SurfaceAIR.h"
#include <string_view>
namespace surface29::access {
using Text=std::string_view;
// Operands of one metadata record, without the brackets.
static std::vector<Text> operands(Text line) {
    std::vector<Text> out;
    size_t from=0;
    bool quoted=false;
    for (size_t i=0;i<=line.size();i++) {
        if (i<line.size() && line[i]=='"') quoted=!quoted;
        if (i<line.size() && (quoted || line[i]!=',')) continue;
        auto part=line.substr(from,i-from);
        while (!part.empty() && part.front()==' ') part.remove_prefix(1);
        out.push_back(part);
        from=i+1;
    }
    return out;
}
static bool number(Text s,const char *form,unsigned &out) {
    int used=0;
    const std::string copy(s);
    return sscanf(copy.c_str(),(std::string(form)+"%n").c_str(),&out,&used)==1 && used==int(copy.size());
}
static bool record(Text ir,unsigned id,Text &out) {
    const auto key="\n!"+std::to_string(id)+" = !{";
    auto at=ir.find(key);
    if (at==ir.npos) return false;
    at+=key.size();
    const auto end=ir.find('\n',at);
    if (end==ir.npos || end==at || ir[end-1]!='}') return false;
    out=ir.substr(at,end-1-at);
    return true;
}
static bool has(Text s,Text what) {return s.find(what)!=s.npos;}
// False if the body can reach memory this file does not follow. WRITES if it
// may change device memory through any pointer.
static bool body(Text ir,bool &writes) {
    writes=false;
    bool fetched=false;
    for (size_t at=0;at<ir.size();) {
        auto end=ir.find('\n',at);
        if (end==ir.npos) end=ir.size();
        auto line=ir.substr(at,end-at);
        at=end+1;
        while (!line.empty() && line.front()==' ') line.remove_prefix(1);
        if (line.empty() || line[0]=='!' || line[0]==';') continue;
        const bool device=has(line,"addrspace(1)");
        if (line.starts_with("declare ")) {
            // Code of another library, such as a visible function.
            const auto name=line.find('@');
            if (name==line.npos) return false;
            const auto callee=line.substr(name);
            if (!callee.starts_with("@air.") && !callee.starts_with("@llvm.")) return false;
            continue;
        }
        if (line.starts_with("define ") || line.starts_with("@")) continue;
        if (line.starts_with("store ") || has(line," = atomicrmw ") || has(line," = cmpxchg ")) {
            writes|=device;continue;
        }
        if (has(line,"asm ") || has(line,"invoke ") || has(line,"callbr ") ||
            (device && has(line,"addrspacecast "))) return false;
        if (has(line,"inttoptr ")) {
            if (!device) return false;
            fetched=true;
        }
        // A pointer read from memory. The type comes before the comma.
        if (const auto load=line.find(" = load "); load!=line.npos) {
            const auto type=line.substr(load,line.find(", ptr",load)-load);
            fetched|=has(type,"ptr") || has(type,"%");
        }
        const auto call=line.starts_with("call ") ? 0:line.find(" call ");
        if (call==line.npos) continue;
        const auto name=line.find('@',call),local=line.find(" %",call);
        // Through a pointer. A returned structure type is no callee.
        if (name==line.npos || (local<name && !line.substr(local).starts_with(" %struct."))) return false;
        if (!device) continue;
        const auto callee=line.substr(name);
        static constexpr Text image[]={"@air.sample_","@air.read_texture","@air.gather_","@air.get_",
            "@air.calculate_","@air.write_texture","@air.is_null_"};
        bool known=callee.starts_with("@llvm.lifetime.") || callee.starts_with("@llvm.assume");
        for (auto k:image) known|=callee.starts_with(k);
        // A helper of this module has its own lines above or below.
        writes|=!known && (callee.starts_with("@air.") || callee.starts_with("@llvm."));
    }
    return !(writes && fetched);
}
// Slots below 31 of ENTRY as a mask. False if anything is unclear.
static bool parse(Text ir,const std::string &entry,unsigned &mask) {
    mask=0;
    unsigned out=0,in=0;
    const auto key="!{ptr @"+entry+", !";
    const auto at=ir.find(key);
    if (at==ir.npos || ir.find(key,at+1)!=ir.npos ||
        sscanf(std::string(ir.substr(at+key.size(),64)).c_str(),"%u, !%u}",&out,&in)!=2) return false;
    bool writes=false;
    if (!body(ir,writes)) return false;
    Text list;
    if (!record(ir,in,list)) return false;
    if (list.empty()) return true;
    unsigned expected=0;
    for (auto item:operands(list)) {
        unsigned id=0,index=0;
        Text line;
        if (!number(item,"!%u",id) || !record(ir,id,line)) return false;
        const auto part=operands(line);
        size_t k=1;
        if (part.size()<2 || !number(part[0],"i32 %u",index) || index!=expected++) return false;
        // A disabled argument counts like an enabled one.
        if (part[k]=="!\"air.function_constant\"") k+=2;
        if (k>=part.size()) return false;
        if (part[k]!="!\"air.buffer\"") {
            static constexpr Text harmless[]={"vertex_input","fragment_input","position","vertex_id",
                "instance_id","base_vertex","base_instance","front_facing","point_coord","primitive_id",
                "sample_id","sample_mask","sample_mask_in","barycentric_coord","render_target",
                "render_target_array_index","viewport_array_index","amplification_id","amplification_count",
                "texture","sampler"};
            bool ok=false;
            for (auto h:harmless) ok|=part[k]=="!\"air."+std::string(h)+"\"";
            if (!ok) return false; // argument buffers and function tables too
            continue;
        }
        unsigned slot=0,count=0,space=0;
        bool placed=false,read=false,other=false;
        for (size_t j=k+1;j<part.size();j++) {
            if (part[j]=="!\"air.location_index\"") {
                if (placed || j+2>=part.size() || !number(part[j+1],"i32 %u",slot) ||
                    !number(part[j+2],"i32 %u",count)) return false;
                placed=true;j+=2;
            } else if (part[j]=="!\"air.address_space\"") {
                if (space || j+1>=part.size() || !number(part[j+1],"i32 %u",space)) return false;
                ++j;
            } else if (part[j]=="!\"air.arg_name\"" || part[j]=="!\"air.arg_type_name\"") ++j;
            else if (part[j]=="!\"air.read\"") read=true;
            else if (part[j]=="!\"air.write\"" || part[j]=="!\"air.read_write\"") other=true;
        }
        if (!placed || !count || slot>=31 || count>31-slot || (space!=1 && space!=2)) return false;
        // Nothing can write the constant address space.
        if (read && !other && (space==2 || !writes)) continue;
        for (unsigned i=0;i<count;i++) mask|=1u<<(slot+i);
    }
    return true;
}
static bool slots(air::Reader &r,const void *data,size_t n,const std::string &entry,unsigned &mask) {
    if (!r.ready || n<20 || n>512*1024) return false;
    auto ctx=r.ContextCreate();
    air::V m=nullptr;
    char *error=nullptr;
    auto buf=r.CreateMemoryBufferWithMemoryRangeCopy((const char *)data,n,"surface-access");
    bool ok=false;
    if (r.ParseIRInContext(ctx,buf,&m,&error)) {
        if (error) r.DisposeMessage(error);
    } else {
        if (auto *raw=r.PrintModuleToString(m)) {
            const Text ir(raw);
            ok=ir.size()<=2*1024*1024 && parse(ir,entry,mask);
            r.DisposeMessage(raw);
        }
        r.DisposeModule(m);
    }
    r.ContextDispose(ctx);
    return ok;
}
} // namespace surface29::access
