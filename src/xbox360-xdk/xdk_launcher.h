#pragma once

// Shows the ButterscotchX launcher on `device` (IDirect3DDevice9*) and writes the chosen
// data.win path to outPath. Returns false when nothing was chosen or it could not start.
bool XdkLauncher_run(void* device, char* outPath, int outSize);
