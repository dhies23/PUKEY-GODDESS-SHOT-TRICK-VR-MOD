#pragma once

// UE 5.8 Steam Shipping builds. Code, read-only data and globals moved
// independently. Never infer a new layout from a single matching entry.
struct GameBuild {
    DWORD steam,stamp,draw,engine,slate,playerView,cinema,glassCall,project,objects,names;
    DWORD selector,selectorClass,glass;
};
static constexpr GameBuild gameBuilds[]={
    {27263398,0xe5534ab5,0x287c3f0,0x89a3348,0x31bc900,0x2c7ca40,0x2c8e94f,
     0x2c7b68d,0x287bc70,0x891db00,0x884fb10,0x7858c00,0x8afbf48,0x7907f90},
    {27430232,0x8ed99cff,0x287c2d0,0x89a1348,0x31bc780,0x2c7c920,0x2c8e82f,
     0x2c7b56d,0x287bb50,0x891bb00,0x884db10,0x78579f0,0x8af9f48,0x7907000}
};
inline const GameBuild* gameBuildFor(DWORD stamp){
    for(auto& build:gameBuilds)if(build.stamp==stamp)return &build;
    return nullptr;
}
