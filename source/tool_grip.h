#pragma once
// In view space, like the Blender prop just queued by TablePlay. Keep the
// controller and collision poses untouched. Fit the glove around the handle.
struct ToolGrip {
    RoomPoint origin={},right={},up={},back={};
    float glass=0;
    int prop=0;
    bool valid=false;
    void fit(int hand,int kind,RoomPoint c,RoomPoint x,RoomPoint y,RoomPoint wrist){
        *this={};
        float side=hand?1.f:-1.f;
        float depth=.020f,along=.022f,height=.0315f;
        RoomPoint shaft=y;
        // Each rest-mesh socket is on its usable grip, measured in metres.
        // Retain the instance scale when locating the socket.
        switch(kind){
            case 1: { // The full-size glass and the split preview have different diameters.
                float scale=sqrtf(dotRoom(y,y));
                glass=fminf(1,fmaxf(0,(scale-1)*1.074f));
                c=c+y*(-.006f);depth=.0125f+.0215f*scale;along=.018f;
                break;
            }
            case 2: { // Keep the printed face clear. Pinch at the bottom edge.
                if(dotRoom(x.cross(y),x.cross(y))<.0001f)return;
                right=unitRoom(x.cross(y))*(-side);
                up=unitRoom(x)*side;back=right.cross(up);
                origin=c+up*.0315f+back*.094f+right*(.020f*side);
                prop=kind;valid=true;return;
            }
            case 42: c=c+y*(-.049f);depth=.026f;along=.016f;height=.014f;break; // seated doll
            case 3: c=c+y*(-.048f);shaft=y*(-1);depth=.0212f;break; // ice pick
            case 4: c=c+y*.052f;depth=.018f;height=.0395f;break; // bell
            case 5: c=c+y*(-.009f);depth=.024f;along=.012f;break; // lighter
            case 6: c=c+y*(-.006f);shaft=y*(-1);depth=.022f;break; // syringe
            case 7: c=c+y*(-.017f);depth=.024f;height=.0125f;along=.016f;break; // key loop
            case 8: c=c+y*(-.044f);break; // mallet
            case 10: c=c+x*.006f+y*(-.008f);shaft=y+x*(-.40f);depth=.026f;along=.018f;break;
            default:return;
        }
        if(dotRoom(shaft,shaft)<.0001f)return;
        up=unitRoom(shaft);
        auto lateral=[&](RoomPoint v){return v+up*(-dotRoom(v,up));};
        auto toward=lateral(c*(-1));
        if(dotRoom(toward,toward)<.0004f)toward=lateral({0,0,1});
        if(dotRoom(toward,toward)<.0004f)toward=lateral({1,0,0});
        toward=unitRoom(toward);
        // An aim pose can point straight down. Do not roll the whole fist
        // sideways or flip it at the pole of the controller direction.
        auto w=lateral(wrist);
        toward=unitRoom(toward+w*fmaxf(0,dotRoom(toward,w)));
        float turn=kind==10?.20f:kind==4?.95f:.78f;
        back=unitRoom(toward+up.cross(toward)*(side*turn));
        if(kind==5){
            // The engraved face stays visible. Fingers come around its narrow edge.
            auto edge=unitRoom(x);
            if(dotRoom(edge,up.cross(toward))*side<0)edge=edge*(-1);
            back=unitRoom(edge+toward*.18f);
        }
        right=unitRoom(up.cross(back));
        back=right.cross(up);
        origin=c+right*(depth*side)+up*height+back*along;
        prop=kind;valid=true;
    }
};
