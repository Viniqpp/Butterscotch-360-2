#pragma once

// Shows the ButterscotchX launcher on `device` (IDirect3DDevice9*) and writes the chosen
// data.win path to outPath. Returns false when nothing was chosen or it could not start.
bool XdkLauncher_run(void* device, char* outPath, int outSize);

// Loading screen on its own thread while a data.win is parsed; hide before the renderer
// takes the device (both are no-ops when it could not start).
void XdkLauncher_showLoading(void* device);
void XdkLauncher_hideLoading();      // stops the thread; the screen stays drawable
void XdkLauncher_drawLoadingFrame(float progress); // main thread, progress 0..1
void XdkLauncher_endLoading();       // frees the loading screen
bool XdkLauncher_fastLoadEnabled();  // launcher setting: compress and preload textures
