#pragma once
// The coin in Table.pvm has its skull on +Z and the red side on -Z.
// Shared with the offline hand replay. Mirror X only for the left glove.
struct CoinPose {
    static RoomPoint palmOffset(){return {-.0162f,-.030f,.004f};}
    static RoomPoint thumbCoinPoint(){return {-.05035f,-.006f,-.038f};}
    static RoomPoint palmNormal(){return {-1,0,0};}
};
