// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. Consume the compiled AIR function, including functions
// loaded from .metallib, without dispatching by entry point or library name.
// Lower a bounded, side-effect-free subset to Layer.metal's data ABI.
#pragma once
#include <array>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <vector>
namespace surface20::air {
using V=void *;
using U=unsigned;
// The bundled lavapipe already exports the stable LLVM C interface on
// arm64 and arm64e. Resolve only from that loaded image. Never load a host
// compiler in the guest or assume a private LLVM C++ object layout.
#define AIR_API(X) \
 X(V,ContextCreate,()) X(void,ContextDispose,(V)) \
 X(V,CreateMemoryBufferWithMemoryRangeCopy,(const char*,size_t,const char*)) \
 X(int,ParseIRInContext,(V,V,V*,char**)) X(void,DisposeModule,(V)) \
 X(char*,PrintModuleToString,(V)) X(void,DisposeMessage,(char*)) \
 X(V,GetNamedFunction,(V,const char*)) X(U,CountBasicBlocks,(V)) X(U,CountParams,(V)) \
 X(V,GetParam,(V,U)) X(V,GetFirstBasicBlock,(V)) X(V,GetBasicBlockTerminator,(V)) \
 X(V,GetFirstInstruction,(V)) X(V,GetNextInstruction,(V)) X(U,GetInstructionOpcode,(V)) \
 X(V,GetCalledValue,(V)) X(const char*,GetValueName2,(V,size_t*)) \
 X(int,GetNumOperands,(V)) X(V,GetOperand,(V,U)) X(V,IsAConstantFP,(V)) \
 X(double,ConstRealGetDouble,(V,int*)) X(V,IsAConstantInt,(V)) X(uint64_t,ConstIntGetZExtValue,(V)) \
 X(V,IsAConstantAggregateZero,(V)) X(V,IsAConstantVector,(V)) X(V,IsAConstantDataVector,(V)) \
 X(V,GetAggregateElement,(V,U)) X(U,GetNumIndices,(V)) X(const U*,GetIndices,(V)) \
 X(int,GetMaskValue,(V,U)) X(U,GetNumMaskElements,(V)) X(V,GetGEPSourceElementType,(V)) \
 X(V,GetModuleDataLayout,(V)) X(uint64_t,OffsetOfElement,(V,V,U)) X(uint64_t,ABISizeOfType,(V,V)) \
 X(U,GetTypeKind,(V)) X(V,StructGetTypeAtIndex,(V,U)) X(U,CountStructElementTypes,(V)) \
 X(V,GetElementType,(V)) X(U,GetVectorSize,(V)) X(V,TypeOf,(V)) X(V,IsAInstruction,(V))
struct Reader {
#define AIR_DECL(t,n,a) t (*n)a=nullptr;
    AIR_API(AIR_DECL)
#undef AIR_DECL
    bool ready=false;
    explicit Reader(void *lib) {
        if (!lib) return;
#define AIR_SYM(t,n,a) n=reinterpret_cast<decltype(n)>(dlsym(lib,"LLVM" #n)); if (!n) return;
        AIR_API(AIR_SYM)
#undef AIR_SYM
        ready=true;
    }
};
#undef AIR_API
// A scalar reference is a checked offset into a Metal binding. A nonzero
// stride addresses the vertex selected by the draw, including baseVertex.
enum Kind:U { Invalid, Number, Attr, Buffer, Interpolated, Sample };
struct Ref {
    Kind kind=Invalid;
    U slot=0,offset=0,stride=0;
    float number=0;
    bool operator==(const Ref &) const=default;
    bool dynamic() const {return kind==Attr || (kind==Buffer && stride);}
    bool uniform() const {return kind==Number || (kind==Buffer && !stride);}
};
inline Ref number(float x) {return {Number,0,0,0,x};}
struct Plan {
    Ref v[4]{},matrix[4][4]{},vary[4]{},mul[4][4]{},add[4][4]{};
    U inputs=0,lanes=0,steps=0,texture=0,sampler=0;
    bool sampled=false;
    std::string varying;
};
enum Op:U { Ret=1, Add=9, Sub=11, Mul=13, Load=27, GEP=29, ZExt=31,
            Call=45, Extract=50, Insert=51, Shuffle=52, Field=53, SetField=54 };
struct Node { V v; U lane; };
struct Module {
    Reader &r;
    V ctx=nullptr,m=nullptr,fn=nullptr,layout=nullptr,result=nullptr;
    std::array<std::string,32> args{};
    unsigned budget=1024;
    bool pixelLinear=false;
    std::string vary;
    Module(Reader &reader):r(reader) {}
    ~Module() {if (m) r.DisposeModule(m); if (ctx) r.ContextDispose(ctx);}
    U op(V v) {return v && r.IsAInstruction(v) ? r.GetInstructionOpcode(v):0;}
    V arg(V v,U k) {return v && k<U(r.GetNumOperands(v)) ? r.GetOperand(v,k):nullptr;}
    bool integer(V v,U &x) {
        if (!v || !r.IsAConstantInt(v)) return false;
        uint64_t n=r.ConstIntGetZExtValue(v);
        if (n>1048576) return false;
        x=U(n); return true;
    }
    std::string meta(V v) {
        for (U i=0;i<r.CountParams(fn);i++) if (r.GetParam(fn,i)==v) return args[i];
        return {};
    }
    bool slot(V v,const char *kind,U &out) {
        auto a=meta(v);
        auto at=a.find("\"air.location_index\", i32 ");
        if (at==std::string::npos || a.find(kind)==std::string::npos) return false;
        return sscanf(a.c_str()+at,"\"air.location_index\", i32 %u,",&out)==1 && out<31;
    }
    U width(V v) {
        if (!v) return 0;
        V t=r.TypeOf(v);
        if (r.GetTypeKind(t)==2) return 1;
        if (r.GetTypeKind(t)==13 && r.GetTypeKind(r.GetElementType(t))==2) return r.GetVectorSize(t);
        return 0;
    }
    bool sample(V v) {
        if (op(v)!=Call || r.GetNumOperands(v)!=10) return false;
        size_t n=0;auto name=r.GetValueName2(r.GetCalledValue(v),&n);
        U a,b,c;
        return name && std::string(name,n)=="air.sample_texture_2d.v4f32" &&
            integer(arg(v,3),a) && a==1 && r.IsAConstantAggregateZero(arg(v,4)) &&
            integer(arg(v,5),b) && !b && integer(arg(v,8),c) && !c;
    }
    static std::string label(const std::string &line) {
        auto i=line.find("generated(");
        if (i==std::string::npos) return {};
        auto j=line.find('"',i);
        return j==std::string::npos ? std::string{}:line.substr(i,j-i);
    }
    bool parse(const char *data,size_t n,const char *name,bool vertex) {
        if (!r.ready || !name || n<20 || n>512*1024 ||
            (memcmp(data,"BC\xc0\xde",4) && memcmp(data,"\xde\xc0\x17\x0b",4))) return false;
        ctx=r.ContextCreate();
        V buf=r.CreateMemoryBufferWithMemoryRangeCopy(data,n,"surface-air");
        char *error=nullptr;
        if (r.ParseIRInContext(ctx,buf,&m,&error)) {
            if (error) r.DisposeMessage(error);
            return false;
        }
        fn=r.GetNamedFunction(m,name);
        if (!fn || r.CountBasicBlocks(fn)!=1 || r.CountParams(fn)>32) return false;
        V block=r.GetFirstBasicBlock(fn),term=r.GetBasicBlockTerminator(block);
        if (op(term)!=Ret || !(result=arg(term,0))) return false;
        layout=r.GetModuleDataLayout(m);
        unsigned count=0;
        for (V v=r.GetFirstInstruction(block);v;v=r.GetNextInstruction(v)) {
            if (++count>128) return false;
            switch(op(v)) {
                case Ret:case Add:case Sub:case Mul:case Load:case GEP:case ZExt:
                case Extract:case Insert:case Shuffle:case Field:case SetField: break;
                case Call: if (!vertex && sample(v)) break; return false;
                default:return false;
            }
        }
        auto raw=r.PrintModuleToString(m);
        if (!raw) return false;
        std::string ir(raw); r.DisposeMessage(raw);
        if (ir.find(vertex ? "!air.vertex =" : "!air.fragment =")==std::string::npos ||
            ir.find("load volatile")!=std::string::npos || ir.find("load atomic")!=std::string::npos ||
            ir.find("!air.function_constants =")!=std::string::npos) return false;
        // air2ir3 55865cc src/a8xx_sampler.c. Normalized and pixel-space
        // samplers need different UVs. Admit only this exact immutable one.
        pixelLinear=ir.find("@__air_sampler_state = internal addrspace(2) constant [2 x i64] [i64 34901797601053257, i64 0]")!=std::string::npos;
        bool output=false;
        for (size_t i=ir.find("\n!");i!=std::string::npos;) {
            size_t next=ir.find('\n',i+1);
            std::string line=ir.substr(i+1,next-i-1);
            if (line.find(vertex ? "!{!\"air.position\"" : "!{!\"air.render_target\", i32 0, i32 0,")!=std::string::npos) output=true;
            if (line.find("!{!\"air.vertex_output\"")!=std::string::npos) {
                if (!vary.empty()) return false;
                vary=label(line);
            }
            size_t start=line.find("!{i32 ");
            if (start!=std::string::npos && line.find(", !\"air.")!=std::string::npos) {
                U id=0;int used=0;
                if (sscanf(line.c_str()+start,"!{i32 %u, !\"air.%n",&id,&used)==1 && used>0 && id<args.size())
                    args[id]=line;
            }
            i=next;
        }
        return output;
    }
    // Strip lane routing only. Any undefined lane, nonconstant subscript,
    // unsupported conversion or additional control flow rejects the PSO.
    bool unpack(Node &n) {
        for (int depth=0;depth<24;depth++) {
            if (!budget || !n.v || n.lane>=width(n.v)) return false;
            --budget;
            auto v=n.v;
            U k;
            switch(op(v)) {
            case Insert:
                if (!integer(arg(v,2),k)) return false;
                n=k==n.lane ? Node{arg(v,1),0}:Node{arg(v,0),n.lane};break;
            case Extract:
                if (!integer(arg(v,1),k)) return false;
                n={arg(v,0),k};break;
            case Shuffle: {
                if (n.lane>=r.GetNumMaskElements(v)) return false;
                int j=r.GetMaskValue(v,n.lane);
                U w=width(arg(v,0));
                if (j<0 || !w || U(j)>=2*w) return false;
                n={arg(v,U(j)/w),U(j)%w};break;
            }
            default:return true;
            }
        }
        return false;
    }
    Ref leaf(Node n) {
        if (!unpack(n)) return {};
        V v=n.v;
        if (r.IsAConstantAggregateZero(v)) return number(0);
        if (r.IsAConstantVector(v) || r.IsAConstantDataVector(v)) v=r.GetAggregateElement(v,n.lane);
        if (!v) return {};
        if (r.IsAConstantFP(v)) {
            int loss=0;float f=float(r.ConstRealGetDouble(v,&loss));
            if (!loss && std::isfinite(f)) return number(f);
            return {};
        }
        U id;
        if (slot(v,"\"air.vertex_input\"",id)) return {Attr,id,n.lane*4,0};
        if (meta(v).find("\"air.fragment_input\"")!=std::string::npos)
            return {Interpolated,0,n.lane,0};
        if (op(v)!=Load) return {};
        V base=arg(v,0);
        uint64_t off=n.lane*4,step=0;
        if (op(base)==GEP) {
            V t=r.GetGEPSourceElementType(base);
            for (int k=1;k<r.GetNumOperands(base);k++) {
                V idx=arg(base,k);
                U i=0;
                if (k>1 && r.GetTypeKind(t)==10) {
                    if (!integer(idx,i) || i>=r.CountStructElementTypes(t)) return {};
                    off+=r.OffsetOfElement(layout,t,i); t=r.StructGetTypeAtIndex(t,i);
                    continue;
                }
                if (k>1) {
                    if (r.GetTypeKind(t)!=11 && r.GetTypeKind(t)!=13) return {};
                    t=r.GetElementType(t);
                }
                uint64_t stride=r.ABISizeOfType(layout,t);
                if (!stride || stride>65536) return {};
                if (integer(idx,i)) off+=stride*i;
                else {
                    if (op(idx)==ZExt) idx=arg(idx,0);
                    if (step || meta(idx).find("\"air.vertex_id\"")==std::string::npos) return {};
                    step=stride;
                }
            }
            base=arg(base,0);
        }
        if (!slot(base,"\"air.buffer\"",id) || off>65532 || (off&3)) return {};
        return {Buffer,id,U(off),U(step)};
    }
    // Factor a position component into a row of the 4x4 vertex transform.
    // Each term is a vertex scalar times a constant/uniform scalar.
    bool position(Plan &p,U row,Node n,unsigned depth=0) {
        if (depth>8 || !unpack(n)) return false;
        if (op(n.v)==Add)
            return position(p,row,{arg(n.v,0),n.lane},depth+1) && position(p,row,{arg(n.v,1),n.lane},depth+1);
        Ref x{},factor=number(1);
        if (op(n.v)==Mul) {
            x=leaf({arg(n.v,0),n.lane});factor=leaf({arg(n.v,1),n.lane});
            if (x.uniform()) std::swap(x,factor);
            if (!x.dynamic() || !factor.uniform()) return false;
        } else {
            x=leaf(n);
            if (x.uniform()) {
                if (x==number(0)) return true;
                factor=x; x=number(1);
            } else if (!x.dynamic()) return false;
        }
        U j=0;
        while (j<p.inputs && !(p.v[j]==x)) ++j;
        if (j>=4 || p.matrix[j][row].kind) return false;
        if (j==p.inputs) p.v[p.inputs++]=x;
        p.matrix[j][row]=factor;
        return true;
    }
    bool vertex(Plan &p) {
        V pos=result,vals=nullptr;
        if (op(pos)==SetField) {
            if (r.CountStructElementTypes(r.TypeOf(result))!=2) return false;
            V part[2]{};
            for (unsigned k=0;k<2;k++) {
                if (op(pos)!=SetField || r.GetNumIndices(pos)!=1) return false;
                U j=*r.GetIndices(pos);
                if (j>1 || part[j]) return false;
                part[j]=arg(pos,1);
                pos=arg(pos,0);
            }
            pos=part[0];vals=part[1];
        }
        if (width(pos)!=4) return false;
        for (U i=0;i<4;i++) if (!position(p,i,{pos,i})) return false;
        if (!p.inputs) return false;
        p.varying=vary;
        p.lanes=width(vals);
        if (p.lanes>4 || (vals && (!p.lanes || vary.empty()))) return false;
        for (U i=0;i<p.lanes;i++) {
            Ref a=leaf({vals,i});
            if (!(a.dynamic() || a.kind==Number)) return false;
            p.vary[i]=a;
        }
        return true;
    }
    bool sampler(V v,U &id) {
        if (slot(v,"\"air.sampler\"",id)) return true;
        size_t n=0;auto *name=r.GetValueName2(v,&n);
        if (!pixelLinear || !name || std::string(name,n)!="__air_sampler_state") return false;
        id=31;
        return true;
    }
    bool varyingInput(const Plan &p,V v) {
        auto a=meta(v);
        return p.lanes==width(v) && !p.varying.empty() && label(a)==p.varying &&
            a.find("\"air.center\"")!=std::string::npos && a.find("\"air.perspective\"")!=std::string::npos;
    }
    // Each color lane can have a different multiply/add chain. Preserve
    // step order, reject nonlinear expressions and incompatible varyings.
    bool color(Plan &p,U lane,Node n,U &steps,U &basis,unsigned depth=0) {
        if (depth>5 || !unpack(n)) return false;
        const U opcode=op(n.v);
        if (opcode==Mul || opcode==Add) {
            Node x{arg(n.v,0),n.lane},y{arg(n.v,1),n.lane};
            auto f=leaf(y);
            if (!f.uniform()) {std::swap(x,y);f=leaf(y);}
            if (!f.uniform() || !color(p,lane,x,steps,basis,depth+1) || steps>=4) return false;
            (opcode==Mul ? p.mul:p.add)[steps++][lane]=f;
            return true;
        }
        if (opcode==Field && r.GetNumIndices(n.v)==1 && *r.GetIndices(n.v)==0) {
            V call=arg(n.v,0);
            U tex=0,samp=0;
            if (!sample(call) || p.lanes!=2 || lane!=n.lane ||
                !varyingInput(p,arg(call,2)) ||
                !slot(arg(call,0),"\"air.texture\"",tex) ||
                !sampler(arg(call,1),samp) ||
                (p.sampled && (tex!=p.texture || samp!=p.sampler)) || basis==Interpolated) return false;
            p.sampled=true;p.texture=tex;p.sampler=samp;basis=Sample;
            return true;
        }
        auto a=leaf(n);
        if (a.kind==Interpolated && a.offset==lane && varyingInput(p,n.v) && basis!=Sample) {
            basis=Interpolated; return true;
        }
        if (!a.uniform()) return false;
        p.mul[0][lane]=number(0);p.add[0][lane]=a;
        steps=1;
        return true;
    }
    bool fragment(Plan &p) {
        if (width(result)!=4) return false;
        U basis=0;
        for (U i=0;i<4;i++) {
            U k=0;
            if (!color(p,i,{result,i},k,basis)) return false;
            if (k>p.steps) p.steps=k;
        }
        return true;
    }
};
} // namespace surface20::air
