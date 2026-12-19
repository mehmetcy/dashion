#pragma once
#include "nextion.h"

// Splash screen with the animated logo (blocks for about 3 s).
void uiSplash(Nextion& nx);

// Main screen: status bar + pages of gauges. Call uiLoop() as often as possible.
void uiBegin(Nextion& nx);
void uiLoop();

// Page change by `dir` pages (also used by the serial test commands)
void uiStep(int dir);
