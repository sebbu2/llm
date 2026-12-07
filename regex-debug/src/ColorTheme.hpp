#pragma once
#include <imgui.h>

struct HighlightPalette {
    bool colorizeEnabled = true;

    ImU32 activeStepTokenBg   = IM_COL32(66, 135, 245, 130);
    ImU32 policyWarnBg        = IM_COL32(235, 175, 45, 110);
    ImU32 policyBlockedBg     = IM_COL32(225, 65, 65, 130);

    ImU32 matchSpanBg         = IM_COL32(55, 195, 110, 95);
    ImU32 backtrackSpanBg     = IM_COL32(240, 125, 45, 125);
    ImU32 cursorLineCol       = IM_COL32(255, 230, 90, 230);

    ImU32 groupColors[6] = {
        IM_COL32(80, 200, 120, 105),  // $0 / full match
        IM_COL32(95, 165, 255, 110),  // $1
        IM_COL32(235, 130, 225, 110), // $2
        IM_COL32(250, 195, 85, 110),  // $3
        IM_COL32(90, 220, 215, 110),  // $4
        IM_COL32(215, 145, 255, 110)  // $5+
    };
};
