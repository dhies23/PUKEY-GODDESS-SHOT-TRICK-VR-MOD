// Draw into the same canvas and use the same original button skins as the
// VR tab. Cover native controls completely while the guide owns input.
const auto& w=o.setup;
const bool sitting=w.fit.posture==VrFit::Seated;
static const wchar_t* frame=L"FRAME_HEADING_SERIF.uasset.png";
g.Clear(C(0xff0c080d));
bg(base,RectF(87,230,1746,625),0xff221a21);
bg(frame,RectF(558,26,804,155),0xff151017);
text(w.first?L"VR 初次校准":L"VR 重新校准",960,73,46,teal,560);
text(DeviceName(profile),1740,73,27,off,340,AlignRight);
const wchar_t* stages[]={L"01　游玩姿势",L"02　视点校准",L"03　操作偏好"};
for(int i=0;i<3;i++){
    const float x=185.f+526*i;
    bg(i==w.step?focus:row,RectF(x,178,498,86),i==w.step?pink:0xff181018);
    text(stages[i],x+249,219,35,i<w.step?teal:white,450);
}
auto button=[&](int id,const wchar_t* label,float x,float y,float width,float height,bool chosen=false,bool enabled=true){
    bool hover=enabled && hot.id==id;
    bg(!enabled?row:chosen?focus:plain,RectF(x,y,width,height),chosen?pink:0xff51484d);
    if(hover)FillRound(g,RectF(x+3,y+3,width-6,height-10),19,0,chosen?white:pink,5);
    text(label,x+width/2,y+height*.46f,height>104?46.f:34.f,enabled?white:0xff847984,width-32);
};
wchar_t line[120]={};
if(w.step==0){
    text(L"选择你现在的游玩姿势",960,326,42,white,1480);
    button(ChooseSeat,L"坐姿游玩",224,388,696,130,sitting);
    button(ChooseStand,L"站姿游玩",1000,388,696,130,!sitting);
    text(L"保持自然坐姿，全程无需站起",572,552,30,sitting?teal:off,672);
    text(L"双脚站稳，给双手留出活动空间",1348,552,30,!sitting?teal:off,672);
    bg(hot.id==Height?active:row,RectF(223,616,1474,117),0xff070406);
    text(L"身高",272,674,37,white,145,AlignLeft);
    swprintf_s(line,L"%d cm",w.fit.bodyCm);
    text(line,468,674,38,teal,166);
    arrow(617,674,-1,hot.id==Height && hot.part<0);
    arrow(1570,674,1,hot.id==Height && hot.part==1);
    float pos=692.f+8.f*(w.fit.bodyCm-120);
    DrawLine(g,692,674,1492,674,0xff776e77,9);
    DrawLine(g,692,674,pos,674,white,9);
    for(int k=0;k<=10;k++)DrawLine(g,692+80.f*k,662,692+80.f*k,686,off,2);
    FillRound(g,RectF(pos-10,650,20,48),4,teal);
    text(L"填平时的站立身高。点滑条选择，左右箭头每次调整 1 厘米。",960,786,31,off,1540);
}else{
    swprintf_s(line,L"%s　·　身高 %d cm",sitting?L"坐姿":L"站姿",w.fit.bodyCm);
    if(w.step==1){
        using E=VrEyeSample;
        const auto& eyes=w.eyes;
        text(line,517,332,32,off,678);
        if(eyes.phase==E::Ready)swprintf_s(line,L"眼高 %d cm",w.fit.eyeCm);
        else wcscpy_s(line,eyes.busy()?L"正在测量眼高":L"按身高估算");
        text(line,517,424,50,teal,665);
        for(int j=0;j<10;j++)FillRound(g,RectF(247.f+55*j,486,45,9),4,j<eyes.progress?teal:0xff554b55);
        const wchar_t* status=eyes.phase==E::NoFloor?L"设备未提供地面高度，可以手动微调":
            eyes.phase==E::Lost?L"等待头显恢复位置追踪":
            eyes.phase==E::HoldStill?L"请抬头平视，保持身体平稳":
            eyes.phase==E::TimedOut?L"未取得稳定读数，可重测或微调":
            eyes.phase==E::Mismatch?L"读数与姿势不符，请检查姿势或地面":
            eyes.phase==E::Ready?L"已测量，可在右侧微调视点":
            eyes.phase==E::Manual?L"已使用估算值，可在右侧微调":
            L"面向正前方，平视并保持 1 秒";
        text(status,517,555,30,white,720);
        button(Measure,L"重新测量",236,615,562,90,false,eyes.phase!=E::NoFloor);
        button(Estimate,L"按身高估算",236,720,562,90);
        DrawLine(g,878,321,878,785,0xff5f535e,2);
        text(L"视点微调",1319,332,34,white,675);
        text(eyes.busy()?L"测量完成后可调整":L"正值抬高或后移，每次调整 2 厘米",1319,774,29,off,740);
    }else{
        text(line,960,326,38,white,1350);
        text(hot.id>=0 && hot.id<V::Count?V::spec(hot.id).tip:
            L"这些选项以后都能在「VR 设置」里修改",960,783,31,off,1510);
    }
    for(int k=0;k<(w.step==1?3:6);k++){
        float x=setupX(w.step,k),y=setupY(w.step,k);
        int id=setupField(w.step,k);
        bool over=hot.id==id;
        bg(over?active:row,RectF(x,y,750,92),0xff080509);
        text(V::spec(id).title,x+32,y+46,33,white,290,AlignLeft);
        wchar_t value[64]={};
        display(id,prefs.values[id],value);
        text(w.eyes.busy()?L"测量中":value,x+512,y+46,34,w.eyes.busy()?off:teal,225);
        if(!w.eyes.busy()){
            arrow(x+360,y+46,-1,over && hot.part<0);
            arrow(x+673,y+46,1,over && hot.part==1);
        }
    }
}
button(Later,w.first?L"稍后校准":L"取消校准",180,895,426,100);
if(w.step)button(Previous,L"上一步",748,895,424,100);
button(Next,w.step<2?L"下一步":w.first?L"保存并回正":L"应用并返回",1316,895,424,100,true,!w.eyes.busy());
const wchar_t* note=o.error?L"保存失败，请检查模组目录的写入权限后重试":
    hot.id==Later?(w.first?L"这次使用当前设置，下次启动会再次提示":L"放弃本次校准，保留进入前的设置"):
    w.step==2?(w.first?L"面向正前方保存。以后可在「VR 设置」里重新校准。":L"应用后回到「VR 设置」，点「确定」保存并回正。"):
    profile==6?L"用射线瞄准并按 Select，或伸出食指点按":L"用射线瞄准并扣扳机，或伸出食指点按";
text(note,960,1030,28,o.error?0xffff78a5:off,1580);
