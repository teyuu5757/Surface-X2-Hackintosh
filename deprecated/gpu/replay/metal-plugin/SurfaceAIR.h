// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. Consume the compiled AIR function, including functions
// loaded from .metallib, without dispatching by entry point or library name.
// Lower a bounded, side-effect-free subset to Layer.metal's data ABI.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>
namespace surface29::air {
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
 X(uint64_t,StoreSizeOfType,(V,V)) X(V,GetModuleDataLayout,(V)) X(uint64_t,OffsetOfElement,(V,V,U)) X(uint64_t,ABISizeOfType,(V,V)) \
 X(U,GetTypeKind,(V)) X(V,StructGetTypeAtIndex,(V,U)) X(U,CountStructElementTypes,(V)) \
 X(V,GetElementType,(V)) X(U,GetVectorSize,(V)) X(V,TypeOf,(V)) X(V,IsAInstruction,(V))
// Optional specialization through the C interface already in XCM. No
// guest code generation, global pass registry or C++ ABI dependency.
#define FC_API(X) \
 X(V,GetAllocatedType,(V)) X(V,IsAFunction,(V)) \
 X(U,GetEnumAttributeKindForName,(const char*,size_t)) X(V,CreateEnumAttribute,(V,U,uint64_t)) \
 X(void,AddAttributeAtIndex,(V,U,V)) X(void,RemoveEnumAttributeAtIndex,(V,U,U)) \
 X(U,GetNumSuccessors,(V)) X(V,GetSwitchCaseValue,(V,U)) \
 X(V,GetNextBasicBlock,(V)) X(U,GetICmpPredicate,(V)) X(U,GetPointerAddressSpace,(V)) \
 X(V,GetNamedGlobal,(V,const char*)) X(V,GetFirstUse,(V)) X(V,GetNextUse,(V)) X(V,GetUser,(V)) \
 X(V,GetFirstFunction,(V)) X(V,GetNextFunction,(V)) X(const char*,GetSection,(V)) \
 X(V,GetInstructionParent,(V)) X(V,GetBasicBlockParent,(V)) X(V,IsAGlobalVariable,(V)) \
 X(U,GetIntTypeWidth,(V)) X(V,ConstInt,(V,unsigned long long,int)) X(void,ReplaceAllUsesWith,(V,V)) \
 X(V,IntTypeInContext,(V,U)) X(V,ConstBitCast,(V,V)) X(V,ConstVector,(V*,U)) \
 X(V,GlobalGetValueType,(V)) X(int,IsConstant,(V)) X(int,IsUndef,(V)) X(int,IsPoison,(V)) \
 X(V,IsAConstantExpr,(V)) X(V,IsAConstantArray,(V)) X(U,GetConstOpcode,(V)) \
 X(V,GetInitializer,(V)) X(int,IsGlobalConstant,(V)) X(uint64_t,GetArrayLength2,(V)) \
 X(V,CreatePassBuilderOptions,()) X(void,DisposePassBuilderOptions,(V)) \
 X(V,RunPasses,(V,const char*,V,V)) X(void,ConsumeError,(V))
struct Reader {
#define AIR_DECL(t,n,a) t (*n)a=nullptr;
    AIR_API(AIR_DECL)
    FC_API(AIR_DECL)
#undef AIR_DECL
    U (*fpPredicate)(V)=nullptr;
    bool ready=false,canFold=false;
    explicit Reader(void *lib) {
        if (!lib) return;
#define AIR_SYM(t,n,a) n=reinterpret_cast<decltype(n)>(dlsym(lib,"LLVM" #n)); if (!n) return;
        AIR_API(AIR_SYM)
        ready=true;
        fpPredicate=reinterpret_cast<decltype(fpPredicate)>(dlsym(lib,"LLVMGetFCmpPredicate"));
        FC_API(AIR_SYM)
        canFold=true;
#undef AIR_SYM
    }
};
#undef AIR_API
#undef FC_API
// A scalar reference is a checked offset into a Metal binding. A nonzero
// stride addresses the vertex selected by the draw, including baseVertex.
enum Kind:U { Invalid, Number, Attr, Buffer, Interpolated, Sample, Table };
struct Ref {
    Kind kind=Invalid;
    U slot=0,offset=0,stride=0;
    float number=0;
    std::array<float,8> table{};
    U bytes=4;
    bool negative=false;
    U integerKind=0; // signed or unsigned 32-bit input
    bool operator==(const Ref &) const=default;
    bool dynamic() const {return kind==Attr || kind==Table || (kind==Buffer && stride);}
    bool uniform() const {return kind==Number || (kind==Buffer && !stride);}
};
inline Ref number(float x) {return {Number,0,0,0,x};}
// One input word per stage. Enumerate bounded alternatives at PSO
// creation. Only a proven slot may execute with the live binding.
// No per-pixel predicate, device memory or short-circuit speculation.
struct Condition {
    U slot=0,offset=0,bytes=0,compare=0,mask=0;
    bool equal=true;
    U cases=0;
    bool masked=false;
    static constexpr U capacity=12;
    std::array<U,capacity> keys{};
    bool indexed=false;
    U floating=0;
    float threshold=0;
    U size() const {return cases ? cases:bytes ? 2:1;}
    U index(U x) const {
        if (indexed) return x;
        if (floating) {
            float value;
            memcpy(&value,&x,sizeof value);
            // The Metal fast-math modes are not interchangeable at a
            // NaN or a denormal. Select no arm and retain XCM in that case.
            if (!std::isfinite(value) || std::fpclassify(value)==FP_SUBNORMAL) return size();
            switch (floating) {
                case 1:case 9:return value==threshold;
                case 2:case 10:return value>threshold;
                case 3:case 11:return value>=threshold;
                case 4:case 12:return value<threshold;
                case 5:case 13:return value<=threshold;
                case 6:case 14:return value!=threshold;
                default:return size();
            }
        }
        if (!bytes) return 0;
        if (!cases) return ((x&mask)==compare)==equal;
        if (masked) x&=mask;
        for (U i=0;i<cases;i++) if (x==keys[i]) return i;
        return cases; // unproved default edge
    }
    bool operator==(const Condition &) const=default;
};
struct Plan {
    Ref v[4]{},matrix[4][4]{},vary[4]{},mul[4][4]{},add[4][4]{};
    U inputs=0,lanes=0,steps=0,texture=0,sampler=0;
    U satMask[4]{};
    U sdrMask=0; // matching RGB lanes, or zero for a bounded-only reduction
    // A linear projection of one perspective color for R8 / RG8.
    Ref project[2][3]{};
    U rows=0;
    bool flatHalf=false;
    bool readPixel=false,halfSample=false,redAlpha=false;
    bool valid=false,sampled=false,requiresUnorm=false,clampOutput=false,saturate=false,halfStore=false;
    std::string varying;
};
enum Op:U { FDiv=16, UIToFP=35, SIToFP=36, Neg=66, Ret=1, Br=2, Switch=3, And=23, Or=24, Xor=25, Trunc=30, FPTrunc=37, FPExt=38, ICmp=42, FCmp=43, Phi=44, Select=46, Add=9, Sub=11, Mul=13, Local=26, Load=27, Store=28, GEP=29, ZExt=31,
            Call=45, Extract=50, Insert=51, Shuffle=52, Field=53, SetField=54 };
struct Node { V v; U lane; };
struct Flag {
    U index;
    std::string name;
    std::array<uint32_t,4> data{};
    std::string type="bool";
    U bits=8,lanes=1;
};
using Flags=std::vector<Flag>;
struct Module {
    Reader &r;
    V ctx=nullptr,m=nullptr,fn=nullptr,layout=nullptr,result=nullptr;
    std::array<std::string,64> args{};
    unsigned budget=1024;
    bool pixelLinear=false,pixelZero=false,borderLinear=false,specialized=false,missingFlag=false;
    std::string vary;
    std::vector<std::string> outputs;
    U returns=0,colorIndex[3]{}; // aggregate fields of the colour outputs
    bool output=false;
    Module(Reader &reader):r(reader) {}
    ~Module() {if (m) r.DisposeModule(m); if (ctx) r.ContextDispose(ctx);}
    U op(V v) {return v && r.IsAInstruction(v) ? r.GetInstructionOpcode(v):0;}
    V arg(V v,U k) {return v && k<U(r.GetNumOperands(v)) ? r.GetOperand(v,k):nullptr;}
    bool integer(V v,U &x) {
        if (!v || !r.IsAConstantInt(v) || (r.canFold && r.GetIntTypeWidth(r.TypeOf(v))>64)) return false;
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
    bool isHalf(V v) {
        if (!v) return false;
        V t=r.TypeOf(v);
        return r.GetTypeKind(t)==1 || (r.GetTypeKind(t)==13 && r.GetTypeKind(r.GetElementType(t))==1);
    }
    U width(V v) {
        if (!v) return 0;
        V t=r.TypeOf(v);
        if (isHalf(v)) return r.GetTypeKind(t)==13 ? r.GetVectorSize(t):1;
        if (r.GetTypeKind(t)==2) return 1;
        if (r.GetTypeKind(t)==13 && r.GetTypeKind(r.GetElementType(t))==2) return r.GetVectorSize(t);
        return 0;
    }
    bool unitClamp(V v) {
        if (op(v)!=Call || r.GetNumOperands(v)!=4 || width(v)!=1) return false;
        size_t n=0;auto name=r.GetValueName2(r.GetCalledValue(v),&n);
        return name && std::string(name,n)=="air.fast_clamp.f32" &&
            leaf({arg(v,1),0})==number(0) && leaf({arg(v,2),0})==number(1);
    }
    bool scalarSaturate(V v) {
        return isHalf(v) ? call(v,"air.saturate.f16"):call(v,"air.fast_saturate.f32");
    }
    bool saturatedConstant(V v,Ref *out=nullptr) {
        if (!scalarSaturate(v) || !r.IsAConstantFP(arg(v,0)) || width(v)!=1) return false;
        int loss=0;float x=float(r.ConstRealGetDouble(arg(v,0),&loss));
        if (loss || !std::isfinite(x)) return false;
        if (out) *out=number(std::clamp(x,0.f,1.f));
        return true;
    }
    bool sample(V v) {
        if (op(v)!=Call || r.GetNumOperands(v)!=10) return false;
        size_t n=0;auto name=r.GetValueName2(r.GetCalledValue(v),&n);
        U a,b,c;
        if (!name || (std::string(name,n)!="air.sample_texture_2d.v4f32" &&
                      std::string(name,n)!="air.sample_texture_2d.v4f16")) return false;
        return integer(arg(v,3),a) && a==1 && r.IsAConstantAggregateZero(arg(v,4)) &&
            integer(arg(v,5),b) && b<=1 && integer(arg(v,8),c) && !c &&
            leaf({arg(v,6),0})==number(0) && leaf({arg(v,7),0})==number(0);
    }
    // air2ir3 translator_calls.cpp distinguishes sample and integer
    // read. A read here is only at uint2(position.xy), mip zero, with no
    // offsets. Layer's nearest lookup then addresses the same texel.
    bool builtin(V v,const char *name,U args) {
        return op(v)==Call && U(r.GetNumOperands(v))==args+1 && symbol(r.GetCalledValue(v))==name;
    }
    bool pixelCoord(V v) {
        if (!builtin(v,"air.convert.u.v2i32.f.v2f32",1) &&
            !builtin(v,"air.convert.s.v2i32.f.v2f32",1)) return false;
        V xy=arg(v,0);
        return op(xy)==Shuffle && r.GetNumMaskElements(xy)==2 &&
               r.GetMaskValue(xy,0)==0 && r.GetMaskValue(xy,1)==1 &&
               meta(arg(xy,0)).find("\"air.position\"")!=std::string::npos;
    }
    bool pixelRead(V v) {
        // air2ir3 translator_calls.cpp, AIR 2.2 and 2.9. Access
        // is not the mip level. Read-write resources stay on XCM.
        if (op(v)!=Call) return false;
        auto name=symbol(r.GetCalledValue(v));
        if (name!="air.read_texture_2d.v4f32" && name!="air.read_texture_2d.v4f16") return false;
        U n=r.GetNumOperands(v),level,access;
        if (n!=5 && n!=7) return false;
        if (!integer(arg(v,n-3),level) || level || !integer(arg(v,n-2),access) || access>1) return false;
        if (n==5) return pixelCoord(arg(v,1));
        return builtin(arg(v,1),"air.get_read_sampler",0) && pixelCoord(arg(v,2)) &&
               r.IsAConstantAggregateZero(arg(v,3));
    }
    bool dot(V v) {
        if (op(v)!=Call || r.GetNumOperands(v)!=3 || width(v)!=1 || isHalf(v)) return false;
        U n=width(arg(v,0));
        return n>=2 && n<=4 && width(arg(v,1))==n &&
               symbol(r.GetCalledValue(v))=="air.dot.v"+std::to_string(n)+"f32";
    }
    bool mix(V v) {
        if (op(v)!=Call || r.GetNumOperands(v)!=4 || isHalf(v)) return false;
        U n=width(v);
        return n && n<=4 && n==width(arg(v,0)) && n==width(arg(v,1)) && n==width(arg(v,2)) &&
            symbol(r.GetCalledValue(v))==(n==1 ? "air.mix.f32":"air.mix.v"+std::to_string(n)+"f32");
    }
    static std::string label(const std::string &line) {
        auto i=line.find("generated(");
        if (i==std::string::npos) return {};
        auto j=line.find('"',i);
        return j==std::string::npos ? std::string{}:line.substr(i,j-i);
    }
    // Adapt air2ir3 55865cc specialize.cpp / fc_ctor_eval.cpp to XCM's
    // LLVM C ABI. Only substitute typed values and proven, unique stores.
    // No default bits for an absent value, no execution of guest code.
    enum Failure { OK, Unset, Type, Init, Flow, Opcode, Signature };
    Failure failure=OK;
    U constantIndex=128,rejectedOp=0;
    bool typed=false,vector=false;
    std::vector<std::pair<std::string,bool>> predicates;
    std::vector<std::pair<std::string,U>> attributes;
    U maskedTargets=0,signatureBit=0,colors=0;
    U mainTarget=0; // the one color output a pipeline without output 0 has
    V colorValue[3]{};
    bool fail(Failure f) {failure=f;return false;}
    std::string symbol(V v) {
        size_t n=0;
        auto s=r.GetValueName2(v,&n);
        return s && n<=256 ? std::string(s,n):std::string{};
    }
    bool call(V v,const char *name) {
        return op(v)==Call && r.GetNumOperands(v)==2 && symbol(r.GetCalledValue(v))==name;
    }
    V literal(V type,const Flag &flag) {
        const U lanes=flag.lanes;
        if (!lanes || lanes>4) return nullptr;
        V t=type;
        if (lanes!=1) {
            if (r.GetTypeKind(t)!=13 || r.GetVectorSize(t)!=lanes) return nullptr;
            t=r.GetElementType(t);
        }
        U kind=r.GetTypeKind(t);
        U bits=kind==8 ? r.GetIntTypeWidth(t):kind==1 ? 16:kind==2 ? 32:0;
        if (!bits || bits!=flag.bits || (kind==1)!=(flag.type=="half") ||
            (kind==2)!=(flag.type=="float")) return nullptr;
        V values[4]{},integerType=r.IntTypeInContext(ctx,bits);
        for (U i=0;i<lanes;i++) {
            uint32_t x=flag.data[i];
            if (flag.type=="bool" && x>1) return nullptr;
            V v=r.ConstInt(integerType,x,0);
            values[i]=kind==8 ? v:r.ConstBitCast(v,t);
        }
        typed|=flag.type!="bool";
        vector|=lanes!=1;
        return lanes==1 ? values[0]:r.ConstVector(values,lanes);
    }
    bool specialize(V global,const Flag *flag) {
        if (!global || !r.IsAGlobalVariable(global)) return false;
        V value=flag ? literal(r.GlobalGetValueType(global),*flag):nullptr;
        if (flag && !value) return false;
        for (V u=r.GetFirstUse(global);u;u=r.GetNextUse(u)) {
            V v=r.GetUser(u);
            if (arg(v,0)!=global) return false;
            if (call(v,"air.is_function_constant_defined")) {
                V t=r.TypeOf(v);
                if (r.GetTypeKind(t)!=8 || r.GetIntTypeWidth(t)!=1) return false;
                r.ReplaceAllUsesWith(v,r.ConstInt(t,flag!=nullptr,0));
            } else if (op(v)==Load && r.TypeOf(v)==r.GlobalGetValueType(global)) {
                if (value) r.ReplaceAllUsesWith(v,value);
            } else return false;
        }
        return true;
    }
    // Static constructors may store through a typed struct GEP while
    // the entry reads the same field through an i8 GEP. Resolve both with
    // AIR's own data layout. Never reinterpret overlapping or partial data.
    struct Access {V inst;U offset,bytes;};
    bool accesses(V ptr,V ctor,U offset,U extent,std::vector<Access> &refs,U depth,U &limit) {
        if (depth>4) return false;
        for (V use=r.GetFirstUse(ptr);use;use=r.GetNextUse(use)) {
            if (!limit) return false;
            --limit;
            V v=r.GetUser(use);
            if (r.IsAConstantExpr(v) && r.GetConstOpcode(v)==GEP && arg(v,0)==ptr) {
                V t=r.GetGEPSourceElementType(v);
                uint64_t off=offset;
                for (int i=1;i<r.GetNumOperands(v);i++) {
                    U index;
                    if (!integer(arg(v,i),index)) return false;
                    if (i>1 && r.GetTypeKind(t)==10) {
                        if (index>=r.CountStructElementTypes(t)) return false;
                        off+=r.OffsetOfElement(layout,t,index);
                        t=r.StructGetTypeAtIndex(t,index);
                    } else {
                        if (i>1) {
                            if (r.GetTypeKind(t)!=11 && r.GetTypeKind(t)!=13) return false;
                            t=r.GetElementType(t);
                        }
                        uint64_t stride=r.ABISizeOfType(layout,t);
                        if (!stride || stride>extent) return false;
                        off+=stride*index;
                    }
                    if (off>=extent) return false;
                }
                if (!accesses(v,ctor,U(off),extent,refs,depth+1,limit)) return false;
                continue;
            }
            if (op(v)!=Load && op(v)!=Store) return false;
            bool write=op(v)==Store;
            V owner=r.GetBasicBlockParent(r.GetInstructionParent(v));
            if (arg(v,write)!=ptr || (owner==ctor)!=write) return false;
            // The same no-cross-constructor rule applies to aggregate
            // fields. Their global initializer may still be visible.
            const char *section=r.GetSection(owner);
            if (!write && section && !strcmp(section,"air.static_init")) return false;
            V t=r.TypeOf(write ? arg(v,0):v);
            uint64_t n=r.StoreSizeOfType(layout,t);
            if (!n || n>16 || n>extent-offset) return false;
            refs.push_back({v,offset,U(n)});
        }
        return true;
    }
    void aggregate(V global,V ctor,bool &changed) {
        V t=r.GlobalGetValueType(global);
        if (r.GetTypeKind(t)!=10 && r.GetTypeKind(t)!=11) return;
        uint64_t n=r.ABISizeOfType(layout,t);
        U limit=512;
        std::vector<Access> refs;
        if (!n || n>4096 || !accesses(global,ctor,0,U(n),refs,0,limit)) return;
        for (auto load:refs) if (op(load.inst)==Load && r.GetFirstUse(load.inst)) {
            V value=nullptr;
            for (auto store:refs) if (op(store.inst)==Store &&
                    store.offset<load.offset+load.bytes && load.offset<store.offset+store.bytes) {
                if (value || store.offset!=load.offset || store.bytes!=load.bytes) {value=nullptr;break;}
                value=arg(store.inst,0);
            }
            if (!value || r.TypeOf(value)!=r.TypeOf(load.inst) ||
                !r.IsConstant(value) || r.IsPoison(value) || r.IsUndef(value)) continue;
            r.ReplaceAllUsesWith(load.inst,value);
            changed=true;
        }
    }
    bool retainedMetadata(V cast) {
        if (!r.IsAConstantExpr(cast) || r.GetConstOpcode(cast)!=60) return false; // addrspacecast
        V u=r.GetFirstUse(cast);
        if (!u || r.GetNextUse(u) || !r.IsAConstantArray(r.GetUser(u))) return false;
        u=r.GetFirstUse(r.GetUser(u));
        if (!u || r.GetNextUse(u) || !r.IsAGlobalVariable(r.GetUser(u))) return false;
        return symbol(r.GetUser(u))=="llvm.compiler.used";
    }
    // Only the entry block is unconditional. Re-run SCCP after resolving
    // the globals it initializes so a folded branch can expose more stores.
    bool propagate(V ctor,bool &changed) {
        if (!ctor) return true;
        V block=r.GetFirstBasicBlock(ctor);
        unsigned count=0;
        std::vector<V> banks;
        for (V v=r.GetFirstInstruction(block);v;v=r.GetNextInstruction(v)) {
            if (++count>4096) return false;
            if (call(v,"air.normalize_function_constant_predicate.i8")) {
                U i;
                if (r.GetFirstUse(v) && integer(arg(v,0),i) && i<=1 && r.TypeOf(v)==r.TypeOf(arg(v,0))) {
                    r.ReplaceAllUsesWith(v,arg(v,0));changed=true;
                }
                continue;
            }
            if (op(v)!=Store) continue;
            V dest=arg(v,1),val=arg(v,0);
            if (r.CountBasicBlocks(ctor)==1) {
                V base=dest;
                while (r.IsAConstantExpr(base) && r.GetConstOpcode(base)==GEP) base=arg(base,0);
                if (r.IsAGlobalVariable(base) && banks.size()<256 &&
                    std::find(banks.begin(),banks.end(),base)==banks.end()) {
                    banks.push_back(base);
                    aggregate(base,ctor,changed);
                }
            }
            if (!r.IsAGlobalVariable(dest) || !r.IsConstant(val) ||
                r.IsUndef(val) || r.IsPoison(val) || r.TypeOf(val)!=r.GlobalGetValueType(dest)) continue;
            bool safe=true;
            std::vector<V> loads;
            for (V u=r.GetFirstUse(dest);u;u=r.GetNextUse(u)) {
                V load=r.GetUser(u);
                if (load==v || retainedMetadata(load)) continue;
                if (op(load)!=Load || arg(load,0)!=dest || r.TypeOf(load)!=r.TypeOf(val) ||
                    loads.size()>=256) {safe=false;break;}
                V parent=r.GetInstructionParent(load);
                // Static initializers from different source units must
                // not read a value before its defining constructor runs.
                V parentFn=r.GetBasicBlockParent(parent);
                const char *section=r.GetSection(parentFn);
                if (parentFn!=ctor && section && !strcmp(section,"air.static_init")) {
                    safe=false;break;
                }
                if (parent==block) {
                    V it=r.GetNextInstruction(v);
                    while (it && it!=load) it=r.GetNextInstruction(it);
                    if (!it) {safe=false;break;}
                }
                if (r.GetFirstUse(load)) loads.push_back(load);
            }
            if (!safe) continue;
            for (V load:loads) {r.ReplaceAllUsesWith(load,val);changed=true;}
            U bit;
            auto key=symbol(dest);
            // RenderBox also emits a separate constructor for integer
            // attributes. The global's zero initializer is not a binding.
            if (key.find("__metal_implicit_attr_int_expr_")!=key.npos &&
                integer(val,bit) && r.GetIntTypeWidth(r.TypeOf(val))==32 && bit<8) {
                bool seen=false;
                for (auto &p:attributes) if (p.first==key) {seen=true;if (p.second!=bit) return false;}
                if (!seen) attributes.emplace_back(key,bit);
            }
            if (key.starts_with("__metal_implicit_fc_pred_") && integer(val,bit) && bit<=1) {
                bool seen=false;
                for (auto &p:predicates) if (p.first==key) {seen=true;if (p.second!=bool(bit)) return false;}
                if (!seen) predicates.emplace_back(key,bit);
            }
        }
        return true;
    }
    U initializers=0,initStage=4,callGroup=7;
    // Match air2ir3 55865cc specialize.cpp's multiple air.static_init
    // sections. Only propagate from distinct, unconditional writers. No
    // order dependence between constructors, calls or host execution.
    bool fold(const std::string &ir,const Flags &flags) {
        if (!r.canFold || flags.size()>256 || ir.size()>2*1024*1024 ||
            ir.find("store volatile")!=ir.npos || ir.find("store atomic")!=ir.npos) return fail(Init);
        V ctors[12]{};
        unsigned functions=0;
        for (V f=r.GetFirstFunction(m);f;f=r.GetNextFunction(f)) {
            if (++functions>512) return fail(Init);
            const char *section=r.GetSection(f);
            if (section && !strcmp(section,"air.static_init")) {
                if (initializers>=12 || !r.CountBasicBlocks(f) || r.CountBasicBlocks(f)>128 ||
                    r.CountParams(f)) return fail(Init);
                ctors[initializers++]=f;
            }
        }
        initStage=0;
        auto list=ir.find("!air.function_constants = !{");
        if (list==ir.npos) return fail(Init);
        size_t at=ir.find('{',list)+1;
        unsigned used=0;
        const std::string tag="!{ptr addrspace(2) @";
        while (at<ir.size() && ir[at]!='}') {
            U id=0;int size=0;
            if (++used>128 || sscanf(ir.c_str()+at,"!%u%n",&id,&size)!=1 || !size) return fail(Init);
            at+=size;
            if (ir.compare(at,2,", ")==0) at+=2;
            else if (at>=ir.size() || ir[at]!='}') return fail(Init);
            auto prefix="\n!"+std::to_string(id)+" = "+tag;
            auto start=ir.find(prefix);
            if (start==ir.npos) return fail(Init);
            start+=prefix.size();
            auto end=ir.find('\n',start),comma=ir.find(", !\"",start);
            if (comma>=end || comma-start>256) return fail(Init);
            std::string key=ir.substr(start,comma-start);
            auto sep=ir.find("\", !\"",comma+4);
            if (sep>=end) return fail(Init);
            auto type=ir.substr(comma+4,sep-comma-4);
            auto first=sep+5,last=ir.find('"',first);
            U index=0;
            char required[6]{};
            if (last>=end || sscanf(ir.c_str()+last,"\", i32 %u, i1 %5[a-z]",&index,required)!=2 ||
                (strcmp(required,"true") && strcmp(required,"false")) ||
                key.find(".MTL_FC_INIT_"+std::to_string(index)+"_")==key.npos) return fail(Init);
            auto name=ir.substr(first,last-first);
            constantIndex=index;
            const Flag *matched=nullptr;
            for (auto &flag:flags)
                if (flag.name.empty() ? flag.index==index:flag.name==name) {
                    if (type!=flag.type+(flag.lanes>1 ? std::to_string(flag.lanes):"") ||
                        (matched && matched->data!=flag.data)) return fail(Type);
                    matched=&flag;
                }
            if (!matched && !strcmp(required,"true")) return fail(Unset);
            if (!specialize(r.GetNamedGlobal(m,key.c_str()),matched)) return fail(Type);
        }
        if (!used) return fail(Init);
        initStage=3;
        for (unsigned step=0;step<8;step++) {
            V options=r.CreatePassBuilderOptions();
            if (!options) return fail(Init);
            V err=r.RunPasses(m,"function(sccp,simplifycfg,instsimplify,dce)",nullptr,options);
            r.DisposePassBuilderOptions(options);
            if (err) {r.ConsumeError(err);return fail(Init);}
            bool changed=false;
            initStage=2;
            for (U k=0;k<initializers;k++) {
                if (!propagate(ctors[k],changed)) return fail(Init);
            }
            initStage=4;
            if (!changed) {specialized=true;return true;}
        }
        return fail(Init);
    }
    Condition cond{};
    bool simplified=false,hadPhi=false,hadBranch=false,hadSelect=false;
    bool hadSwitch=false,limit=false,byID=false,perPixel=false,arithmetic=false;
    U reduced=0,helpers=0;
    bool local=false,promoted=false,pruned=false;
    enum Reject {Stack,Function,Math,Memory,Cast,Merge,Complex,Other};
    Reject reason=Other;
    // air2ir3 55865cc fc_ctor_eval.cpp PIPE_MAIN. Fold feature guards
    // before expanding calls. The XCM LLVM C ABI operates on a private
    // copy only. Limit expansion to small, nonrecursive leaves. No JIT.
    bool optimize(const char *name,const char *passes) {
        V options=r.CreatePassBuilderOptions();
        if (!options) return false;
        V err=r.RunPasses(m,passes,nullptr,options);
        r.DisposePassBuilderOptions(options);
        if (err) {r.ConsumeError(err);return false;}
        fn=r.GetNamedFunction(m,name);
        return fn && r.CountBasicBlocks(fn) && r.CountParams(fn)<=args.size();
    }
    bool cleanup(const char *name) {
        // Remove unreachable wrappers first so they do not keep a large
        // switch alive. Global DCE runs only after AIR metadata extraction.
        if (local && !optimize(name,"globaldce")) return false;
        bool stack=false;
        U seen=0,expansion=0;
        V dispatch=nullptr;
        const auto always=r.GetEnumAttributeKindForName("alwaysinline",12);
        const auto never=r.GetEnumAttributeKindForName("noinline",8);
        const auto noopt=r.GetEnumAttributeKindForName("optnone",7);
        for (V b=r.GetFirstBasicBlock(fn);b;b=r.GetNextBasicBlock(b))
            for (V v=r.GetFirstInstruction(b);v;v=r.GetNextInstruction(v)) {
                if (++seen>2048) {limit=true;return false;}
                if (op(v)==Local) {
                    local=stack=true;
                    U n;
                    if (!integer(arg(v,0),n) || !n || n>4096 ||
                        r.ABISizeOfType(layout,r.GetAllocatedType(v))>4096/n) return false;
                }
                if (op(v)!=Call || !always || !never || !noopt) continue;
                V callee=r.GetCalledValue(v);
                if (!callee || !r.IsAFunction(callee) || callee==fn ||
                    !r.CountBasicBlocks(callee) || r.CountBasicBlocks(callee)>128) continue;
                // A color program may call one large opcode dispatcher
                // several times with different literal keys. Inline it
                // only after proving every call's key. SCCP then keeps
                // precisely the selected successor and its PHI operands.
                bool large=r.CountBasicBlocks(callee)>8;
                if (large) {
                    if (dispatch || !r.CountParams(callee) || !r.IsAConstantInt(arg(v,0))) continue;
                    auto term=r.GetBasicBlockTerminator(r.GetFirstBasicBlock(callee));
                    if (op(term)!=Switch || arg(term,0)!=r.GetParam(callee,0)) continue;
                }
                U cost=0;
                bool leaf=true;
                for (V bb=r.GetFirstBasicBlock(callee);bb && leaf;bb=r.GetNextBasicBlock(bb))
                    for (V q=r.GetFirstInstruction(bb);q;q=r.GetNextInstruction(q)) {
                        if (++cost>(large ? 1200u:96u) || op(q)==Local) {leaf=false;break;}
                        if (op(q)!=Call) continue;
                        V other=r.GetCalledValue(q);
                        if (!other || !r.IsAFunction(other) || other==callee || other==fn ||
                            (r.CountBasicBlocks(other) && !large)) {leaf=false;break;}
                        // A secondary helper cannot itself be expanded by
                        // this pass. A live call still fails opcode checks.
                        if (r.CountBasicBlocks(other)) {
                            if (r.CountBasicBlocks(other)>16) {leaf=false;break;}
                            U nested=0;
                            for (V sub=r.GetFirstBasicBlock(other);sub && leaf;sub=r.GetNextBasicBlock(sub))
                                for (V ins=r.GetFirstInstruction(sub);ins;ins=r.GetNextInstruction(ins)) {
                                    if (++nested>128) {leaf=false;break;}
                                    if (op(ins)!=Call) continue;
                                    V dest=r.GetCalledValue(ins);
                                    if (!dest || !r.IsAFunction(dest) || r.CountBasicBlocks(dest)) {leaf=false;break;}
                                }
                        }
                    }
                if (!leaf || helpers>=8 || (!large && expansion+cost>256)) continue;
                // Do not inline helpers used by other helpers: otherwise
                // a small entry can trigger unbounded module-wide growth.
                U uses=0;
                for (V u=r.GetFirstUse(callee);u;u=r.GetNextUse(u)) {
                    V user=r.GetUser(u);
                    if (++uses>8 || op(user)!=Call || r.GetCalledValue(user)!=callee ||
                        (large && !r.IsAConstantInt(arg(user,0))) ||
                        r.GetBasicBlockParent(r.GetInstructionParent(user))!=fn) {leaf=false;break;}
                }
                if (!leaf || cost*uses>(large ? 8192u:256u)) continue;
                if (large) dispatch=callee;
                else expansion+=cost;
                r.RemoveEnumAttributeAtIndex(callee,~0u,noopt);
                r.RemoveEnumAttributeAtIndex(callee,~0u,never);
                r.AddAttributeAtIndex(callee,~0u,r.CreateEnumAttribute(ctx,always,0));
                ++helpers;
            }
        if (!stack && !helpers) {promoted=local;return true;}
        if (!optimize(name,helpers ?
            "globaldce,always-inline,globaldce,function(sroa,mem2reg,early-cse<memssa>,sccp,instcombine<no-verify-fixpoint>,simplifycfg,adce,simplifycfg)":
            "function(sroa,mem2reg,early-cse<memssa>,sccp,instcombine<no-verify-fixpoint>,simplifycfg,adce,simplifycfg)")) return false;
        bool again=false;
        promoted=local;
        for (V b=r.GetFirstBasicBlock(fn);b;b=r.GetNextBasicBlock(b))
            for (V v=r.GetFirstInstruction(b);v;v=r.GetNextInstruction(v)) {
                if (op(v)==Local) promoted=false;
                again|=reduction(v);
            }
        pruned=true;
        return !again || simplify(name);
    }
    // LLVM cannot fold Metal's vector reductions by itself. Only reduce
    // literal i1 lanes. Undefined lanes and live varying predicates stay
    // in the IR. Do this before pruning PHIs and checking live opcodes.
    bool reduction(V v) {
        if (op(v)!=Call || r.GetNumOperands(v)!=2 || !r.GetFirstUse(v)) return false;
        V x=arg(v,0),t=r.TypeOf(x),res=r.TypeOf(v);
        if (!r.IsConstant(x) || r.GetTypeKind(t)!=13 || r.GetTypeKind(res)!=8 ||
            r.GetIntTypeWidth(res)!=1 || r.GetElementType(t)!=res) return false;
        U n=r.GetVectorSize(t);
        if (n<2 || n>4) return false;
        auto name=symbol(r.GetCalledValue(v)),suffix=".v"+std::to_string(n)+"i1";
        bool all=name=="air.all"+suffix;
        if (!all && name!="air.any"+suffix) return false;
        bool value=all;
        for (U i=0;i<n;i++) {
            U bit;
            if (!integer(r.GetAggregateElement(x,i),bit) || bit>1) return false;
            value=all ? (value && bit):(value || bit);
        }
        r.ReplaceAllUsesWith(v,r.ConstInt(res,value,0));
        ++reduced;
        return true;
    }
    // A shared mode word can control several branches. Substitute it
    // only when *every* use is masked, including uses outside entry.
    // At most two live bits => at most four plans and no assumed default.
    bool flags(V x,Condition &c) {
        U mask=0,uses=0;
        for (V u=r.GetFirstUse(x);u;u=r.GetNextUse(u)) {
            V v=r.GetUser(u);
            U bits;
            if (++uses>32 || op(v)!=And || arg(v,0)!=x ||
                !integer(arg(v,1),bits)) return false;
            mask|=bits;
        }
        if (!mask || __builtin_popcount(mask)>2) return false;
        c.masked=true;c.mask=mask;c.cases=1;
        while (mask) {
            U bit=mask&-mask;
            for (U i=0;i<c.cases;i++) c.keys[c.cases+i]=c.keys[i]|bit;
            mask^=bit;c.cases*=2;
        }
        return true;
    }
    V substitute=nullptr;
    bool predicate(V pred,V table) {
        if (!pred || r.GetTypeKind(r.TypeOf(pred))!=8 ||
            (!table && r.GetIntTypeWidth(r.TypeOf(pred))!=1)) return false;
        V x=pred;
        U compare=0,mask=~0u;
        bool eq=false;
        if (!table && op(x)==Xor) {
            U one;
            if (!integer(arg(x,1),one) || one!=1) return false;
            eq=true;x=arg(x,0);
        }
        if (!table && op(x)==ICmp) {
            U kind=r.GetICmpPredicate(x);
            if ((kind!=32 && kind!=33) || !integer(arg(x,1),compare)) return false;
            eq^=kind==32;
            x=arg(x,0);
        } else if (op(x)==Trunc) {
            U width=r.GetIntTypeWidth(r.TypeOf(x));
            if (!width || width>32) return false;
            mask=~0u>>(32-width);x=arg(x,0);
        }
        if (table && op(x)==ZExt) x=arg(x,0);
        if (op(x)==And) {
            U bits;
            if (!integer(arg(x,1),bits)) return false;
            mask&=bits;x=arg(x,0);
        }
        if (table && op(x)==ZExt) x=arg(x,0);
        // Specialize a scalar condition uniform across the draw. Keep
        // spatial, vector and computed predicates on the original path.
        U floating=0;
        float threshold=0;
        if (!table && x==pred && op(x)==FCmp && r.fpPredicate) {
            auto rhs=arg(x,1);
            if (!rhs || !r.IsAConstantFP(rhs) || r.GetTypeKind(r.TypeOf(rhs))!=2) return false;
            int loss=0;
            threshold=float(r.ConstRealGetDouble(rhs,&loss));
            floating=r.fpPredicate(x);
            if (loss || !std::isfinite(threshold) || std::fpclassify(threshold)==FP_SUBNORMAL ||
                !(floating%8) || floating%8==7 || floating>=15) return false;
            x=arg(x,0);
        }
        if (op(x)!=Load || r.GetTypeKind(r.TypeOf(x))!=(floating ? 2:8) ||
            r.GetInstructionParent(x)!=r.GetFirstBasicBlock(fn)) return false;
        U bits=floating ? 32:r.GetIntTypeWidth(r.TypeOf(x));
        if (bits!=8 && bits!=16 && bits!=32) return false;
        V ptr=arg(x,0);
        if (!ptr || r.GetTypeKind(r.TypeOf(ptr))!=12 || r.GetPointerAddressSpace(r.TypeOf(ptr))!=2)
            return false;
        uint64_t offset=0;
        // Allow only constant, in-range structure/array paths in an
        // air.read constant buffer. Reject dynamic/pointer indirections.
        for (U depth=0;op(ptr)==GEP;depth++) {
            if (depth>=4 || r.GetNumOperands(ptr)>9) return false;
            V t=r.GetGEPSourceElementType(ptr);
            for (int k=1;k<r.GetNumOperands(ptr);k++) {
                U j;
                if (!integer(arg(ptr,k),j) || j>65535) return false;
                if (k>1 && r.GetTypeKind(t)==10) {
                    if (j>=r.CountStructElementTypes(t)) return false;
                    auto off=r.OffsetOfElement(layout,t,j);
                    if (off>65536) return false;
                    offset+=off;t=r.StructGetTypeAtIndex(t,j);
                } else {
                    if (k>1) {
                        if (r.GetTypeKind(t)!=11 && r.GetTypeKind(t)!=13) return false;
                        t=r.GetElementType(t);
                    }
                    auto size=r.ABISizeOfType(layout,t);
                    if (!size || size>65536) return false;
                    offset+=size*j;
                }
            }
            ptr=arg(ptr,0);
        }
        U slotID;
        if (!slot(ptr,"\"air.buffer\"",slotID) || meta(ptr).find("\"air.read\"")==std::string::npos ||
            offset+bits/8>65536) return false;
        Condition c{slotID,U(offset),bits/8,compare,mask,eq};
        c.floating=floating;
        c.threshold=threshold;
        if (table) {
            // LLVM 22 keeps case keys separate from successor operands.
            U n=r.GetNumSuccessors(table);
            if (n<2 || n>Condition::capacity+1) return false;
            c.masked=mask!=~0u;
            c.cases=n-1;
            for (U i=0;i<c.cases;i++)
                if (!integer(r.GetSwitchCaseValue(table,i+1),c.keys[i])) return false;
        }
        if (!table && !floating && flags(x,c)) {
            substitute=x;
        }
        cond=c;
        return true;
    }
    bool simplify(const char *name) {
        return optimize(name,"function(sccp,simplifycfg,early-cse,instsimplify,adce)");
    }
    // Link AIR stages by generated varying labels. Only bypass an
    // insertvalue on a single-use return chain, never a side-effecting
    // instruction. ADCE retains live writes and opaque calls for rejection.
    bool linkOutputs(const char *name,const std::vector<std::string> &live) {
        bool changed=false;
        for (V b=r.GetFirstBasicBlock(fn);b;b=r.GetNextBasicBlock(b)) {
            V ret=r.GetBasicBlockTerminator(b);
            if (op(ret)!=Ret) continue;
            V user=ret,unused[32]{};
            U n=0;
            for (V v=arg(ret,0);op(v)==SetField && n<32;v=arg(v,0)) {
                V u=r.GetFirstUse(v);
                if (!u || r.GetNextUse(u) || r.GetUser(u)!=user || r.GetNumIndices(v)!=1) break;
                U j=*r.GetIndices(v);
                if (j && j<=outputs.size() && !outputs[j-1].empty() &&
                    std::find(live.begin(),live.end(),outputs[j-1])==live.end()) unused[n++]=v;
                user=v;
            }
            while (n) {
                V v=unused[--n];
                r.ReplaceAllUsesWith(v,arg(v,0));
                changed=true;
            }
        }
        if (!changed) return true;
        pruned=true;
        return optimize(name,"function(adce,simplifycfg,instsimplify,adce,simplifycfg)");
    }
    bool control(const char *name,U arm,bool vertex,const std::vector<std::string> *live) {
        // As in air2ir3's specialization pass, eliminate unreachable edges
        // and their PHI incoming values before inspecting the live opcodes.
        if (!r.canFold) return r.CountBasicBlocks(fn)==1;
        if (r.CountBasicBlocks(fn)>64) {limit=true;return false;}
        unsigned count=0;
        for (V b=r.GetFirstBasicBlock(fn);b;b=r.GetNextBasicBlock(b))
            for (V v=r.GetFirstInstruction(b);v;v=r.GetNextInstruction(v)) {
                if (++count>2048) {limit=true;return false;}
                local|=op(v)==Local;
                hadSwitch|=op(v)==Switch;
                perPixel|=op(v)==FCmp;
                reduction(v);
                hadPhi|=op(v)==Phi;
                hadBranch|=op(v)==Br || op(v)==Switch;
                hadSelect|=op(v)==Select;
            }
        if (reduced && !simplify(name)) return false;
        if (!hadBranch && !hadSelect && !hadPhi) return !arm && cleanup(name) && (!live || linkOutputs(name,*live));
        for (U attempt=0;attempt<2;attempt++) {
            V entry=r.GetFirstBasicBlock(fn),test=nullptr,table=nullptr;
            for (V v=r.GetFirstInstruction(entry);v;v=r.GetNextInstruction(v)) {
                if (op(v)==Switch) {table=v;test=arg(v,0);break;}
                if (!test && (op(v)==Select || (op(v)==Br && r.GetNumOperands(v)==3)))
                    test=arg(v,0);
            }
            if (table && vertex) {
                V id=op(test)==ZExt ? arg(test,0):test;
                if (meta(id).find("\"air.vertex_id\"")!=std::string::npos &&
                    r.GetTypeKind(r.TypeOf(id))==8 && (r.GetIntTypeWidth(r.TypeOf(id))==16 ||
                    r.GetIntTypeWidth(r.TypeOf(id))==32)) {
                    cond.indexed=true;cond.cases=8;
                    if (arm>=cond.size()) return false;
                    r.ReplaceAllUsesWith(id,r.ConstInt(r.TypeOf(id),arm,0));
                    if (!simplify(name)) return false;
                    break;
                }
            }
            if (test && predicate(test,table)) {
                if (arm>=cond.size()) return false;
                V value=substitute ? substitute:test;
                r.ReplaceAllUsesWith(value,r.ConstInt(r.TypeOf(value),cond.cases ? cond.keys[arm]:arm,0));
                if (!simplify(name)) return false;
                break;
            }
            if (attempt || !simplify(name)) break;
        }
        if (arm && !cond.bytes && !cond.indexed) return false;
        if (!cleanup(name) || (live && !linkOutputs(name,*live)) || r.CountBasicBlocks(fn)!=1) return false;
        simplified=true;
        return true;
    }
    // Resolve finite vertex-id selectors to gathered inputs, never
    // evaluate an arbitrary shader or substitute a fragment coordinate.
    // The draw validates each actual id (including indexed baseVertex).
    bool indexExpr(V v,U id,U &out,U depth=0) {
        if (!v || depth>8 || !budget || r.GetTypeKind(r.TypeOf(v))!=8) return false;
        --budget;
        U bits=r.GetIntTypeWidth(r.TypeOf(v));
        if (!bits || bits>32) return false;
        if (integer(v,out)) return true;
        if (meta(v).find("\"air.vertex_id\"")!=std::string::npos &&
            (bits==16 || bits==32)) {out=id;return true;}
        U a,b;
        U k=op(v);
        if (k!=Trunc && k!=ZExt && k!=ICmp && k!=And && k!=Or && k!=Xor) return false;
        if (!indexExpr(arg(v,0),id,a,depth+1)) return false;
        if (k==Trunc || k==ZExt) {out=a&(~0u>>(32-bits));return true;}
        if (!indexExpr(arg(v,1),id,b,depth+1)) return false;
        if (k!=ICmp) {out=k==And ? a&b:k==Or ? a|b:a^b;return true;}
        switch (r.GetICmpPredicate(v)) {
        case 32:out=a==b;break;case 33:out=a!=b;break;
        case 34:out=a>b;break;case 35:out=a>=b;break;
        case 36:out=a<b;break;case 37:out=a<=b;break;
        default:return false;
        }
        return true;
    }
    bool fma(V v) {
        if (op(v)!=Call || r.GetNumOperands(v)!=4 || isHalf(v)) return false;
        U w=width(v);
        if (!w || w>4) return false;
        for (U i=0;i<3;i++) if (r.TypeOf(arg(v,i))!=r.TypeOf(v)) return false;
        auto name=symbol(r.GetCalledValue(v));
        auto type=w==1 ? std::string("f32"):"v"+std::to_string(w)+"f32";
        return name=="air.fma."+type || name=="llvm.fma."+type || name=="llvm.fmuladd."+type;
    }
    bool extendHalf(V v) {
        U w=width(v);
        if (!w || w>4 || isHalf(v)) return false;
        if (op(v)!=FPExt) {
            if (op(v)!=Call || r.GetNumOperands(v)!=2) return false;
            auto lanes=w==1 ? std::string{}:"v"+std::to_string(w);
            if (symbol(r.GetCalledValue(v))!="air.convert.f."+lanes+"f32.f."+lanes+"f16") return false;
        }
        return isHalf(arg(v,0)) && width(arg(v,0))==w;
    }
    // air2ir3 55865cc translator_calls.cpp: retain signedness and lane
    // count through conversion. Only a direct integer load is a binding.
    U integerCast(V v) {
        if (!r.canFold || (op(v)!=Call && op(v)!=UIToFP && op(v)!=SIToFP) ||
            !width(v) || width(v)>4 || isHalf(v) || op(arg(v,0))!=Load) return 0;
        V t=r.TypeOf(arg(v,0));
        U w=width(v);
        if (w>1) {
            if (r.GetTypeKind(t)!=13 || r.GetVectorSize(t)!=w) return 0;
            t=r.GetElementType(t);
        }
        if (r.GetTypeKind(t)!=8 || r.GetIntTypeWidth(t)!=32) return 0;
        if (op(v)!=Call) return op(v)==UIToFP ? 2:1;
        if (r.GetNumOperands(v)!=2) return 0;
        auto name=symbol(r.GetCalledValue(v));
        auto lanes=w==1 ? std::string{}:"v"+std::to_string(w);
        if (name=="air.convert.f."+lanes+"f32.s."+lanes+"i32") return 1;
        if (name=="air.convert.f."+lanes+"f32.u."+lanes+"i32") return 2;
        return 0;
    }
    bool sat(V v) {
        if (isHalf(v) || op(v)!=Call || r.GetNumOperands(v)!=2 || width(v)<1 ||
            width(v)>4 || r.TypeOf(v)!=r.TypeOf(arg(v,0))) return false;
        U w=width(v);
        auto type=w==1 ? std::string("f32"):"v"+std::to_string(w)+"f32";
        return symbol(r.GetCalledValue(v))=="air.fast_saturate."+type;
    }
    bool vectorClamp(V v) {
        U w=width(v);
        if (op(v)!=Call || w<2 || w>4 || isHalf(v) ||
            r.GetNumOperands(v)!=4 || symbol(r.GetCalledValue(v))!="air.fast_clamp.v"+std::to_string(w)+"f32" ||
            r.TypeOf(v)!=r.TypeOf(arg(v,0))) return false;
        for (U k:{1u,2u}) {
            V x=arg(v,k);
            if (width(x)!=w || !(r.IsAConstantAggregateZero(x) || r.IsAConstantVector(x) ||
                r.IsAConstantDataVector(x))) return false;
            for (U i=0;i<w;i++) if (leaf({x,i})!=number(float(k-1))) return false;
        }
        return true;
    }
    bool edge(V v) {
        // A UNORM store already has these two bounds. Permit only
        // terminal max(x,0) and min(x,1), never an arbitrary threshold.
        if (op(v)!=Call || isHalf(v) || r.GetNumOperands(v)!=3) return false;
        U w=width(v);
        if (!w || w>4 || r.TypeOf(v)!=r.TypeOf(arg(v,0)) || r.TypeOf(v)!=r.TypeOf(arg(v,1))) return false;
        auto type=w==1 ? std::string("f32"):"v"+std::to_string(w)+"f32";
        auto key=symbol(r.GetCalledValue(v));
        return key=="air.fast_fmax."+type || key=="air.fast_fmin."+type;
    }
    bool unpackColor(V v) {
        return call(v,"air.unpack.unorm4x8.v4f32") && width(v)==4 && op(arg(v,0))==Load &&
            r.GetTypeKind(r.TypeOf(arg(v,0)))==8 && r.canFold && r.GetIntTypeWidth(r.TypeOf(arg(v,0)))==32;
    }
    bool halfReturn(V v) {
        if (!v || (op(v)!=FPTrunc && !call(v,"air.convert.f.v4f16.f.v4f32"))) return false;
        V t=r.TypeOf(v);
        return r.GetTypeKind(t)==13 && r.GetVectorSize(t)==4 && r.GetTypeKind(r.GetElementType(t))==1 &&
               !isHalf(arg(v,0)) && width(arg(v,0))==4;
    }
    // Bitcode, function constants and the entry signature. The control flow
    // is still the original one. SurfaceTrace.h starts from here.
    bool open(const char *data,size_t n,const char *name,bool vertex,const Flags &flags={}) {
        if (!r.ready || !name || n<20 || n>512*1024 ||
            (memcmp(data,"BC\xc0\xde",4) && memcmp(data,"\xde\xc0\x17\x0b",4))) return false;
        ctx=r.ContextCreate();
        V buf=r.CreateMemoryBufferWithMemoryRangeCopy(data,n,"surface-air");
        char *error=nullptr;
        if (r.ParseIRInContext(ctx,buf,&m,&error)) {
            if (error) r.DisposeMessage(error);
            return false;
        }
        auto raw=r.PrintModuleToString(m);
        if (!raw) return false;
        std::string ir(raw); r.DisposeMessage(raw);
        if (ir.find(vertex ? "!air.vertex =" : "!air.fragment =")==std::string::npos ||
            ir.find("load volatile")!=std::string::npos || ir.find("load atomic")!=std::string::npos)
            return false;
        layout=r.GetModuleDataLayout(m);
        if (ir.find("!air.function_constants =")!=std::string::npos && !fold(ir,flags)) {
            missingFlag=true;
            return false;
        }
        fn=r.GetNamedFunction(m,name);
        if (!fn || !r.CountBasicBlocks(fn) || r.CountParams(fn)>args.size() ||
            ir.size()>2*1024*1024) return fail(Flow);
        // air2ir3 55865cc src/a8xx_sampler.c. Normalized and pixel-space
        // samplers need different UVs. The second word here is pixel-space
        // nearest with transparent border, not clamp-to-edge. Match the
        // global declaration itself, never a substring in debug metadata.
        pixelZero=ir.find("\n@__air_sampler_state = internal addrspace(2) constant [2 x i64] [i64 34901797601050624, i64 0]")!=std::string::npos;
        pixelLinear=ir.find("@__air_sampler_state = internal addrspace(2) constant [2 x i64] [i64 34901797601053257, i64 0]")!=std::string::npos;
        // air2ir3 a8xx_sampler.c, pixel coordinates, linear min/mag,
        // transparent black border. Match both sampler words.
        borderLinear=ir.find("\n@__air_sampler_state = internal addrspace(2) constant [2 x i64] [i64 34901797601053184, i64 0]")!=std::string::npos;
        // Follow the entry's signature, not incidental metadata order.
        // Predicated fields retain their LLVM aggregate indices even when
        // disabled. An unresolved output is never assumed to be inactive.
        auto record=[&](U id) {
            auto prefix="\n!"+std::to_string(id)+" = !{";
            size_t at=ir.find(prefix);
            if (at==ir.npos) return std::string{};
            at+=prefix.size();
            return ir.substr(at,ir.find('}',at)-at);
        };
        auto enabled=[&](const std::string &line) -> int {
            auto at=line.find("!\"air.function_constant\", !");
            if (at==line.npos) return 1;
            U id=0;
            if (sscanf(line.c_str()+at,"!\"air.function_constant\", !%u",&id)!=1) return -1;
            auto desc=record(id);
            for (auto &p:predicates)
                if (desc.starts_with("ptr addrspace(2) @"+p.first+", !\"bool\",")) return p.second;
            return -1;
        };
        const auto key="!{ptr @"+std::string(name)+", !";
        auto at=ir.find(key);
        U out=0,in=0;
        if (at==ir.npos || ir.find(key,at+1)!=ir.npos ||
            sscanf(ir.c_str()+at+key.size(),"%u, !%u}",&out,&in)!=2) return fail(Signature);
        // Only index 0 of a colour attachment. Never drop a live
        // secondary output, depth write, dual-source blend or sample mask.
        auto target=[&](const std::string &line) -> U {
            const std::string tag="!\"air.render_target\", ";
            auto pos=line.find(tag);
            if (pos==line.npos) return 8;
            auto slot=line.substr(pos+tag.size());
            for (U i=0;i<8;i++)
                if (slot.starts_with("i32 "+std::to_string(i)+", i32 0,")) return i;
            for (auto &a:attributes)
                if (slot.starts_with("ptr addrspace(2) @"+a.first+", i32 0,")) return a.second;
            return 8;
        };
        for (U inputs:{0u,1u}) {
            auto list=record(inputs ? in:out);
            U count=0;
            for (size_t pos=0;pos<list.size();) {
                U id=0;int n=0;
                if (sscanf(list.c_str()+pos,"!%u%n",&id,&n)!=1 || !n || count>=args.size())
                    return fail(Signature);
                pos+=n;
                if (pos!=list.size()) {
                    if (list.compare(pos,2,", ")) return fail(Signature);
                    pos+=2;
                }
                auto line=record(id);
                auto active=enabled(line);
                if (inputs) {
                    U index=0;
                    if (sscanf(line.c_str(),"i32 %u,",&index)!=1 || index!=count ||
                        index>=r.CountParams(fn)) return fail(Signature);
                    if (active==1) args[index]=line;
                    else if (!r.canFold) return fail(Signature);
                } else if (active<0) return fail(Signature);
                else if (vertex) {
                    if (!count) {
                        if (!active || !line.starts_with("!\"air.position\",")) return fail(Signature);
                        output=true;
                    } else {
                        bool varying=line.find("!\"air.vertex_output\",")!=line.npos;
                        if (active && !varying && line.find("!\"air.point_size\",")==line.npos)
                            return fail(Signature);
                        if (active && varying && label(line).empty()) return fail(Signature);
                        outputs.push_back(active && varying ? label(line):"");
                    }
                } else if (active) {
                    U rt=target(line);
                    if (rt<8 && (maskedTargets&(1u<<rt))) {++count;continue;}
                    if (rt>=3 || (colors&(1u<<rt))) {
                        // The high bits of the existing attachment mask
                        // distinguish a live second output from bad metadata.
                        signatureBit=rt>=8 ? (line.find("!\"air.depth")!=line.npos ? 25:24):
                                     rt ? 16+rt:27;
                        return fail(Signature);
                    }
                    colors|=1u<<rt;
                    colorIndex[rt]=count;
                    if (rt==mainTarget) output=true;
                }
                ++count;
            }
            if (inputs && count!=r.CountParams(fn)) return fail(Signature);
            if (!inputs) returns=count;
        }
        return true;
    }
    bool parse(const char *data,size_t n,const char *name,bool vertex,const Flags &flags={},U arm=0,
               const std::vector<std::string> *live=nullptr,const std::function<void()> &opened={}) {
        if (!open(data,n,name,vertex,flags)) return false;
        if (opened) opened();
        // Both draw entry points enforce instanceCount==1, baseInstance==0.
        if (vertex && r.canFold) for (U i=0;i<r.CountParams(fn);i++) {
            if (args[i].find("\"air.instance_id\"")==std::string::npos) continue;
            V id=r.GetParam(fn,i);
            if (r.GetTypeKind(r.TypeOf(id))!=8 || r.GetIntTypeWidth(r.TypeOf(id))>32) return fail(Signature);
            r.ReplaceAllUsesWith(id,r.ConstInt(r.TypeOf(id),0,0));
            if (!simplify(name)) return fail(Flow);
        }
        if (!control(name,arm,vertex,vertex ? live:nullptr)) return fail(Flow);
        // Some disabled arguments are referenced only in dead helper
        // paths. Recheck after specialization and output pruning.
        for (U i=0;i<r.CountParams(fn);i++)
            if (args[i].empty() && r.GetFirstUse(r.GetParam(fn,i))) {
                signatureBit=26;
                return fail(Signature);
            }
        V block=r.GetFirstBasicBlock(fn),term=r.GetBasicBlockTerminator(block);
        if (op(term)!=Ret || !(result=arg(term,0))) return false;
        unsigned count=0;
        for (V v=r.GetFirstInstruction(block);v;v=r.GetNextInstruction(v)) {
            if (++count>512) return fail(Opcode);
            rejectedOp=op(v);
            reason=rejectedOp==Local ? Stack:rejectedOp==Phi ? Merge:
                rejectedOp==Call ? Function:rejectedOp==Store ? Memory:
                rejectedOp>=30 && rejectedOp<=41 ? Cast:rejectedOp==Select ? Complex:
                (rejectedOp>=8 && rejectedOp<=25) || rejectedOp==66 ? Math:Other;
            switch(rejectedOp) {
                case Ret:case Add:case Sub:case Mul:case Load:case GEP:case ZExt:
                case Extract:case Insert:case Shuffle:case Field:case SetField: break;
                case Neg:
                    if (vertex || isHalf(v)) return fail(Opcode);
                    break;
                case FCmp:return fail(Flow);
                case ICmp:case Or:case And:case Xor:case Trunc:case Select:
                    if (!vertex || !r.canFold) return fail(Flow);
                    break;
                case FDiv:
                    if (!vertex && !isHalf(v) && width(v)==1 && leaf({arg(v,0),0})==number(1) &&
                        edge(arg(v,1))) break; // recheck the exact divisor in color()
                    return fail(Opcode);
                case UIToFP:case SIToFP:
                    if (integerCast(v)) break;
                    return fail(Opcode);
                case FPExt:case FPTrunc:case Call:
                    if (integerCast(v) || (!vertex && sat(v))) break;
                    if (fma(v)) break;
                    if (extendHalf(v) || unpackColor(v)) break;
                    if (dot(v)) break;
                    if (!vertex && (mix(v) || pixelRead(v) || pixelCoord(v) ||
                        builtin(v,"air.get_read_sampler",0) || sample(v) || edge(v) || vectorClamp(v) || unitClamp(v) || halfReturn(v) ||
                        scalarSaturate(v) || call(v,"air.fast_saturate.v4f32"))) break;
                    if (rejectedOp==Call) {
                        auto name=symbol(r.GetCalledValue(v));
                        callGroup=name.find("read_texture")!=name.npos ? 0:
                            name.find("gather")!=name.npos ? 1:
                            name.find("sample")!=name.npos ? 2:
                            name.find("convert")!=name.npos ? 4:
                            name.find("clamp")!=name.npos || name.find("saturate")!=name.npos ? 5:
                            name.find("f16")!=name.npos ? 6:
                            name.starts_with("air.") || name.starts_with("llvm.") ? 3:7;
                    }
                    return fail(Opcode);
                default:return fail(Opcode);
            }
        }
        if (!vertex && (returns>1 || r.GetTypeKind(r.TypeOf(result))==10)) {
            if (r.GetTypeKind(r.TypeOf(result))!=10 ||
                r.CountStructElementTypes(r.TypeOf(result))!=returns) return fail(Signature);
            for (U rt=0;rt<3;rt++) if (colors&(1u<<rt)) {
                V v=result;
                while (op(v)==SetField && r.GetNumIndices(v)==1 && *r.GetIndices(v)!=colorIndex[rt])
                    v=arg(v,0);
                if (op(v)!=SetField || r.GetNumIndices(v)!=1) return fail(Signature);
                colorValue[rt]=arg(v,1);
            }
            result=colorValue[0];
        } else if (!vertex) colorValue[0]=result;
        if (outputs.size()==1) vary=outputs[0];
        return output;
    }
    // Strip lane routing only. Any undefined lane, nonconstant subscript,
    // unsupported conversion or additional control flow rejects the PSO.
    bool unpack(Node &n) {
        for (int depth=0;depth<24;depth++) {
            if (!budget || !n.v || n.lane>=width(n.v)) return false;
            --budget;
            auto v=n.v;
            if (extendHalf(v)) {n.v=arg(v,0);continue;}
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
        if (op(v)==Select && r.canFold) {
            if (!r.IsConstant(arg(v,1)) || !r.IsConstant(arg(v,2))) return {};
            Ref yes=leaf({arg(v,1),n.lane}),no=leaf({arg(v,2),n.lane});
            if (yes.kind!=Number || no.kind!=Number) return {};
            Ref result{Table,0,0,8};
            for (U k=0;k<result.stride;k++) {
                U bit;
                if (!indexExpr(arg(v,0),k,bit) || bit>1) return {};
                result.table[k]=bit ? yes.number:no.number;
            }
            byID=true;
            return result;
        }
        Ref clamped;
        if (saturatedConstant(v,&clamped)) return clamped;
        if (r.IsAConstantAggregateZero(v)) return number(0);
        if (r.IsAConstantVector(v) || r.IsAConstantDataVector(v)) v=r.GetAggregateElement(v,n.lane);
        if (!v) return {};
        if (r.IsAConstantFP(v)) {
            int loss=0;float f=float(r.ConstRealGetDouble(v,&loss));
            if (!loss && std::isfinite(f)) return number(f);
            return {};
        }
        U id;
        if (!isHalf(v) && slot(v,"\"air.vertex_input\"",id)) return {Attr,id,n.lane*4,0};
        if (meta(v).find("\"air.fragment_input\"")!=std::string::npos)
            return {Interpolated,0,n.lane,0};
        U bytes=isHalf(v) ? 2:4;
        U kind=integerCast(v);
        if (kind) v=arg(v,0);
        else if (unpackColor(v)) {v=arg(v,0);bytes=1;}
        if (op(v)!=Load) return {};
        V base=arg(v,0);
        uint64_t off=n.lane*bytes,step=0;
        if (op(base)==GEP && r.canFold && r.GetNumOperands(base)==3 &&
            r.IsAGlobalVariable(arg(base,0)) && r.IsGlobalConstant(arg(base,0))) {
            // A common fullscreen triangle/quad uses a constant floatN
            // table indexed by vertex_id. Copy only proven finite values.
            if (bytes!=4 || kind) return {};
            V g=arg(base,0),t=r.GlobalGetValueType(g),idx=arg(base,2);
            U zero;
            if (op(idx)==ZExt) idx=arg(idx,0);
            if (r.GetGEPSourceElementType(base)!=t || r.GetTypeKind(t)!=11 ||
                !integer(arg(base,1),zero) || zero ||
                meta(idx).find("\"air.vertex_id\"")==std::string::npos ||
                r.GetElementType(t)!=r.TypeOf(v) || r.GetArrayLength2(t)>8) return {};
            V init=r.GetInitializer(g);
            if (!init) return {};
            Ref item{Table,0,n.lane,U(r.GetArrayLength2(t))};
            for (U i=0;i<item.stride;i++) {
                V element=r.GetAggregateElement(init,i);
                if (!element || r.IsUndef(element) || r.IsPoison(element)) return {};
                auto val=leaf({element,n.lane});
                if (val.kind!=Number) return {};
                item.table[i]=val.number;
            }
            return item;
        }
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
        if (!slot(base,"\"air.buffer\"",id) || off>65536-bytes || off%bytes) return {};
        Ref ref{Buffer,id,U(off),U(step)};
        ref.bytes=bytes;ref.integerKind=kind;return ref;
    }
    // Factor a position component into a row of the 4x4 vertex transform.
    // Each term is a vertex scalar times a constant/uniform scalar.
    bool position(Plan &p,U row,Node n,unsigned depth=0) {
        if (depth>8 || !unpack(n)) return false;
        if (op(n.v)==Add)
            return position(p,row,{arg(n.v,0),n.lane},depth+1) && position(p,row,{arg(n.v,1),n.lane},depth+1);
        Ref x{},factor=number(1);
        bool fused=fma(n.v);
        if (fused && !position(p,row,{arg(n.v,2),n.lane},depth+1)) return false;
        if (fused || op(n.v)==Mul) {
            x=leaf({arg(n.v,0),n.lane});factor=leaf({arg(n.v,1),n.lane});
            // AIR often promotes a 2D position to xy01 before a 4x4
            // transform. The constant w multiplies the translation column.
            if (x.uniform() && factor.uniform()) {
                if (factor==number(0) || x==number(0)) return true;
                if (factor.kind==Number) std::swap(x,factor);
                if (x.kind!=Number) return false;
            } else {
                if (x.uniform()) std::swap(x,factor);
                if (!x.dynamic() || !factor.uniform()) return false;
            }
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
    bool vertex(Plan &p,const Module *fragment=nullptr) {
        V pos=result,vals=nullptr;
        if (op(pos)==SetField) {
            const U count=r.CountStructElementTypes(r.TypeOf(result));
            if (!count || count>32 || outputs.size()+1!=count) return false;
            V part[32]{};
            while (op(pos)==SetField) {
                if (r.GetNumIndices(pos)!=1) return false;
                U j=*r.GetIndices(pos);
                if (j>=count || part[j]) return false;
                part[j]=arg(pos,1);
                pos=arg(pos,0);
            }
            pos=part[0];
            if (!pos) return false;
            if (count==2 && !fragment && !vary.empty()) {
                if (!part[1]) return false;
                vals=part[1];
            } else {
                // Only one live interpolant can be represented. Extra
                // declared, unwritten outputs may be absent in insertvalue.
                if (!r.canFold || (!fragment && count!=1)) return false;
                for (U i=0;fragment && i<r.CountParams(fragment->fn);i++) {
                    const auto &a=fragment->args[i];
                    if (a.find("!\"air.fragment_input\"")==std::string::npos ||
                        !r.GetFirstUse(r.GetParam(fragment->fn,i))) continue;
                    if (vals) return false;
                    vary=label(a);
                    if (vary.empty()) return false;
                    for (U j=1;j<count;j++) if (outputs[j-1]==vary) {
                        if (vals || !part[j]) return false;
                        vals=part[j];
                    }
                    if (!vals) return false;
                }
            }
        }
        if (width(pos)!=4 || isHalf(pos)) return false;
        if (cond.indexed) {
            // All ID variants feed exactly the same identity transform.
            // Vary the gathered binding only, never the fragment program.
            p.inputs=4;
            for (U i=0;i<4;i++) {
                p.v[i]=leaf({pos,i});
                if (!p.v[i].uniform() && !p.v[i].dynamic()) return false;
                p.matrix[i][i]=number(1);
            }
        } else for (U i=0;i<4;i++) if (!position(p,i,{pos,i})) return false;
        if (!p.inputs) return false;
        p.varying=vary;
        p.flatHalf=isHalf(vals);
        p.lanes=width(vals);
        if (p.lanes>4 || (vals && (!p.lanes || vary.empty()))) return false;
        for (U i=0;i<p.lanes;i++) {
            Ref a=leaf({vals,i});
            if (!(a.dynamic() || a.uniform())) return false;
            p.vary[i]=a;
        }
        return true;
    }
    bool sampler(V v,U &id) {
        if (slot(v,"\"air.sampler\"",id)) return true;
        size_t n=0;auto *name=r.GetValueName2(v,&n);
        if (unsigned(pixelLinear)+pixelZero+borderLinear!=1 ||
            !name || std::string(name,n)!="__air_sampler_state") return false;
        id=borderLinear ? 33:pixelLinear ? 31:32;
        return true;
    }
    bool varyingInput(const Plan &p,V v) {
        auto a=meta(v);
        return p.flatHalf==isHalf(v) && p.lanes==width(v) && !p.varying.empty() && label(a)==p.varying &&
            a.find("\"air.center\"")!=std::string::npos && a.find("\"air.perspective\"")!=std::string::npos;
    }
    bool uv(const Plan &p,V v) {
        if (width(v)!=2 || p.lanes<2) return false;
        // Some AIR programs carry xy in a float4 varying. Prove the
        // swizzle instead of treating any pair of coordinates as xy.
        for (U i=0;i<2;i++) {
            Node n{v,i};
            if (!unpack(n) || n.lane!=i || !varyingInput(p,n.v)) return false;
        }
        return true;
    }
    // Each color lane can have a different multiply/add chain. Preserve
    // step order, reject nonlinear expressions and incompatible varyings.
    bool color(Plan &p,U lane,Node n,U &steps,U &basis,unsigned depth=0) {
        if (depth>5 || !unpack(n)) return false;
        const U opcode=op(n.v);
        if (opcode==Call && dot(n.v)) {
            // Constant unit-vector projections only. Do not turn general
            // cross-channel matrices into independent channel operations.
            for (U side=0;side<2;side++) {
                U index=4;
                bool unit=true;
                for (U k=0;k<width(arg(n.v,side));k++) {
                    auto x=leaf({arg(n.v,side),k});
                    if (x==number(0)) continue;
                    if (index!=4 || !(x==number(1))) {unit=false;break;}
                    index=k;
                }
                if (unit && index<4) return color(p,lane,{arg(n.v,1-side),index},steps,basis,depth+1);
            }
            return false;
        }
        if (opcode==Call && mix(n.v)) {
            // mix(0,1,t), or mix(0,x,t) with a uniform scale. Only
            // remove operations whose two endpoints are proven.
            auto a=leaf({arg(n.v,0),n.lane}),b=leaf({arg(n.v,1),n.lane});
            if (a.kind==Number && b.kind==Number && a.number!=0) {
                // mix(a,b,t) = a+(b-a)*t. Only fold the constant
                // subtraction when the result is exactly representable.
                float span=b.number-a.number;
                if (!std::isfinite(span) || double(span)!=double(b.number)-a.number ||
                    !color(p,lane,{arg(n.v,2),n.lane},steps,basis,depth+1) || steps>=4) return false;
                p.mul[steps][lane]=number(span);
                p.add[steps++][lane]=a;
                arithmetic=true;
                return true;
            }
            if (!(a==number(0))) return false;
            auto t=leaf({arg(n.v,2),n.lane});
            U k=b.uniform() ? 2:1;
            auto m=k==2 ? b:t;
            if (!m.uniform() || !color(p,lane,{arg(n.v,k),n.lane},steps,basis,depth+1) || steps>=4) return false;
            p.mul[steps++][lane]=m;arithmetic=true;
            return true;
        }
        if (opcode==Neg) {
            if (!color(p,lane,{arg(n.v,0),n.lane},steps,basis,depth+1) || steps>=4) return false;
            p.mul[steps++][lane]=number(-1);arithmetic=true;
            return true;
        }
        // The existing IR3 fragment program supports an optional
        // saturate after each affine step. Keep the exact step and
        // require agreement across all live channels below.
        if (opcode==Call && !isHalf(n.v) && ((sat(n.v) && width(n.v)>1) || vectorClamp(n.v))) {
            if (!color(p,lane,{arg(n.v,0),n.lane},steps,basis,depth+1)) return false;
            if (!steps) steps=1;
            p.satMask[steps-1]|=1u<<lane;
            return true;
        }
        if (opcode==Call && !depth && edge(n.v)) {
            V v=n.v;
            // A power-of-two ceiling on an unblended UNORM store.
            // Preserve the final lower bound and omit no intermediate
            // rounding on FP16, packed or blended destinations.
            if (symbol(r.GetCalledValue(v)).starts_with("air.fast_fmin.")) {
                for (unsigned side=0;side<2;side++) {
                    auto bound=leaf({arg(v,side),n.lane});
                    if (bound.kind!=Number || (bound.number!=.5f && bound.number!=.25f)) continue;
                    if (!color(p,lane,{arg(v,1-side),n.lane},steps,basis,depth+1) || steps>2) return false;
                    p.mul[steps][lane]=number(1.f/bound.number);
                    p.satMask[steps++]|=1u<<lane;
                    p.mul[steps++][lane]=bound;
                    p.clampOutput=true;arithmetic=true;
                    return true;
                }
            }
            for (U k=0;k<2 && edge(v);k++) {
                auto bias=number(symbol(r.GetCalledValue(v)).starts_with("air.fast_fmax.") ? 0:1);
                if (leaf({arg(v,1),n.lane})==bias) v=arg(v,0);
                else if (leaf({arg(v,0),n.lane})==bias) v=arg(v,1);
                else return false;
            }
            p.clampOutput=true;arithmetic=true;
            return color(p,lane,{v,n.lane},steps,basis,depth+1);
        }
        if (fma(n.v)) {
            Node x{arg(n.v,0),n.lane},y{arg(n.v,1),n.lane};
            Ref a=leaf({arg(n.v,2),n.lane}),m=leaf(y);
            if (!m.uniform()) {std::swap(x,y);m=leaf(y);}
            if (!m.uniform() || !a.uniform() || !color(p,lane,x,steps,basis,depth+1) || steps>=4) return false;
            p.mul[steps][lane]=m;p.add[steps++][lane]=a;
            arithmetic=true;
            return true;
        }
        if (opcode==Sub && !isHalf(n.v)) {
            Node x{arg(n.v,0),n.lane},y{arg(n.v,1),n.lane};
            auto bias=leaf(y);
            bool reverse=!bias.uniform();
            if (reverse) {std::swap(x,y);bias=leaf(y);}
            if (!bias.uniform() || !color(p,lane,x,steps,basis,depth+1) || steps>=4) return false;
            if (reverse) p.mul[steps][lane]=number(-1);
            else bias.negative=true;
            p.add[steps++][lane]=bias;
            arithmetic=true;
            return true;
        }
        if (opcode==Mul && !isHalf(n.v)) {
            // SkyLight scales an SDR sample by 1/max(1,R,G,B). This
            // factor is exactly one only for bounded source texels.
            // Match the complete tree and the very same sample result.
            for (U side=0;side<2;side++) {
                Node factor{arg(n.v,side),n.lane},src{arg(n.v,1-side),n.lane};
                if (!unpack(factor) || op(factor.v)!=FDiv || !unpack(src) ||
                    op(src.v)!=Field || src.lane!=lane || !sample(arg(src.v,0))) continue;
                U terms=0;
                if (!boundedMax({arg(factor.v,1),0},src.v,terms,0) || !(terms&16)) continue;
                // Only a complete 1/max(1,R,G,B) with unscaled alpha
                // has the exact wide-source implementation in Layer.metal.
                if (terms==23 && lane<3 && !depth) p.sdrMask|=1u<<lane;
                else p.requiresUnorm=true;
                return color(p,lane,src,steps,basis,depth+1);
            }
        }
        if (opcode==Mul || opcode==Add) {
            if (isHalf(n.v)) return false; // no intermediate rounding in the fixed shader
            Node x{arg(n.v,0),n.lane},y{arg(n.v,1),n.lane};
            auto f=leaf(y);
            if (!f.uniform()) {std::swap(x,y);f=leaf(y);}
            if (!f.uniform() || !color(p,lane,x,steps,basis,depth+1) || steps>=4) return false;
            (opcode==Mul ? p.mul:p.add)[steps++][lane]=f;
            return true;
        }
        if (opcode==Call && !depth && scalarSaturate(n.v) &&
            width(n.v)==1 && !saturatedConstant(n.v)) {
            // A terminal clamp is already performed on an unblended
            // UNORM store. It cannot be moved across a blend or a multiply.
            p.clampOutput=true;
            return color(p,lane,{arg(n.v,0),0},steps,basis,depth+1);
        }
        if (opcode==Call && unitClamp(n.v)) {
            // Only samples from a checked UNORM texture are already in [0,1].
            // Do not discard a clamp on a computed or interpolated value.
            if (!color(p,lane,{arg(n.v,0),0},steps,basis,depth+1)) return false;
            p.requiresUnorm=true;
            return !steps && basis==Sample;
        }
        if (opcode==Field && r.GetNumIndices(n.v)==1 && *r.GetIndices(n.v)==0) {
            V call=arg(n.v,0);
            U tex=0,samp=0;
            bool read=pixelRead(call);
            if (!read && !sample(call)) return false;
            // A scalar shadow mask may return (0,0,0,sample.r).
            // Require three proven zero lanes. No other consumer may
            // share the remapped input, even in a multi-sample expression.
            if (lane!=n.lane) {
                if (lane!=3 || n.lane || depth || basis || steps || p.sampled || read ||
                    isHalf(n.v) || p.steps!=1) return false;
                for (U k=0;k<3;k++) if (p.mul[0][k]!=number(0) || p.add[0][k]!=number(0)) return false;
                p.redAlpha=true;
            }
            if (!slot(arg(call,0),"\"air.texture\"",tex) || basis==Interpolated) return false;
            if (!read && (!sample(call) || !uv(p,arg(call,2)) || !sampler(arg(call,1),samp))) return false;
            if (p.sampled && (read!=p.readPixel || tex!=p.texture || samp!=p.sampler ||
                              isHalf(n.v)!=p.halfSample)) return false;
            p.readPixel=read;p.halfSample=isHalf(n.v);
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
    bool boundedMax(Node n,V sampleValue,U &terms,U depth) {
        if (depth>4 || !unpack(n)) return false;
        if (n.v==sampleValue) {
            if (n.lane>=4) return false;
            terms|=1u<<n.lane;
            return true;
        }
        if (!edge(n.v) || !builtin(n.v,"air.fast_fmax.f32",2)) {
            if (!(leaf(n)==number(1))) return false;
            terms|=16;return true;
        }
        return boundedMax({arg(n.v,0),0},sampleValue,terms,depth+1) &&
               boundedMax({arg(n.v,1),0},sampleValue,terms,depth+1);
    }
    // Fold a linear RGB basis change into the six gathered vertex
    // values. Perspective interpolation commutes with a linear map.
    // Bias and UNORM conversion stay in the fragment program.
    bool projection(Plan &p,V value,U lanes) {
        if (p.lanes!=4 || p.flatHalf || p.halfStore || p.saturate ||
            lanes>2 || !lanes || isHalf(value)) return false;
        Ref rows[2][4]{};
        for (U lane=0;lane<lanes;lane++) {
            Node n{value,lane};
            if (!unpack(n) || !dot(n.v) || width(arg(n.v,0))!=4) return false;
            V rgb=arg(n.v,0),row=arg(n.v,1);
            if (op(rgb)!=Insert) std::swap(rgb,row);
            if (op(rgb)!=Insert || !varyingInput(p,arg(rgb,0)) ||
                !(leaf({rgb,3})==number(1))) return false;
            for (U c=0;c<4;c++) {
                if (c<3) {
                    Node x{rgb,c};
                    if (!unpack(x) || x.v!=arg(rgb,0) || x.lane!=c) return false;
                }
                auto ref=leaf({row,c});
                if (!ref.uniform()) return false;
                rows[lane][c]=ref;
            }
        }
        for (U i=0;i<lanes;i++) {
            for (U j=0;j<3;j++) p.project[i][j]=rows[i][j];
            p.add[0][i]=rows[i][3];
        }
        p.rows=lanes;p.steps=1;arithmetic=true;return true;
    }
    bool fragment(Plan &p,U channels=4,U slot=0) {
        V value=slot<3 ? colorValue[slot]:nullptr;
        if (!value) return false;
        if (halfReturn(value)) {
            p.halfStore=true;value=arg(value,0);
        }
        if (sat(value) || vectorClamp(value)) {
            p.saturate=true;value=arg(value,0);
        }
        U lanes=width(value);
        if (lanes<channels || lanes>4) return false;
        if (channels==lanes && lanes<=2 && projection(p,value,lanes)) return true;
        // Short returns are used only for unblended R8/RG8 targets.
        U basis=0;
        for (U i=0;i<lanes;i++) {
            U k=0;
            if (!color(p,i,{value,i},k,basis)) return false;
            if (k>p.steps) p.steps=k;
        }
        for (U j=0;j<p.steps;j++) if (p.satMask[j] && p.satMask[j]!=(1u<<lanes)-1)
            return false;
        if (p.sdrMask && p.sdrMask!=7) p.requiresUnorm=true;
        if (p.halfSample && (p.steps || p.saturate || p.clampOutput || lanes!=4)) return false;
        if (p.saturate && !p.steps) p.steps=1;
        return true;
    }
};
} // namespace surface29::air
