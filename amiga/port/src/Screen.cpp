/* Port replacement for Screen.cpp: no window. The renderer handle is the
 * backend's single renderer (see compat/SDL3/SDL.h). */
#define GAMESCREEN_DEFINITION
#include "Screen.h"
#include "Constants.h"
#include "Graphics.h"


void ScreenSettings_default(struct ScreenSettings* s)
{
    s->windowDisplay = 0;
    s->windowWidth = SCREEN_WIDTH_PIXELS * 2;
    s->windowHeight = SCREEN_HEIGHT_PIXELS * 2;
    s->fullscreen = false;
    s->useVsync = true;
    s->scalingMode = SCALING_INTEGER;
    s->linearFilter = false;
    s->badSignal = false;
}

void Screen::init(const struct ScreenSettings* settings)
{
    windowDisplay = settings->windowDisplay;
    windowWidth = settings->windowWidth;
    windowHeight = settings->windowHeight;
    isWindowed = !settings->fullscreen;
    isFiltered = settings->linearFilter;
    scalingMode = settings->scalingMode;
    vsync = settings->useVsync;
    badSignalEffect = settings->badSignal;
    m_window = NULL;
    m_renderer = vvv_renderer;
}
void Screen::destroy(void) {}
void Screen::GetSettings(struct ScreenSettings* s)
{
    s->windowDisplay = windowDisplay;
    s->windowWidth = windowWidth;
    s->windowHeight = windowHeight;
    s->fullscreen = !isWindowed;
    s->useVsync = vsync;
    s->scalingMode = scalingMode;
    s->linearFilter = isFiltered;
    s->badSignal = badSignalEffect;
}
void Screen::LoadIcon(void) {}
void Screen::ResizeScreen(int, int) {}
void Screen::ResizeToNearestMultiple(void) {}
void Screen::GetScreenSize(int* x, int* y) { *x = SCREEN_WIDTH_PIXELS; *y = SCREEN_HEIGHT_PIXELS; }
extern "C" void vvv_present(void);
void Screen::RenderPresent(void) { vvv_present(); }
void Screen::toggleFullScreen(void) {}
void Screen::toggleScalingMode(void) {}
void Screen::toggleLinearFilter(void) {}
void Screen::toggleVSync(void) {}
void Screen::recacheTextures(void) {}
bool Screen::isForcedFullscreen(void) { return false; }
