#pragma once
// Compare original Slate glyphs once, before either eye is projected. A font
// atlas is shared by many unrelated lines. Matching resource or length alone
// cannot distinguish them, and depth/height alone would discard real lines.
namespace sf_dialogue {
struct Vertex {
    float tex[4],material[2];
    SF_V2 position;
    DWORD ink,outline;
    WORD size[2];
};
struct Array {const void* data;int count,capacity;};
struct BatchData {Array list,sourceV,sourceI,finalV,finalI;};
static_assert(sizeof(Vertex)==44 && offsetof(Vertex,position)==24 && sizeof(Array)==16,
              "SlateCore FSlateVertex and Shipping TArray layout");
static bool storage(const Array& a,int limit){
    return a.data && !(uintptr_t(a.data)&3) && a.count>0 && a.count<=a.capacity && a.capacity<=limit;
}
// FSlateBatchData owns both the uncached source arrays and the final merged
// arrays. A cached element or detached list is not proof of that ownership.
// Require both source pointers AND an exact back-reference to the original
// render batch array. Never index a source array with final draw offsets.
static const BatchData* buffers(const SF_View& source,const SF_Batch& b){
    if(!b.vertices || uintptr_t(b.vertices)<65536 || (uintptr_t(b.vertices)&7) ||
       uintptr_t(b.indices)!=uintptr_t(b.vertices)+sizeof(Array))return nullptr;
    auto owner=(const BatchData*)(uintptr_t(b.vertices)-offsetof(BatchData,sourceV));
    if(owner->list.data!=source.data || owner->list.count!=source.num ||
       !storage(owner->list,1<<16) || !storage(owner->finalV,1<<21) ||
       !storage(owner->finalI,1<<22))return nullptr;
    return owner;
}
struct Line {
    const Vertex* v;
    float x,y,height,opacity;
    int index,count;
    bool mixed; // Only part of this draw belongs to the speech row.
};
static bool line(const BatchData& source,const SF_Batch& b,int index,int start,int n,
                 int w,int h,Line& out,const UiLayout& ui,bool multi=false){
    if(n<4 || n>4*128 || n%4 || start<0 || start>b.nv-n || b.vo<0 || b.io<0 || b.vo>source.finalV.count-b.nv ||
       b.io>source.finalI.count-b.ni || b.ni!=6*(b.nv/4))return false;
    const auto v=(const Vertex*)source.finalV.data+b.vo+start;
    const auto ix=(const DWORD*)source.finalI.data+b.io+start/4*6;
    float l=float(w),t=float(h),r=0.f,d=0.f;
    unsigned alpha=0;
    // Validation accepts either local quad numbers or already-rebased
    // indices. Draws always use the original vertex base and index buffer.
    unsigned base=((const DWORD*)source.finalI.data)[b.io]<4?0u:unsigned(b.vo);
    for(int k=0;k<n;k++){
        const float x=v[k].position.x+b.dyn.x,y=v[k].position.y+b.dyn.y;
        if(!(x>=0 && x<=w && y>=0 && y<=h*.36f &&
             v[k].tex[0]>=0 && v[k].tex[0]<=1 && v[k].tex[1]>=0 && v[k].tex[1]<=1))return false;
        l=fminf(l,x);r=fmaxf(r,x);t=fminf(t,y);d=fmaxf(d,y);
        alpha+=v[k].ink>>24;
        if(k%4==0){
            unsigned mask=0;
            for(int j=0;j<6;j++){
                unsigned corner=ix[k/4*6+j]-base-unsigned(start+k);
                if(corner>=4)return false;
                mask|=1u<<corner;
            }
            if(mask!=15)return false;
        }
    }
    // The upper speech strip is separate from fees, status, challenge,
    // tooltips and choices. Never compare a partial hit to an intact one.
    if(!alpha || !(d-t>.005f*h && d-t<(multi?.135f:.083f)*h && r>l && l<.67f*w && r>.33f*w))return false;
    // Explicitly owned buttons, card faces and the round readout win over
    // the speech heuristic even if their font and text are identical.
    auto intersects=[&](const UiRect& a){
        return a.l*w<r && a.r*w>l && a.t*h<d && a.b*h>t;
    };
    if(intersects(ui.counter))return false;
    for(unsigned j=0;j<ui.count && j<_countof(ui.buttons);j++)
        if(intersects(ui.buttons[j]))return false;
    if(b.clip && b.clip->scissor.set){
        const auto& z=b.clip->scissor.value;
        if(!(z.tl.x<=l+1 && z.tl.y<=t+1 && z.br.x>=r-1 && z.br.y>=d-1))return false;
    }
    out={v,l,t,d-t,float(alpha)/n,index,n};
    return true;
}
static bool same(const SF_Batch& a,const Line& one,const SF_Batch& b,const Line& two,int w,int h){
    float dy=two.y-one.y,dx=two.x-one.x;
    if(one.count!=two.count || a.resource!=b.resource || a.shaderType!=b.shaderType ||
       a.flags!=b.flags || a.effects!=b.effects || memcmp(a.shader,b.shader,sizeof(a.shader)) ||
       !(fabsf(dx)<.012f*w && fabsf(dy)>fmaxf(.021f*h,.62f*one.height) && fabsf(dy)<.29f*h))return false;
    if(a.clip!=b.clip){
        // Distinct clipped widgets are independent even when the atlas,
        // alignment and visible word match (e.g. two identical buttons).
        if(!a.clip || !b.clip || a.clip->scissor.set!=b.clip->scissor.set)return false;
        if(a.clip->scissor.set){
            const auto& x=a.clip->scissor.value;const auto& y=b.clip->scissor.value;
            if(fabsf(x.tl.x-y.tl.x)>1 || fabsf(x.tl.y-y.tl.y)>1 ||
               fabsf(x.br.x-y.br.x)>1 || fabsf(x.br.y-y.br.y)>1)return false;
        }
    }
    for(int k=0;k<one.count;k++){
        auto& u=one.v[k];auto& v=two.v[k];
        if(u.tex[0]!=v.tex[0] || u.tex[1]!=v.tex[1] ||
           ((u.ink^v.ink)&0xffffff) || ((u.outline^v.outline)&0xffffff) ||
           fabsf(v.position.x+b.dyn.x-u.position.x-a.dyn.x-dx)>1.05f ||
           fabsf(v.position.y+b.dyn.y-u.position.y-a.dyn.y-dy)>1.05f)return false;
    }
    return true;
}
// Index counts trimmed from the start (+) or end (-) of a single draw.
// Never slide the vertex base along with the first index. A merged second
// row already contains the first row's vertex count in all its indices.
constexpr short Drop=32767;
static short edgePair(const BatchData& source,const SF_Batch& b,int i,
                      int w,int h,const UiLayout& ui,Line& run){
    if(b.nv<8 || b.vo<0 || b.io<0 || b.vo>source.finalV.count-b.nv ||
       b.io>source.finalI.count-b.ni)return 0;
    Line a={},other={};
    if(b.nv%8==0 && line(source,b,i,0,b.nv/2,w,h,a,ui,true) &&
       line(source,b,i,b.nv/2,b.nv/2,w,h,other,ui,true) &&
       same(b,a,b,other,w,h) && fabsf(a.y-other.y)>.85f*a.height){
        bool keepSecond=other.opacity>a.opacity || (other.opacity==a.opacity && other.y<a.y);
        run=keepSecond?other:a;
        return short(keepSecond?b.ni/2:-b.ni/2);
    }
    // A Slate merge can include a third label. Find whole, vertically
    // disjoint rows. Never match a prefix of a longer line or cut a hole
    // through an unrelated middle label.
    const auto v=(const Vertex*)source.finalV.data+b.vo;
    int start[17]={},rows=0;
    float top=0,bottom=0;
    for(int k=0;k<b.nv;k+=4){
        float t=float(h),d=0;
        for(int j=0;j<4;j++){
            float y=v[k+j].position.y+b.dyn.y;
            if(!(y>=0 && y<=h))return 0;
            t=fminf(t,y);d=fmaxf(d,y);
        }
        if(!k || t>bottom+.003f*h || d<top-.003f*h){
            if(rows>=16)return 0;
            start[rows++]=k;top=t;bottom=d;
        }else{top=fminf(top,t);bottom=fmaxf(bottom,d);}
    }
    if(rows<3)return 0;
    start[rows]=b.nv;
    for(int edge:{0,rows-1}){
        int n=start[edge+1]-start[edge];
        if(!line(source,b,i,start[edge],n,w,h,a,ui))continue;
        for(int j=0;j<rows;j++){
            if(edge==j || start[j+1]-start[j]!=n ||
               !line(source,b,i,start[j],n,w,h,other,ui))continue;
            if(other.opacity>=a.opacity && same(b,a,b,other,w,h)){
                run=other;run.mixed=true;
                return short((edge?-1:1)*n/4*6);
            }
        }
    }
    return 0;
}
// Only the private submission links and draw ranges change. The game keeps its source
// buffers, line breaks, enable state, fades and text-reveal timing.
struct Plan {
    BYTE upper[SF_MAX_BATCH]={};
    int count=0;
    bool verified=false;
    void mark(int i){upper[i]=1;++count;}
};
static int filter(const SF_View* original,const void*& batchView,int& first,TIntervalI32 range,
                  int w,int h,Plan& plan,const UiLayout& ui){
    if(!original || !batchView || first<0 || w<320 || h<180)return 0;
    __try{
        const auto view=(const SF_View*)batchView;
        if(!view->data || view->num<1 || view->num>SF_MAX_BATCH ||
           view->num!=original->num || !original->data)return 0;
        int visited=0;
        const BatchData* source=nullptr;
        for(int i=first;i>=0;i=view->data[i].next){
            if(i>=view->num || ++visited>view->num)return 0;
            if(!source)source=buffers(*original,original->data[i]);
        }
        if(!source)return 0;
        plan.verified=true;
        Line lines[48];int total=0;
        short edit[SF_MAX_BATCH]={};
        int changes=0;
        for(int i=first;i>=0;i=view->data[i].next){
            const auto& b=view->data[i];
            if(!sf_text_batch(b) || !b.resource || b.instance || b.custom || b.primitive!=2 ||
               b.nv<4 || b.nv>1024 || b.nv%4 || b.ni!=b.nv/4*6 || b.layer<range.Min || b.layer>range.Max ||
               (b.clip && (b.clip->scissor.set>1 || b.clip->stencil.num)))continue;
            Line run={};
            bool single=line(*source,b,i,0,b.nv,w,h,run,ui);
            // Two tightly spaced rows can fit inside one line's maximum
            // height. Also compare the halves if their origins differ.
            if(!single || (b.nv%8==0 &&
                 fabsf(run.v[b.nv/2].position.y-run.v[0].position.y)>.021f*h)){
                auto trim=edgePair(*source,b,i,w,h,ui,run);
                if(trim){edit[i]=trim;++changes;}
                if(!run.count)continue;
            }
            if(!run.mixed)plan.mark(i);
            int j=0;
            for(;j<total;j++){
                auto& prior=lines[j];
                if(!same(view->data[prior.index],prior,b,run,w,h))continue;
                // Never discard a mixed draw or move its unrelated labels.
                // If its speech is already the clearest, the standalone
                // instance can safely be removed. Otherwise fail open.
                if(prior.mixed && (run.mixed || run.opacity>prior.opacity))continue;
                if(run.mixed && run.opacity<prior.opacity)continue;
                if(run.mixed || (!prior.mixed && (run.opacity>prior.opacity ||
                   (run.opacity==prior.opacity && run.y<prior.y)))){
                    edit[prior.index]=Drop;prior=run;
                }else edit[i]=Drop;
                ++changes;break;
            }
            if(j==total && total<int(_countof(lines)))lines[total++]=run;
        }
        if(!changes)return 0;
        auto next=(SF_View*)sf_slot_begin();
        if(!next)return 0;
        auto copy=(SF_Batch*)(next+1);
        memcpy(copy,view->data,sizeof(*copy)*view->num);
        int head=-1,previous=-1;
        for(int i=first;i>=0;i=view->data[i].next){
            if(edit[i]==Drop)continue;
            if(edit[i]>0){copy[i].io+=edit[i];copy[i].ni-=edit[i];}
            else if(edit[i]<0){copy[i].ni+=edit[i];copy[i].nv=copy[i].ni/6*4;}
            if(previous<0)head=i;else copy[previous].next=i;
            previous=i;
        }
        if(previous<0)return 0;
        copy[previous].next=-1;*next={copy,view->num,0};
        batchView=next;first=head;
        return changes;
    }__except(EXCEPTION_EXECUTE_HANDLER){plan.count=0;plan.verified=false;return 0;}
}
} // namespace sf_dialogue
