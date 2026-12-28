// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. Trace a specialized AIR function with the uniforms of one
// draw. Everything a buffer decides is evaluated here, on the CPU. Only the
// arithmetic that differs per pixel is left, and Program.metal executes it.
//
// The control flow follows air2ir3 55865cc (translator, fc_ctor_eval.cpp).
// Its output is native ir3. Ours is a bounded list of vector operations for
// one reviewed GPU program, because the kernel accepts data, never code.
#pragma once
#include "SurfaceAIR.h"
#include <bit>
#include <map>
#include <unordered_map>

namespace surface29::trace {
using air::U;
using air::V;

// Extra entry points of the LLVM C interface. Missing ones only disable tracing.
#define TRACE_API(X) \
 X(U,CountIncoming,(V)) X(V,GetIncomingValue,(V,U)) X(V,GetIncomingBlock,(V,U)) X(V,GetSuccessor,(V,U)) \
 X(int,GetVolatile,(V))
struct Extra {
#define TRACE_DECL(t,n,a) t (*n)a=nullptr;
    TRACE_API(TRACE_DECL)
#undef TRACE_DECL
    bool ready=false;
    explicit Extra(void *lib) {
        if (!lib) return;
#define TRACE_SYM(t,n,a) n=reinterpret_cast<decltype(n)>(dlsym(lib,"LLVM" #n)); if (!n) return;
        TRACE_API(TRACE_SYM)
#undef TRACE_SYM
        ready=true;
    }
};
#undef TRACE_API

enum class Type:uint8_t {None,Half,Float,Int,Ptr};
struct Lane {Type type=Type::None;uint8_t bits=0;U offset=0;};
constexpr U none=~0u;

// Stage inputs. Fragment inputs keep AIR's own varying label.
struct Input {
    enum Kind:uint8_t {Off,Position,Varying,Buffer,Texture,Sampler,Pixel,Attribute,VertexID,Instance,Unsupported};
    Kind kind=Off;
    U slot=0,base=0,lanes=0;
    bool flatW=false;           // interpolated without perspective
    std::string label;
};
struct Object {
    enum Kind:uint8_t {Buffer,Texture,Sampler,Constexpr,Local,Table};
    Kind kind;
    U slot=0;
    uint64_t word=0;            // constexpr sampler
    std::vector<uint8_t> bytes; // constant table, or the size of a local
    bool operator==(const Object &) const=default;
};

// Register machine for one stage. No LLVM object outlives compile().
enum class Do:uint8_t {
    Copy,Pick,Place,Math,Compare,Choose,Convert,Load,Store,Address,Local,
    Call,Builtin,Jump,Branch,Switch,Return,Stop
};
struct Step {
    Do what=Do::Stop;
    uint8_t type=0,sub=0;
    uint16_t n=0;
    U dst=0,a=0,b=0,c=0,extra=0;
};
enum class Fn:uint8_t {
    Sample,Read,Discard,ToFloat,ToInt,Fma,Saturate,Clamp,Min,Max,Abs,Sqrt,Rsqrt,Pow,Exp2,Exp,Log2,Log,
    Floor,Ceil,Trunc,Round,Fract,Mix,Dot,Fwidth,Dx,Dy,Any,All,Sign,Width,Height,ReadSampler,
    Min3,Max3,Null,Skip,Count
};
struct Join {U dst,n;std::vector<std::pair<U,U>> from;};
struct Block {U first=0,last=0,join=none;std::vector<Join> phis;std::vector<U> next;};
struct Function {std::vector<Block> blocks;std::vector<std::pair<U,U>> params;}; // register, lanes
struct Constant {Type type;uint8_t bits;int64_t i;float f;U object;};

struct Stage {
    std::vector<Step> steps;
    std::vector<Function> functions;
    std::vector<U> pool;                    // operand lists
    std::vector<Lane> lanes;                // per register
    std::vector<std::pair<U,Constant>> constants;
    std::vector<Object> objects;
    std::vector<Input> inputs;
    std::vector<std::pair<std::string,U>> outputs; // vertex: label, first lane
    U result=0,results=0,color=none;
    std::vector<std::string> refused;       // what a Stop step stands for
    std::string why;
};

// Follow one AIR module and flatten it. Unsupported constructs only fail the
// draw that reaches them, so a dead arm of a uniform branch costs nothing.
class Compiler {
    air::Reader &r;
    const Extra &x;
    air::Module &m;
    Stage &s;
    std::map<V,U> value;            // first register
    std::map<V,std::vector<Lane>> shapes;
    std::map<V,U> function,block;
    std::vector<V> queue;
    bool fail(std::string why) {if (s.why.empty()) s.why=std::move(why);return false;}
    U alloc(const std::vector<Lane> &shape) {
        U at=U(s.lanes.size());
        s.lanes.insert(s.lanes.end(),shape.begin(),shape.end());
        return at;
    }
    bool flatten(V type,U base,std::vector<Lane> &out) {
        switch (r.GetTypeKind(type)) {
            case 0:return true;
            case 1:out.push_back({Type::Half,16,base});break;
            case 2:out.push_back({Type::Float,32,base});break;
            case 8: {
                U n=r.GetIntTypeWidth(type);
                if (n>64) return false;
                out.push_back({Type::Int,uint8_t(n),base});break;
            }
            case 10:
                for (U i=0;i<r.CountStructElementTypes(type);i++)
                    if (!flatten(r.StructGetTypeAtIndex(type,i),base+U(r.OffsetOfElement(m.layout,type,i)),out)) return false;
                return true;
            case 11: {
                V e=r.GetElementType(type);
                uint64_t n=r.GetArrayLength2(type),size=r.ABISizeOfType(m.layout,e);
                if (n>4096) return false;
                for (U i=0;i<n;i++) if (!flatten(e,base+U(i*size),out)) return false;
                return true;
            }
            case 12:out.push_back({Type::Ptr,64,base});break;
            case 13: {
                V e=r.GetElementType(type);
                U n=r.GetVectorSize(type),kind=r.GetTypeKind(e);
                U size=kind==1 ? 2:kind==2 ? 4:kind==8 ? (r.GetIntTypeWidth(e)+7)/8:8;
                for (U i=0;i<n;i++) if (!flatten(e,base+i*size,out)) return false;
                return true;
            }
            default:return false;
        }
        return out.size()<=4096;
    }
    const std::vector<Lane> &shape(V type) {
        auto it=shapes.find(type);
        if (it!=shapes.end()) return it->second;
        std::vector<Lane> out;
        if (!flatten(type,0,out)) {fail("type");out.clear();}
        return shapes.emplace(type,std::move(out)).first->second;
    }
    U object(Object o) {
        for (U i=0;i<s.objects.size();i++) if (s.objects[i]==o) return i;
        s.objects.push_back(std::move(o));
        return U(s.objects.size()-1);
    }
    // Constant data of a table, written at its LLVM layout.
    bool bytes(V c,V type,uint8_t *out,U limit) {
        U kind=r.GetTypeKind(type);
        if (r.IsUndef(c) || r.IsAConstantAggregateZero(c)) return true;
        auto put=[&](const void *p,U n) {if (n>limit) return false;memcpy(out,p,n);return true;};
        if (kind==1) {int l;_Float16 h=_Float16(r.ConstRealGetDouble(c,&l));return put(&h,2);}
        if (kind==2) {int l;float f=float(r.ConstRealGetDouble(c,&l));return put(&f,4);}
        if (kind==8) {
            uint64_t i=r.ConstIntGetZExtValue(c);
            return put(&i,(r.GetIntTypeWidth(type)+7)/8);
        }
        if (kind!=10 && kind!=11 && kind!=13) return false;
        U n=kind==10 ? r.CountStructElementTypes(type):kind==11 ? U(r.GetArrayLength2(type)):r.GetVectorSize(type);
        for (U i=0;i<n;i++) {
            V e=kind==10 ? r.StructGetTypeAtIndex(type,i):r.GetElementType(type);
            uint64_t at=kind==10 ? r.OffsetOfElement(m.layout,type,i):i*(kind==11 ? r.ABISizeOfType(m.layout,e):
                        r.StoreSizeOfType(m.layout,e));
            V k=r.GetAggregateElement(c,i);
            if (!k || at>limit || !bytes(k,e,out+at,limit-U(at))) return false;
        }
        return true;
    }
    bool pointer(V c,Constant &k) {
        if (!r.IsAGlobalVariable(c)) return false;
        size_t n=0;const char *p=r.GetValueName2(c,&n);
        std::string name(p ? p:"",n);
        V init=r.GetInitializer(c);
        if (!init || !r.IsGlobalConstant(c)) return false;
        Object o{Object::Table};
        if (name.starts_with("__air_sampler_state")) {
            V a=r.GetAggregateElement(init,0),b=r.GetAggregateElement(init,1);
            if (!a || !b || r.ConstIntGetZExtValue(b)) return false;
            o.kind=Object::Constexpr;o.word=r.ConstIntGetZExtValue(a);
        } else {
            V type=r.GlobalGetValueType(c);
            uint64_t size=r.ABISizeOfType(m.layout,type);
            if (!size || size>65536) return false;
            o.bytes.resize(size);
            if (!bytes(init,type,o.bytes.data(),U(size))) return false;
        }
        k={Type::Ptr,64,0,0,object(std::move(o))};
        return true;
    }
    bool constant(V c,V type,U at) {
        const auto &lanes=shape(type);
        if (lanes.empty()) return false;
        if (r.IsUndef(c)) return true; // registers start undefined
        if (r.IsAConstantAggregateZero(c)) {
            for (U i=0;i<lanes.size();i++) s.constants.push_back({at+i,{lanes[i].type,lanes[i].bits,0,0,none}});
            return true;
        }
        Constant k{lanes[0].type,lanes[0].bits,0,0,none};
        int loses=0;
        if (r.IsAConstantFP(c)) k.f=float(r.ConstRealGetDouble(c,&loses));
        else if (r.IsAConstantInt(c)) k.i=int64_t(r.ConstIntGetZExtValue(c));
        else if (lanes[0].type==Type::Ptr && lanes.size()==1) {
            if (!pointer(c,k)) return true; // reaching it fails the draw
        } else {
            U kind=r.GetTypeKind(type);
            U n=kind==10 ? r.CountStructElementTypes(type):kind==11 ? U(r.GetArrayLength2(type)):
                kind==13 ? r.GetVectorSize(type):0;
            if (!n) return false;
            for (U i=0;i<n;i++) {
                V e=r.GetAggregateElement(c,i);
                if (!e || !constant(e,r.TypeOf(e),at)) return false;
                at+=U(shape(r.TypeOf(e)).size());
            }
            return true;
        }
        s.constants.push_back({at,k});
        return true;
    }
    U reg(V v) {
        auto it=value.find(v);
        if (it!=value.end()) return it->second;
        V type=r.TypeOf(v);
        U at=alloc(shape(type));
        value.emplace(v,at);
        // Instructions and parameters are filled in when they execute.
        if (!r.IsAInstruction(v) && !parameter.count(v) && !constant(v,type,at)) fail("constant");
        return at;
    }
    std::map<V,U> parameter;
    U list(const std::vector<U> &v) {
        U at=U(s.pool.size());
        s.pool.insert(s.pool.end(),v.begin(),v.end());
        return at;
    }
    U lanesOf(V v) {return U(shape(r.TypeOf(v)).size());}
    U element(V type,const U *idx,U n) { // flat lane of an aggregate index path
        U at=0;
        for (U i=0;i<n;i++) {
            U kind=r.GetTypeKind(type);
            for (U j=0;j<idx[i];j++) at+=U(shape(kind==10 ? r.StructGetTypeAtIndex(type,j):r.GetElementType(type)).size());
            type=kind==10 ? r.StructGetTypeAtIndex(type,idx[i]):r.GetElementType(type);
        }
        return at;
    }
    static bool builtin(std::string name,Fn &fn,U &sign) {
        static const std::map<std::string,Fn> known={
            {"sample_texture_2d",Fn::Sample},{"read_texture_2d",Fn::Read},{"discard_fragment",Fn::Discard},
            {"fma",Fn::Fma},{"saturate",Fn::Saturate},{"clamp",Fn::Clamp},{"fmin",Fn::Min},{"fmax",Fn::Max},
            {"fabs",Fn::Abs},{"sqrt",Fn::Sqrt},{"rsqrt",Fn::Rsqrt},{"pow",Fn::Pow},{"powr",Fn::Pow},
            {"exp2",Fn::Exp2},{"exp",Fn::Exp},{"log2",Fn::Log2},{"log",Fn::Log},{"floor",Fn::Floor},{"ceil",Fn::Ceil},
            {"trunc",Fn::Trunc},{"rint",Fn::Round},{"fract",Fn::Fract},{"mix",Fn::Mix},{"dot",Fn::Dot},
            {"fwidth",Fn::Fwidth},{"dfdx",Fn::Dx},{"dfdy",Fn::Dy},{"any",Fn::Any},{"all",Fn::All},{"sign",Fn::Sign},
            {"get_width_texture_2d",Fn::Width},{"get_height_texture_2d",Fn::Height},{"get_read_sampler",Fn::ReadSampler},
            {"fmin3",Fn::Min3},{"fmax3",Fn::Max3}};
        if (name.starts_with("llvm.lifetime.") || name.starts_with("llvm.assume") ||
            name.starts_with("llvm.experimental.noalias") || name.starts_with("llvm.dbg.")) {fn=Fn::Skip;return true;}
        if (!name.starts_with("air.")) return false;
        name.erase(0,4);
        if (name.starts_with("convert.")) {
            // air.convert.<f|s|u>.<to>.<f|s|u>.<from>. Only the name tells a
            // signed integer. Rounding and saturating forms have more parts.
            std::vector<std::string> part;
            for (size_t at=8;at!=name.npos+1;) {
                const size_t dot=name.find('.',at);
                part.push_back(name.substr(at,dot==name.npos ? dot:dot-at));
                at=dot==name.npos ? name.npos+1:dot+1;
            }
            auto kind=[&](U i) {return part[i]=="f" || part[i]=="s" || part[i]=="u";};
            if (part.size()!=4 || !kind(0) || !kind(2)) return false;
            fn=part[0]=="f" ? Fn::ToFloat:Fn::ToInt;
            sign=(part[0]=="s" ? 1:0)|(part[2]=="s" ? 2:0);
            return true;
        }
        if (name.starts_with("fast_")) name.erase(0,5);
        // An absent binding is a value. Only sampling it is an error.
        if (name.starts_with("get_null_")) {fn=Fn::Null;return true;}
        auto it=known.find(name.substr(0,name.find('.')));
        if (it==known.end()) return false;
        fn=it->second;
        return true;
    }
    bool instruction(V v) {
        using namespace air;
        const U op=r.GetInstructionOpcode(v);
        const bool empty=r.GetTypeKind(r.TypeOf(v))==0;
        auto arg=[&](U i) {return r.GetOperand(v,i);};
        Step t;
        if (!empty) {t.dst=reg(v);t.n=uint16_t(lanesOf(v));t.type=t.n ? uint8_t(s.lanes[t.dst].type):0;}
        auto copy=[&](std::vector<U> from) {t.what=Do::Copy;t.a=list(from);};
        switch (op) {
            case Phi:return true;
            case 7:t.what=Do::Stop;break;
            case Ret:
                t.what=Do::Return;
                if (r.GetNumOperands(v)) {t.a=reg(arg(0));t.n=uint16_t(lanesOf(arg(0)));}
                break;
            case Br:case Switch: {
                const U n=r.GetNumSuccessors(v);
                t.what=op==Switch ? Do::Switch:n==1 ? Do::Jump:Do::Branch;
                if (n>1) t.a=reg(arg(0));
                std::vector<U> to;
                for (U i=0;i<n;i++) {
                    to.push_back(block.at(x.GetSuccessor(v,i)));
                    if (op==Switch) {
                        uint64_t k=i ? r.ConstIntGetZExtValue(r.GetSwitchCaseValue(v,i)):0;
                        to.push_back(U(k));
                        if (k>0xffffffffu) return fail("switch");
                    }
                }
                t.n=uint16_t(n);t.b=list(to);
                break;
            }
            case 8:case Add:case 10:case Sub:case 12:case Mul:case 14:case 15:case FDiv:case 17:case 18:case 19:
            case 20:case 21:case 22:case And:case Or:case Xor:
                t.what=Do::Math;t.sub=uint8_t(op);t.a=reg(arg(0));t.b=reg(arg(1));break;
            case Neg:t.what=Do::Math;t.sub=uint8_t(op);t.a=t.b=reg(arg(0));break;
            case ICmp:case FCmp:
                t.what=Do::Compare;t.a=reg(arg(0));t.b=reg(arg(1));
                t.sub=uint8_t(op==ICmp ? r.GetICmpPredicate(v):r.fpPredicate ? r.fpPredicate(v):0);
                if (!t.sub) return fail("compare");
                break;
            case Select:
                t.what=Do::Choose;t.a=reg(arg(0));t.b=reg(arg(1));t.c=reg(arg(2));
                t.sub=lanesOf(arg(0))==1 ? 0:1;break;
            case Trunc:case ZExt:case 32:case 33:case 34:case UIToFP:case SIToFP:case FPTrunc:case FPExt:
                t.what=Do::Convert;t.sub=uint8_t(op);t.a=reg(arg(0));break;
            case 41:case 68: { // bitcast between equal lanes, freeze
                const auto from=shape(r.TypeOf(arg(0))),to=shape(r.TypeOf(v));
                if (from.size()!=to.size()) return fail("bitcast");
                t.what=Do::Convert;t.sub=41;t.a=reg(arg(0));break;
            }
            case Extract: {
                V i=arg(1);
                if (r.IsAConstantInt(i)) {copy({reg(arg(0))+U(r.ConstIntGetZExtValue(i))});break;}
                t.what=Do::Pick;t.a=reg(arg(0));t.b=reg(i);t.extra=lanesOf(arg(0));break;
            }
            case Insert: {
                V i=arg(2);
                if (r.IsAConstantInt(i)) {
                    std::vector<U> from(t.n);
                    for (U k=0;k<t.n;k++) from[k]=k==r.ConstIntGetZExtValue(i) ? reg(arg(1)):reg(arg(0))+k;
                    copy(from);break;
                }
                t.what=Do::Place;t.a=reg(arg(0));t.b=reg(i);t.c=reg(arg(1));break;
            }
            case Shuffle: {
                std::vector<U> from(t.n);
                U a=reg(arg(0)),b=reg(arg(1)),n=lanesOf(arg(0));
                for (U k=0;k<t.n;k++) {
                    int i=r.GetMaskValue(v,k);
                    from[k]=i<0 ? none:U(i)<n ? a+U(i):b+U(i)-n;
                }
                copy(from);break;
            }
            case Field: {
                U at=reg(arg(0))+element(r.TypeOf(arg(0)),r.GetIndices(v),r.GetNumIndices(v));
                std::vector<U> from(t.n);
                for (U k=0;k<t.n;k++) from[k]=at+k;
                copy(from);break;
            }
            case SetField: {
                U at=element(r.TypeOf(v),r.GetIndices(v),r.GetNumIndices(v)),n=lanesOf(arg(1));
                U a=reg(arg(0)),b=reg(arg(1));
                std::vector<U> from(t.n);
                for (U k=0;k<t.n;k++) from[k]=k>=at && k<at+n ? b+k-at:a+k;
                copy(from);break;
            }
            case air::Local: {
                V type=r.GetAllocatedType(v);
                uint64_t size=r.ABISizeOfType(m.layout,type);
                if (!r.IsAConstantInt(arg(0)) || r.ConstIntGetZExtValue(arg(0))!=1 || size>4096) return fail("alloca");
                Object o{Object::Local,U(s.objects.size())};
                o.bytes.resize(size);
                s.objects.push_back(std::move(o));
                t.what=Do::Local;t.extra=U(s.objects.size()-1);break;
            }
            case Load:case Store: {
                if (x.GetVolatile(v)) return fail("volatile");
                V type=op==Load ? r.TypeOf(v):r.TypeOf(arg(0));
                t.what=op==Load ? Do::Load:Do::Store;
                t.a=reg(arg(op==Load ? 0:1));
                if (op==Store) {t.b=reg(arg(0));t.n=uint16_t(lanesOf(arg(0)));}
                std::vector<U> at;
                for (auto &l:shape(type)) at.push_back(l.offset);
                t.extra=list(at);break;
            }
            case GEP: {
                V type=r.GetGEPSourceElementType(v);
                std::vector<U> parts;
                int64_t fixed=0;
                for (U k=1;k<U(r.GetNumOperands(v));k++) {
                    V i=arg(k);
                    if (k>1) {
                        U kind=r.GetTypeKind(type);
                        if (kind==10) {
                            U f=U(r.ConstIntGetZExtValue(i));
                            fixed+=int64_t(r.OffsetOfElement(m.layout,type,f));
                            type=r.StructGetTypeAtIndex(type,f);continue;
                        }
                        type=r.GetElementType(type);
                    }
                    U step=U(r.ABISizeOfType(m.layout,type));
                    if (r.IsAConstantInt(i)) {
                        U bits=r.GetIntTypeWidth(r.TypeOf(i));
                        fixed+=(int64_t(r.ConstIntGetZExtValue(i)<<(64-bits))>>(64-bits))*step;
                    } else {parts.push_back(reg(i));parts.push_back(step);}
                }
                if (fixed>INT32_MAX || fixed<INT32_MIN || parts.size()>64) return fail("offset");
                t.what=Do::Address;t.a=reg(arg(0));t.extra=U(int32_t(fixed));t.sub=uint8_t(parts.size()/2);t.b=list(parts);
                break;
            }
            case 60:copy({reg(arg(0))});break;
            case Call: {
                V callee=r.GetCalledValue(v);
                size_t n=0;const char *p=callee ? r.GetValueName2(callee,&n):nullptr;
                std::string name(p ? p:"",n);
                std::vector<U> args;
                const U count=U(r.GetNumOperands(v))-1;
                if (callee && r.IsAFunction(callee) && r.CountBasicBlocks(callee)) {
                    if (!function.count(callee)) {function[callee]=U(function.size());queue.push_back(callee);}
                    for (U k=0;k<count;k++) args.push_back(reg(arg(k)));
                    t.what=Do::Call;t.extra=function[callee];t.a=list(args);break;
                }
                Fn fn;
                if (!builtin(name,fn,t.c)) {t.what=Do::Stop;break;}
                if (fn==Fn::Skip) return true;
                for (U k=0;k<count;k++) {args.push_back(reg(arg(k)));args.push_back(lanesOf(arg(k)));}
                t.what=Do::Builtin;t.sub=uint8_t(fn);t.a=list(args);t.b=count;break;
            }
            default:t.what=Do::Stop;break;
        }
        if (t.what==Do::Stop) {
            std::string what="opcode "+std::to_string(op);
            if (op==Call) if (V f=r.GetCalledValue(v)) {
                size_t n=0;const char *p=r.GetValueName2(f,&n);
                what.assign(p ? p:"",n);
            }
            t.extra=U(std::find(s.refused.begin(),s.refused.end(),what)-s.refused.begin());
            if (t.extra==s.refused.size()) s.refused.push_back(what);
        }
        s.steps.push_back(t);
        return s.why.empty();
    }
    // Where the two sides of a branch meet again (immediate postdominator).
    void joins(Function &f) {
        const U n=U(f.blocks.size()),words=(n+64)/64;
        std::vector<uint64_t> post(size_t(n+1)*words,~uint64_t(0));
        auto row=[&](U i) {return post.data()+size_t(i)*words;};
        for (U w=0;w<words;w++) row(n)[w]=0;
        row(n)[n/64]|=uint64_t(1)<<(n%64);
        std::vector<uint64_t> tmp(words);
        for (bool changed=true;changed;) {
            changed=false;
            for (U b=n;b--;) {
                std::fill(tmp.begin(),tmp.end(),~uint64_t(0));
                if (f.blocks[b].next.empty()) memcpy(tmp.data(),row(n),words*8);
                for (U to:f.blocks[b].next) for (U w=0;w<words;w++) tmp[w]&=row(to)[w];
                tmp[b/64]|=uint64_t(1)<<(b%64);
                if (memcmp(tmp.data(),row(b),words*8)) {memcpy(row(b),tmp.data(),words*8);changed=true;}
            }
        }
        auto count=[&](U b) {U c=0;for (U w=0;w<words;w++) c+=U(__builtin_popcountll(row(b)[w]));return c;};
        std::vector<U> depth(n+1);
        for (U b=0;b<=n;b++) depth[b]=count(b);
        for (U b=0;b<n;b++) for (U c=0;c<=n;c++)
            if (c!=b && (row(b)[c/64]>>(c%64)&1) && depth[c]+1==depth[b]) f.blocks[b].join=c;
    }
    bool body(V fn,U index) {
        Function f;
        for (U i=0;i<r.CountParams(fn);i++) {
            V p=r.GetParam(fn,i);
            parameter[p]=i;
            f.params.push_back({reg(p),lanesOf(p)});
        }
        U n=0;
        for (V b=r.GetFirstBasicBlock(fn);b;b=r.GetNextBasicBlock(b)) block[b]=n++;
        if (n>1024) return fail("blocks");
        for (V b=r.GetFirstBasicBlock(fn);b;b=r.GetNextBasicBlock(b)) {
            Block out;
            out.first=U(s.steps.size());
            for (V v=r.GetFirstInstruction(b);v;v=r.GetNextInstruction(v)) {
                if (r.GetInstructionOpcode(v)==air::Phi) {
                    Join p{reg(v),lanesOf(v),{}};
                    for (U k=0;k<x.CountIncoming(v);k++)
                        p.from.push_back({block.at(x.GetIncomingBlock(v,k)),reg(x.GetIncomingValue(v,k))});
                    out.phis.push_back(std::move(p));
                }
                if (!instruction(v)) return false;
                if (s.steps.size()>40000 || s.lanes.size()>200000) return fail("size");
            }
            out.last=U(s.steps.size());
            V term=r.GetBasicBlockTerminator(b);
            for (U k=0;term && k<r.GetNumSuccessors(term);k++) out.next.push_back(block.at(x.GetSuccessor(term,k)));
            f.blocks.push_back(std::move(out));
        }
        joins(f);
        if (s.functions.size()<=index) s.functions.resize(index+1);
        s.functions[index]=std::move(f);
        return true;
    }
    static bool after(const std::string &line,const char *key,U &n) {
        auto at=line.find(key);
        return at!=line.npos && sscanf(line.c_str()+at+strlen(key),"%u",&n)==1;
    }
public:
    Compiler(air::Reader &reader,const Extra &extra,air::Module &module,Stage &out):r(reader),x(extra),m(module),s(out) {}
    bool run(bool vertex) {
        function[m.fn]=0;queue.push_back(m.fn);
        for (U i=0;i<queue.size();i++) if (i>=256 || !body(queue[i],function[queue[i]])) return fail("functions");
        const auto params=s.functions[0].params;
        if (params.size()>m.args.size()) return fail("arguments");
        for (U i=0;i<params.size();i++) {
            const auto &line=m.args[i];
            Input in;
            in.base=params[i].first;in.lanes=params[i].second;
            auto is=[&](const char *k) {return line.find(k)!=line.npos;};
            if (line.empty()) {s.inputs.push_back(in);continue;}
            if (is("\"air.position\"")) in.kind=Input::Position;
            else if (is("\"air.fragment_input\"")) {
                in.kind=Input::Varying;in.label=air::Module::label(line);in.flatW=is("\"air.no_perspective\"");
                if (in.label.empty() || is("\"air.flat\"") || is("\"air.sample\",") || is("\"air.centroid\""))
                    in.kind=Input::Unsupported;
            } else if (is("\"air.buffer\"")) in.kind=after(line,"!\"air.location_index\", i32 ",in.slot) ? Input::Buffer:Input::Unsupported;
            else if (is("\"air.texture\"")) in.kind=after(line,"!\"air.location_index\", i32 ",in.slot) ? Input::Texture:Input::Unsupported;
            else if (is("\"air.sampler\"")) in.kind=after(line,"!\"air.location_index\", i32 ",in.slot) ? Input::Sampler:Input::Unsupported;
            else if (is("\"air.render_target\"")) in.kind=after(line,"!\"air.render_target\", i32 ",in.slot) ? Input::Pixel:Input::Unsupported;
            else if (is("\"air.vertex_input\"")) in.kind=after(line,"!\"air.location_index\", i32 ",in.slot) ? Input::Attribute:Input::Unsupported;
            else if (is("\"air.vertex_id\"")) in.kind=Input::VertexID;
            else if (is("\"air.instance_id\"")) in.kind=Input::Instance;
            else in.kind=Input::Unsupported;
            if (in.kind==Input::Buffer) object({Object::Buffer,in.slot});
            if (in.kind==Input::Texture) object({Object::Texture,in.slot});
            if (in.kind==Input::Sampler) object({Object::Sampler,in.slot});
            s.inputs.push_back(in);
        }
        V type=nullptr;
        for (V b=r.GetFirstBasicBlock(m.fn);b && !type;b=r.GetNextBasicBlock(b)) {
            V term=r.GetBasicBlockTerminator(b);
            if (term && r.GetInstructionOpcode(term)==air::Ret && r.GetNumOperands(term)) type=r.TypeOf(r.GetOperand(term,0));
        }
        if (!type) return fail("result");
        s.results=U(shape(type).size());
        const bool record=r.GetTypeKind(type)==10;
        auto field=[&](U i) {U at=0;for (U k=0;k<i;k++) at+=U(shape(r.StructGetTypeAtIndex(type,k)).size());return at;};
        if (!m.output) return fail("output");
        if (vertex) {
            for (U i=0;i<m.outputs.size();i++) if (!m.outputs[i].empty()) {
                if (!record) return fail("result");
                s.outputs.push_back({m.outputs[i],field(i+1)});
            }
        } else s.color=record ? field(m.colorIndex[m.mainTarget]):0;
        return s.why.empty();
    }
};

// ---------------------------------------------------------------- values ----
enum class Is:uint8_t {
    Undefined,Number,Integer,Pointer,Varying,Position,Texel,Pixel,
    Add,Mul,Min,Max,Rcp,Abs,Sqrt,Pow,Log2,Floor,Less,LessEqual,Equal,Choose,Dx,Dy,Fetch
};
struct Node {
    Is is=Is::Undefined;
    U a=0,b=0,c=0;
    float f=0;
    int64_t i=0;
    bool operator==(const Node &) const=default;
};
struct Hash {
    size_t operator()(const Node &n) const {
        uint64_t h=uint64_t(n.is)*0x9e3779b97f4a7c15ull;
        for (uint64_t v:{uint64_t(n.a)|uint64_t(n.b)<<32,uint64_t(n.c)|uint64_t(std::bit_cast<U>(n.f))<<32,uint64_t(n.i)})
            h=(h^v)*0xff51afd7ed558ccdull,h^=h>>32;
        return h;
    }
};
struct SamplerState {
    // air2ir3 55865cc a8xx_sampler.c: 0 clamp to zero, 1 edge, 2 repeat, 3 mirrored repeat
    uint8_t s=1,t=1;
    bool linear=false,pixel=false,valid=false,mips=false; // mips: only for an image with one level
    bool operator==(const SamplerState &) const=default;
    U word() const {return s|t<<3|linear<<6|pixel<<7|valid<<8|mips<<9;}
};
inline SamplerState decode(uint64_t w) {
    SamplerState s;
    s.s=w&7;s.t=(w>>3)&7;s.linear=(w>>9)&1;s.pixel=(w>>15)&1;
    const bool minimum=(w>>11)&1;
    const U mip=(w>>13)&3,aniso=((w>>20)&15)+1,border=(w>>56)&3;
    s.mips=mip;
    s.valid=s.s<=3 && s.t<=3 && minimum==s.linear && aniso==1 && ((s.s && s.t) || !border);
    return s;
}
struct Unit {
    U slot=0;
    bool pixel=false;           // the destination, for framebuffer fetch
    SamplerState sampler;
    bool operator==(const Unit &) const=default;
};
// What one draw supplies. A false return ends the trace, never guesses.
struct Source {
    virtual bool read(U slot,uint64_t offset,void *out,U bytes)=0;
    virtual bool attribute(U slot,float (&out)[4])=0;
    virtual bool sampler(U slot,SamplerState &out)=0;
    virtual bool texture(U slot,U &width,U &height)=0;
    U vertexID=0;
    virtual ~Source()=default;
};

class Graph {
    std::unordered_map<Node,U,Hash> known;
public:
    std::vector<Node> nodes;
    std::vector<Unit> units;
    bool ok=true;
    std::string why;
    Graph() {known.reserve(2048);nodes.reserve(2048);nodes.push_back({});known.emplace(nodes[0],0);}
    U fail(std::string w) {if (ok) {ok=false;why=std::move(w);}return 0;}
    U add(const Node &n) {
        auto [it,fresh]=known.try_emplace(n,U(nodes.size()));
        if (fresh) {
            nodes.push_back(n);
            if (nodes.size()>16384) fail("nodes");
        }
        return it->second;
    }
    U number(float f) {return add({Is::Number,0,0,0,f==0 ? 0.f:f});}
    U integer(int64_t i) {return add({Is::Integer,0,0,0,0,i});}
    const Node &operator[](U i) const {return nodes[i];}
    bool undefined(U i) const {return nodes[i].is==Is::Undefined;}
    bool fixed(U i) const {return nodes[i].is==Is::Number;}
    bool whole(U i) const {return nodes[i].is==Is::Integer;}
    bool is(U i,float f) const {return fixed(i) && nodes[i].f==f;}
    // One operation on 32-bit floats. Metal's fast math is already implied by
    // AIR's flags, so x*0 and x-x may fold. Half values keep float precision.
    U op(Is k,U a,U b=0) {
        const bool two=k==Is::Add || k==Is::Mul || k==Is::Min || k==Is::Max || k==Is::Pow ||
                       k==Is::Less || k==Is::LessEqual || k==Is::Equal;
        if (undefined(a) || (two && undefined(b))) return 0;
        if (nodes[a].is==Is::Pointer || whole(a) || (two && (nodes[b].is==Is::Pointer || whole(b)))) return fail("operand");
        const float x=nodes[a].f,y=nodes[b].f;
        if (fixed(a) && (!two || fixed(b))) {
            switch (k) {
                case Is::Add:return number(x+y);
                case Is::Mul:return number(x*y);
                case Is::Min:return number(std::fmin(x,y));
                case Is::Max:return number(std::fmax(x,y));
                case Is::Rcp:return number(1/x);
                case Is::Abs:return number(std::fabs(x));
                case Is::Sqrt:return number(std::sqrt(x));
                case Is::Pow:return number(std::pow(x,y));
                case Is::Log2:return number(std::log2(x));
                case Is::Floor:return number(std::floor(x));
                case Is::Less:return number(x<y);
                case Is::LessEqual:return number(x<=y);
                case Is::Equal:return number(x==y);
                case Is::Dx:case Is::Dy:return number(0);
                default:return fail("fold");
            }
        }
        if (k==Is::Add || k==Is::Mul || k==Is::Min || k==Is::Max || k==Is::Equal) if (fixed(a) || (!fixed(b) && a>b)) std::swap(a,b);
        if (k==Is::Add) {
            if (is(b,0)) return a;
            if (fixed(b) && nodes[a].is==Is::Add && fixed(nodes[a].b)) return op(k,nodes[a].a,number(nodes[b].f+nodes[nodes[a].b].f));
        }
        if (k==Is::Mul) {
            if (is(b,0)) return b;
            if (is(b,1)) return a;
            if (fixed(b) && nodes[a].is==Is::Mul && fixed(nodes[a].b)) return op(k,nodes[a].a,number(nodes[b].f*nodes[nodes[a].b].f));
            // Boolean values are 0 or 1, so a product is a logical AND.
            if (a==b && truth(a)) return a;
        }
        if ((k==Is::Min || k==Is::Max) && a==b) return a;
        if (k==Is::Min && truth(a) && is(b,1)) return a;
        if (k==Is::Max && truth(a) && is(b,0)) return a;
        if (k==Is::Pow && is(b,1)) return a;
        if ((k==Is::Less && a==b)) return number(0);
        if (((k==Is::LessEqual || k==Is::Equal) && a==b)) return number(1);
        if (k==Is::Abs && (nodes[a].is==Is::Abs || truth(a) || nodes[a].is==Is::Sqrt)) return a;
        return add({k,a,two ? b:0});
    }
    bool truth(U a) const {
        auto k=nodes[a].is;
        if (k==Is::Mul || k==Is::Max) return truth(nodes[a].a) && truth(nodes[a].b);
        return k==Is::Less || k==Is::LessEqual || k==Is::Equal || is(a,0) || is(a,1);
    }
    U neg(U a) {return op(Is::Mul,a,number(-1));}
    U sub(U a,U b) {return op(Is::Add,a,neg(b));}
    U div(U a,U b) {return op(Is::Mul,a,op(Is::Rcp,b));}
    U inverse(U a) {return op(Is::Add,number(1),neg(a));}
    U clamp(U v,U lo,U hi) {return op(Is::Min,op(Is::Max,v,lo),hi);}
    U choose(U c,U a,U b) {
        if (a==b || undefined(b)) return a;
        if (undefined(a)) return b;
        if (undefined(c)) return 0;
        if (whole(c)) return nodes[c].i&1 ? a:b;
        if (fixed(c)) return nodes[c].f!=0 ? a:b;
        if (nodes[a].is==Is::Pointer || nodes[b].is==Is::Pointer) return fail("pointer");
        // An integer that differs per pixel is only kept as a 0/1 value.
        auto bit=[&](U v) {return whole(v) && (nodes[v].i==0 || nodes[v].i==1) ? number(float(nodes[v].i)):v;};
        a=bit(a);b=bit(b);
        if (whole(a) || whole(b)) return fail("integer");
        if (is(a,1) && is(b,0)) return c;
        if (is(a,0) && is(b,1)) return inverse(c);
        return add({Is::Choose,c,a,b});
    }
};

// ---------------------------------------------------------------- trace -----
class Tracer {
    const Stage &s;
    Source &in;
    std::vector<U> regs;
    std::map<U,std::vector<U>> memory; // one node per byte offset of a local
    U budget=60000,depth=0;
    struct End {bool returned=false,merged=false;U from=0;std::vector<U> value;}; // merged: PHI values of the join
public:
    Graph g;
    struct Interpolant {std::string label;U lane;bool flatW;};
    std::vector<Interpolant> varyings;
private:
    U load(U ptr,U at,const Lane &l) {
        const Node p=g[ptr];
        if (p.is!=Is::Pointer) return g.fail(p.is==Is::Undefined ? "null pointer":"computed pointer");
        const auto &o=s.objects[p.a];
        const int64_t off=p.i+at;
        const U bytes=(l.bits+7)/8;
        if (off<0) return g.fail("bounds");
        uint8_t raw[8]{};
        if (o.kind==Object::Local) {
            auto &m=memory[p.a];
            return size_t(off)<m.size() ? m[size_t(off)]:g.fail("bounds");
        }
        if (o.kind==Object::Table) {
            if (size_t(off)+bytes>o.bytes.size()) return g.fail("bounds");
            memcpy(raw,o.bytes.data()+off,bytes);
        } else if (o.kind!=Object::Buffer || !in.read(o.slot,uint64_t(off),raw,bytes)) return g.fail("buffer");
        if (l.type==Type::Half) {_Float16 h;memcpy(&h,raw,2);return g.number(h);}
        if (l.type==Type::Float) {float f;memcpy(&f,raw,4);return g.number(f);}
        if (l.type!=Type::Int) return g.fail("load");
        uint64_t v;memcpy(&v,raw,8);
        return g.integer(int64_t(v));
    }
    static int64_t trim(int64_t v,U bits,bool sign) {
        if (bits>=64) return v;
        v=int64_t(uint64_t(v)<<(64-bits));
        return sign ? v>>(64-bits):int64_t(uint64_t(v)>>(64-bits));
    }
    U math(U op,U a,U b,const Lane &l) {
        using namespace air;
        if (l.type!=Type::Int) switch (op) {
            case Add:return g.op(Is::Add,a,b);
            case Sub:return g.sub(a,b);
            case Mul:return g.op(Is::Mul,a,b);
            case FDiv:return g.div(a,b);
            case Neg:return g.neg(a);
            default:return g.fail("float operation");
        }
        if (g.undefined(a) || g.undefined(b)) return 0;
        if (!g.whole(a) || !g.whole(b)) {
            // Only logic on comparison results may depend on the pixel.
            if (l.bits!=1) return g.fail("integer operation");
            auto bit=[&](U v) {return g.whole(v) ? g.number(float(g[v].i&1)):v;};
            a=bit(a);b=bit(b);
            if (op==And) return g.op(Is::Mul,a,b);
            if (op==Or) return g.op(Is::Max,a,b);
            if (op==Xor) return g.is(b,1) ? g.inverse(a):g.is(a,1) ? g.inverse(b):g.is(b,0) ? a:g.is(a,0) ? b:
                                g.inverse(g.op(Is::Equal,a,b));
            return g.fail("logic");
        }
        const int64_t x=trim(g[a].i,l.bits,false),y=trim(g[b].i,l.bits,false);
        const int64_t sx=trim(x,l.bits,true),sy=trim(y,l.bits,true);
        uint64_t v=0;
        switch (op) {
            case 8:v=uint64_t(x)+uint64_t(y);break;
            case 10:v=uint64_t(x)-uint64_t(y);break;
            case 12:v=uint64_t(x)*uint64_t(y);break;
            case 14:if (!y) return g.fail("divide");v=uint64_t(x)/uint64_t(y);break;
            case 15:if (!sy || sy==-1) return g.fail("divide");v=uint64_t(sx/sy);break;
            case 17:if (!y) return g.fail("divide");v=uint64_t(x)%uint64_t(y);break;
            case 18:if (!sy || sy==-1) return g.fail("divide");v=uint64_t(sx%sy);break;
            case 20:if (y>=l.bits) return 0;v=uint64_t(x)<<y;break;
            case 21:if (y>=l.bits) return 0;v=uint64_t(x)>>y;break;
            case 22:if (y>=l.bits) return 0;v=uint64_t(sx>>y);break;
            case And:v=uint64_t(x&y);break;
            case Or:v=uint64_t(x|y);break;
            case Xor:v=uint64_t(x^y);break;
            default:return g.fail("integer operation");
        }
        return g.integer(trim(int64_t(v),l.bits,false));
    }
    U compare(U p,U a,U b,const Lane &l) {
        if (g.undefined(a) || g.undefined(b)) return 0;
        if (l.type==Type::Ptr) return g.fail("pointer");
        if (l.type==Type::Int) {
            if (!g.whole(a) || !g.whole(b)) {
                // A 0/1 value against a literal.
                if (p!=32 && p!=33) return g.fail("integer compare");
                if (g.whole(a)) std::swap(a,b);
                if (!g.whole(b) || (g[b].i!=0 && g[b].i!=1) || !g.truth(a)) return g.fail("integer compare");
                return (p==32)==(g[b].i==1) ? a:g.inverse(a);
            }
            const int64_t x=trim(g[a].i,l.bits,false),y=trim(g[b].i,l.bits,false);
            const int64_t sx=trim(x,l.bits,true),sy=trim(y,l.bits,true);
            bool v=false;
            switch (p) {
                case 32:v=x==y;break;case 33:v=x!=y;break;
                case 34:v=uint64_t(x)>uint64_t(y);break;case 35:v=uint64_t(x)>=uint64_t(y);break;
                case 36:v=uint64_t(x)<uint64_t(y);break;case 37:v=uint64_t(x)<=uint64_t(y);break;
                case 38:v=sx>sy;break;case 39:v=sx>=sy;break;case 40:v=sx<sy;break;case 41:v=sx<=sy;break;
                default:return g.fail("integer compare");
            }
            return g.integer(v);
        }
        U v=0;
        switch (p) { // finite inputs, as AIR's fast flags promise
            case 1:case 9:v=g.op(Is::Equal,a,b);break;
            case 2:case 10:v=g.op(Is::Less,b,a);break;
            case 3:case 11:v=g.op(Is::LessEqual,b,a);break;
            case 4:case 12:v=g.op(Is::Less,a,b);break;
            case 5:case 13:v=g.op(Is::LessEqual,a,b);break;
            case 6:case 14:v=g.op(Is::Equal,a,b);v=g.fixed(v) ? g.number(g[v].f==0):g.inverse(v);break;
            default:return g.fail("float compare");
        }
        return g.fixed(v) ? g.integer(g[v].f!=0):v;
    }
    U convert(U op,U a,const Lane &from,const Lane &to) {
        if (g.undefined(a)) return 0;
        switch (op) {
            case 41:
                if (from.type==to.type) return a;
                if (g.whole(a) && to.type==Type::Float) return g.number(std::bit_cast<float>(uint32_t(g[a].i)));
                if (g.whole(a) && to.type==Type::Half) return g.number(std::bit_cast<_Float16>(uint16_t(g[a].i)));
                if (g.fixed(a) && from.type==Type::Float) return g.integer(std::bit_cast<uint32_t>(g[a].f));
                if (g.fixed(a) && from.type==Type::Half) return g.integer(std::bit_cast<uint16_t>(_Float16(g[a].f)));
                return g.fail("bitcast");
            case 30:case 31:case 32:
                if (!g.whole(a)) return from.bits==1 && op==31 && g.truth(a) ? a:g.fail("integer cast");
                return g.integer(trim(trim(g[a].i,from.bits,op==32),to.bits,false));
            case 33:case 34:return toInteger(a,to.bits,op==34);
            case 35:case 36:
                if (!g.whole(a)) return a; // an exact, float-valued integer
                return g.number(op==36 ? float(trim(g[a].i,from.bits,true)):float(uint64_t(trim(g[a].i,from.bits,false))));
            case 37:return g.fixed(a) ? g.number(_Float16(g[a].f)):a;
            case 38:return a;
            default:return g.fail("cast");
        }
    }
    U toInteger(U a,U bits,bool sign) {
        if (g.undefined(a)) return 0;
        if (g.whole(a)) return a;
        if (g.fixed(a)) {
            double v=std::trunc(double(g[a].f)),lo=sign ? -std::ldexp(1.,int(bits)-1):0,hi=std::ldexp(1.,int(sign ? bits-1:bits))-1;
            if (!(v>=lo && v<=hi)) return g.fail("integer range");
            return g.integer(trim(sign ? int64_t(v):int64_t(uint64_t(v)),bits,false));
        }
        // Metal truncates. Pixel positions are the only such value here.
        if (g[a].is!=Is::Position && !positive(a)) return g.fail("integer conversion");
        return g.op(Is::Floor,a);
    }
    bool positive(U a) const {
        const auto &n=g[a];
        switch (n.is) {
            case Is::Number:return n.f>=0;
            case Is::Position:return n.a<2;
            case Is::Abs:case Is::Sqrt:case Is::Pow:return true;
            case Is::Add:case Is::Mul:case Is::Min:return positive(n.a) && positive(n.b);
            case Is::Max:return positive(n.a) || positive(n.b);
            case Is::Floor:case Is::Rcp:return positive(n.a);
            default:return g.truth(a);
        }
    }
    U unit(const Unit &u) {
        for (U i=0;i<g.units.size();i++) if (g.units[i]==u) return i;
        if (g.units.size()>=4) return g.fail("textures");
        g.units.push_back(u);
        return U(g.units.size()-1);
    }
    void builtin(const Step &t) {
        const U *arg=&s.pool[t.a];
        auto reg=[&](U k,U i) {U n=arg[2*k+1];return regs[arg[2*k]+(n==1 ? 0:i)];};
        auto each=[&](auto f) {for (U i=0;i<t.n;i++) regs[t.dst+i]=f(i);};
        const auto fn=Fn(t.sub);
        switch (fn) {
            case Fn::Discard:g.fail("discard");return;
            case Fn::ReadSampler:case Fn::Null:regs[t.dst]=0;return;
            case Fn::Width:case Fn::Height: {
                const auto &p=g[reg(0,0)];
                U w=0,h=0;
                if (p.is!=Is::Pointer || s.objects[p.a].kind!=Object::Texture || !in.texture(s.objects[p.a].slot,w,h)) {g.fail("texture");return;}
                regs[t.dst]=g.integer(fn==Fn::Width ? w:h);return;
            }
            case Fn::Sample:case Fn::Read: {
                const Node p=g[reg(0,0)];
                if (p.is!=Is::Pointer || s.objects[p.a].kind!=Object::Texture) {g.fail("texture");return;}
                Unit u;u.slot=s.objects[p.a].slot;
                U x=0,y=0;
                if (fn==Fn::Sample) {
                    // AIR: texture, sampler, coord, flag, offset, bias flag, lod, clamp, access
                    if (t.b!=9 || arg[2*2+1]!=2 || arg[2*4+1]!=2) {g.fail("sample form");return;}
                    const Node q=g[reg(1,0)];
                    if (q.is!=Is::Pointer) {g.fail("sampler");return;}
                    const auto &o=s.objects[q.a];
                    if (o.kind==Object::Constexpr) u.sampler=decode(o.word);
                    else if (o.kind!=Object::Sampler || !in.sampler(o.slot,u.sampler)) {g.fail("sampler");return;}
                    for (U i=0;i<2;i++) {
                        const Node k=g[reg(4,i)];
                        if (k.is!=Is::Integer || k.i) {g.fail("texel offset");return;}
                    }
                    x=reg(2,0);y=reg(2,1);
                } else {
                    const U at=t.b==4 ? 1:t.b==6 ? 2:0;
                    if (!at || arg[2*at+1]!=2) {g.fail("read form");return;}
                    const Node level=g[reg(t.b-2,0)];
                    if (level.is!=Is::Integer || level.i) {g.fail("mip");return;}
                    if (at==2) for (U i=0;i<2;i++) {
                        const Node k=g[reg(3,i)];
                        if (k.is!=Is::Integer || k.i) {g.fail("texel offset");return;}
                    }
                    u.sampler={0,0,false,true,true};
                    auto centre=[&](U v) {return g.op(Is::Add,g.whole(v) ? g.number(float(trim(g[v].i,32,true))):v,g.number(.5f));};
                    x=centre(reg(at,0));y=centre(reg(at,1));
                }
                if (!u.sampler.valid) {g.fail("sampler state");return;}
                if (g.undefined(x) || g.undefined(y)) {g.fail("coordinate");return;}
                const U id=unit(u),fetch=g.add({Is::Fetch,x,y,id});
                for (U i=0;i<t.n;i++) regs[t.dst+i]=i<4 ? g.add({Is::Texel,fetch,i}):g.integer(1);
                return;
            }
            case Fn::Dot: {
                U sum=g.number(0);
                for (U i=0;i<arg[1];i++) sum=g.op(Is::Add,g.op(Is::Mul,reg(0,i),reg(1,i)),sum);
                regs[t.dst]=sum;return;
            }
            case Fn::Any:case Fn::All: {
                U v=regs[arg[0]];
                for (U i=1;i<arg[1];i++) v=math(fn==Fn::Any ? air::Or:air::And,v,regs[arg[0]+i],{Type::Int,1});
                regs[t.dst]=v;return;
            }
            case Fn::ToFloat:
                each([&](U i) {
                    U v=reg(0,i);const Lane &l=s.lanes[arg[0]+(arg[1]==1 ? 0:i)];
                    return l.type==Type::Int ? convert(t.c&2 ? 36:35,v,l,{Type::Float,32}):v;
                });return;
            case Fn::ToInt:
                each([&](U i) {
                    U v=reg(0,i);const Lane &l=s.lanes[arg[0]+(arg[1]==1 ? 0:i)];
                    if (l.type!=Type::Int) return toInteger(v,s.lanes[t.dst].bits,t.c&1);
                    return convert(l.bits>s.lanes[t.dst].bits ? 30:t.c&2 ? 32:31,v,l,s.lanes[t.dst]);
                });return;
            case Fn::Fma:each([&](U i) {return g.op(Is::Add,g.op(Is::Mul,reg(0,i),reg(1,i)),reg(2,i));});return;
            case Fn::Saturate:each([&](U i) {return g.clamp(reg(0,i),g.number(0),g.number(1));});return;
            case Fn::Clamp:each([&](U i) {return g.clamp(reg(0,i),reg(1,i),reg(2,i));});return;
            case Fn::Min:each([&](U i) {return g.op(Is::Min,reg(0,i),reg(1,i));});return;
            case Fn::Max:each([&](U i) {return g.op(Is::Max,reg(0,i),reg(1,i));});return;
            case Fn::Min3:each([&](U i) {return g.op(Is::Min,g.op(Is::Min,reg(0,i),reg(1,i)),reg(2,i));});return;
            case Fn::Max3:each([&](U i) {return g.op(Is::Max,g.op(Is::Max,reg(0,i),reg(1,i)),reg(2,i));});return;
            case Fn::Abs:each([&](U i) {return g.op(Is::Abs,reg(0,i));});return;
            case Fn::Sqrt:each([&](U i) {return g.op(Is::Sqrt,reg(0,i));});return;
            case Fn::Rsqrt:each([&](U i) {return g.op(Is::Rcp,g.op(Is::Sqrt,reg(0,i)));});return;
            case Fn::Pow:each([&](U i) {return g.op(Is::Pow,reg(0,i),reg(1,i));});return;
            case Fn::Exp2:each([&](U i) {return g.op(Is::Pow,g.number(2),reg(0,i));});return;
            case Fn::Exp:each([&](U i) {return g.op(Is::Pow,g.number(2.718281828459045f),reg(0,i));});return;
            case Fn::Log2:each([&](U i) {return g.op(Is::Log2,reg(0,i));});return;
            case Fn::Log:each([&](U i) {return g.op(Is::Mul,g.op(Is::Log2,reg(0,i)),g.number(.6931471805599453f));});return;
            case Fn::Floor:each([&](U i) {return g.op(Is::Floor,reg(0,i));});return;
            case Fn::Ceil:each([&](U i) {return g.neg(g.op(Is::Floor,g.neg(reg(0,i))));});return;
            case Fn::Fract:each([&](U i) {U v=reg(0,i);return g.sub(v,g.op(Is::Floor,v));});return;
            case Fn::Trunc:each([&](U i) {
                U v=reg(0,i);
                return g.fixed(v) ? g.number(std::trunc(g[v].f)):positive(v) ? g.op(Is::Floor,v):g.fail("trunc");});return;
            case Fn::Round:each([&](U i) {
                U v=reg(0,i);return g.fixed(v) ? g.number(std::nearbyint(g[v].f)):g.fail("round");});return;
            case Fn::Mix:each([&](U i) {return g.op(Is::Add,g.op(Is::Mul,g.sub(reg(1,i),reg(0,i)),reg(2,i)),reg(0,i));});return;
            case Fn::Sign:each([&](U i) {
                U v=reg(0,i),z=g.number(0);
                return g.choose(g.op(Is::Less,v,z),g.number(-1),g.choose(g.op(Is::Less,z,v),g.number(1),z));});return;
            case Fn::Dx:each([&](U i) {return g.op(Is::Dx,reg(0,i));});return;
            case Fn::Dy:each([&](U i) {return g.op(Is::Dy,reg(0,i));});return;
            case Fn::Fwidth:each([&](U i) {
                return g.op(Is::Add,g.op(Is::Abs,g.op(Is::Dx,reg(0,i))),g.op(Is::Abs,g.op(Is::Dy,reg(0,i))));});return;
            default:g.fail("builtin");
        }
    }
    void enter(const Block &b,U from) {
        std::vector<U> tmp;
        for (auto &p:b.phis) for (auto &[block,at]:p.from) if (block==from) {
            for (U i=0;i<p.n;i++) tmp.push_back(regs[at+i]);
            break;
        }
        size_t k=0;
        for (auto &p:b.phis) for (U i=0;i<p.n && k<tmp.size();i++) regs[p.dst+i]=tmp[k++];
        U want=0;
        for (auto &p:b.phis) want+=p.n;
        if (want!=tmp.size()) g.fail("phi");
    }
    // Run from a block up to, but not into, the join.
    End run(const Function &f,U at,U from,U join,bool entered) {
        End end;
        while (g.ok) {
            if (at==join) {end.from=from;return end;}
            const Block &b=f.blocks[at];
            if (!entered) enter(b,from);
            entered=false;
            for (U pc=b.first;pc<b.last && g.ok;pc++) {
                const Step &t=s.steps[pc];
                if (!budget--) {budget=0;g.fail("budget");return end;}
                switch (t.what) {
                    case Do::Copy: {
                        U tmp[256];
                        if (t.n>256) {g.fail("aggregate");break;}
                        for (U i=0;i<t.n;i++) {U k=s.pool[t.a+i];tmp[i]=k==none ? 0:regs[k];}
                        for (U i=0;i<t.n;i++) regs[t.dst+i]=tmp[i];
                        break;
                    }
                    case Do::Pick:case Do::Place: {
                        const Node i=g[regs[t.b]];
                        const U n=t.what==Do::Pick ? t.extra:t.n;
                        if (i.is!=Is::Integer || i.i<0 || i.i>=n) {g.fail("dynamic index");break;}
                        if (t.what==Do::Pick) regs[t.dst]=regs[t.a+U(i.i)];
                        else {
                            for (U k=0;k<n;k++) regs[t.dst+k]=regs[t.a+k];
                            regs[t.dst+U(i.i)]=regs[t.c];
                        }
                        break;
                    }
                    case Do::Math:for (U i=0;i<t.n;i++) regs[t.dst+i]=math(t.sub,regs[t.a+i],regs[t.b+i],s.lanes[t.dst+i]);break;
                    case Do::Compare:for (U i=0;i<t.n;i++) regs[t.dst+i]=compare(t.sub,regs[t.a+i],regs[t.b+i],s.lanes[t.a+i]);break;
                    case Do::Choose:for (U i=0;i<t.n;i++) regs[t.dst+i]=g.choose(regs[t.a+(t.sub ? i:0)],regs[t.b+i],regs[t.c+i]);break;
                    case Do::Convert:for (U i=0;i<t.n;i++) regs[t.dst+i]=convert(t.sub,regs[t.a+i],s.lanes[t.a+i],s.lanes[t.dst+i]);break;
                    case Do::Load:for (U i=0;i<t.n;i++) regs[t.dst+i]=load(regs[t.a],s.pool[t.extra+i],s.lanes[t.dst+i]);break;
                    case Do::Store: {
                        const Node p=g[regs[t.a]];
                        if (p.is!=Is::Pointer || s.objects[p.a].kind!=Object::Local) {g.fail("store");break;}
                        auto &m=memory[p.a];
                        for (U i=0;i<t.n;i++) {
                            int64_t o=p.i+s.pool[t.extra+i];
                            if (o<0 || size_t(o)>=m.size()) {g.fail("bounds");break;}
                            m[size_t(o)]=regs[t.b+i];
                        }
                        break;
                    }
                    case Do::Address: {
                        Node p=g[regs[t.a]];
                        if (p.is!=Is::Pointer) {g.fail("address");break;}
                        p.i+=int32_t(t.extra);
                        for (U i=0;i<t.sub;i++) {
                            const U k=s.pool[t.b+2*i];
                            const Node n=g[regs[k]];
                            if (n.is!=Is::Integer) {g.fail("computed address");break;}
                            p.i+=trim(n.i,s.lanes[k].bits,true)*s.pool[t.b+2*i+1];
                        }
                        regs[t.dst]=g.add(p);break;
                    }
                    case Do::Local:
                        memory[t.extra].assign(s.objects[t.extra].bytes.size(),0);
                        regs[t.dst]=g.add({Is::Pointer,t.extra});break;
                    case Do::Builtin:builtin(t);break;
                    case Do::Call: {
                        if (depth>=8) {g.fail("depth");break;}
                        const auto &callee=s.functions[t.extra];
                        std::vector<U> args;
                        for (U i=0;i<callee.params.size();i++) for (U k=0;k<callee.params[i].second;k++)
                            args.push_back(regs[s.pool[t.a+i]+k]);
                        size_t used=0;
                        for (auto &[to,n]:callee.params) for (U k=0;k<n;k++) regs[to+k]=args[used++];
                        ++depth;
                        End done=run(callee,0,none,U(callee.blocks.size()),true);
                        --depth;
                        if (!g.ok) break;
                        if (done.value.size()<t.n) {g.fail("call");break;}
                        for (U i=0;i<t.n;i++) regs[t.dst+i]=done.value[i];
                        break;
                    }
                    case Do::Return:
                        end.returned=true;end.value.assign(regs.begin()+t.a,regs.begin()+t.a+t.n);
                        return end;
                    case Do::Jump:from=at;at=s.pool[t.b];goto next;
                    case Do::Switch: {
                        const Node k=g[regs[t.a]];
                        if (k.is!=Is::Integer) {g.fail("switch");break;}
                        U to=s.pool[t.b];
                        for (U i=1;i<t.n;i++) if (s.pool[t.b+2*i+1]==U(k.i)) {to=s.pool[t.b+2*i];break;}
                        from=at;at=to;goto next;
                    }
                    case Do::Branch: {
                        const U c=regs[t.a];
                        if (g.undefined(c)) {g.fail("undefined branch");break;}
                        if (g.whole(c) || g.fixed(c)) {
                            const bool yes=g.whole(c) ? g[c].i&1:g[c].f!=0;
                            from=at;at=s.pool[t.b+(yes ? 0:1)];goto next;
                        }
                        // Both arms run and their results are blended by the
                        // condition. They cannot write anything visible.
                        const U meet=b.join;
                        if (meet==none || depth>=16) {g.fail("branch");break;}
                        auto before=memory;
                        ++depth;
                        End yes=run(f,s.pool[t.b],at,meet,false);
                        std::vector<U> left;
                        auto gather=[&](const End &e,std::vector<U> &out) {
                            if (meet>=f.blocks.size() || e.returned) return;
                            if (e.merged) {out=e.value;return;}
                            for (auto &p:f.blocks[meet].phis) for (auto &[block,k]:p.from) if (block==e.from) {
                                for (U i=0;i<p.n;i++) out.push_back(regs[k+i]);
                                break;
                            }
                        };
                        if (!g.ok) break;
                        gather(yes,left);
                        auto wrote=memory;memory=before;
                        End no=run(f,s.pool[t.b+1],at,meet,false);
                        --depth;
                        if (!g.ok) break;
                        std::vector<U> right;
                        gather(no,right);
                        for (auto &[id,m]:memory) {
                            auto &w=wrote[id];
                            if (w.size()!=m.size()) {if (before.count(id)) g.fail("memory");continue;}
                            for (size_t i=0;i<m.size();i++) m[i]=g.choose(c,w[i],m[i]);
                        }
                        if (yes.returned!=no.returned) {g.fail("early return");break;}
                        if (yes.returned) {
                            if (yes.value.size()!=no.value.size()) {g.fail("return");break;}
                            for (size_t i=0;i<yes.value.size();i++) yes.value[i]=g.choose(c,yes.value[i],no.value[i]);
                            return yes;
                        }
                        if (left.size()!=right.size() || meet>=f.blocks.size()) {g.fail("join");break;}
                        for (size_t i=0;i<left.size();i++) left[i]=g.choose(c,left[i],right[i]);
                        if (meet==join) {end.merged=true;end.value=std::move(left);return end;}
                        size_t k=0;
                        for (auto &p:f.blocks[meet].phis) for (U i=0;i<p.n && k<left.size();i++) regs[p.dst+i]=left[k++];
                        from=no.from;at=meet;entered=true;goto next;
                    }
                    case Do::Stop:g.fail(s.refused[t.extra]);break;
                }
            }
            if (g.ok) g.fail("fell through");
            next:;
        }
        return end;
    }
public:
    Tracer(const Stage &stage,Source &source):s(stage),in(source),regs(stage.lanes.size(),0) {}
    bool run(std::vector<U> &out) {
        for (auto &[at,k]:s.constants) {
            regs[at]=k.type==Type::Ptr ? (k.object==none ? 0:g.add({Is::Pointer,k.object})):
                     k.type==Type::Int ? g.integer(trim(k.i,k.bits,false)):g.number(k.f);
        }
        for (auto &i:s.inputs) switch (i.kind) {
            case Input::Position:for (U k=0;k<i.lanes;k++) regs[i.base+k]=g.add({Is::Position,k});break;
            case Input::Varying:
                for (U k=0;k<i.lanes;k++) {
                    U id=0;
                    while (id<varyings.size() && !(varyings[id].label==i.label && varyings[id].lane==k)) id++;
                    if (id==varyings.size()) varyings.push_back({i.label,k,i.flatW});
                    regs[i.base+k]=g.add({Is::Varying,id});
                }
                break;
            case Input::Buffer:case Input::Texture:case Input::Sampler: {
                const auto kind=i.kind==Input::Buffer ? Object::Buffer:i.kind==Input::Texture ? Object::Texture:Object::Sampler;
                U id=none;
                for (U k=0;k<s.objects.size();k++) if (s.objects[k].kind==kind && s.objects[k].slot==i.slot) id=k;
                if (id==none) {g.fail("binding");return false;}
                regs[i.base]=g.add({Is::Pointer,id});break;
            }
            case Input::Pixel: {
                Unit u;u.slot=i.slot;u.pixel=true;u.sampler={1,1,false,true,true};
                const U id=unit(u);
                const U f=g.add({Is::Fetch,g.add({Is::Position,0}),g.add({Is::Position,1}),id});
                for (U k=0;k<i.lanes;k++) regs[i.base+k]=g.add({Is::Texel,f,k});
                break;
            }
            case Input::Attribute: {
                float v[4];
                if (!in.attribute(i.slot,v)) {g.fail("attribute");return false;}
                for (U k=0;k<i.lanes && k<4;k++)
                    regs[i.base+k]=s.lanes[i.base+k].type==Type::Int ? g.fail("integer attribute"):g.number(v[k]);
                break;
            }
            case Input::VertexID:regs[i.base]=g.integer(in.vertexID);break;
            // Both draw entry points enforce one instance and baseInstance 0.
            case Input::Instance:regs[i.base]=g.integer(0);break;
            default:break; // stays undefined, a use of it is refused
        }
        End e=run(s.functions[0],0,none,U(s.functions[0].blocks.size()),true);
        if (!g.ok || !e.returned) return false;
        out=std::move(e.value);
        return true;
    }
};
} // namespace surface29::trace
