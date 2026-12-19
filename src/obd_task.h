#pragma once

// Starts the OBD task on core 0 (next to the Bluetooth stack).
// In DEMO_MODE it generates simulated values instead.
void obdTaskStart();

// Forget the saved adapter and scan again (called from the UI).
void obdForgetAdapter();
