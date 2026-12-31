#pragma once
// Included in HeldProps. Vertices retain the intact glass's pivot. Read each
// closed cell once, then rotate about its own centroid in the tabletop frame.
static constexpr UINT shardFirst=11,shardCount=28;
struct Cell {RoomPoint pivot={};std::vector<RoomPoint> hull;};
Cell cells[shardCount];
bool cell(const Range& p,const Vertex* v){
    auto& b=cells[p.kind-shardFirst];
    if(!b.hull.empty() || p.num>384)return false;
    for(UINT i=0;i<p.num;++i){
        auto a=v[p.first+i].p;
        RoomPoint point={a[0],a[1],a[2]};
        if(!(dotRoom(point,point)<.003f))return false;
        b.pivot=b.pivot+point;b.hull.push_back(point);
    }
    b.pivot=b.pivot*(1.f/p.num);
    return b.pivot.x*b.pivot.x+b.pivot.z*b.pivot.z>.00001f;
}
static constexpr UINT dropKind=39,poolKind=40,crownKind=41,drops=18;
void spill(RoomPoint origin,RoomPoint x,RoomPoint y,RoomPoint z,float t,float scale,float force,float alpha){
    auto addWet=[&](UINT kind,RoomPoint c,RoomPoint a,RoomPoint b,RoomPoint d,float opacity){
        Pose pose={{c,opacity},{a,0},{b,0},{d,0}};
        items[count++]={pose,kind,0,false,0};
    };
    // Preserve the wine column at contact. The initial meniscus is 52 mm
    // above the inside floor, which is 10 mm above the underside of the foot.
    auto table=origin+y*(-.0397f);
    float collapse=fminf(1,t/.17f);
    float area=1.f+fminf(1,t/.29f)*(2.2f*force);
    float base=.010f*(1-fminf(1,t*t*240));
    float level=52.f/(area*area)*(1-.62f*collapse);
    addWet(poolKind,table+y*base,x*area,y*level,z*(area*.94f),alpha*(.98f-.26f*collapse));
    if(t>0 && t<.285f){
        float rise=sinf(3.14159265f*t/.285f);
        float width=.69f+1.45f*t/.285f;
        auto root=table+y*(base+.00068f*level);
        addWet(crownKind,root,x*width,y*(rise*1.38f*force),z*width,alpha*.91f);
    }
    // Keep both eyes on the same trajectories. Each drop stretches along
    // its instantaneous velocity and leaves a small spot exactly at landing.
    RoomPoint up=y*(1/scale);
    for(UINT j=0;j<drops;++j){
        float u=float((j*7+2)%19)/19.f,v=float((j*13+6)%23)/23.f;
        float angle=2.39996323f*j;
        auto out=(x*cosf(angle)+z*sinf(angle))*(1/scale);
        float h=(.021f+.036f*u)*scale;
        float speed=(.32f+.61f*v)*force;
        float size=(.42f+.57f*v)*scale;
        float land=(speed+sqrtf(speed*speed+19.62f*h))/9.81f;
        float distance=(.052f+.14f*u)*force;
        float lateral=distance/land;
        auto start=table+out*(.013f*scale);
        if(t<land){
            float vy=speed-9.81f*t;
            auto along=unitRoom(out*lateral+up*vy);
            auto side=unitRoom(up.cross(out));
            float stretch=size*(1.06f+.50f*fabsf(vy));
            auto at=start+out*(lateral*t)+up*fmaxf(.006f*stretch,h+t*(speed-4.905f*t));
            addWet(dropKind,at,side*size,along*stretch,side.cross(along)*size,alpha);
        }else{
            float spread=.15f+.19f*fminf(1,(t-land)/.054f);
            auto at=start+out*distance;
            addWet(poolKind,at,x*(spread*size/scale),y*.69f,z*(spread*size/scale),alpha*.82f);
        }
    }
}
void fracture(RoomPoint origin,RoomPoint x,RoomPoint y,RoomPoint z,float time,float force){
    if(time<0 || time>=2.4f || count+shardCount+drops+2>_countof(items))return;
    float scale=sqrtf(dotRoom(y,y));
    if(!(scale>.25f && scale<3))return;
    force=fminf(1.15f,fmaxf(.70f,force));
    float alpha=fminf(1.f,(2.4f-time)*2);
    for(UINT i=0;i<shardCount;i++){
        const auto& b=cells[i];
        if(b.hull.empty())continue;
        const auto p=b.pivot;
        bool foot=i>=24;
        RoomPoint radial=unitRoom({p.x,0,p.z}),tangent={-radial.z,0,radial.x};
        float u=float((i*17+3)%29)/29.f,v=float((i*11+5)%31)/31.f;
        float speed=(foot?.16f:.32f+.38f*u)*force;
        float kick=(foot?.22f:.39f+.83f*v)*force;
        const float g=9.81f;
        float height=(p.y+.04f)*scale;
        float hit=(kick+sqrtf(kick*kick+2*g*fmaxf(0,height-.004f)))/g;
        float after=fmaxf(0,time-hit);
        float rebound=(g*hit-kick)*.23f;
        float lift=time<hit?height+time*(kick-.5f*g*time):
            fmaxf(0,after*(rebound-.5f*g*after));
        float t=fminf(1.f,time/hit);
        float spin=(i%2?1.f:-1.f)*3.14159265f*(foot?.035f:(i%3?.5f:1.5f))*t;
        spin+=sinf(3.14159265f*fminf(1,after*g/(2*rebound)))*.28f;
        float yaw=(u-.5f)*5.6f*(t+.22f*fminf(1,after/.16f));
        float s=sinf(spin),c=cosf(spin),a=sinf(yaw),d=cosf(yaw);
        auto rotate=[&](RoomPoint axis){
            auto q=axis*c+tangent.cross(axis)*s+tangent*(dotRoom(tangent,axis)*(1-c));
            return RoomPoint{q.x*d+q.z*a,q.y,q.z*d-q.x*a};
        };
        auto project=[&](RoomPoint q){return x*q.x+y*q.y+z*q.z;};
        auto rx=rotate({1,0,0}),ry=rotate({0,1,0}),rz=rotate({0,0,1});
        RoomPoint plane={rx.y,ry.y,rz.y};
        float support=0;
        for(auto point:b.hull)support=fmaxf(support,dotRoom(plane,p+point*(-1.f))*scale);
        // Clamp every rotating vertex to the felt, not just its centre.
        float h=time<hit?fmaxf(support,lift+(.004f-support)*(-t)):support+lift;
        float drift=speed*(fminf(time,hit)+.065f*(1-expf(-after*8)));
        auto offset=(radial+tangent*((v-.5f)*.68f))*(drift/scale);
        auto center=RoomPoint{p.x,h/scale-.04f,p.z}+offset;
        auto pivot=origin+project(center+rotate(p)*(-1));
        Pose pose={{pivot,alpha},{project(rx),0},{project(ry),0},{project(rz),0}};
        items[count++]={pose,shardFirst+i,0,false,0};
    }
    spill(origin,x,y,z,time,scale,force,alpha);
}
