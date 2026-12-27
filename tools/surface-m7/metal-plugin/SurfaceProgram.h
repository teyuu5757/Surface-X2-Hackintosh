// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. Pack the arithmetic left by SurfaceTrace.h into the vector
// operations of Program.metal. Anything that does not fit is refused, and the
// encoder is replayed by the original renderer.
#pragma once
#include "SurfaceTrace.h"

namespace surface29::trace {
// The data ABI of Program.metal, in 32-bit words of the parameter page.
struct Page {
    static constexpr U viewport=16,scissor=20,origin=24,count=28,swap=29,result=30,
        vertices=64,constants=160,code=416,firstConstant=8,lastConstant=63,operations=192,interpolants=12,
        budget=32u<<20; // operations * pixels in one job, programBudget in MetalBridge.h
};
enum Code:U {Mad,CodeMin,CodeMax,CodeChoose,CodeLess,CodeLessEqual,CodeEqual,CodeRcp,CodeSqrt,CodePow,CodeFloor,
             CodeCurve,CodeDx,CodeDy,CodeSample,CodeLog2,CodeMatch,Magnitude}; // Magnitude is only an operand modifier

struct Program {
    std::vector<std::array<uint32_t,2>> code;
    std::vector<std::array<float,4>> constants; // from Page::firstConstant
    std::vector<Unit> units;                    // as sampled, texture slot only
    std::vector<Tracer::Interpolant> varyings;  // set before packing
    std::array<U,Page::interpolants> inputs;    // which of them each lane carries
    U result=0;                                 // operand
    bool position=false;                        // read other than to address the attachment
};

class Packer {
    using Vec=std::array<U,4>;                  // nodes, none = unused lane
    struct Source {U reg=0;bool constant=true,neg=false,abs=false;std::array<uint8_t,4> lane{};};
    struct Place {U reg,lane;};
    struct Op {U code=0,dst=0,mask=0,unit=0;bool sat=false;Source a,b,c;U block=none;};
    struct Toe {U x=0;std::array<float,7> k{};};
    struct Match {Vec in{none,none,none,none};std::array<U,3> out{};std::array<std::array<float,4>,18> k{};U tall=0;};
    Graph &g;
    Program &out;
    std::vector<Op> ops;
    std::unordered_map<U,Place> where;
    std::unordered_map<U,U> uses;
    std::vector<std::array<bool,4>> filled;     // constant lanes in use
    U next=4,depth=0;                           // registers 0..3 hold the inputs
    bool ok=true;
    U one,zero;

    bool refuse(const char *w) {if (ok) {ok=false;why=w;}return false;}
    bool leaf(U n) const {auto k=g[n].is;return k==Is::Varying || k==Is::Position;}
    bool find(U n,Place &p) const {
        auto it=where.find(n);
        if (it==where.end()) return false;
        p=it->second;return true;
    }
    bool number(U n,float &f) const {if (!g.fixed(n)) return false;f=g[n].f;return true;}
    // Several lanes with one operation: pick the constants for all of them.
    Source literal(const std::array<float,4> &v,const std::array<bool,4> &want) {
        Source s;s.constant=true;
        auto place=[&](U c,bool commit) {
            auto &slot=out.constants[c];auto used=filled[c];auto value=slot;
            for (U i=0;i<4;i++) if (want[i]) {
                U l=0;
                while (l<4 && !(used[l] && std::bit_cast<U>(value[l])==std::bit_cast<U>(v[i]))) l++;
                if (l==4) {
                    l=0;while (l<4 && used[l]) l++;
                    if (l==4) return false;
                    used[l]=true;value[l]=v[i];
                }
                s.lane[i]=uint8_t(l);
            }
            if (commit) {slot=value;filled[c]=used;}
            return true;
        };
        for (U c=0;c<out.constants.size();c++) if (place(c,true)) {s.reg=c;return s;}
        out.constants.push_back({});filled.push_back({});
        if (!place(U(out.constants.size()-1),true)) refuse("constant");
        s.reg=U(out.constants.size()-1);
        return s;
    }
    static bool each(const Vec &v,auto f) {for (U n:v) if (n!=none && !f(n)) return false;return true;}
    bool located(const Vec &v,Source &s) {
        U reg=none;
        for (U i=0;i<4;i++) if (v[i]!=none) {
            Place p;
            if (!find(v[i],p) || (reg!=none && reg!=p.reg)) return false;
            reg=p.reg;s.lane[i]=uint8_t(p.lane);
        }
        s.reg=reg==none ? 0:reg;s.constant=reg==none;
        return true;
    }
    Source source(Vec v) {
        Source s;
        if (!ok) return s;
        if (++depth>400) refuse("depth");
        struct Leave {U &d;~Leave() {--d;}} leave{depth};
        if (located(v,s)) return s;
        std::array<float,4> f{};std::array<bool,4> want{};
        bool numbers=true;
        for (U i=0;i<4;i++) if (v[i]!=none) {want[i]=true;numbers&=number(v[i],f[i]);}
        if (numbers) return literal(f,want);
        bool neg=false,abs=false;
        if (each(v,[&](U n) {Place p;return g[n].is==Is::Mul && g.is(g[n].b,-1) && !find(n,p);})) {
            neg=true;for (U &n:v) if (n!=none) n=g[n].a;
        }
        if (each(v,[&](U n) {Place p;return g[n].is==Is::Abs && !find(n,p);})) {
            abs=true;for (U &n:v) if (n!=none) n=g[n].a;
        }
        if (neg || abs) {s=source(v);s.neg=abs ? neg:neg!=s.neg;s.abs|=abs;return s;}
        // Equal lanes are computed once.
        Vec unique{none,none,none,none};
        std::array<U,4> to{};
        U n=0;
        for (U i=0;i<4;i++) if (v[i]!=none) {
            U k=0;while (k<n && unique[k]!=v[i]) k++;
            if (k==n) unique[n++]=v[i];
            to[i]=k;
        }
        siblings(unique,n);
        for (U i=0;i<4;i++) if (v[i]!=none) to[i]=U(std::find(unique.begin(),unique.end(),v[i])-unique.begin());
        fetches(unique);
        if (located(v,s)) return s;
        const U reg=compute(unique);
        s.reg=reg;s.constant=false;
        for (U i=0;i<4;i++) s.lane[i]=uint8_t(to[i]);
        return s;
    }
    // The channels of one colour usually go through the same steps, but the
    // caller may ask for one at a time. Equal structure means equal height,
    // so none of these nodes can depend on another.
    void siblings(Vec &unique,U n) {
        const Vec asked=unique;
        const auto known=[&](U k) {return std::find(asked.begin(),asked.begin()+n,k)!=asked.begin()+n;};
        bool same=true;
        for (U i=0;i<n;i++) same&=!cheap(asked[i]) && g[asked[i]].is>=Is::Add && form[asked[i]]==form[asked[0]];
        std::vector<U> list(asked.begin(),asked.begin()+n);
        if (same) for (U k:groups[form[asked[0]]]) if (list.size()<4 && !known(k) && !where.count(k)) list.push_back(k);
        // Prefer the channel each value was sampled from.
        unique={none,none,none,none};
        std::vector<U> rest;
        for (U k:list) {
            const U c=channel(k,0);
            if (c<4 && unique[c]==none) unique[c]=k;
            else rest.push_back(k);
        }
        for (U k:rest) for (U &u:unique) if (u==none) {u=k;break;}
    }
    U channel(U n,U level) const {
        const Node &o=g[n];
        if (o.is==Is::Texel) return o.b;
        if (o.is==Is::Varying) return n<slots.size() && slots[n]!=none ? slots[n]%4:none;
        if (o.is==Is::Position) return o.a;
        if (o.is<Is::Add || o.is==Is::Fetch || level>12) return none;
        for (U k:{o.a,o.b,o.c}) if (k) {const U c=channel(k,level+1);if (c!=none) return c;}
        return none;
    }
    std::vector<U> slots; // by node: input lane of a varying
    U structure(U n) {
        auto it=form.find(n);
        if (it!=form.end()) return it->second;
        const Node o=g[n];
        std::array<U,4> key{U(o.is),0,0,0};
        if (o.is==Is::Texel) key[1]=o.a;
        else if (o.is>=Is::Add) {
            key[1]=structure(o.a);
            if (o.is==Is::Fetch) key={U(o.is),n,0,0};
            else {
                if (o.b) key[2]=structure(o.b);
                if (o.is==Is::Choose) key[3]=structure(o.c);
            }
        }
        const U id=forms.try_emplace(key,U(forms.size()+1)).first->second;
        form.emplace(n,id);
        return id;
    }
    U height(U n) {
        auto it=tall.find(n);
        if (it!=tall.end()) return it->second;
        const Node o=g[n];
        U h=0;
        if (o.is==Is::Texel || o.is>=Is::Add) {
            h=height(o.a);
            if (o.is!=Is::Texel && o.b) h=std::max(h,height(o.b));
            if (o.is==Is::Choose) h=std::max(h,height(o.c));
            ++h;
        }
        return tall[n]=h;
    }
    U height(const Vec &v) {
        U h=0;
        for (U n:v) if (n!=none && !where.count(n)) h=std::max(h,height(n));
        return h;
    }
    std::unordered_map<U,U> tall;
    std::map<std::array<U,4>,U> forms;
    std::unordered_map<U,U> form;
    std::unordered_map<U,std::vector<U>> groups;
    // A texture sample always fills a whole register.
    void fetches(const Vec &v) {
        for (U n:v) if (n!=none && ok && g[n].is==Is::Texel && !where.count(n)) {
            const U f=g[n].a;
            sample(f,nullptr,nullptr,none);
        }
    }
    U sample(U f,const Source *scale,const Source *bias,U dst) {
        Op op;op.code=CodeSample;op.mask=15;op.unit=g[f].c;
        op.a=source({g[f].a,g[f].b,none,none});
        op.b=scale ? *scale:source({one,one,one,one});
        op.c=bias ? *bias:source({zero,zero,zero,zero});
        op.dst=dst==none ? next++:dst;
        ops.push_back(op);
        if (!scale) for (U i=0;i<4;i++) where[g.add({Is::Texel,f,i})]={op.dst,i};
        return op.dst;
    }
    // choose(v<0, -m, m) with m = |v|<t ? c*|v|+f : pow(a*|v|+b, g)+e
    bool toe(U n,Toe &t) const {
        const Node &o=g[n];
        if (o.is!=Is::Choose || g[o.a].is!=Is::Less || !g.is(g[o.a].b,0)) return false;
        const U v=g[o.a].a,m=o.c;
        if (g[o.b].is!=Is::Mul || g[o.b].a!=m || !g.is(g[o.b].b,-1)) return false;
        const Node &p=g[m];
        if (p.is!=Is::Choose || g[p.a].is!=Is::Less || !number(g[p.a].b,t.k[0])) return false;
        const U x=g[p.a].a;
        if (g[x].is!=Is::Abs || g[x].a!=v) return false;
        auto affine=[&](U e,float &scale,float &offset) {
            scale=1;offset=0;
            if (g[e].is==Is::Add && number(g[e].b,offset)) e=g[e].a;
            else offset=0;
            if (g[e].is==Is::Mul && number(g[e].b,scale)) e=g[e].a;
            else scale=1;
            return e==x;
        };
        if (!affine(p.b,t.k[1],t.k[2])) return false;
        U w=p.c;
        if (g[w].is==Is::Add && number(g[w].b,t.k[6])) w=g[w].a;
        else t.k[6]=0;
        if (g[w].is!=Is::Pow || !number(g[w].b,t.k[5]) || !affine(g[w].a,t.k[3],t.k[4])) return false;
        t.x=v;
        return true;
    }
    // Offsets of an input are computed again, instead of collecting them from
    // the registers of several earlier operations.
    bool cheap(U n) const {
        const Node &o=g[n];
        return (o.is==Is::Add || o.is==Is::Mul) && leaf(o.a) && g.fixed(o.b);
    }
    struct Shape {U code=0;bool sat=false;U a=none,b=none,c=none,from=0;}; // from: a plain move of that register
    bool ready(U n) const {return leaf(n) || g.fixed(n) || where.count(n);}
    Shape shape(U n) {
        Shape s;
        if (ready(n) && !cheap(n)) {
            Place p;
            s.a=n;s.b=one;s.c=zero;s.from=find(n,p) ? p.reg+2:1;
            return s;
        }
        const Node o=g[n];
        // min(max(x,0),1) of an arithmetic result is the write modifier.
        if (o.is==Is::Min && g.is(o.b,1) && g[o.a].is==Is::Max && g.is(g[o.a].b,0) && !where.count(o.a)) {
            const U x=g[o.a].a;
            if (!ready(x)) {
                Shape inner=shape(x);
                if (!inner.sat && !inner.from && inner.code!=CodeCurve && inner.code!=Magnitude) {inner.sat=true;return inner;}
            }
            Place p;
            s.sat=true;s.a=x;s.b=one;s.c=zero;s.from=find(x,p) ? p.reg+2:1;return s;
        }
        s.a=o.a;s.b=o.b;
        switch (o.is) {
            case Is::Add: {
                U m=o.a,rest=o.b;
                if (g[m].is!=Is::Mul || where.count(m)) std::swap(m,rest);
                if (g[m].is==Is::Mul && !where.count(m)) {s.a=g[m].a;s.b=g[m].b;s.c=rest;}
                else {s.a=o.a;s.b=one;s.c=o.b;}
                return s;
            }
            case Is::Mul:s.c=zero;return s;
            case Is::Abs:s.code=Magnitude;s.a=n;s.b=one;s.c=zero;return s;
            case Is::Min:s.code=CodeMin;return s;
            case Is::Max:s.code=CodeMax;return s;
            case Is::Less:s.code=CodeLess;return s;
            case Is::LessEqual:s.code=CodeLessEqual;return s;
            case Is::Equal:s.code=CodeEqual;return s;
            case Is::Pow:s.code=CodePow;return s;
            case Is::Choose: {
                Toe t;
                if (toe(n,t)) {s.code=CodeCurve;s.a=t.x;s.b=n;return s;}
                s.code=CodeChoose;s.c=o.c;return s;
            }
            case Is::Rcp:s.code=CodeRcp;break;
            case Is::Sqrt:s.code=CodeSqrt;break;
            case Is::Floor:s.code=CodeFloor;break;
            case Is::Log2:s.code=CodeLog2;break;
            case Is::Dx:s.code=CodeDx;break;
            case Is::Dy:s.code=CodeDy;break;
            default:refuse("operation");
        }
        s.b=none;
        return s;
    }
    U likeness(U a,U b) const {
        if (a==b) return 8;
        const Node &x=g[a],&y=g[b];
        U v=x.is==y.is ? 2:0;
        if (x.is==Is::Texel && y.is==Is::Texel && x.a==y.a) v+=3;
        Place p,q;
        if (find(a,p) && find(b,q) && p.reg==q.reg) v+=3;
        return v;
    }
    U compute(const Vec &v) {
        std::array<Shape,4> s;
        for (U i=0;i<4;i++) if (v[i]!=none) s[i]=shape(v[i]);
        U dst=none,done=0;
        for (U i=0;i<4 && ok;i++) if (v[i]!=none && !(done&(1u<<i))) {
            Op op;op.code=s[i].code;op.sat=s[i].sat;
            Vec a{none,none,none,none},b=a,c=a;
            for (U j=i;j<4;j++) if (v[j]!=none && s[j].code==s[i].code && s[j].sat==s[i].sat &&
                                    s[j].from==s[i].from) {
                auto &t=s[j];
                const bool swaps=t.code==Mad || t.code==CodeMin || t.code==CodeMax || t.code==CodeEqual;
                if (j!=i && swaps && likeness(t.a,s[i].a)+likeness(t.b,s[i].b)<likeness(t.b,s[i].a)+likeness(t.a,s[i].b))
                    std::swap(t.a,t.b);
                op.mask|=1u<<j;done|=1u<<j;
                a[j]=t.a;b[j]=t.b;c[j]=t.c;
            }
            if (op.code==CodeCurve) {
                op.block=curves(v,op.mask);op.a=source(a);
            } else if (op.code==Mad && op.mask==15 && tap(a)) {
                const Source y=source(c),x=source(b);
                op.a=source({g[g[a[0]].a].a,g[g[a[0]].a].b,none,none});
                op.code=CodeSample;op.unit=g[g[a[0]].a].c;op.b=x;op.c=y;
            } else {
                // The deepest operand first keeps fewer registers in use.
                std::array<std::pair<Vec *,Source *>,3> in{{{&a,&op.a},{&b,&op.b},{&c,&op.c}}};
                std::stable_sort(in.begin(),in.end(),[&](auto &x,auto &y) {return height(*x.first)>height(*y.first);});
                for (auto &[lanes,s]:in) if ((*lanes)[i]!=none) *s=source(*lanes);
            }
            if (op.code==Magnitude) op.code=Mad;
            if (dst==none) dst=next++;
            op.dst=dst;
            ops.push_back(op);
            for (U j=0;j<4;j++) if (op.mask&(1u<<j) && !g.fixed(v[j])) where.try_emplace(v[j],Place{dst,j});
            if (ops.size()>Page::operations) refuse("length");
        }
        return dst==none ? 0:dst;
    }
    // One sample, used once and in channel order, scales and adds in place.
    bool tap(const Vec &a) {
        for (U i=0;i<4;i++) {
            const Node &n=g[a[i]];
            if (n.is!=Is::Texel || n.b!=i || n.a!=g[a[0]].a || where.count(a[i]) || uses[a[i]]!=1) return false;
        }
        return true;
    }
    U curves(const Vec &v,U mask) {
        std::array<std::array<float,4>,7> k{};
        for (U i=0;i<4;i++) if (mask&(1u<<i)) {
            Toe t;
            if (!toe(v[i],t)) refuse("curve");
            for (U j=0;j<7;j++) k[j][i]=t.k[j];
        }
        return block(k,mask);
    }
    // Constants an operation finds by position. Equal blocks are shared.
    template<size_t N> U block(const std::array<std::array<float,4>,N> &k,U mask) {
        const std::array<bool,4> want{bool(mask&1),bool(mask&2),bool(mask&4),bool(mask&8)};
        for (U c=0;c+N<=out.constants.size();c++) {
            bool same=true;
            for (U j=0;j<N && same;j++) for (U i=0;i<4;i++) if (want[i])
                same&=filled[c+j][i] && std::bit_cast<U>(out.constants[c+j][i])==std::bit_cast<U>(k[j][i]);
            if (same) return c;
        }
        const U at=U(out.constants.size());
        for (auto &row:k) {out.constants.push_back(row);filled.push_back(want);}
        return at;
    }
    // Sum of decoded channels times constants, plus an offset.
    bool linear(U n,float scale,std::map<U,float> &terms,float &offset,U level=0) const {
        float f;Toe t;
        if (number(n,f)) {offset+=scale*f;return true;}
        if (level>8) return false;
        if (g[n].is==Is::Add) return linear(g[n].a,scale,terms,offset,level+1) && linear(g[n].b,scale,terms,offset,level+1);
        if (g[n].is==Is::Mul && number(g[n].b,f)) return linear(g[n].a,scale*f,terms,offset,level+1);
        if (!toe(n,t)) return false;
        terms[n]+=scale;
        return true;
    }
    // Three encoded channels, each a mix of the same three decoded ones, are
    // one operation. Take the division and product by alpha along with them.
    void conversions(const std::unordered_map<U,bool> &seen) {
        struct Mix {U node;Toe encode;std::map<U,float> terms;float offset=0;};
        std::vector<std::vector<Mix>> sets;
        for (U n=0;n<g.nodes.size();n++) {
            Mix m;m.node=n;
            if (g[n].is!=Is::Choose || !seen.count(n) || !toe(n,m.encode) || g[m.encode.x].is!=Is::Add ||
                !linear(m.encode.x,1,m.terms,m.offset) || m.terms.size()!=3) continue;
            auto same=[&](auto &set) {
                return std::equal(m.terms.begin(),m.terms.end(),set[0].terms.begin(),
                                  [](auto &a,auto &b) {return a.first==b.first;});
            };
            auto it=std::find_if(sets.begin(),sets.end(),same);
            if (it==sets.end()) sets.push_back({m});else it->push_back(m);
        }
        std::vector<Match> found;
        for (auto &set:sets) if (set.size()==3) {
            Match m;
            U j=0;
            for (auto &term:set[0].terms) {
                Toe decode;
                toe(term.first,decode);
                m.in[j]=decode.x;
                for (U i=0;i<7;i++) m.k[i][j]=decode.k[i];
                for (U i=0;i<3;i++) m.k[14+j][i]=set[i].terms[term.first];
                ++j;
            }
            for (U i=0;i<3;i++) {
                m.out[i]=set[i].node;m.k[17][i]=set[i].offset;
                for (U l=0;l<7;l++) m.k[7+l][i]=set[i].encode.k[l];
            }
            for (U i=0;i<14;i++) m.k[i][3]=0;
            premultiplied(m,seen);
            for (U n:m.in) if (n!=none) m.tall=std::max(m.tall,height(n));
            found.push_back(m);
        }
        std::stable_sort(found.begin(),found.end(),[](auto &a,auto &b) {return a.tall<b.tall;});
        for (auto &m:found) {
            Op op;op.code=CodeMatch;op.mask=m.in[3]==none ? 7:15;
            op.block=block(m.k,15);op.a=source(m.in);op.dst=next++;
            ops.push_back(op);
            for (U i=0;i<3;i++) where[m.out[i]]={op.dst,i};
            if (m.in[3]!=none) where[m.in[3]]={op.dst,3};
        }
    }
    // in = colour * 1/max(alpha,least), and alpha * out is all that is used.
    void premultiplied(Match &m,const std::unordered_map<U,bool> &seen) {
        U over=none;
        Vec color{none,none,none,none};
        for (U i=0;i<3;i++) {
            const Node &n=g[m.in[i]];
            if (n.is!=Is::Mul) return;
            const bool second=g[n.b].is==Is::Rcp;
            const U r=second ? n.b:n.a;
            if (g[r].is!=Is::Rcp || (over!=none && over!=r)) return;
            over=r;color[i]=second ? n.a:n.b;
        }
        const Node &limit=g[g[over].a];
        float least;
        if (limit.is!=Is::Max || !number(limit.b,least)) return;
        color[3]=limit.a;
        std::array<U,3> product;
        for (U i=0;i<3;i++) {
            product[i]=none;
            if (uses[m.out[i]]!=1) return;
            for (U n=0;n<g.nodes.size();n++) if (g[n].is==Is::Mul && seen.count(n) &&
                ((g[n].a==m.out[i] && g[n].b==color[3]) || (g[n].b==m.out[i] && g[n].a==color[3]))) product[i]=n;
            if (product[i]==none) return;
        }
        m.in=color;m.out=product;m.k[14][3]=1;m.k[17][3]=least;
    }
    // Only values the program reads are interpolated. Keep the lanes of one
    // input together, a colour is then a single operand.
    bool interpolants(const std::unordered_map<U,bool> &seen) {
        slots.assign(g.nodes.size(),none);
        std::vector<std::vector<U>> sets;
        for (U i=0;i<slots.size();i++) if (g[i].is==Is::Varying && seen.count(i)) {
            auto &label=out.varyings[g[i].a].label;
            auto it=std::find_if(sets.begin(),sets.end(),[&](auto &k) {return out.varyings[g[k[0]].a].label==label;});
            if (it==sets.end()) sets.push_back({i});else it->push_back(i);
        }
        std::stable_sort(sets.begin(),sets.end(),[](auto &a,auto &b) {return a.size()>b.size();});
        U room[3]{};
        for (auto &k:sets) {
            U r=0;while (r<3 && room[r]+k.size()>4) r++;
            if (r==3) return false;
            for (U i:k) {out.inputs[4*r+room[r]]=g[i].a;slots[i]=4*r+room[r]++;}
        }
        return true;
    }
    // Another valid order of the operations: always the ready one that leaves
    // the fewest registers in use. A reader stays behind the writers it had.
    void reorder() {
        const size_t n=ops.size();
        std::vector<std::vector<U>> after(n);
        std::vector<U> waits(n,0),left(next,0);
        std::vector<bool> begun(next,false),done(n,false);
        for (U r=0;r<4;r++) begun[r]=true;
        reads(last,[&](U r,U) {left[r]=1;});
        auto inputs=[&](const Op &o) {
            std::vector<U> v;
            reads(o,[&](U r,U) {if (std::find(v.begin(),v.end(),r)==v.end()) v.push_back(r);});
            return v;
        };
        for (U i=0;i<n;i++) for (U r:inputs(ops[i])) {
            ++left[r];
            for (U j=0;j<i;j++) if (ops[j].dst==r) {after[j].push_back(i);++waits[i];}
        }
        std::vector<Op> order;
        while (order.size()<n) {
            U best=none;int least=99;
            for (U i=0;i<n;i++) if (!done[i] && !waits[i]) {
                int cost=begun[ops[i].dst] ? 0:1;
                for (U r:inputs(ops[i])) cost-=left[r]==1;
                if (cost<least) {least=cost;best=i;}
            }
            done[best]=true;begun[ops[best].dst]=true;
            for (U r:inputs(ops[best])) --left[r];
            for (U j:after[best]) --waits[j];
            order.push_back(ops[best]);
        }
        ops=std::move(order);
    }
    // Drop lanes that nobody reads, from the last operation to the first.
    void prune() {
        std::vector<U> live(next,0);
        reads(last,[&](U r,U l) {live[r]|=1u<<l;});
        std::vector<Op> kept;
        for (size_t i=ops.size();i--;) {
            Op o=ops[i];
            o.mask&=live[o.dst];
            if (!o.mask) continue;
            live[o.dst]&=~o.mask;
            reads(o,[&](U r,U l) {live[r]|=1u<<l;});
            kept.push_back(o);
        }
        std::reverse(kept.begin(),kept.end());
        ops=std::move(kept);
    }
    static void reads(const Op &o,auto f) {
        const Source *in[]={&o.a,&o.b,&o.c};
        for (U k=0;k<3;k++) if (!in[k]->constant) {
            // The coordinates of a sample are always the first two lanes.
            const U lanes=k ? o.mask:o.code==CodeSample ? 3:o.code==CodeMatch ? 15:o.mask;
            for (U l=0;l<4;l++) if (lanes&(1u<<l)) f(in[k]->reg,in[k]->lane[l]);
        }
    }
    struct Home {U reg=none,lane=none;}; // lane: where a moved number went
    std::vector<Home> homes;
    Op last; // reads the colour
    // Virtual registers in order of definition, eight real ones. Values can
    // share a register by lane, and a single number can move to any lane.
    bool allocate(bool share) {
        out.code.clear();
        homes.assign(next,{});
        auto &home=homes;
        std::vector<std::array<U,4>> last(next,std::array<U,4>{});
        std::vector<U> lanes(next,0);
        std::vector<bool> fixed(next,false);
        const U end=U(ops.size());
        auto word=[&](const Source &s) {
            U x=s.constant ? s.reg+Page::firstConstant:home[s.reg].reg;
            for (U k=0;k<4;k++) x|=U(!s.constant && home[s.reg].lane!=none ? home[s.reg].lane:s.lane[k])<<(6+2*k);
            return x|(s.abs ? 0x4000u:0)|(s.neg ? 0x8000u:0);
        };
        for (U i=0;i<end;i++) {
            auto &o=ops[i];
            reads(o,[&](U r,U l) {last[r][l]=std::max(last[r][l],i+1);});
            lanes[o.dst]|=o.mask;
            for (U l=0;l<4;l++) if (o.mask&(1u<<l)) last[o.dst][l]=std::max(last[o.dst][l],i+1);
            if (o.code==CodeSample || o.code==CodeCurve || o.code==CodeMatch) fixed[o.dst]=true;
        }
        reads(this->last,[&](U r,U l) {last[r][l]=end+1;});
        std::array<std::array<U,4>,8> busy{}; // first operation that may write the lane
        for (U r=0;r<4;r++) {home[r].reg=r;busy[r]=last[r];}
        for (U i=0;i<end;i++) {
            Op o=ops[i];
            const U v=o.dst;
            if (home[v].reg==none) {
                const auto fits=[&](U r,U want) {
                    for (U l=0;l<4;l++) if (want&(1u<<l) && busy[r][l]>i+1) return false;
                    return true;
                };
                const auto in_use=[&](U r) {U n=0;for (U b:busy[r]) n+=b>i+1;return n;};
                U best=none,most=0;
                for (U r=0;r<8;r++) if (fits(r,share ? lanes[v]:15u)) {
                    const U n=in_use(r);
                    if (best==none || n>most) {best=r;most=n;}
                }
                const bool number=!fixed[v] && std::has_single_bit(lanes[v]);
                if (share && number) for (U r=0;r<8;r++) for (U l=0;l<4;l++) if (busy[r][l]<=i+1) {
                    const U n=in_use(r);
                    if (best==none || n>most) {best=r;most=n;home[v].lane=l;}
                }
                if (best==none) return false;
                home[v].reg=best;
                for (U l=0;l<4;l++) if (lanes[v]&(1u<<l)) busy[best][home[v].lane==none ? l:home[v].lane]=last[v][l];
            }
            if (home[v].lane!=none) {
                const U from=U(std::countr_zero(o.mask)),to=home[v].lane;
                for (auto *s:{&o.a,&o.b,&o.c}) s->lane[to]=s->lane[from];
                o.mask=1u<<to;
            }
            uint32_t w0=(o.code&15)|(o.code&16)<<11|home[v].reg<<4|o.mask<<8|(o.sat ? 0x1000u:0)|o.unit<<13,w1=word(o.a)|word(o.b)<<16;
            w0|=(o.block!=none ? o.block+Page::firstConstant:word(o.c))<<16;
            out.code.push_back({w0,w1});
        }
        out.result=word(this->last.a);
        return true;
    }
public:
    const char *why="";
    Packer(Graph &graph,Program &program):g(graph),out(program),one(graph.number(1)),zero(graph.number(0)) {out.inputs.fill(none);}
    bool run(const std::array<U,4> &color) {
        std::vector<U> todo(color.begin(),color.end());
        std::unordered_map<U,bool> seen;
        auto visit=[&](U n) {++uses[n];if (!seen[n]) {seen[n]=true;todo.push_back(n);}};
        const auto place=[&](U n) {return g[n].is==Is::Position;};
        for (U n:todo) {
            out.position|=place(n);
            if (g.undefined(n) || g.whole(n) || g[n].is==Is::Pointer) return refuse("result");
            seen[n]=true;++uses[n];
        }
        while (!todo.empty()) {
            const Node o=g[todo.back()];todo.pop_back();
            if (o.is==Is::Texel || o.is>=Is::Add) {
                visit(o.a);
                if (o.is!=Is::Texel && o.b) visit(o.b);
                if (o.is==Is::Choose) visit(o.c);
                out.position|=!(o.is==Is::Fetch && g.units[o.c].pixel) && (place(o.a) ||
                    (o.is!=Is::Texel && o.b && place(o.b)) || (o.is==Is::Choose && place(o.c)));
            }
        }
        if (!interpolants(seen)) return refuse("interpolants");
        for (U i=0;i<g.nodes.size();i++) {
            if (g[i].is==Is::Varying && slots[i]!=none) where[i]={slots[i]/4,slots[i]%4};
            if (g[i].is==Is::Position) where[i]={3,g[i].a};
            if (g[i].is==Is::Position && g[i].a>=2 && seen.count(i)) return refuse("position");
        }
        for (U i=0;i<g.nodes.size();i++) if (seen.count(i) && g[i].is>=Is::Add && g[i].is!=Is::Fetch)
            groups[structure(i)].push_back(i);
        conversions(seen);
        const Source s=source(color);
        if (!ok) return false;
        last=Op{};last.mask=15;last.a=s;
        if (ops.size()>Page::operations) return refuse("length");
        if (out.constants.size()>Page::lastConstant+1-Page::firstConstant) return refuse("constants");
        prune();
        bool fits=allocate(false) || allocate(true);
        if (!fits) {reorder();fits=allocate(true);}
        if (!fits) return refuse("registers");
        return true;
    }
};
} // namespace surface29::trace
