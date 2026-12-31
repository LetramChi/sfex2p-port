// Colors of the simple menu (without OpenGL). The F1 one has its own (psx_menu_panel.cpp).
#ifndef SFEX_MENU_THEME_H
#define SFEX_MENU_THEME_H

typedef struct LngColor { float r, g, b; } LngColor;
typedef struct LauncherTheme { LngColor panel, control_hovered, border, accent2, text, text_muted; } LauncherTheme;
static const LauncherTheme kMenuTheme = {
    {0.071f, 0.094f, 0.149f}, {0.129f, 0.176f, 0.271f}, {0.157f, 0.196f, 0.282f},
    {0.180f, 0.490f, 1.000f}, {0.910f, 0.925f, 0.961f}, {0.494f, 0.541f, 0.639f},
};

#endif
