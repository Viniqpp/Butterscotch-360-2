// Butterscotch Xbox 360 ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â XDK Entry Point
// Uses official Xbox 360 SDK: D3D9, XAudio2, XInputGetState

#include <xtl.h>
#include <d3d9.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>


// Core headers ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â compiled as C++ alongside the .c files (via /TP flag)
#include "runner.h"
#include "runner_keyboard.h"
#include "runner_gamepad.h"
#include <malloc.h>
#include "vm.h"
#include "xdk_launcher.h"
#include "data_win.h"
#include "json_reader.h"
#include "utils.h"
#include "log.h"
#include "profiler.h"
#include "stb_ds.h"

#include "d3d9_renderer.h"
#include "xaudio2_audio.h"
#include "xdk_file_system.h"
static bool g_captureRequested; // Back + RB pressed: capture the next presented frame

// Debug output is invisible on a retail/RGH console without xbdm, so mirror
// every line to game:\butterscotch.log. Write-through keeps the last lines
// on disk even if the console crashes or powers off.
// shortcut: one unbuffered write per line is slow; fine while the port is being brought up.
extern "C" ULONG __cdecl DbgPrint(const char* format, ...); // kernel export; Xenia copies it into xenia.log
static HANDLE g_logFile = INVALID_HANDLE_VALUE;
static void xdkWriteLog(const char* text) {
    DbgPrint("%s", text);
    static bool openTried = false; // read-only game:\ (Xenia, discs): don't retry per line
    if (!openTried) {
        openTried = true;
        // Appended across runs: a crash (or console power-off) is followed by a relaunch, and
        // chapter switches relaunch too, so overwriting would lose the interesting run.
        g_logFile = CreateFileA("game:\\butterscotch.log", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, NULL);
        if (g_logFile != INVALID_HANDLE_VALUE) {
            if (GetFileSize(g_logFile, NULL) > 2u * 1024u * 1024u) { // keep it small: start over
                SetFilePointer(g_logFile, 0, NULL, FILE_BEGIN);
                SetEndOfFile(g_logFile);
            }
            SetFilePointer(g_logFile, 0, NULL, FILE_END);
            DWORD written = 0;
            const char* mark = "\n===== new run =====\n";
            WriteFile(g_logFile, mark, (DWORD)strlen(mark), &written, NULL);
        }
    }
    if (g_logFile == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(g_logFile, text, (DWORD)strlen(text), &written, NULL);
}

void xdkLog(const char* format, ...) { // also used by xdk_launcher.cpp
    char line[1024];
    va_list va;
    va_start(va, format);
    vsnprintf(line, sizeof(line), format, va); // compat_msvc.h wrapper: always terminated
    va_end(va);
    xdkWriteLog(line);
}

// The core's log.c forwards every log line to the platform (cli/main.c has the desktop one).
void platformLog(const logType type, const char* format, va_list va) {
    char line[1024];
    vsnprintf(line, sizeof(line), format, va);
    xdkWriteLog(type == LOG_TYPE_ERROR ? "BS error: " : type == LOG_TYPE_WARNING ? "BS warning: " : "BS: ");
    xdkWriteLog(line);
}

// game_change(working_directory, "-game <path>") -> g_nextGame, a game:\ path.
// Segments are normalised so ".." never climbs above game:\ (where the launcher sits).
static char g_nextGame[256];
static char g_nextArgs[256];
// The running game's folder: "game:" for a game at the root, or game:\games\<Group>\<Name>
// style folders below it. game_change paths and the save area are relative to it.
static char g_gameRoot[260] = "game:";

static void xdkSetGameRoot(const char* dataWinPath) {
    // game:\games\Deltarune\chapter5_windows\data.win -> game:\games\Deltarune
    // game:\games\Other\MyGame\data.win -> game:\games\Other\MyGame
    strcpy(g_gameRoot, "game:");
    if (_strnicmp(dataWinPath, "game:\\games\\", 12)) return;
    const char* p = dataWinPath + 12;
    const char* end = strchr(p, '\\');
    if (!end) return;
    if (!_strnicmp(p, "Other\\", 6)) { // one more level: Other\<Name>
        const char* next = strchr(end + 1, '\\');
        if (next) end = next;
    }
    snprintf(g_gameRoot, sizeof(g_gameRoot), "%.*s", (int)(end - dataWinPath), dataWinPath);
}

static void xdkPrepareGameChange(Runner* runner) {
    const char* params = runner->pendingLaunchParameters;
    const char* wd = runner->pendingWorkingDirectory ? runner->pendingWorkingDirectory : "";
    const char* rel = strstr(params, "-game");
    rel = rel ? rel + 5 : params;
    while (*rel == ' ') rel++;
    bool quoted = *rel == '"';
    if (quoted) rel++;
    // The path ends at its closing quote or the first space; the rest are game
    // arguments (Deltarune: "launcher switch_-1 returning_0") for parameter_string().
    size_t relLen = strcspn(rel, quoted ? "\"" : " ");
    const char* rest = rel + relLen + (quoted && rel[relLen] ? 1 : 0);
    while (*rest == ' ') rest++;
    snprintf(g_nextArgs, sizeof(g_nextArgs), "%s", rest);
    char joined[512];
    // An absolute host path (C:\...) means nothing on the console: keep only the relative part.
    snprintf(joined, sizeof(joined), "%s\\%.*s", strchr(wd, ':') ? "" : wd, (int)relLen, rel);
    strcpy(g_nextGame, g_gameRoot);
    for (char* seg = strtok(joined, "\\/"); seg; seg = strtok(NULL, "\\/")) {
        if (!strcmp(seg, ".") || !seg[0]) continue;
        if (!strcmp(seg, "..")) {
            char* last = strrchr(g_nextGame, '\\');
            if (last) *last = '\0';
            continue;
        }
        if (strlen(g_nextGame) + strlen(seg) + 2 >= sizeof(g_nextGame)) break;
        strcat(g_nextGame, "\\");
        strcat(g_nextGame, seg);
    }
    xdkLog("BS: game_change(\"%s\", \"%s\") -> %s [%s]\n", wd, params, g_nextGame, g_nextArgs);
}

// ===[ POSIX clock polyfill implementation ]===
double _xdk_monotonic_ms(void) {
    LARGE_INTEGER freq, counter;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0 ||
        !QueryPerformanceCounter(&counter)) {
        return (double)GetTickCount();
    }
    return (double)counter.QuadPart / (double)freq.QuadPart * 1000.0;
}

// Screen dimensions (720p native)
static int SCREEN_WIDTH = 1280; // replaced by the console's video mode in main()
static int SCREEN_HEIGHT = 720;

// ===[ Controller Mapping ]===

typedef struct {
    WORD xpadButton;
    int32_t gmlKey;
} XpadMapping;

static XpadMapping* xpadMappings = NULL;
static int xpadMappingCount = 0;
static WORD prevButtons = 0;
static BYTE prevLeftTrigger = 0;
static BYTE prevRightTrigger = 0;

static void setupDefaultMappings(void) {
    static XpadMapping defaults[] = {
        { XINPUT_GAMEPAD_DPAD_UP,    38 },  // VK_UP
        { XINPUT_GAMEPAD_DPAD_DOWN,  40 },  // VK_DOWN
        { XINPUT_GAMEPAD_DPAD_LEFT,  37 },  // VK_LEFT
        { XINPUT_GAMEPAD_DPAD_RIGHT, 39 },  // VK_RIGHT
        { XINPUT_GAMEPAD_A,          13 },  // VK_RETURN (confirm)
        { XINPUT_GAMEPAD_B,          16 },  // VK_SHIFT (cancel)
        { XINPUT_GAMEPAD_X,          17 },  // VK_CONTROL
        { XINPUT_GAMEPAD_Y,          88 },  // 'X' key
        { XINPUT_GAMEPAD_START,      27 },  // VK_ESCAPE (menu)
        { XINPUT_GAMEPAD_BACK,       27 },  // VK_ESCAPE
    };
    xpadMappings = (XpadMapping*)malloc(sizeof(defaults));
    if (!xpadMappings) {
        xpadMappingCount = 0;
        xdkLog("BS: default controller mapping allocation failed\n");
        return;
    }
    memcpy(xpadMappings, defaults, sizeof(defaults));
    xpadMappingCount = sizeof(defaults) / sizeof(XpadMapping);
}

static float xdkNormalizeStick(SHORT value) {
    return value < 0 ? (float)value / 32768.0f : (float)value / 32767.0f;
}

// Publish the physical XInput state through the modern RunnerGamepad API as
// well as the legacy keyboard mappings below. Edge transitions are generated
// once per simulated game frame, not once per outer polling iteration.
static void updateNativeGamepad(Runner* runner, const XINPUT_GAMEPAD* pad, bool connected) {
    if (!runner || !runner->gamepads) return;
    RunnerGamepadState* state = runner->gamepads;
    bool previous[GP_BUTTON_COUNT];
    for (int i = 0; i < GP_BUTTON_COUNT; i++)
        previous[i] = state->slots[0].buttonDown[i];

    RunnerGamepad_beginFrame(state);
    GamepadSlot* slot = &state->slots[0];
    for (int i = 0; i < GP_BUTTON_COUNT; i++)
        slot->buttonDownPrev[i] = previous[i];

    slot->connected = connected;
    if (connected && pad) {
        slot->jid = 0;
        strcpy(slot->description, "Xbox 360 Controller");
        strcpy(slot->guid, "xinput:0");

        bool down[GP_BUTTON_COUNT] = { false };
        float values[GP_BUTTON_COUNT] = { 0.0f };
        down[0] = (pad->wButtons & XINPUT_GAMEPAD_A) != 0;
        down[1] = (pad->wButtons & XINPUT_GAMEPAD_B) != 0;
        down[2] = (pad->wButtons & XINPUT_GAMEPAD_X) != 0;
        down[3] = (pad->wButtons & XINPUT_GAMEPAD_Y) != 0;
        down[6] = (pad->wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
        down[7] = (pad->wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
        down[8] = (pad->wButtons & XINPUT_GAMEPAD_BACK) != 0;
        down[9] = (pad->wButtons & XINPUT_GAMEPAD_START) != 0;
        down[10] = (pad->wButtons & XINPUT_GAMEPAD_LEFT_THUMB) != 0;
        down[11] = (pad->wButtons & XINPUT_GAMEPAD_RIGHT_THUMB) != 0;
        down[12] = (pad->wButtons & XINPUT_GAMEPAD_DPAD_UP) != 0;
        down[13] = (pad->wButtons & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
        down[14] = (pad->wButtons & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
        down[15] = (pad->wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;

        values[4] = (float)pad->bLeftTrigger / 255.0f;
        values[5] = (float)pad->bRightTrigger / 255.0f;
        down[4] = values[4] >= slot->triggerThreshold;
        down[5] = values[5] >= slot->triggerThreshold;
        for (int i = 0; i < GP_BUTTON_COUNT; i++) {
            if (i != 4 && i != 5) values[i] = down[i] ? 1.0f : 0.0f;
        }

        slot->axisValue[0] = xdkNormalizeStick(pad->sThumbLX);
        slot->axisValue[1] = -xdkNormalizeStick(pad->sThumbLY);
        slot->axisValue[2] = xdkNormalizeStick(pad->sThumbRX);
        slot->axisValue[3] = -xdkNormalizeStick(pad->sThumbRY);
        for (int i = 0; i < GP_BUTTON_COUNT; i++) {
            slot->buttonDown[i] = down[i];
            slot->buttonValue[i] = values[i];
            slot->buttonPressed[i] = down[i] && !previous[i];
            slot->buttonReleased[i] = !down[i] && previous[i];
        }
        state->connectedCount = 1;
    } else {
        memset(slot->buttonDown, 0, sizeof(slot->buttonDown));
        memset(slot->buttonValue, 0, sizeof(slot->buttonValue));
        memset(slot->axisValue, 0, sizeof(slot->axisValue));
        slot->description[0] = '\0';
        slot->guid[0] = '\0';
        state->connectedCount = 0;
    }
}

// Mirrors the modern platformSwapBuffers() hook: finish the D3D scene only
// after the GUI pass has been drawn, then present the completed back buffer.
static void platformSwapBuffers(D3D9Renderer* renderer) {
    if (!renderer || !renderer->pd3dDevice) return;
    IDirect3DDevice9* device = (IDirect3DDevice9*)renderer->pd3dDevice;

    if (g_captureRequested && renderer->sceneActive) { // Back + RB: save what the GPU drew
        g_captureRequested = false;
        static int captureIndex = 0;
        D3D9Renderer_capture((Renderer*)renderer, captureIndex++);
    }
    if (renderer->sceneActive) {
        HRESULT hr = device->EndScene();
        renderer->sceneActive = false;
        if (FAILED(hr)) xdkLog("BS: EndScene failed: 0x%08X\n", (unsigned)hr);
    }

    HRESULT hr = device->Present(NULL, NULL, NULL, NULL);
    if (FAILED(hr)) xdkLog("BS: Present failed: 0x%08X\n", (unsigned)hr);
}

static void shutdownXdk(Runner* runner, VMContext* vm, Renderer* renderer,
                        XdkAudioSystem* xdkAudio, DataWin* dataWin,
                        XdkFileSystem* xdkFs, JsonValue* configRoot,
                        IDirect3DDevice9* device, IDirect3D9* d3d) {
    // Runner_free closes outstanding FileSystem handles and resets the VM,
    // so its dependencies must remain alive until it has completed.
    if (runner) Runner_free(runner);

    if (xdkAudio && xdkAudio->base.vtable && xdkAudio->base.vtable->destroy)
        xdkAudio->base.vtable->destroy((AudioSystem*)xdkAudio);
    if (renderer && renderer->vtable && renderer->vtable->destroy)
        renderer->vtable->destroy(renderer);
    if (vm) VM_free(vm);
    if (dataWin) DataWin_free(dataWin);
    if (configRoot) JsonReader_free(configRoot);
    free(xdkFs);

    if (device) device->Release();
    if (d3d) d3d->Release();
    free(xpadMappings);
    xpadMappings = NULL;
    xpadMappingCount = 0;
}

void XdkBuiltins_register(VMContext* vm); // xdk_builtins.cpp

// game:\INPUT.TXT: scripted pad input for unattended tests. One press per line,
// "<game step> <steps held> <BUTTON>[+BUTTON...]", e.g. "600 6 A" or "640 4 DOWN".
typedef struct { uint32_t start, length; WORD mask; } XdkScriptedPress;
static XdkScriptedPress g_inputScript[512];
static int g_inputScriptCount;
static uint32_t g_scriptStep; // game steps run so far

static void xdkLoadInputScript(void) {
    FILE* f = fopen("game:\\INPUT.TXT", "rb");
    if (!f) return;
    static const struct { const char* name; WORD mask; } names[] = {
        { "A", XINPUT_GAMEPAD_A }, { "B", XINPUT_GAMEPAD_B }, { "X", XINPUT_GAMEPAD_X },
        { "Y", XINPUT_GAMEPAD_Y }, { "START", XINPUT_GAMEPAD_START }, { "BACK", XINPUT_GAMEPAD_BACK }, { "RB", XINPUT_GAMEPAD_RIGHT_SHOULDER },
        { "UP", XINPUT_GAMEPAD_DPAD_UP }, { "DOWN", XINPUT_GAMEPAD_DPAD_DOWN },
        { "LEFT", XINPUT_GAMEPAD_DPAD_LEFT }, { "RIGHT", XINPUT_GAMEPAD_DPAD_RIGHT },
    };
    char line[128], buttons[96];
    unsigned start, length;
    while (g_inputScriptCount < 512 && fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%u %u %95s", &start, &length, buttons) != 3) continue;
        WORD mask = 0;
        for (char* b = strtok(buttons, "+"); b; b = strtok(NULL, "+"))
            for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++)
                if (!strcmp(b, names[k].name)) mask |= names[k].mask;
        XdkScriptedPress press = { start, length, mask };
        g_inputScript[g_inputScriptCount++] = press;
    }
    fclose(f);
    xdkLog("BS: INPUT.TXT: %d scripted presses\n", g_inputScriptCount);
}

// Watchdog: when the game stops stepping for 5 seconds (an endless GML loop or a
// stuck wait), log the GML call stack and bytecode position once so freezes
// reported from the console or Xenia can be traced.
extern volatile const char* g_d3dPhase; // d3d9_renderer.cpp
static VMContext* volatile g_watchVm;
static volatile uint32_t g_loopTick; // bumped every main-loop iteration

static DWORD WINAPI xdkWatchdog(LPVOID) {
    uint32_t lastTick = g_loopTick, stuckFor = 0;
    bool reported = false;
    for (;;) {
        Sleep(1000);
        uint32_t tick = g_loopTick;
        if (tick != lastTick) { lastTick = tick; stuckFor = 0; reported = false; continue; }
        if (++stuckFor < 5 || reported || !g_watchVm) continue;
        reported = true;
        VMContext* vm = g_watchVm; // racy read of a stopped thread's state: diagnostics only
        xdkLog("BS: HANG: no progress for 5s at step %u, bytecode ip=0x%X\n", g_scriptStep, (unsigned)vm->ip);
        xdkLog("BS: HANG:   renderer step: %s\n", (const char*)g_d3dPhase);
        int depth = 0;
        for (CallFrame* f = vm->currentCallFrame; f && depth < 12; f = f->parent, depth++)
            if (f->codeIndex < vm->dataWin->code.count)
                xdkLog("BS: HANG:   in %s\n", vm->dataWin->code.entries[f->codeIndex].name);
    }
}

// CONFIG.JSN "heapCheck": true validates the heap after every step and draw and logs
// the first phase that finds it damaged (slow; for tracking memory corruption).
static bool g_heapCheck;
static bool g_profile; // CONFIG.JSN "profile": true logs the costliest GML code with every perf line
static bool g_heapReported;
static void xdkHeapCheck(const char* phase, Runner* runner) {
    if (!g_heapCheck || g_heapReported) return;
    int status = _heapchk();
    if (status == _HEAPOK || status == _HEAPEMPTY) return;
    g_heapReported = true;
    xdkLog("BS: HEAP CORRUPTED after %s (status %d) at step %u, room %s\n", phase, status, g_scriptStep,
           runner && runner->currentRoom ? runner->currentRoom->name : "?");
}

// With "heapCheckRoom", the heap is also validated around every builtin call while
// that room is current, naming the first call that leaves it damaged.
static char g_heapCheckRoom[64];
static const char* volatile g_lastBuiltin; // for the crash report below
static void xdkBuiltinHeapHook(VMContext* ctx, const char* name, bool before) {
    if (before) g_lastBuiltin = name;
    if (g_heapReported || !g_heapCheckRoom[0]) return;
    if (before && strstr(name, "free") || before && strstr(name, "destroy") || before && strstr(name, "delete") ||
        before && strstr(name, "clear") || before && strstr(name, "surface") || before && !strncmp(name, "ds_", 3)) {
        Runner* r = ctx->runner; // log memory-releasing calls in the checked room: the last one before a crash is the suspect
        if (r && r->currentRoom && r->currentRoom->name && !strcmp(r->currentRoom->name, g_heapCheckRoom))
            xdkLog("BS: call %s in %s\n", name, VM_getCurrentCallFrameCodeName(ctx));
    }
    Runner* runner = ctx->runner;
    if (!runner || !runner->currentRoom || !runner->currentRoom->name ||
        strcmp(runner->currentRoom->name, g_heapCheckRoom)) return;
    int status = _heapchk();
    if (status == _HEAPOK || status == _HEAPEMPTY) return;
    g_heapReported = true;
    xdkLog("BS: HEAP CORRUPTED %s builtin %s, in %s (status %d) at step %u\n", before ? "before" : "after",
           name, VM_getCurrentCallFrameCodeName(ctx), status, g_scriptStep);
}

// A crash inside a game step logs the GML script and the last builtin it called,
// then continues to Xenia's/the console's normal crash handling.
static int xdkCrashFilter(unsigned long code) {
    VMContext* vm = g_watchVm;
    xdkLog("BS: CRASH 0x%08lX during step %u: last builtin %s, script %s\n", code, g_scriptStep,
           g_lastBuiltin ? g_lastBuiltin : "?",
           vm && vm->currentCallFrame ? VM_getCurrentCallFrameCodeName(vm) : "?");
    return EXCEPTION_CONTINUE_SEARCH;
}

static void xdkStepGuarded(Runner* runner) {
    __try {
        Runner_step(runner);
    } __except (xdkCrashFilter(GetExceptionCode())) {
    }
}

// Test aid, CONFIG.JSN "warpRoom": "<room name>", "warpStep": N: at game step N the game
// goes to that room with its own room_goto (after a save was loaded through INPUT.TXT).
static char g_warpRoom[64];
static uint32_t g_warpStep;

static void xdkMaybeWarp(VMContext* vm) {
    if (!g_warpRoom[0] || g_scriptStep != g_warpStep) return;
    DataWin* dw = vm->dataWin;
    for (uint32_t i = 0; i < dw->room.count; i++) {
        if (!dw->room.rooms[i].name || strcmp(dw->room.rooms[i].name, g_warpRoom)) continue;
        BuiltinFunc roomGoto = VM_findBuiltin(vm, "room_goto");
        RValue arg = RValue_makeReal((GMLReal)i);
        if (roomGoto) roomGoto(vm, &arg, 1);
        xdkLog("BS: warp to %s (room %u) at step %u\n", g_warpRoom, i, g_scriptStep);
        return;
    }
    xdkLog("BS: warp room %s not found\n", g_warpRoom);
}

// Diagnostic, CONFIG.JSN "hideObject": "<object name>": every instance of that object is
// kept invisible, to find which object causes a rendering problem on real hardware.
static char g_hideObject[256];

// "a,b*,*c*": comma-separated names; a leading/trailing * matches any prefix/suffix.
static bool xdkNameMatches(const char* name, const char* patterns) {
    if (!name) return false;
    char buf[64];
    for (const char* p = patterns; *p; ) {
        size_t len = strcspn(p, ",");
        if (len < sizeof(buf)) {
            memcpy(buf, p, len); buf[len] = 0;
            bool head = buf[0] == '*', tail = len > 0 && buf[len - 1] == '*';
            char* core = buf + (head ? 1 : 0);
            if (tail && len > 1) buf[len - 1] = 0;
            const char* hit = strstr(name, core);
            if (hit && (head || hit == name) && (tail || !strcmp(hit, core))) return true;
        }
        p += len;
        if (*p == ',') p++;
    }
    return false;
}

static void xdkHideObject(Runner* runner) {
    if (!g_hideObject[0]) return;
    DataWin* dw = runner->vmContext ? runner->vmContext->dataWin : NULL;
    if (!dw) return;
    for (ptrdiff_t i = 0; i < arrlen(runner->instances); i++) {
        Instance* inst = runner->instances[i];
        if (inst && inst->objectIndex >= 0 && (uint32_t)inst->objectIndex < dw->objt.count &&
            xdkNameMatches(dw->objt.objects[inst->objectIndex].name, g_hideObject))
            inst->visible = false;
    }
}

static WORD xdkScriptedButtons(uint32_t step) {
    WORD mask = 0;
    for (int i = 0; i < g_inputScriptCount; i++)
        if (step - g_inputScript[i].start < g_inputScript[i].length) mask |= g_inputScript[i].mask;
    return mask;
}

WORD xdkScriptedButtonsAt(uint32_t frame) { return g_inputScriptCount ? xdkScriptedButtons(frame) : 0; }

// ===[ Main Entry Point ]===

VOID __cdecl main() {
    xdkLog("BS: main() entered\n");

    XVIDEO_MODE videoMode;
    XGetVideoMode(&videoMode); // EDRAM caps the back buffer near 720p; the scaler handles 1080p output
    if (!videoMode.fIsWideScreen) {
        SCREEN_WIDTH = 640;
        SCREEN_HEIGHT = 480;
    }
    xdkLog("BS: video mode %dx%d\n", SCREEN_WIDTH, SCREEN_HEIGHT);

    IDirect3D9* pD3D = Direct3DCreate9(D3D_SDK_VERSION);
    if (!pD3D) { xdkLog("BS: FATAL: D3D create failed\n"); return; }
    xdkLog("BS: D3D9 created\n");

    D3DPRESENT_PARAMETERS d3dpp;
    ZeroMemory(&d3dpp, sizeof(d3dpp));
    d3dpp.BackBufferWidth        = SCREEN_WIDTH;
    d3dpp.BackBufferHeight       = SCREEN_HEIGHT;
    d3dpp.BackBufferFormat       = D3DFMT_A8R8G8B8;
    d3dpp.FrontBufferFormat      = D3DFMT_LE_X8R8G8B8;
    d3dpp.MultiSampleType        = D3DMULTISAMPLE_NONE;
    d3dpp.BackBufferCount        = 1;
    d3dpp.EnableAutoDepthStencil = TRUE;
    d3dpp.AutoDepthStencilFormat = D3DFMT_D24S8;
    d3dpp.SwapEffect             = D3DSWAPEFFECT_DISCARD;
    d3dpp.PresentationInterval   = D3DPRESENT_INTERVAL_ONE;

    IDirect3DDevice9* pd3dDevice = NULL;
    HRESULT hr = pD3D->CreateDevice(0, D3DDEVTYPE_HAL, NULL,
                                    D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                    &d3dpp, &pd3dDevice);
    if (FAILED(hr)) {
        xdkLog("BS: FATAL: CreateDevice failed\n");
        shutdownXdk(NULL, NULL, NULL, NULL, NULL, NULL, NULL, pd3dDevice, pD3D);
        return;
    }
    xdkLog("BS: D3D device created\n");


    // ===[ Locate data.win ]===
    // On Xbox 360, game content is at game:\ (DVD/HDD) or d:\ (dev kit)
    const char* dataWinPath = NULL;

    // Try multiple paths. Use fopen() for detection since it goes through
    // the Xbox CRT which handles game:\ paths reliably on both hardware and emulators.
    static const char* searchPaths[] = {
        "game:\\data.win",
        "game:\\butterscotch\\data.win",
        "d:\\data.win",
        "d:\\butterscotch\\data.win",
        NULL,
    };

    // A game_change (e.g. Deltarune's chapter select) relaunches this XEX with
    // the next data.win in the launch data; otherwise search the usual places.
    static char launchPath[520]; // "path\0arguments\0" from xdkPrepareGameChange
    const char* launchArgs = NULL;
    DWORD launchSize = 0;
    if (XGetLaunchDataSize(&launchSize) == ERROR_SUCCESS && launchSize > 0 && launchSize <= sizeof(launchPath) &&
        XGetLaunchData(launchPath, sizeof(launchPath)) == ERROR_SUCCESS) {
        launchPath[sizeof(launchPath) - 1] = '\0';
        size_t pathSize = strlen(launchPath) + 1;
        if (pathSize < launchSize) launchArgs = launchPath + pathSize;
        FILE* testFile = fopen(launchPath, "rb");
        if (testFile) {
            fclose(testFile);
            dataWinPath = launchPath;
            xdkLog("BS: game_change target %s\n", dataWinPath);
        }
    }

    // game:\BOOT.TXT ("chapter3_windows\data.win", optionally followed by a line of
    // arguments) skips straight to that game: used for unattended tests and by players
    // who want one chapter only.
    static char bootPath[260], bootArgs[256];
    if (!dataWinPath) {
        FILE* boot = fopen("game:\\BOOT.TXT", "rb");
        if (boot) {
            char line[200] = "";
            if (fgets(line, sizeof(line), boot)) {
                line[strcspn(line, "\r\n")] = 0;
                if (fgets(bootArgs, sizeof(bootArgs), boot)) bootArgs[strcspn(bootArgs, "\r\n")] = 0;
                sprintf(bootPath, "game:\\%s", line);
                FILE* testFile = fopen(bootPath, "rb");
                if (testFile) {
                    fclose(testFile);
                    dataWinPath = bootPath;
                    if (bootArgs[0]) launchArgs = bootArgs;
                    xdkLog("BS: BOOT.TXT target %s\n", dataWinPath);
                }
            }
            fclose(boot);
        }
    }

    xdkLoadInputScript();
    // Nothing chosen yet (no game_change, no BOOT.TXT) and a games\ folder: show the launcher.
    static char launcherPath[260];
    if (!dataWinPath && GetFileAttributesA("game:\\games") != INVALID_FILE_ATTRIBUTES &&
        XdkLauncher_run(pd3dDevice, launcherPath, sizeof(launcherPath)))
        dataWinPath = launcherPath;
    xdkLog("BS: searching for data.win\n");
    char msg[256];
    for (int i = 0; !dataWinPath && searchPaths[i]; i++) {
        xdkLog("BS: trying %s\n", searchPaths[i]);

        FILE* testFile = fopen(searchPaths[i], "rb");
        if (testFile) {
            fclose(testFile);
            dataWinPath = searchPaths[i];
            xdkLog("BS: found data.win at %s\n", dataWinPath);
            break;
        }
    }

    if (!dataWinPath) {
        xdkLog("BS: FATAL: data.win not found\n");
        shutdownXdk(NULL, NULL, NULL, NULL, NULL, NULL, NULL, pd3dDevice, pD3D);
        return;
    }
    if (strlen(dataWinPath) < sizeof(g_d3d9DataWinPath)) strcpy(g_d3d9DataWinPath, dataWinPath);
    xdkSetGameRoot(dataWinPath);
    XdkFileSystem_setGameRoot(g_gameRoot);
    xdkLog("BS: game root %s\n", g_gameRoot);
    { // Each data.win (e.g. every Deltarune chapter) has its own shaders\ folder.
        const char* slash = strrchr(dataWinPath, '\\');
        size_t dirLen = slash ? (size_t)(slash - dataWinPath + 1) : 0;
        if (dirLen + 9 < sizeof(g_d3d9ShaderDir)) {
            memcpy(g_d3d9ShaderDir, dataWinPath, dirLen);
            strcpy(g_d3d9ShaderDir + dirLen, "shaders\\");
        }
    }

    { MEMORYSTATUS m0; GlobalMemoryStatus(&m0); xdkLog("BS: parsing data.win (free=%uMB)\n", (unsigned)(m0.dwAvailPhys >> 20)); }

    DataWinParserOptions parseOpts;
    memset(&parseOpts, 0, sizeof(parseOpts));
    parseOpts.parseGen8 = true;  parseOpts.parseOptn = true;  parseOpts.parseLang = true;
    parseOpts.parseExtn = true;  parseOpts.parseSond = true;  parseOpts.parseAgrp = true;
    parseOpts.parseSprt = true;  parseOpts.parseBgnd = true;  parseOpts.parsePath = true;
    parseOpts.parseScpt = true;  parseOpts.parseGlob = true;  parseOpts.parseShdr = true;
    parseOpts.parseFont = true;  parseOpts.parseTmln = true;  parseOpts.parseObjt = true;
    parseOpts.parseRoom = true;  parseOpts.parseTgin = true;  parseOpts.parseTpag = true;  parseOpts.parseCode = true;
    parseOpts.parseVari = true;  parseOpts.parseFunc = true;  parseOpts.parseStrg = true;
    parseOpts.parseTxtr = true;  parseOpts.parseAudo = true;
    parseOpts.skipLoadingPreciseMasksForNonPreciseSprites = true;
    // 512 MB is shared by CPU and GPU: read texture/audio blobs and rooms from disk on demand
    // instead of keeping the whole data.win (126 MB for Deltarune Ch3) resident.
    parseOpts.lazyLoadTextures = true;
    parseOpts.lazyLoadAudio = true;
    parseOpts.lazyLoadRooms = true;
    XdkLauncher_showLoading(pd3dDevice);
    DataWin* dataWin = DataWin_parse(dataWinPath, parseOpts);

    if (!dataWin) {
        xdkLog("BS: FATAL: DataWin_parse returned NULL\n");
        XdkLauncher_hideLoading();
        shutdownXdk(NULL, NULL, NULL, NULL, NULL, NULL, NULL, pd3dDevice, pD3D);
        return;
    }
    { // Compressed texture/audio data kept in RAM (lazy loading keeps this near zero).
        uint64_t texBytes = 0, audioBytes = 0;
        for (uint32_t i = 0; i < dataWin->txtr.count; i++)
            if (dataWin->txtr.textures[i].blobData) texBytes += dataWin->txtr.textures[i].blobSize;
        for (uint32_t i = 0; i < dataWin->audo.count; i++)
            if (dataWin->audo.entries[i].data) audioBytes += dataWin->audo.entries[i].dataSize;
        xdkLog("BS: data.win parsed OK (resident blobs: textures %uMB, audio %uMB)\n",
               (unsigned)(texBytes >> 20), (unsigned)(audioBytes >> 20));
    }

    xdkLog("BS: game=%s\n", dataWin->gen8.displayName ? dataWin->gen8.displayName : "Unknown");

    // ===[ Load CONFIG.JSN (optional) ]===
    char configPath[512];
    const char* lastSlash = strrchr(dataWinPath, '\\');
    if (!lastSlash) lastSlash = strrchr(dataWinPath, '/');
    if (lastSlash) {
        size_t dirLen = (size_t)(lastSlash - dataWinPath + 1);
        memcpy(configPath, dataWinPath, dirLen);
        sprintf(configPath + dirLen, "CONFIG.JSN");
    } else {
        strcpy(configPath, "CONFIG.JSN");
    }

    JsonValue* configRoot = NULL;
    HANDLE hConfig = CreateFileA(configPath, GENERIC_READ, FILE_SHARE_READ,
                                 NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hConfig != INVALID_HANDLE_VALUE) {
        DWORD configSize = GetFileSize(hConfig, NULL);
        // CONFIG.JSN is optional and small. Reject invalid/oversized files
        // rather than allocating from an unchecked DWORD or parsing a partial read.
        if (configSize != INVALID_FILE_SIZE && configSize <= 1024U * 1024U) {
            char* configText = (char*)malloc((size_t)configSize + 1);
            if (configText) {
                DWORD bytesRead = 0;
                BOOL readOk = ReadFile(hConfig, configText, configSize, &bytesRead, NULL);
                if (readOk && bytesRead == configSize) {
                    configText[bytesRead] = '\0';
                    configRoot = JsonReader_parse(configText);
                    if (configRoot) xdkLog("Loaded CONFIG.JSN\n");
                } else {
                    xdkLog("Ignoring unreadable CONFIG.JSN\n");
                }
                free(configText);
            } else {
                xdkLog("Ignoring CONFIG.JSN: out of memory\n");
            }
        } else {
            xdkLog("Ignoring invalid or oversized CONFIG.JSN\n");
        }
        CloseHandle(hConfig);
    }

    // ===[ Create Subsystems ]===
    xdkLog("BS: creating subsystems\n");
    XdkFileSystem* xdkFs = XdkFileSystem_create(dataWinPath);
    FileSystem* fileSystem = (FileSystem*)xdkFs;

    XdkLauncher_hideLoading(); // the renderer takes the device back
    xdkLog("BS: creating renderer\n");
    Renderer* renderer = D3D9Renderer_create(pd3dDevice);
    // Launcher "fast load": every page DXT-compressed and preloaded before the first frame.
    bool fastLoad = XdkLauncher_fastLoadEnabled();
    if (renderer && fastLoad) ((D3D9Renderer*)renderer)->compressTextures = true;
    if (renderer && configRoot) { // CONFIG.JSN: "compressTextures": true compresses every page
        JsonValue* compress = JsonReader_getJsonValueByKey(configRoot, "compressTextures");
        if (compress && JsonReader_isBool(compress))
            ((D3D9Renderer*)renderer)->compressTextures = JsonReader_getBool(compress);
        JsonValue* hide = JsonReader_getJsonValueByKey(configRoot, "hideObject");
        if (hide && JsonReader_getString(hide)) strncpy(g_hideObject, JsonReader_getString(hide), sizeof(g_hideObject) - 1);
        JsonValue* warp = JsonReader_getJsonValueByKey(configRoot, "warpRoom");
        JsonValue* warpStep = JsonReader_getJsonValueByKey(configRoot, "warpStep");
        if (warp && JsonReader_getString(warp) && warpStep && JsonReader_isNumber(warpStep)) {
            strncpy(g_warpRoom, JsonReader_getString(warp), sizeof(g_warpRoom) - 1);
            g_warpStep = (uint32_t)JsonReader_getDouble(warpStep);
        }
        JsonValue* prof = JsonReader_getJsonValueByKey(configRoot, "profile");
        if (prof && JsonReader_isBool(prof)) g_profile = JsonReader_getBool(prof);
        JsonValue* heap = JsonReader_getJsonValueByKey(configRoot, "heapCheck");
        if (heap && JsonReader_isBool(heap)) g_heapCheck = JsonReader_getBool(heap);
        JsonValue* heapRoom = JsonReader_getJsonValueByKey(configRoot, "heapCheckRoom");
        if (heapRoom && JsonReader_getString(heapRoom)) {
            strncpy(g_heapCheckRoom, JsonReader_getString(heapRoom), sizeof(g_heapCheckRoom) - 1);
        }
        JsonValue* trace = JsonReader_getJsonValueByKey(configRoot, "traceSurfaces");
        if (trace && JsonReader_isNumber(trace)) g_d3d9TraceSurfaces = (int)JsonReader_getDouble(trace);
        JsonValue* traceRoom = JsonReader_getJsonValueByKey(configRoot, "traceRoom");
        if (traceRoom && JsonReader_getString(traceRoom))
            strncpy(g_d3d9TraceRoom, JsonReader_getString(traceRoom), sizeof(g_d3d9TraceRoom) - 1);
    }

    xdkLog("BS: creating VM\n");
    VMContext* vm = VM_create(dataWin);
    if (vm) XdkBuiltins_register(vm);
    g_watchVm = vm;
    g_vmBuiltinHook = xdkBuiltinHeapHook; // records the last builtin for crash reports (cheap)
    { // hardware thread 1: the loader threads use 2-4
        HANDLE watchdog = CreateThread(NULL, 64 * 1024, xdkWatchdog, NULL, CREATE_SUSPENDED, NULL);
        if (watchdog) { XSetThreadProcessor(watchdog, 1); ResumeThread(watchdog); CloseHandle(watchdog); }
    }
    // CONFIG.JSN "disassemble": ["gml_Object_x_Draw_0", ...] dumps those scripts to the log
    JsonValue* disasm = configRoot ? JsonReader_getJsonValueByKey(configRoot, "disassemble") : NULL;
    if (vm && disasm && JsonReader_isArray(disasm)) {
        VM_buildCrossReferences(vm);
        for (int i = 0; i < JsonReader_arrayLength(disasm); i++) {
            const char* name = JsonReader_getString(JsonReader_getArrayElement(disasm, i));
            ptrdiff_t idx = name ? shgeti(vm->codeIndexByName, (char*)name) : -1;
            if (idx >= 0) VM_disassemble(vm, vm->codeIndexByName[idx].value);
            else xdkLog("BS: disassemble: '%s' not found\n", name ? name : "?");
        }
    }

    xdkLog("BS: creating audio system\n");
    XdkAudioSystem* xdkAudio = XdkAudioSystem_create();
    AudioSystem* audioSystem = (AudioSystem*)xdkAudio;

    if (!xdkFs || !renderer || !vm || !xdkAudio) {
        xdkLog("BS: FATAL: subsystem allocation failed (fs=%d renderer=%d vm=%d audio=%d)\n",
                 xdkFs != NULL, renderer != NULL, vm != NULL, xdkAudio != NULL);
        shutdownXdk(NULL, vm, renderer, xdkAudio, dataWin, xdkFs, configRoot, pd3dDevice, pD3D);
        return;
    }

    xdkLog("BS: creating modern runner\n");
    Runner* runner = Runner_create(dataWin, vm, renderer, fileSystem, audioSystem, 0);
    if (!runner) {
        xdkLog("BS: FATAL: Runner_create returned NULL\n");
        shutdownXdk(NULL, vm, renderer, xdkAudio, dataWin, xdkFs, configRoot, pd3dDevice, pD3D);
        return;
    }
    if (fastLoad) { // the loading screen stays up while every page loads (capped at 3 minutes)
        DWORD start = GetTickCount();
        int total = 0, pending;
        while ((pending = D3D9Renderer_preloadStep(renderer, &total)) > 0 && GetTickCount() - start < 180000)
        { g_loopTick++; XdkLauncher_drawLoadingFrame(total ? 1.0f - (float)pending / (float)total : 0.0f); }
        xdkLog("BS: fast load: %d pages preloaded in %u ms (%u MB)\n", total, (unsigned)(GetTickCount() - start),
               ((D3D9Renderer*)renderer)->textureBytesAllocated >> 20);
    }
    XdkLauncher_endLoading();
    // parameter_count()/parameter_string(): argv[0] like the PC runner, then any
    // game_change arguments (Deltarune chapters check "launcher", "returning_N").
    arrput(runner->gameArgs, _strdup(dataWinPath));
    if (launchArgs && launchArgs[0]) {
        char args[256];
        snprintf(args, sizeof(args), "%s", launchArgs);
        for (char* tok = strtok(args, " "); tok; tok = strtok(NULL, " ")) arrput(runner->gameArgs, _strdup(tok));
    }
    if (!((D3D9Renderer*)renderer)->initialized) {
        xdkLog("BS: FATAL: D3D9 renderer initialization failed\n");
        shutdownXdk(runner, vm, renderer, xdkAudio, dataWin, xdkFs, configRoot, pd3dDevice, pD3D);
        return;
    }
    if (!xdkAudio->initialized) {
        xdkLog("BS: FATAL: XAudio2 initialization failed\n");
        shutdownXdk(runner, vm, renderer, xdkAudio, dataWin, xdkFs, configRoot, pd3dDevice, pD3D);
        return;
    }

    // Parse CONFIG.JSN options
    if (configRoot) {
        JsonValue* disabledArr = JsonReader_getJsonValueByKey(configRoot, "disabledObjects");
        if (disabledArr && JsonReader_isArray(disabledArr)) {
            sh_new_strdup(runner->disabledObjects);
            int count = JsonReader_arrayLength(disabledArr);
            for (int i = 0; i < count; i++) {
                JsonValue* elem = JsonReader_getArrayElement(disabledArr, i);
                if (elem && JsonReader_isString(elem)) {
                    const char* name = JsonReader_getString(elem);
                    shput(runner->disabledObjects, name, 1);
                }
            }
        }

        JsonValue* mappingsObj = JsonReader_getJsonValueByKey(configRoot, "controllerMappings");
        if (mappingsObj && JsonReader_isObject(mappingsObj)) {
            int count = JsonReader_objectLength(mappingsObj);
            xpadMappings = count > 0 ? (XpadMapping*)malloc(sizeof(XpadMapping) * count) : NULL;
            xpadMappingCount = 0;
            for (int i = 0; xpadMappings && i < count; i++) {
                const char* btnStr = JsonReader_getJsonKeyByIndex(mappingsObj, i);
                JsonValue* gmlVal = JsonReader_getJsonValueByIndex(mappingsObj, i);
                if (!btnStr || !gmlVal) continue;
                xpadMappings[xpadMappingCount].xpadButton = (WORD)atoi(btnStr);
                xpadMappings[xpadMappingCount].gmlKey = (int32_t)JsonReader_getInt(gmlVal);
                xpadMappingCount++;
            }
            // Empty or unusable custom mappings fall back to the defaults below.
            if (xpadMappingCount == 0) { free(xpadMappings); xpadMappings = NULL; }
        }
    }

    if (!xpadMappings) setupDefaultMappings();

    // Runner_create owns renderer/audio initialization in the modern runtime.

    // Initialize first room
    xdkLog("BS: init first room\n");
    Runner_initFirstRoom(runner);
    xdkLog("BS: first room OK\n");

    Gen8* gen8 = &dataWin->gen8;
    int32_t gameW = (int32_t)gen8->defaultWindowWidth;
    int32_t gameH = (int32_t)gen8->defaultWindowHeight;
    xdkLog("BS: gameW=%d gameH=%d screenW=%d screenH=%d\n", gameW, gameH, SCREEN_WIDTH, SCREEN_HEIGHT);

    xdkLog("BS: entering modern main loop\n");

    LARGE_INTEGER freq, lastTime, currentTime;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0 ||
        !QueryPerformanceCounter(&lastTime)) {
        xdkLog("BS: FATAL: performance counter unavailable\n");
        shutdownXdk(runner, vm, renderer, xdkAudio, dataWin, xdkFs, configRoot, pd3dDevice, pD3D);
        return;
    }
    double accumulator = 0.0;
    double perfStepMs = 0.0, perfDrawMs = 0.0, perfPresentMs = 0.0;
    int perfFrames = 0, perfSteps = 0;

    while (!runner->shouldExit) {
        if (runner->pendingLaunchParameters) { // game_change: restart as a fresh process, like GameMaker
            xdkPrepareGameChange(runner);
            break;
        }
        if (!QueryPerformanceCounter(&currentTime)) {
            xdkLog("BS: performance counter query failed; stopping main loop\n");
            break;
        }
        double deltaTime = (double)(currentTime.QuadPart - lastTime.QuadPart) / (double)freq.QuadPart;
        lastTime = currentTime;
        if (deltaTime < 0.0) deltaTime = 0.0;
        if (deltaTime > 0.25) deltaTime = 0.25;

        // Poll XInput. Treat a disconnected controller as neutral so keys do not stick.
        XINPUT_STATE state;
        memset(&state, 0, sizeof(state));
        WORD buttons = 0;
        g_loopTick++;
        bool controllerConnected = XInputGetState(0, &state) == ERROR_SUCCESS;
        WORD scripted = g_inputScriptCount ? xdkScriptedButtons(g_scriptStep) : 0;
        if (scripted) { // INPUT.TXT: as if pressed on the pad (keyboard mapping and gamepad both see it)
            state.Gamepad.wButtons |= scripted;
            controllerConnected = true;
        }
        if (controllerConnected) {
            buttons = state.Gamepad.wButtons;
            if ((buttons & XINPUT_GAMEPAD_BACK) && (buttons & XINPUT_GAMEPAD_RIGHT_SHOULDER) &&
                !(prevButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER))
                g_captureRequested = true;

            const SHORT deadzone = 16384;
            SHORT lx = state.Gamepad.sThumbLX;
            SHORT ly = state.Gamepad.sThumbLY;
            if (lx < -deadzone) buttons |= XINPUT_GAMEPAD_DPAD_LEFT;
            if (lx >  deadzone) buttons |= XINPUT_GAMEPAD_DPAD_RIGHT;
            if (ly >  deadzone) buttons |= XINPUT_GAMEPAD_DPAD_UP;
            if (ly < -deadzone) buttons |= XINPUT_GAMEPAD_DPAD_DOWN;
            prevRightTrigger = state.Gamepad.bRightTrigger;
        } else {
            prevRightTrigger = 0;
        }

        for (int i = 0; i < xpadMappingCount; i++) {
            WORD mask = xpadMappings[i].xpadButton;
            int32_t gmlKey = xpadMappings[i].gmlKey;
            bool wasPressed = (prevButtons & mask) != 0;
            bool isPressed = (buttons & mask) != 0;

            if (isPressed && !wasPressed)
                RunnerKeyboard_onKeyDown(runner->keyboard, gmlKey);
            else if (!isPressed && wasPressed)
                RunnerKeyboard_onKeyUp(runner->keyboard, gmlKey);
        }
        prevButtons = buttons;

        bool speedCapRemoved = prevRightTrigger > 128;
        double gameSpeed = (double)Runner_getEffectiveGameSpeed(runner);
        double targetFrameTime = gameSpeed > 0.0 ? (1.0 / gameSpeed) : (1.0 / 60.0);

        accumulator += deltaTime;
        double maxAccumulator = targetFrameTime * 4.0;
        if (accumulator > maxAccumulator) accumulator = maxAccumulator;
        if (speedCapRemoved && targetFrameTime > accumulator) accumulator = targetFrameTime;

        int gameFramesRan = 0;
        double perfT0 = _xdk_monotonic_ms();
        while (accumulator >= targetFrameTime && !runner->shouldExit) {
            if (gameFramesRan > 0) RunnerKeyboard_beginFrame(runner->keyboard);
            g_scriptStep++;
            xdkMaybeWarp(vm);
            xdkHideObject(runner);
            updateNativeGamepad(runner, &state.Gamepad, controllerConnected);
            // delta_time (microseconds): fixed step, so time-driven code (e.g. Deltarune
            // Ch5's music-synced pillars/lyrics) advances in step with the game.
            runner->deltaTime = (GMLReal)(targetFrameTime * 1000000.0);
            xdkStepGuarded(runner);
            xdkHeapCheck("Runner_step", runner);
            accumulator -= targetFrameTime;
            gameFramesRan++;
        }
        double perfT1 = _xdk_monotonic_ms();
        perfStepMs += perfT1 - perfT0;
        perfSteps += gameFramesRan;

        // Render once after catch-up steps. This follows the modern renderer lifecycle:
        // draw-pre -> application surface/views -> draw-post -> GUI -> present.
        if (gameFramesRan > 0 && !runner->shouldExit) {
            gameW = runner->applicationWidth > 0 ? runner->applicationWidth : (int32_t)gen8->defaultWindowWidth;
            gameH = runner->applicationHeight > 0 ? runner->applicationHeight : (int32_t)gen8->defaultWindowHeight;

            Runner_beginFrame(runner, gameW, gameH,
                              SCREEN_WIDTH, SCREEN_HEIGHT,
                              SCREEN_WIDTH, SCREEN_HEIGHT);
            // The XDK backend currently aliases application_surface to the host
            // framebuffer. Clear it once before Draw Pre, then preserve that
            // pass when Runner_drawViews performs its normal clear callback.
            renderer->vtable->clearScreen(renderer,
                runner->drawBackgroundColor ? runner->backgroundColor : 0, 1.0f);
            Runner_drawPre(runner, SCREEN_WIDTH, SCREEN_HEIGHT);
            // Suppress only Runner_drawViews' own initial clear, after any
            // intentional clear calls made by Draw Pre have already run.
            ((D3D9Renderer*)renderer)->skipNextClearScreen = true;
            Runner_drawViews(runner, gameW, gameH, false);
            // A room whose views do not clear must not leave the skip armed for a game's own
            // draw_clear later in the frame (Deltarune Ch5's darkness overlay turned cyan).
            ((D3D9Renderer*)renderer)->skipNextClearScreen = false;
            renderer->vtable->endFrameInit(renderer);
            Runner_drawPost(runner, SCREEN_WIDTH, SCREEN_HEIGHT);
            renderer->vtable->endFrameEnd(renderer);
            Runner_drawGUI(runner, SCREEN_WIDTH, SCREEN_HEIGHT, gameW, gameH);
            double perfT2 = _xdk_monotonic_ms();
            platformSwapBuffers((D3D9Renderer*)renderer);
            double perfT3 = _xdk_monotonic_ms();
            perfDrawMs += perfT2 - perfT1;
            xdkHeapCheck("draw", runner);
            perfPresentMs += perfT3 - perfT2;
            // Every 60 rendered frames: where the time goes (game logic vs CPU draw vs GPU present).
            if (++perfFrames == 60) {
                MEMORYSTATUS mem;
                GlobalMemoryStatus(&mem);
                xdkLog("BS perf: per frame step=%.1fms (%d steps) draw=%.1fms present=%.1fms free=%uMB textures=%uMB steps=%u inst=%d switches=%u draws=%u quads=%u room=%s\n",
                       perfStepMs / 60.0, perfSteps, perfDrawMs / 60.0, perfPresentMs / 60.0,
                       (unsigned)(mem.dwAvailPhys / (1024 * 1024)),
                       ((D3D9Renderer*)renderer)->textureBytesAllocated >> 20, (unsigned)g_scriptStep,
                       (int)arrlen(runner->instances), ((D3D9Renderer*)renderer)->targetSwitches / 60,
                       ((D3D9Renderer*)renderer)->drawCalls / 60, ((D3D9Renderer*)renderer)->quadsDrawn / 60,
                       runner->currentRoom ? runner->currentRoom->name : "?");
                perfStepMs = perfDrawMs = perfPresentMs = 0.0;
                perfFrames = perfSteps = 0;
                ((D3D9Renderer*)renderer)->targetSwitches = 0;
                ((D3D9Renderer*)renderer)->drawCalls = ((D3D9Renderer*)renderer)->quadsDrawn = 0;
                if (g_profile && runner->vmContext) {
                    Profiler** prof = &runner->vmContext->profiler;
                    if (*prof) {
                        char* report = Profiler_createReport(*prof, 10, 60);
                        if (report) { xdkLog("%s\n", report); free(report); }
                        Profiler_reset(*prof);
                    } else {
                        Profiler_setEnabled(prof, true);
                    }
                }
            }

            Runner_handlePendingRoomChange(runner);
            RunnerKeyboard_beginFrame(runner->keyboard);
        }

        if (audioSystem && audioSystem->vtable && audioSystem->vtable->update) {
            float audioDelta = (float)deltaTime;
            if (audioDelta > 0.1f) audioDelta = 0.1f;
            audioSystem->vtable->update(audioSystem, audioDelta);
        }

        // Avoid a full-speed busy loop when the room speed is low.
        if (!speedCapRemoved && accumulator < targetFrameTime) {
            DWORD sleepMs = (DWORD)((targetFrameTime - accumulator) * 1000.0);
            if (sleepMs > 0) Sleep(sleepMs > 2 ? sleepMs - 1 : sleepMs);
        }
    }

    // ===[ Cleanup ]===
    // game_change relaunches without teardown: XLaunchNewImage replaces the whole
    // process, and freeing the runner first crashed on freed memory (0xFEEEFEEE).
    if (g_nextGame[0]) { // relaunch ourselves for the next data.win; does not return on success
        char launchData[520]; // "path\0arguments\0"
        size_t pathSize = strlen(g_nextGame) + 1, argsSize = strlen(g_nextArgs) + 1;
        memcpy(launchData, g_nextGame, pathSize);
        memcpy(launchData + pathSize, g_nextArgs, argsSize);
        XSetLaunchData(launchData, (DWORD)(pathSize + argsSize));
        XLaunchNewImage("game:\\default.xex", 0);
        xdkLog("BS: XLaunchNewImage failed\n");
    }
    xdkLog("BS: shutting down runner\n");
    shutdownXdk(runner, vm, renderer, xdkAudio, dataWin, xdkFs, configRoot, pd3dDevice, pD3D);
}
