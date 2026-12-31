#pragma once
// Model SlateCore's Shipping FSlateBatchData without relying on the plugin
// structs for the vertex layout. The measurement is after the Slate detour.
struct DialogueFixture {
    struct Vertex {
        float tex[4],material[2],x,y;
        DWORD color,secondary;
        WORD size[2];
    };
    static_assert(sizeof(Vertex)==44);
    struct Array {void* data;int count,capacity;};
    struct Native {
        Array list,sourceV,sourceI,finalV,finalI;
    } native={};
    SF_Batch list[8]={};
    SF_View view={list,0,0};
    Vertex vertices[512]={};
    DWORD indices[768]={};
    uintptr_t font[2][2]={{1,107},{1,108}};
    int rows[2]={},drawn[2]={};
    float firstRow[2]={};
    void mergeAll(int first=0){
        auto& b=list[first];
        for(int i=first+1;i<view.num;i++){
            const auto& src=list[i];
            for(int j=0;j<src.ni;j++)indices[src.io+j]+=b.nv;
            b.nv+=src.nv;b.ni+=src.ni;
        }
        b.next=-1;
    }
    RasterProbe* raster=nullptr;
    int duplicatePositions=0,repeated=0,hits=0;
    SF_V2 sample[2][128]={};
    DialogueFixture(){
        native.list={list,0,8};
        native.sourceV={vertices,0,512};native.sourceI={indices,0,768};
        native.finalV=native.sourceV;native.finalI=native.sourceI;
    }
    void add(float y,const char* text,int shader=9,float dx=0.f){
        const int n=int(strlen(text)),index=view.num++;
        auto& b=list[index];native.list.count=view.num;
        if(index)list[index-1].next=index;
        b.layer=10+index;b.shaderType=BYTE(shader);b.primitive=2;
        b.resource=font[shader==9];b.next=-1;
        b.vertices=&native.sourceV;b.indices=&native.sourceI;
        b.vo=native.finalV.count;b.io=native.finalI.count;
        b.nv=n*4;b.ni=n*6;
        for(int i=0;i<n;i++){
            const auto ch=BYTE(text[i]);
            for(int j=0;j<4;j++){
                auto& v=vertices[b.vo+i*4+j];
                v.x=1280.f-30.f*n+60.f*i+55.f*(j&1)+dx;
                v.y=y+58.f*(j>>1);
                v.tex[0]=float(ch%16)/16.f+.03f*(j&1);
                v.tex[1]=float(ch/16)/16.f+.03f*(j>>1);
                v.color=0xffffffff;
            }
            const unsigned order[]={0,1,2,2,1,3};
            for(int j=0;j<6;j++)indices[b.io+i*6+j]=i*4+order[j];
        }
        native.finalV.count+=b.nv;native.finalI.count+=b.ni;
        native.sourceV.count=native.finalV.count;native.sourceI.count=native.finalI.count;
    }
    void observe(const void* inputs,const SF_View* batches,int first){
        const float* m=(const float*)((const BYTE*)inputs+SPI_MATRIX);
        int n=0;
        for(int i=first;i>=0;i=batches->data[i].next){
            assert(++n<=batches->num);
            auto& b=batches->data[i];
            assert(b.ni && b.ni%6==0 && b.io+b.ni<=native.finalI.capacity);
            auto& start=vertices[b.vo+indices[b.io]];
            const float x=start.x+b.dyn.x,y=start.y+b.dyn.y;
            const float clipX=m[0]*x+m[4]*y+m[12];
            int e=clipX>0;
            if(!drawn[e])firstRow[e]=y;
            ++drawn[e];rows[e]+=b.ni/6;
            if(!b.clip || !b.clip->scissor.set)continue;
            const auto& cut=b.clip->scissor.value;
            for(int j=0;j<b.ni;j+=6){
                int k=indices[b.io+j];
                assert(k>=0 && k+3<b.nv && b.vo+k+3<native.finalV.capacity);
                if(raster){
                    const auto& tl=vertices[b.vo+k];
                    const auto& br=vertices[b.vo+k+3];
                    raster->glyph(m,cut,tl.x+b.dyn.x,tl.y+b.dyn.y,br.x+b.dyn.x,br.y+b.dyn.y);
                }
                float u=vertices[b.vo+k].x+b.dyn.x+27,v=vertices[b.vo+k].y+b.dyn.y+27;
                auto c=[&](int j){return m[j]*u+m[j+4]*v+m[j+12];};
                float w=c(3);
                if(w<=0 || c(2)<0 || c(2)>w)continue;
                float px=(1+c(0)/w)*1280,py=(1-c(1)/w)*720;
                if(px<cut.tl.x || px>=cut.br.x || py<cut.tl.y || py>=cut.br.y)continue;
                auto& prev=sample[px>=1280][k/4];
                if(prev.x){
                    ++repeated;
                    if(fabsf(prev.x-px)+fabsf(prev.y-py)>2)++duplicatePositions;
                }
                prev={px,py};++hits;
            }
        }
    }
};
static DialogueFixture* dialogueProbe=nullptr;
template<class Run>
static void replayDialogue(SpatialControl* room,float* q,float* p,Run run){
    UiLayout ui={};ui.battle=true;ui.fullPage=true;ui.dialogueBottom=.225f;ui.arrange();
    auto play=[&](DialogueFixture& test,int visible,int glyphs){
        auto t=GetTickCount64();
        room->screen=Match;
        gameUI(room)->send(ui,t);pvr_ap_publish(g_ap,1,t,q,p,0);
        SF_Batch before[8];memcpy(before,test.list,sizeof(before));
        dialogueProbe=&test;
        run(&test.view);dialogueProbe=nullptr;
        assert(!memcmp(test.list,before,sizeof(before)));
        for(int e=0;e<2;++e)if(test.drawn[e]!=visible || test.rows[e]!=glyphs){
            fprintf(stderr,"FAIL dialogue eye %d: %d text runs (%d expected), %d glyphs (%d expected)\n",
                    e,test.drawn[e],visible,test.rows[e],glyphs);
            assert(false);
        }
    };
    for(int n=1;n<=13;n++){
        char line[]="abcdefghiJKLM";line[n]=0;
        DialogueFixture duplicate;
        duplicate.add(70,line);duplicate.add(257,line);
        play(duplicate,1,n);
        DialogueFixture two;
        line[n-1]='X';two.add(70,line);line[n-1]='Y';two.add(145,line);
        play(two,2,2*n);
    }
    RasterProbe raster;
    raster.resize(2560,1440);
    for(bool same:{false,true}){
        DialogueFixture ink;
        ink.add(70,"vocal");ink.add(257,same?"vocal":"vocaL");
        ink.raster=&raster;raster.begin(5);
        play(ink,same?1:2,same?5:10);
        raster.verify(true,same?1:2);
    }
    puts("PASS WARP stereo dialogue pixels: 1 identical line, 2 distinct lines, no overdraw");
    DialogueFixture combined;
    combined.add(70,"answer");combined.add(257,"answer");
    combined.mergeAll();
    play(combined,1,6);
    DialogueFixture faded;
    faded.add(70,"answer");faded.add(257,"answer");
    for(int i=0;i<24;i++)faded.vertices[i].color=0x40ffffff;
    play(faded,1,6);
    for(float y:faded.firstRow)assert(y==257);
    for(bool secondWins:{true,false}){
        DialogueFixture merged;
        merged.add(70,"answer");merged.add(257,"answer");merged.mergeAll();
        for(int i=0;i<24;i++)merged.vertices[(secondWins?0:24)+i].color=0x40ffffff;
        merged.raster=&raster;raster.begin(5);
        play(merged,1,6);
        for(float y:merged.firstRow)assert(y==(secondWins?257:70));
        raster.verify(true,1);
    }
    DialogueFixture buttons;
    buttons.add(70,"OK");buttons.add(257,"OK");
    SF_Clip upper={},lower={};upper.scissor.set=lower.scissor.set=1;
    upper.scissor.value={{900,50},{1660,50},{900,150},{1660,150},1};
    lower.scissor.value={{900,200},{1660,200},{900,340},{1660,340},1};
    buttons.list[0].clip=&upper;buttons.list[1].clip=&lower;
    play(buttons,2,4);
    DialogueFixture partial;
    partial.add(70,"answerX");partial.add(257,"answer");partial.mergeAll();
    play(partial,1,13); // Different sentences. No substring deletion.
    DialogueFixture other;
    other.add(70,"answer");other.add(257,"answer");other.add(510,"info");other.mergeAll();
    play(other,1,10);
    DialogueFixture intact;
    intact.add(1030,"other");intact.add(70,"answer");intact.add(257,"answer");intact.mergeAll();
    play(intact,1,11);
    // Test the plan as well as the submitted glyphs. A partial trim must
    // neither drop the retained label nor transfer it to the speech tile.
    DialogueFixture mixed;
    mixed.add(70,"answer");mixed.add(160,"answer");
    mixed.add(250,"answer");mixed.add(340,"info");mixed.mergeAll(1);
    for(int i=24;i<48;i++)mixed.vertices[i].color=0x40ffffff;
    sf_dialogue::Plan plan;
    int first=0;const void* view=&mixed.view;
    int changes=sf_dialogue::filter(&mixed.view,view,first,{0,100},2560,1440,plan,ui);
    assert(!plan.upper[1] && plan.verified);
    assert(changes==2 && first==1);
    play(mixed,1,10);
    for(bool identical:{false,true}){
        for(float dy:{61.f,70.f,130.f}){
            DialogueFixture wrap;
            wrap.add(70,"same");wrap.add(70+dy,identical?"same":"sand");wrap.mergeAll();
            wrap.raster=&raster;raster.begin(5);
            play(wrap,1,identical?4:8);
            raster.verify(true,identical?1:2);
        }
    }
    DialogueFixture choice;
    choice.add(70,"menu");choice.add(257,"menu");
    ui.add(.41f,.162f,.59f,.236f,91);play(choice,2,8);
    ui.count=0;
    DialogueFixture disabled;
    disabled.add(70,"answer");disabled.add(257,"answer");
    ui.dialogueBottom=0;play(disabled,2,12);ui.dialogueBottom=.225f;
    puts("PASS dialogue fades, disjoint clips, intact different words and unrelated merged HUD");
    DialogueFixture style;
    for(float y:{70.f,257.f}){style.add(y,"hello",8);style.add(y,"hello");}
    play(style,2,10);
    DialogueFixture neighbours;
    neighbours.add(70,"hello");neighbours.add(74,"hello"); // outline offset
    neighbours.add(860,"hello");neighbours.add(1020,"hello"); // choice rows
    play(neighbours,4,20);
    DialogueFixture stale;
    stale.add(70,"hello");stale.add(257,"hello");stale.native.list.count=1;
    play(stale,2,10);
    puts("PASS dialogue both eyes: 1-13 glyph reveal, translated copy, different lines, paired outline/fill, choices, stale source");
}

template<class Run>
static void dialogueAngles(SpatialControl* room,float* p,Run run){
    int frames=0,duplicate=0,overdraw=0,hits=0;
    auto bus=touchBus(room);
    for(int readouts=1;readouts<=3;readouts++)for(int turn=-4;turn<=4;turn++)
    for(int tilt=-3;tilt<=3;tilt++)for(int lean=-2;lean<=2;lean++)
    for(float y:{70.f,143.f,257.f,324.f}){
        UiLayout ui={};
        ui.battle=true;ui.fullPage=true;ui.dialogueBottom=(y+65.f)/1440.f;ui.arrange();
        if(readouts&1)ui.moneyBounds({0,.356f,.22f,.465f,0});
        if(readouts&2)ui.counter={.714f,.167f,.974f,.254f,ui.counter.id};
        float a=turn*.057f,b=tilt*.09f;
        float head[]={sinf(a)*sinf(b),sinf(a)*cosf(b),cosf(a)*sinf(b),cosf(a)*cosf(b)};
        float pos[]={p[0]+lean*.048f,p[1]+lean*.024f,p[2]-.027f*lean};
        bus->move(room->center,{.026f,.018f,.01f},{lean*.11f,tilt*.076f});
        auto t=GetTickCount64();
        gameUI(room)->send(ui,t);pvr_ap_publish(g_ap,1,t,head,pos,0);
        DialogueFixture test;test.add(y,"thirteenABCDE");
        dialogueProbe=&test;run(&test.view);dialogueProbe=nullptr;
        hits+=test.hits;duplicate+=test.duplicatePositions;overdraw+=test.repeated;
        ++frames;
    }
    bus->move(room->center,{});
    fprintf(stderr,"%s dialogue tilt, %d frames, %d hits, %d repeated samples, %d distinct extra positions\n",
        duplicate?"FAIL":"PASS",frames,hits,overdraw,duplicate);
    assert(!duplicate && !overdraw && hits>frames*9);
}
