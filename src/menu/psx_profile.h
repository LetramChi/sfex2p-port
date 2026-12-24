// Los 24 botones de un control, en el orden que usan los archivos de controles
// (de recomp-ui, consoles/psx/psx_profile.h; ver LICENSE).
#ifndef SFEX_PSX_PROFILE_H
#define SFEX_PSX_PROFILE_H

typedef struct ButtonDef { const char* label; int code; } ButtonDef;
static const ButtonDef kPsxPadButtons[] = {
    { "Up", 0 }, { "Down", 1 }, { "Left", 2 }, { "Right", 3 },
    { "Triangle", 4 }, { "Circle", 5 }, { "Cross", 6 }, { "Square", 7 },
    { "L1", 8 }, { "L2", 9 }, { "R1", 10 }, { "R2", 11 },
    { "L3", 12 }, { "R3", 13 }, { "Start", 14 }, { "Select", 15 },
    { "L-Stick Up", 16 }, { "L-Stick Down", 17 }, { "L-Stick Left", 18 }, { "L-Stick Right", 19 },
    { "R-Stick Up", 20 }, { "R-Stick Down", 21 }, { "R-Stick Left", 22 }, { "R-Stick Right", 23 },
};
#define LNG_PSX_PAD_BUTTON_COUNT ((int)(sizeof(kPsxPadButtons) / sizeof(kPsxPadButtons[0])))

#endif
