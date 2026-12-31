#pragma once
#include <stdint.h>

// Pure Slate draw-list policy shared by pukevr.cpp and its offline regression.
// Resource identities stay opaque here; native texture names are verified on
// the exported UMG assets (BeforeStart_V2_Obi, T_CardCheck and CoinFlip).
namespace slate_mask {

enum Role : unsigned char {
    Other = 0,
    Card,
    HandArt,
    Fee,
    Check,
    Info,
    Help,
    Backdrop,
    DiscardCheck,
    Player,
    Wallet,
    Coin
};

inline char lowerAscii(char c)
{
    return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c;
}

inline bool prefix(const char* s, const char* p)
{
    if (!s || !p) return false;
    while (*p) {
        if (lowerAscii(*s++) != lowerAscii(*p++)) return false;
    }
    return true;
}

inline bool equal(const char* s, const char* p)
{
    if (!s || !p) return false;
    while (*s && *p) {
        if (lowerAscii(*s++) != lowerAscii(*p++)) return false;
    }
    return !*s && !*p;
}

inline Role roleFromName(const char* name)
{
    if (!name || !*name) return Other;
    if (equal(name, "T_MainGame_BeforeStart_V2_Obi")) return Backdrop;
    if (prefix(name, "T_CardCheck")) return DiscardCheck;
    if (equal(name, "daialgue_0316")) return Info;
    if (equal(name, "HELP_ICON")) return Help;
    if (equal(name, "T_StatusCheckButton_Fill")) return Check;
    if (prefix(name, "T_COINFLIP")) return Coin;
    if (prefix(name, "Bacchus_GUI_10_CoinFlip")) return Coin;
    if (prefix(name, "MID_M_SkillCard")) return Card;
    if (prefix(name, "Bacchus_GUI_06_HandUI")) return HandArt;
    if (prefix(name, "MID_BaseM_T2DArrayAnimation") ||
        prefix(name, "BaseM_T2DArrayAnimation")) return HandArt;
    return Other;
}

struct Input {
    bool gesture;      // [table] Enabled; never hide the native UI when off
    bool hand;         // a hand/card/choice page is present this frame
    bool discard;      // UiLayout::handInfo().discard (or equivalent fallback)
    bool handCheck;    // the native "view hand" button is present
    bool status;       // the native "view status" button is present
    bool coin;         // skill-owned coin play is live or still fading
};

struct Plan {
    bool active;
    bool stripCards;
    bool stripHandArt;
    bool stripBackdrop;
    bool stripHandCheck;
    bool stripDiscardInfo;
    bool stripDiscardCheck;
    bool stripCoin;
    bool keepInfo;
    bool keepCheck;
};

inline Plan makePlan(const Input& in)
{
    Plan p{};
    if (!in.gesture) return p;
    p.active = in.hand || in.coin;
    if (in.hand) {
        p.stripCards = true;
        p.stripHandArt = true;
        p.stripBackdrop = true;
        p.stripDiscardCheck = true;
        // T_StatusCheckButton_Fill is shared by both native buttons. Only
        // drop it when the scanned layout says this instance is HandCheck.
        p.stripHandCheck = in.handCheck && !in.status;
        p.stripDiscardInfo = in.discard;
        p.keepInfo = true;
        p.keepCheck = in.status;
    }
    if (in.coin) p.stripCoin = true;
    return p;
}

} // namespace slate_mask
