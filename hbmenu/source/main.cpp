// SW2NES for hbmenu (Switch 2 homebrew, kaiHEN): NES emulator front end.
// A port of the CivHomebrew app (app/sw2nes.js): the same screens, settings,
// save formats and defaults, drawn with OpenGL ES at 1920x1080.
#include <switch.h>
#include <GLES3/gl3.h>
#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <atomic>
#include <mutex>
#include <vector>

#include "audio.h"
#include "core.h"

// The active emulation core (chosen per game start; see Settings "Core").
static const CoreApi* C = &QUICKNES_CORE;
#include "crt.h"
#include "uigfx.h"
#include "json.h"
#include "boxart.h"
#include "updater.h"
extern "C" unsigned char* stbi_load(const char* filename, int* x, int* y, int* comp, int req_comp);
extern "C" void stbi_image_free(void* retval_from_stbi_load);
extern "C" int stbi_info(const char* filename, int* x, int* y, int* comp);
#include <minizip/unzip.h>

#ifndef APP_VERSION
#define APP_VERSION "2.0.0"
#endif

using std::string;
using std::vector;
using gfx::Color;

/* ---------------- Constants (as in sw2nes.js) ---------------- */
// ROM folder: sdmc:/roms/nes by default (the shared roms/<system> layout that
// RetroArch users and frontends use); any folder can be chosen in Settings.
static const char* DEFAULT_ROM_DIR = "sdmc:/roms/nes";
static std::string romDir = DEFAULT_ROM_DIR;
static const char* DATA_DIR = "sdmc:/switch/sw2nes";
static const double NES_RATE = 60.0988;
// Npad button bits (the same values the JS app uses).
enum { B_A = 1, B_B = 2, B_X = 4, B_Y = 8, B_L = 64, B_R = 128, B_PLUS = 1024, B_MINUS = 2048,
       B_LEFT = 4096, B_UP = 8192, B_RIGHT = 16384, B_DOWN = 32768, B_SL = 65536, B_SU = 131072, B_SR = 262144, B_SD = 524288 };
enum { N_A = 1, N_B = 2, N_SELECT = 4, N_START = 8, N_UP = 16, N_DOWN = 32, N_LEFT = 64, N_RIGHT = 128 };

// Colours: set by the theme (Settings -> App -> Theme).
static uint32_t C_BG = 0x0b0d12, C_PANEL = 0x151924, C_LINE = 0x2a3142, C_TEXT = 0xeef1f7, C_DIM = 0x9aa3b5, C_ACCENT = 0xe4463b, C_SEL = 0x2b3550;
struct Theme { const char* name; uint32_t bg, panel, line, text, dim, accent, sel; uint32_t faceA = 0, faceB = 0, faceX = 0, faceY = 0; float border = 1.6f; bool italic = false; uint32_t key = 0, keyInk = 0; bool faceInk = false; bool square = false; const char* font = nullptr; const char* fontBold = nullptr; int fontWeight = 0, fontBoldWeight = 0; bool iconItalic = false; };  // iconItalic: button icon letters slanted too  // font: its own (romfs:/fonts), with its bold (or the same file) and a variable font's weights  // square: square corners  // key / keyInk: every button icon's fill and letters (0: the usual); faceInk: the face colours are the letters' (on key)  // border: how thick its borders are (1.6: all themes); italic: slanted text  // face: button-icon colours (0: the usual)
static const Theme THEMES[] = {
    {"Dark", 0x0b0d12, 0x151924, 0x2a3142, 0xeef1f7, 0x9aa3b5, 0xe4463b, 0x2b3550},
    {"Light", 0xe6e9ef, 0xf7f8fa, 0xc5ccd8, 0x1b1f27, 0x566072, 0xd2382c, 0xd9e0ec},
    {"Black", 0x000000, 0x0a0a0c, 0x26262c, 0xf2f2f4, 0x9a9aa3, 0xe4463b, 0x1c1c22},
    {"Blue", 0x0a1020, 0x101a30, 0x22345a, 0xeaf0ff, 0x9fb0d6, 0x3d8bff, 0x1c2d52},
    {"Purple", 0x110b1c, 0x1b1229, 0x372652, 0xf1ecfa, 0xb2a4cf, 0xa66bff, 0x2e2148},
    {"Red", 0x160a0b, 0x221113, 0x47242a, 0xfaeeee, 0xd0a5a8, 0xff4d4d, 0x3d1c21},
    {"Green", 0x08130d, 0x0f1f15, 0x21402c, 0xeaf8ef, 0x9fcab0, 0x3ccf6e, 0x173a24},
    {"Orange", 0x140e08, 0x21170d, 0x47331d, 0xfcf3ea, 0xd3b79c, 0xff8c2a, 0x3d2a16},
    // Retro Red: the 16-bit retro themes' greys, with the 8-bit pad's red A and B buttons as the accent
    {"Retro Red", 0x1f1e23, 0x34333a, 0x000000, 0xffffff, 0xdcdbe2, 0xe0463e, 0x4a3a3c, 0xc8242b, 0xc8242b, 0xc8242b, 0xc8242b, 3.0f, false, 0, 0, false, true, "kenpixel_mini.ttf"}};
static const int THEME_COUNT = (int)(sizeof THEMES / sizeof THEMES[0]);
// The saved theme: by name ("themeName"); settings from before that hold a position in the list all the apps
// shared then (Dark .. Orange, Retro Purple ("Retro" before), Retro Colour, Retro Red, Retro Station / Retro Blue). A
// retro theme this app does not have (each console has its own): this app's first retro theme.
static int themeFromSettings(const Json* name, const Json* index) {
  static const char* OLD[] = {"Dark", "Light", "Black", "Blue", "Purple", "Red", "Green", "Orange", "Retro Purple", "Retro Colour", "Retro Red", "Retro Blue"};
  string want;
  if (name && name->isStr()) want = name->s;
  else if (index && index->isNum() && index->n >= 0 && index->n < (int)(sizeof OLD / sizeof OLD[0])) want = OLD[(int)index->n];
  if (want == "Retro" || want == "Retro Station") want = want == "Retro" ? "Retro Purple" : "Retro Blue";
  if (want.empty()) return 8;
  for (int i = 0; i < THEME_COUNT; i++) if (want == THEMES[i].name) return i;
  if (want.rfind("Retro", 0) == 0) for (int i = 0; i < THEME_COUNT; i++) if (string(THEMES[i].name).rfind("Retro", 0) == 0) return i;
  return 0;
}
static int themeIndex = 8;  // The app's retro theme is the default.
static uint32_t C_FACE[4] = {0, 0, 0, 0};  // A, B, X, Y icon colours of the theme (0: the usual)
static uint32_t C_KEY = 0, C_KEYINK = 0; static bool C_FACEINK = false;  // the theme's button icon fill and letters (0: the usual)
static float lumOf(uint32_t c) { return (0.299f * ((c >> 16) & 255) + 0.587f * ((c >> 8) & 255) + 0.114f * (c & 255)) / 255; }
// A button icon's fill and letter colours: fi 0-3 the A, B, X, Y face buttons, -1 any other (L, R, +, -, the sticks).
static gfx::Color keyFillOf(int fi, bool dim = false) {
  const uint32_t f = fi >= 0 && C_FACE[fi] && !C_FACEINK ? C_FACE[fi] : C_KEY;
  if (f) return gfx::rgb(f, dim ? 0.45f : 1.0f);
  return gfx::rgb(dim ? C_LINE : C_DIM);
}
static gfx::Color keyInkOf(int fi) {
  if (fi >= 0 && C_FACE[fi]) {
    if (C_FACEINK) return gfx::rgb(C_FACE[fi]);
    return lumOf(C_FACE[fi]) > 0.6f ? gfx::rgb(0x1e1b2a) : gfx::rgb(0xffffff);  // dark letters on a light icon, white on a dark one
  }
  return gfx::rgb(C_KEYINK ? C_KEYINK : C_PANEL);
}
// The interface font: the theme's own (the retro theme), else the usual one.
static void applyFonts() {
  const Theme& t = THEMES[themeIndex];
  if (t.font) {
    const string dir = "romfs:/fonts/", r = dir + t.font, b = dir + (t.fontBold ? t.fontBold : t.font);
    if (gfx::setUiFont(r.c_str(), b.c_str(), t.fontWeight, t.fontBoldWeight)) { gfx::setFontScale(1, true); return; }
  }
  gfx::setUiFont(nullptr, nullptr, 0, 0); gfx::setFontScale(1, true);
}
static void applyTheme(int i) {
  themeIndex = i >= 0 && i < THEME_COUNT ? i : 0;
  const Theme& t = THEMES[themeIndex];
  gfx::borderScale = t.border; gfx::italic = t.italic; gfx::squareCorners = t.square; gfx::iconItalic = t.iconItalic; applyFonts();
  C_FACE[0] = t.faceA; C_FACE[1] = t.faceB; C_FACE[2] = t.faceX; C_FACE[3] = t.faceY;
  C_KEY = t.key; C_KEYINK = t.keyInk; C_FACEINK = t.faceInk;
  C_BG = t.bg; C_PANEL = t.panel; C_LINE = t.line; C_TEXT = t.text; C_DIM = t.dim; C_ACCENT = t.accent; C_SEL = t.sel;
}
static Color col(uint32_t c, float a = 1) { return gfx::rgb(c, a); }

static const vector<string> TV_BORDERS = {"Off", "", "", "Silver Grille", "", "", "", "RetroArch Digital", "", "", "", "Charcoal Grille (flat)", "Charcoal Panels (flat)", "Silver Grille (flat)", "Charcoal Grille (flat night)", "Charcoal Panels (flat night)", "Silver Grille (flat night)", "", "", "Silver Grille (night)", "", "", "", "RetroArch Digital (night)", "", "Carbon Fibre",
  "Shelf TV (grey, speakers)", "Shelf TV (white, speakers)", "Shelf TV (black)", "", "Shelf TV (charcoal)", "Shelf TV (grilles)"};
static const int TV_BORDER_COUNT = 32;  // (id 25: the Mega Bezel carbon-fibre frame, GPL-3.0; 26-31: Soqueroeu generic TVs)
// Soqueroeu TVs have a painted, opaque screen: the picture is drawn over the border.
static bool tvBorderUnderPicture(int id) { return id >= 26 && id <= 31; }
// Display order groups variants; the IDs remain stable in saved settings.
static const vector<int> TV_BORDER_ORDER = {0, 11, 14, 12, 15, 3, 13, 19, 16, 7, 23, 25, 26, 27, 28, 30, 31};  // (29, Shelf TV plain, removed)
static vector<string> tvBorderChoices() { vector<string> names; for (int id : TV_BORDER_ORDER) names.push_back(TV_BORDERS[id]); return names; }
static int tvBorderChoice(int id) { auto i = std::find(TV_BORDER_ORDER.begin(), TV_BORDER_ORDER.end(), id); return i == TV_BORDER_ORDER.end() ? 0 : (int)(i - TV_BORDER_ORDER.begin()); }
static int tvBorder = 0;
static bool tvBorderDirty = false;
static const vector<string> ASPECTS = {"1:1", "8:7", "4:3", "Stretch"}, SCALES = {"Integer", "Fit"}, CROPS = {"Off", "Medium", "Full"};
// Overscan: border pixels hidden on every side (Full: what "Hide all edges" hid). Saved as "overscan";
// the old "crop" (Show all, Hide sides, Hide all edges) is read when there is none, Hide sides as Full.
static const int OVERSCAN_PX[3] = {0, 4, 8};
static int overscanFromCrop(int crop) { return crop == 0 ? 0 : 2; }
static const vector<string> CRT_STYLES = {"Off", "Scanlines", "Soft scanlines", "Bold scanlines", "Aperture grille", "Scanlines + grille",
                                          "Slot mask", "Shadow mask", "Dot mask", "LCD matrix", "Screen door"};
static const vector<int> CRT_CHOICES = {0, 1, 2, 3, 4, 5, 9, 10};
// Picture effects: rounded corners and vignette (all black-only, default off).
// Stored values 0..4 retain their original meaning; 5 is the new Very small.
static const vector<string> CORNER_RADII = {"Off", "Very small", "Small", "Medium", "Large", "Extra large"};
static const float CORNER_RADIUS_FRAC[6] = {0, 0.04f, 0.07f, 0.11f, 0.16f, 0.02f};
static int cornerRadiusChoice(int value) { return value == 5 ? 1 : value > 0 ? value + 1 : 0; }
static int cornerRadiusValue(int choice) { return choice == 1 ? 5 : choice > 1 ? choice - 1 : 0; }  // of picture height
static const vector<string> CORNER_SOFTNESS = {"Sharp", "Low", "Medium", "High"};
static const float CORNER_SOFT_FRAC[4] = {0, 0.006f, 0.015f, 0.03f};  // of picture height ("Sharp" = 1 px anti-aliasing)
static const vector<string> VIGNETTES = {"Off", "Light", "Medium", "Strong"};
static const float VIGNETTE_STRENGTH[4] = {0, 0.3f, 0.5f, 0.75f};
static const vector<string> VIGNETTE_SIZES = {"Small", "Medium", "Large"};
static const float VIGNETTE_START[3] = {0.75f, 0.5f, 0.2f};  // where darkening begins (0 centre .. 1 corner)
// GPU shaders (romfs:/shaders). ID 0 ("None") is no longer offered: it stair-stepped under curvature and
// misaligned pixels at non-integer sizes, so settings that chose it load as Sharp bilinear (liveShader).
static constexpr int ZFAST_CRT_SHADER = 6;
static constexpr int CRT_ROYALE_SHADER = 10;
static const vector<string> SHADERS = {"None", "Sharp bilinear", "Bilinear", "Scale2x", "CRT-Geom", "CRT-Lottes", "zfast CRT", "CRT-Easymode", "CRT-Aperture", "LCD grid", "CRT-Royale", "Scale3x", "Scale4x"};
static const vector<string> SHADER_FILES = {"none.glsl", "sharp_bilinear.glsl", "bilinear.glsl", "scale2x.glsl", "crt_geom.glsl", "crt_lottes.glsl", "zfast_crt.glsl", "crt_easymode.glsl", "crt_aperture.glsl", "lcd_grid.glsl", "crt_royale.glsl", "scale3x.glsl", "scale4x.glsl"};
// Group the scaling filters in the menu without changing saved shader IDs.
static const vector<int> SHADER_ORDER = {1, 2, 3, 11, 12, 4, 5, 6, 7, 8, 9, 10};
static int liveShader(int id) { return id == 0 ? 1 : id; }  // retired None -> Sharp bilinear
static vector<string> shaderChoices() { vector<string> names; for (int id : SHADER_ORDER) names.push_back(SHADERS[id]); return names; }
static int shaderChoice(int id) { auto i = std::find(SHADER_ORDER.begin(), SHADER_ORDER.end(), id); return i == SHADER_ORDER.end() ? 0 : (int)(i - SHADER_ORDER.begin()); }
// Brightness boost (AutoHDR-style lift in SDR): exponent k of 1-(1-c)^k.
static const vector<string> BOOSTS = {"Off", "Low", "Medium", "High"};
static const float BOOST_K[4] = {1.0f, 1.3f, 1.6f, 2.0f};

static const vector<string> SIGNALS = {"RGB", "Composite", "Composite + dot crawl", "S-Video"};
static const vector<string> CURVATURES = {"Off", "Very light", "Light", "Medium", "Strong"};
static const float CURVATURE[5] = {0, 0.015f, 0.03f, 0.055f, 0.09f};
// Latency and playback options (all games).
static const vector<string> RUN_AHEADS = {"Off", "1 frame", "2 frames"};
static const vector<string> FRAME_DELAYS = {"Off", "4 ms", "8 ms"};  // 12 ms overran 60 Hz refreshes
static const int FRAME_DELAY_MS[3] = {0, 4, 8};
static const vector<string> AUDIO_BUFFERS = {"Small", "Normal", "Large"};
static const int AUDIO_TARGET_FRAMES[3] = {1920, 2880, 4320};  // queued audio: 40 / 60 / 90 ms at 48 kHz
static const vector<string> DISPLAY_MODES = {"60 Hz", "120 Hz / VRR"};
static const vector<string> REWIND_MODES = {"Off", "Hold", "Toggle"};
static const vector<string> REWIND_SPEEDS = {"1x", "1.5x", "2x", "3x", "4x"};
static const double REWIND_FACTOR[] = {1, 1.5, 2, 3, 4};
static const vector<string> FF_MODES = {"Off", "Hold", "Toggle"};
static const vector<string> FF_SPEEDS = {"1.5x", "2x", "3x", "4x"};
static const double FF_FACTOR[4] = {1.5, 2, 3, 4};
static const vector<string> STATS_LEVELS = {"Off", "FPS", "Full", "Full + graph"};
static const vector<string> OFF_ON = {"Off", "On"};
static const vector<string> FACE_KEYS = {"A", "B", "X", "Y"}, FACE_CHOICES = {"NES A", "NES B", "Turbo A", "Turbo B", "None"};
static const int FACE_BITS[4] = {B_A, B_B, B_X, B_Y}, FACE_TARGETS[2] = {N_A, N_B}, FACE_DEFAULT[4] = {0, 0, 1, 1};
static const int TURBO_FIRST = 2;  // FACE_CHOICES: the first turbo choice (old settings)
static const vector<string> TURBO_RATES = {"10 Hz", "15 Hz", "20 Hz", "30 Hz"};
static const int TURBO_PERIOD[4] = {6, 4, 3, 2};
static const vector<string> PALETTES = {"Default", "Vivid", "Natural", "Warm", "Soft", "Greyscale"};
static const double PALETTE_PARAMS[6][5] = {{0, 0, 0, 0, 0}, {4.0, 2.05, 1.0, 0, 1}, {4.0, 1.4, 1.15, 0, 1}, {4.35, 1.6, 1.0, 0.01, 1}, {4.0, 1.2, 0.95, 0.04, 0.9}, {4.0, 0, 1.0, 0, 1}};
static const vector<string> VOLUMES = {"0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};
static const vector<string> FILTERS = {"Off", "Soft", "Strong"};
static const vector<string> LIST_VIEWS = {"All", "Favourites", "Recent"};
static const int RECENT_MAX = 5, SLOT_COUNT = 4;

/* ---------------- State ---------------- */
// Defaults (the author's chosen setup, 2026-11-14).
static int aspectMode = 2, scaleMode = 0, cropMode = 2, crtStyle = 0, paletteMode = 0, statsLevel = 0;
static int runAhead = 1, frameDelay = 2, audioBuffer = 0, displayMode = 1, ffMode = 1, ffSpeed = 1;
enum MotionMode { MotionOff, MotionBeamLcd, MotionBeamOled, MotionBfi, MotionFramegen, MotionCount };
static int motionMode = MotionOff;
static int rewindMode = 1, rewindSpeed = 0;
// Emulation core: QuickNES (fast, few mappers) or Nestopia UE (accurate, nearly all mappers).
static const vector<string> CORES = {"QuickNES", "Nestopia"};
static int coreSel = 1;
// Advanced options: hidden by default, leaving what a console's own emulator offers.
static bool showAdvanced = false;  // default: hidden (also after Reset all settings)
static const vector<string> ADVANCED_SETTINGS = {"Core", "Scale", "Overscan", "Signal", "Curvature", "Corner radius", "Corner softness", "Vignette strength", "Vignette size",
    "Brightness boost", "Stats", "Debug logging", "Run-ahead", "Frame delay (60 Hz)", "Audio buffer", "Display", "In-game menu background", "Audio filter", "Turbo speed"};
static const vector<string> ADVANCED_MENU = {"Run-ahead", "Stats", "Scale", "Overscan", "Signal", "Curvature", "Corner radius", "Corner softness", "Vignette strength",
    "Vignette size", "Brightness boost", "Settings for", "Save screenshot", "Cheats..."};
static int cornerRadius = 1, cornerSoftness = 1, vignette = 1, vignetteSize = 0, curvature = 0, shader = 6, signalMode = 0, boost = 0;
// Effects belonging to the no-border mode are kept independently of presets.
struct NoBorderEffects { int corner, softness, vignette, vignetteSize, curve; };
static NoBorderEffects noBorderEffects = {1, 1, 1, 0, 0};
static NoBorderEffects currentNoBorderEffects() { return {cornerRadius, cornerSoftness, vignette, vignetteSize, curvature}; }
static void restoreNoBorderEffects() {
  cornerRadius = noBorderEffects.corner; cornerSoftness = noBorderEffects.softness;
  vignette = noBorderEffects.vignette; vignetteSize = noBorderEffects.vignetteSize; curvature = noBorderEffects.curve;
}
// Border effects are fixed to their preset, including when loading saved settings.
static void applyTvBorderEffects() {
  const int value = tvBorder;
  if (!value) return;
  if (tvBorderUnderPicture(value)) {
    curvature = 0; cornerRadius = 1; cornerSoftness = 2; vignette = 1; vignetteSize = 0;  // flat, Small corners, Medium softness
  } else if (value >= 11 && value <= 16) {
    curvature = 0; cornerRadius = 0; vignette = 1; vignetteSize = 0;
  } else if ((value >= 1 && value <= 3) || (value >= 17 && value <= 19) || value == 23 || value == 25) {
    curvature = 2; cornerRadius = 1; cornerSoftness = 2; vignette = 1; vignetteSize = 0;
  } else if ((value >= 7 && value <= 10) || value == 24) {
    curvature = 2; cornerRadius = 5; cornerSoftness = 1; vignette = 1; vignetteSize = 0;
  } else if (value == 4 || value == 20) {
    curvature = 1; cornerRadius = 5; cornerSoftness = 1; vignette = 1; vignetteSize = 0;
  } else if (value == 5 || value == 6 || value == 21 || value == 22) {
    curvature = 2; cornerRadius = 2; cornerSoftness = 3; vignette = 2; vignetteSize = 2;
  }
}
static void activateTvBorder(int value) {
  if (value == tvBorder) return;
  if (!tvBorder && value) noBorderEffects = currentNoBorderEffects();
  tvBorder = value;
  if (tvBorder) applyTvBorderEffects(); else restoreNoBorderEffects();
}
// Keep the previous border active until the requested image is ready.
static int pendingTvBorder = -1;
static int requestedTvBorder() { return pendingTvBorder >= 0 ? pendingTvBorder : tvBorder; }
static void selectTvBorder(int value) {
  tvBorderDirty = true;
  if (!value) { pendingTvBorder = -1; activateTvBorder(0); }
  else if (value == tvBorder) pendingTvBorder = -1;
  else pendingTvBorder = value;
}
static vector<string> borderEffectChoices(const vector<string>& choices, int current) {
  return tvBorder ? vector<string>{choices[current] + " (TV border)"} : choices;
}
static int borderEffectIndex(int current) { return tvBorder ? 0 : current; }
// Advanced options hidden: the picture and effect settings they hide take the defaults (a TV border's own
// effects still apply), so nothing chosen while they were shown stays on with no way to change it.
static void useDefaultsForHidden() {
  if (showAdvanced) return;
  scaleMode = 0; cropMode = 2; signalMode = 0; boost = 0;
  noBorderEffects = {1, 1, 1, 0, 0};
  restoreNoBorderEffects();
  applyTvBorderEffects();  // (with a border: its own effects)
}


// Face button mapping per player (Switch A, B, X, Y -> FACE_CHOICES).
static int faceMap[4] = {0, 0, 1, 1}, faceMap2[4] = {0, 0, 1, 1};
static int remapPlayer = 0;  // Settings: whose buttons the mapping rows edit (not saved)
static int* curMap() { return remapPlayer ? faceMap2 : faceMap; }

// Button mapping, per player: for each NES button (PAD_BUTTONS order) the Switch input that presses
// it (bit: 0-15 buttons, 16-23 stick directions, 24-27 the Joy-Cons' SL / SR), or -1 for none. The
// remap screen (Settings -> Sound & controls, or a game's own from the in-game Controls tab) sets it.
enum { GAME_PAD_BUTTONS = 12, REWIND_BUTTON = 12, FAST_FORWARD_BUTTON = 13, NPAD = 14 };
struct PadButton { const char* name; int target; int def; bool turbo; };
static const PadButton PAD_BUTTONS[NPAD] = {
    {"A", N_A, 1, false}, {"A (second button)", N_A, 2, false}, {"B", N_B, 3, false}, {"B (second button)", N_B, 0, false},
    {"Start", N_START, 10, false}, {"Select", N_SELECT, 11, false},
    {"D-pad up", N_UP, 13, false}, {"D-pad down", N_DOWN, 15, false}, {"D-pad left", N_LEFT, 12, false}, {"D-pad right", N_RIGHT, 14, false},
    {"Turbo A", N_A, -1, true}, {"Turbo B", N_B, -1, true}, {"Rewind", 0, 8, false}, {"Fast-forward", 0, 9, false}};
// Standard layout: Switch B and X press NES A, Y and A press NES B, + Start, - Select.
// A single Joy-Con held sideways, on the standard layout: the same by position (bottom and top A,
// right and left B), its + or - Start, SL Select and SR Start, the stick as the D-pad.
static const int JOY_LEFT_MAP[NPAD] = {12, 14, 15, 13, 11, 24, 18, 16, 17, 19, -1, -1, -1, -1};
static const int JOY_RIGHT_MAP[NPAD] = {0, 3, 2, 1, 10, 26, 20, 22, 23, 21, -1, -1, -1, -1};
static const int JOY_LEFT_START2 = 25, JOY_RIGHT_START2 = 27;  // SR: Start as well
static int padMap[2][NPAD];
struct GamePadMap { int m[2][NPAD]; };
static std::map<string, GamePadMap> gamePadMaps;  // games with their own layout
static int defaultPadButton(int player, int i) { return player && i >= GAME_PAD_BUTTONS ? -1 : PAD_BUTTONS[i].def; }
static void resetPadMap(int player) { for (int i = 0; i < NPAD; i++) padMap[player][i] = defaultPadButton(player, i); }
static void avoidLegacyActionConflicts(int* map) {
  for (int i = 0; i < GAME_PAD_BUTTONS; i++) for (int action = GAME_PAD_BUTTONS; action < NPAD; action++)
    if (map[action] >= 0 && map[action] == map[i]) map[action] = -1;
}
static bool padMapIsDefault(int player) { for (int i = 0; i < NPAD; i++) if (padMap[player][i] != defaultPadButton(player, i)) return false; return true; }
static const u64 MAPPABLE = 0xFFFFFFull | (0xFull << 24);
static const char* switchButtonName(int bit) {
  static const char* N[28] = {"A", "B", "X", "Y", "Left stick press", "Right stick press", "L", "R", "ZL", "ZR", "+", "-",
                              "D-pad left", "D-pad up", "D-pad right", "D-pad down",
                              "Left stick left", "Left stick up", "Left stick right", "Left stick down",
                              "Right stick left", "Right stick up", "Right stick right", "Right stick down",
                              "SL (left Joy-Con)", "SR (left Joy-Con)", "SL (right Joy-Con)", "SR (right Joy-Con)"};
  return bit >= 0 && bit < 28 ? N[bit] : "";
}
// Debug logging (Settings -> App, advanced): off by default, so normal play writes no log.
static bool debugLog = false;
// Touch always works (taps and drags on every screen). "UI size" (Settings -> App): Compact, or
// Normal with taller rows and larger row text (easier to tap).
static bool gameTitles = true;  // the game list shows downloaded titles instead of file names (Settings -> App -> Game names)
static bool gridView = true;  // the game list as a grid of box covers (Settings -> App -> Game list view); without the setting: grid if online
static bool artAsked = false;  // asked once whether to download box art for games without it
static int gridCols = 1, gridRowsShown = 1;
// The grid scrolls smoothly (pixels, not rows): a drag follows the finger and a flick glides on; the D-pad and
// paging slide it to the highlighted game.
static float gridScroll = 0, gridScrollTo = 0, gridFlingV = 0, gridDragV = 0;
static bool gridDragging = false;  // the grid's columns as last drawn (the D-pad moves by them)
static bool detailsPanel = true;  // the game list's box art and description panel (Settings -> App)
static bool touchControls = true;  // UI size: Normal (the default) or Compact  // the larger spacing
// The in-game on-screen Menu button (Settings -> App): 0 when the game is touched (3 s), 1 always, 2 hidden.
static int menuButtonMode = 0;
static const vector<string> MENU_BUTTON_MODES = {"When touched", "Always", "Hidden"};
static int ROW_H = 72;  // 72 at UI size Normal (the default), 40 at Compact
// Touch controls make everything to tap larger: tab rows, buttons, the scroll bar.
static const float BTN_RADIUS = 12;  // buttons and tabs: corners like the windows' (14), not pills
static float tabH() { return 48; }                          // a tab (one size, touch or not)
static float tabRowH() { return tabH() + 2; }               // the tab bar's line
static float btnH() { return 56; }                          // a button (one size, touch or not)
// Row text: larger at UI size Normal, filling the taller rows.
static float rowText() { return touchControls ? 24 : 20; }   // a row's label and value
static float rowSmall() { return touchControls ? 19 : 16; }  // secondary text in a row (time played, dates)
static float headText() { return touchControls ? 16 : 14; }  // column headings
static float barW() { return touchControls ? 14 : 8; }      // the scroll bar
// A drag scrolls the page (as on a phone), leaving the selection where it is; the next button
// press brings the view back to the selection.
static bool touchScrolled = false;
struct Hit { float x, y, w, h; std::function<void()> tap; std::function<void(int)> drag; std::function<void(float, float)> move; };  // drag: rows moved (+ down); move: follows the finger (UI units per frame)
static std::vector<Hit> hits;  // registered while drawing; the next frame's touches use them
static void addHit(float x, float y, float w, float h, std::function<void()> tap, std::function<void(int)> drag = nullptr) {
  hits.push_back(Hit{x, y, w, h, std::move(tap), std::move(drag), nullptr});
}
static void addMoveHit(float x, float y, float w, float h, std::function<void(float, float)> move) {
  hits.push_back(Hit{x, y, w, h, nullptr, nullptr, std::move(move)});
}
// The finger now (UI units): what it is on lights up while held; a tap acts on release.
static bool touchIsDown = false, touchDragging = false;
static float touchX = 0, touchY = 0, touchStartX = 0, touchStartY = 0;
static bool touchHolding(float x, float y, float w, float h) {
  auto in = [&](float px, float py) { return px >= x && px < x + w && py >= y && py < y + h; };
  return touchIsDown && !touchDragging && in(touchX, touchY) && in(touchStartX, touchStartY);
}
static u64 touchPress = 0;
static bool tapThisFrame = false;  // a tap was let go this frame (its target was already lit while held)  // buttons a tap presses for one frame (read by the menus)
static bool touchUp = false, touchDown = false;  // a tap's one-step move
static int turboRate = 1, volumeLevel = 10, audioFilter = 0;
static bool autoLoadState = false, pauseInMenu = false;
// What shows of the game behind the in-game menu: 0 as it is, 1 dimmed, 2 blurred and dimmed. On the menu's
// Picture and Effects tabs it always shows as it is, so changes there can be seen.
static int menuBackdrop = 2;
static const vector<string> MENU_BACKDROPS = {"Off", "Dimmed", "Blurred"};
static void drawMenuBackdrop() {
  if (menuBackdrop == 1) gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, gfx::Color{0, 0, 0, 0.6f});
  else if (menuBackdrop == 2) gfx::blurBackdrop(0.5f);
}
// Settings -> Quick-resume save (on by default): quitting a game saves a state of its own (RESUME_SLOT,
// not one of the player's slots) that opening the game offers first (savestates.inc).
static bool resumeOnQuit = true;
static const int RESUME_SLOT = 99;
// At most one frame in flight: input is read only after the previous frame
// finished on the GPU (the driver default let frames queue up: 100+ ms lag).
static const int frameQueue = 1;
static vector<string> recentGames, favourites, playHistory;
static string searchQuery;  // game list filter (X / Search), not saved
static Json lastPlayedDates = Json::object();

enum RomSort { DefaultOrder, NameAsc, NameDesc, PlayedAsc, PlayedDesc, AddedAsc, AddedDesc };
static const vector<string> ROM_SORT_LABELS = {
    "Default order", "Name (A-Z)", "Name (Z-A)", "Last played (oldest first)",
    "Last played (newest first)", "Date added (oldest first)", "Date added (newest first)"
};
static const vector<int> DEFAULT_ROM_SORT_BY_VIEW = {NameAsc, NameAsc, PlayedDesc};
static vector<int> romSortByView = DEFAULT_ROM_SORT_BY_VIEW;

struct Rom { string name, dir; u64 added = 0; };  // file name (.nes or .zip) and its folder
static vector<Rom> allRoms, roms;
static int selected = 0, top = 0, listView = 0, btnIndex = 0;
static string focusArea = "list";
static double exitArmed = 0;

struct GameVals { int aspect, scale, crop, crt, palette, faces[4], faces2p[4], turbo, volume, filter, corner, cornerSoft, vignette, vignetteSize, curve, shader, signal, boost, tvBorder; NoBorderEffects noBorder; };
struct Cheat { string code, desc; bool on; };
struct Patch { long offset; uint8_t orig; };
struct Running {
  string name, base;
  bool battery = false, perGame = false;
  uint32_t sramHash = 0;
  double sramCheck = 0;
  GameVals globalVals;
  Json slots = Json::object();
  vector<Cheat> cheats;
  vector<Patch> patches;
};
static Running* running = nullptr;
static string mode = "browser";
static bool quitApp = false;
// Settings -> App -> Updates: which GitHub releases the app updates itself from (updater, SW2UI).
// 0 Stable (full releases), 1 Preview (experimental builds too); -1: not chosen yet, follows this build.
static int updateChannel = -1;
// Settings -> App -> Check for updates at start, on by default (-1: never changed, on; 0 off; 1 on): a quiet
// check at each start, and an offer once for each new version (updateAnnounced: the last offered).
static int autoUpdateCheck = -1;
static string updateAnnounced;
static string appSelfPath;  // the running .nro (argv[0]): what an update replaces
static int stateSlot = 1, turbo = 0, paletteApplied = -1;

// UI state
static double toastUntil = 0, hintUntil = 0;
static string toastText, messageText;
static std::function<void()> messageThen;
static std::function<void()> messageNo;  // a question: its second choice, or Back
static bool messageAsk = false;
static string messageYesLabel, messageNoLabel;
static int settingsIndex = 0, settingsTop = 0;

static double nowMs() { return armTicksToNs(armGetSystemTick()) / 1e6; }
static FILE* logFile = nullptr;
static void openLog() {
  if (logFile) return;
  remove((string(DATA_DIR) + "/log.prev.txt").c_str());
  rename((string(DATA_DIR) + "/log.txt").c_str(), (string(DATA_DIR) + "/log.prev.txt").c_str());
  logFile = fopen((string(DATA_DIR) + "/log.txt").c_str(), "w");
}
static void record(const char* fmt, ...) {
  if (!logFile) return;
  va_list ap; va_start(ap, fmt); vfprintf(logFile, fmt, ap); va_end(ap); fputc('\n', logFile); fflush(logFile);
}
// Automated test (autotest.json, see autoBegin): settings changed by a run stay in memory only.
static bool autoTest = false;

/* ---------------- Files ---------------- */
static bool readFile(const string& path, vector<uint8_t>& out, long limit = 4 * 1024 * 1024) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  if (n < 0 || n > limit) { fclose(f); return false; }
  out.resize(n);
  bool ok = n == 0 || fread(out.data(), 1, n, f) == (size_t)n;
  fclose(f);
  return ok;
}
static bool readText(const string& path, string& out) {
  vector<uint8_t> d;
  if (!readFile(path, d, 1024 * 1024)) return false;
  out.assign(d.begin(), d.end());
  return true;
}
// Writes via a temporary file and rename, so a crash never leaves half a save.
static bool writeFile(const string& path, const void* data, size_t n) {
  string tmp = path + ".tmp";
  FILE* f = fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = fwrite(data, 1, n, f) == n;
  ok = fclose(f) == 0 && ok;
  if (!ok) { remove(tmp.c_str()); return false; }
  remove(path.c_str());
  return rename(tmp.c_str(), path.c_str()) == 0;
}
static bool writeText(const string& path, const string& text) { return writeFile(path, text.data(), text.size()); }
static bool exists(const string& path) { struct stat st; return stat(path.c_str(), &st) == 0; }

static string lower(string s) { for (auto& c : s) c = tolower((unsigned char)c); return s; }
static bool hasExt(const string& n, const char* ext) { return n.size() > 4 && lower(n.substr(n.size() - 4)) == ext; }
static bool isRomExt(const string& n) { return hasExt(n, ".nes"); }
static string stripNes(const string& n) { return hasExt(n, ".nes") || hasExt(n, ".zip") ? n.substr(0, n.size() - 4) : n; }
static string sanitize(const string& name) {
  string s = stripNes(name), out;
  for (char c : s) out += (isalnum((unsigned char)c) || c == '.' || c == '_' || c == ' ' || c == '-') ? c : '_';
  if (out.size() > 80) out.resize(80);
  return out.empty() ? "game" : out;
}
static bool contains(const vector<string>& v, const string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
static int indexOf(const vector<string>& v, const string& s) { auto it = std::find(v.begin(), v.end(), s); return it == v.end() ? -1 : (int)(it - v.begin()); }

/* ---------------- Settings ---------------- */
static string SETTINGS() { return string(DATA_DIR) + "/settings.json"; }
static GameVals gameValues() {
  GameVals g = {aspectMode, scaleMode, cropMode, crtStyle, paletteMode, {faceMap[0], faceMap[1], faceMap[2], faceMap[3]}, {faceMap2[0], faceMap2[1], faceMap2[2], faceMap2[3]}, turboRate, volumeLevel, audioFilter,
                cornerRadius, cornerSoftness, vignette, vignetteSize, curvature, shader, signalMode, boost, tvBorder, tvBorder ? noBorderEffects : currentNoBorderEffects()};
  return g;
}
static int pick(const Json* x, int n, int d) { return x && x->isNum() && x->n >= 0 && x->n < n ? (int)x->n : d; }
static void setGameValues(const GameVals& g) {
  aspectMode = g.aspect; scaleMode = g.scale; cropMode = g.crop; crtStyle = g.crt; paletteMode = g.palette;
  for (int i = 0; i < 4; i++) { faceMap[i] = g.faces[i]; faceMap2[i] = g.faces2p[i]; }
  turboRate = g.turbo; volumeLevel = g.volume; audioFilter = g.filter;
  cornerRadius = g.corner; cornerSoftness = g.cornerSoft; vignette = g.vignette; vignetteSize = g.vignetteSize; curvature = g.curve; shader = liveShader(g.shader); signalMode = g.signal; boost = g.boost; tvBorder = g.tvBorder; noBorderEffects = g.noBorder; if (std::find(TV_BORDER_ORDER.begin(), TV_BORDER_ORDER.end(), tvBorder) == TV_BORDER_ORDER.end()) tvBorder = 0; applyTvBorderEffects();
  useDefaultsForHidden();
}
static void setGameValuesJson(const Json& v) {
  aspectMode = pick(v.get("aspect"), ASPECTS.size(), aspectMode); scaleMode = pick(v.get("scale"), SCALES.size(), scaleMode); if (const Json* o = v.get("overscan")) cropMode = pick(o, CROPS.size(), cropMode);
  else if (const Json* c = v.get("crop")) { const int old = pick(c, 3, -1); if (old >= 0) cropMode = overscanFromCrop(old); }
  const Json* c = v.get("crt");
  (void)c;  // the CRT strip styles were replaced by shaders (2.5.0): old values are ignored
  paletteMode = pick(v.get("palette"), PALETTES.size(), paletteMode); turboRate = pick(v.get("turbo"), TURBO_RATES.size(), turboRate);
  volumeLevel = pick(v.get("volume"), VOLUMES.size(), volumeLevel); audioFilter = pick(v.get("filter"), FILTERS.size(), audioFilter);
  cornerRadius = pick(v.get("corner"), CORNER_RADII.size(), cornerRadius); cornerSoftness = pick(v.get("cornerSoft"), CORNER_SOFTNESS.size(), cornerSoftness);
  vignette = pick(v.get("vignette"), VIGNETTES.size(), vignette); vignetteSize = pick(v.get("vignetteSize"), VIGNETTE_SIZES.size(), vignetteSize);
  // "curve": the index since Very light was added; "curvature": Off, Light, Medium, Strong (settings saved before it)
  if (const Json* x = v.get("curve")) curvature = pick(x, CURVATURES.size(), curvature);
  else if (const Json* x = v.get("curvature")) { const int o = pick(x, 4, -1); if (o >= 0) curvature = o ? o + 1 : 0; }
  shader = liveShader(pick(v.get("shader"), SHADERS.size(), shader));
  signalMode = pick(v.get("signal"), SIGNALS.size(), signalMode);
  boost = pick(v.get("boost"), BOOSTS.size(), boost);
  tvBorder = pick(v.get("tvBorder"), TV_BORDERS.size(), tvBorder);
  if (std::find(TV_BORDER_ORDER.begin(), TV_BORDER_ORDER.end(), tvBorder) == TV_BORDER_ORDER.end()) tvBorder = 0;
  if (const Json* o = v.get("noBorderEffects"); o && o->type == Json::OBJ) {
    noBorderEffects.corner = pick(o->get("corner"), CORNER_RADII.size(), noBorderEffects.corner);
    noBorderEffects.softness = pick(o->get("cornerSoft"), CORNER_SOFTNESS.size(), noBorderEffects.softness);
    noBorderEffects.vignette = pick(o->get("vignette"), VIGNETTES.size(), noBorderEffects.vignette);
    noBorderEffects.vignetteSize = pick(o->get("vignetteSize"), VIGNETTE_SIZES.size(), noBorderEffects.vignetteSize);
    noBorderEffects.curve = pick(o->get("curve"), CURVATURES.size(), noBorderEffects.curve);
  } else if (!tvBorder) noBorderEffects = currentNoBorderEffects();
  applyTvBorderEffects();
  useDefaultsForHidden();
  const Json* f = v.get("faces");
  if (f && f->isArr() && f->a.size() == 4) for (int i = 0; i < 4; i++) faceMap[i] = pick(&f->a[i], FACE_CHOICES.size(), FACE_DEFAULT[i]);
  const Json* f2 = v.get("facesP2");
  if (f2 && f2->isArr() && f2->a.size() == 4) for (int i = 0; i < 4; i++) faceMap2[i] = pick(&f2->a[i], FACE_CHOICES.size(), FACE_DEFAULT[i]);
}
static Json noBorderEffectsJson(const NoBorderEffects& e) {
  Json j = Json::object();
  j.set("corner", Json::number(e.corner)); j.set("cornerSoft", Json::number(e.softness));
  j.set("vignette", Json::number(e.vignette)); j.set("vignetteSize", Json::number(e.vignetteSize)); j.set("curve", Json::number(e.curve));
  return j;
}
static Json gameJson(const GameVals& g) {
  Json j = Json::object();
  j.set("aspect", Json::number(g.aspect)); j.set("scale", Json::number(g.scale)); j.set("overscan", Json::number(g.crop)); j.set("crop", Json::number(g.crop ? 2 : 0));  // ("crop": for older versions)
  j.set("crt", Json::number(g.crt)); j.set("palette", Json::number(g.palette));
  Json f = Json::array(); for (int i = 0; i < 4; i++) f.a.push_back(Json::number(g.faces[i]));
  j.set("faces", f);
  Json f2 = Json::array(); for (int i = 0; i < 4; i++) f2.a.push_back(Json::number(g.faces2p[i]));
  j.set("facesP2", f2); j.set("turbo", Json::number(g.turbo)); j.set("volume", Json::number(g.volume)); j.set("filter", Json::number(g.filter));
  j.set("corner", Json::number(g.corner)); j.set("cornerSoft", Json::number(g.cornerSoft)); j.set("vignette", Json::number(g.vignette)); j.set("vignetteSize", Json::number(g.vignetteSize)); j.set("curve", Json::number(g.curve)); j.set("curvature", Json::number(g.curve > 1 ? g.curve - 1 : g.curve)); j.set("shader", Json::number(g.shader)); j.set("signal", Json::number(g.signal)); j.set("boost", Json::number(g.boost));
  j.set("tvBorder", Json::number(g.tvBorder)); j.set("noBorderEffects", noBorderEffectsJson(g.noBorder));
  return j;
}
static Json strings(const vector<string>& v) { Json a = Json::array(); for (auto& s : v) a.a.push_back(Json::string(s)); return a; }

static Json settingsJson(const GameVals& g) {
  Json j = Json::object();
  j.set("v", Json::number(6)); j.set("crt", Json::number(g.crt)); j.set("stats", Json::boolean(statsLevel > 0)); j.set("statsLevel", Json::number(statsLevel));
  j.set("aspect", Json::number(g.aspect)); j.set("scale", Json::number(g.scale)); j.set("overscan", Json::number(g.crop)); j.set("crop", Json::number(g.crop ? 2 : 0));  // ("crop": for older versions)
  Json f = Json::array(); for (int i = 0; i < 4; i++) f.a.push_back(Json::number(g.faces[i]));
  j.set("faces2", f);
  Json f2 = Json::array(); for (int i = 0; i < 4; i++) f2.a.push_back(Json::number(g.faces2p[i]));
  j.set("facesP2", f2); j.set("turbo", Json::number(g.turbo)); j.set("palette", Json::number(g.palette));
  j.set("volume", Json::number(g.volume)); j.set("filter", Json::number(g.filter));
  j.set("corner", Json::number(g.corner)); j.set("cornerSoft", Json::number(g.cornerSoft)); j.set("vignette", Json::number(g.vignette)); j.set("vignetteSize", Json::number(g.vignetteSize)); j.set("curve", Json::number(g.curve)); j.set("curvature", Json::number(g.curve > 1 ? g.curve - 1 : g.curve)); j.set("shader", Json::number(g.shader)); j.set("signal", Json::number(g.signal)); j.set("boost", Json::number(g.boost));
  j.set("tvBorder", Json::number(g.tvBorder)); j.set("noBorderEffects", noBorderEffectsJson(g.noBorder));
  j.set("recent", strings(recentGames)); j.set("favourites", strings(favourites));
  Json sorts = Json::array();
  for (int sort : romSortByView) sorts.a.push_back(Json::number(sort));
  j.set("romSortByView", sorts); j.set("playHistory", strings(playHistory));
  j.set("lastPlayedDates", lastPlayedDates);
  j.set("romDir", Json::string(romDir));
  j.set("advanced", Json::boolean(showAdvanced)); j.set("debugLog", Json::boolean(debugLog)); j.set("updateChannel", Json::number(updateChannel)); j.set("autoUpdateCheck", Json::number(autoUpdateCheck)); j.set("updateAnnounced", Json::string(updateAnnounced)); j.set("touch", Json::boolean(touchControls)); j.set("menuButton", Json::number(menuButtonMode)); j.set("detailsPanel", Json::boolean(detailsPanel)); j.set("gridView", Json::boolean(gridView)); j.set("artAsked", Json::boolean(artAsked)); j.set("gameTitles", Json::boolean(gameTitles)); j.set("theme", Json::number(themeIndex)); j.set("themeName", Json::string(THEMES[themeIndex].name));
  for (int pl = 0; pl < 2; pl++) { Json m = Json::array(); for (int i = 0; i < NPAD; i++) m.a.push_back(Json::number(padMap[pl][i])); j.set("padMap" + std::to_string(pl + 1), m); }
  {
    Json g = Json::object();
    for (auto& kv : gamePadMaps) { Json a = Json::array(); for (int pl = 0; pl < 2; pl++) { Json m = Json::array(); for (int i = 0; i < NPAD; i++) m.a.push_back(Json::number(kv.second.m[pl][i])); a.a.push_back(m); } g.set(kv.first, a); }
    j.set("gamePadMaps", g);
  } j.set("core", Json::number(coreSel));
  j.set("runAhead", Json::number(runAhead)); j.set("frameDelay", Json::number(frameDelay)); j.set("audioBuffer", Json::number(audioBuffer));
  j.set("motion", Json::number(motionMode));
  j.set("display", Json::number(displayMode)); j.set("rewindMode", Json::number(rewindMode)); j.set("rewindSpeed", Json::number(rewindSpeed)); j.set("ffMode", Json::number(ffMode)); j.set("ffSpeed", Json::number(ffSpeed));
  j.set("autoLoad", Json::boolean(autoLoadState)); j.set("resumeOnQuit", Json::boolean(resumeOnQuit)); j.set("pauseMenu", Json::boolean(pauseInMenu)); j.set("menuBackdrop", Json::number(menuBackdrop));
  return j;
}
static void saveSettings() {
  tvBorderDirty = false;
  if (autoTest) return;  // a test run leaves the player's settings alone
  GameVals g = running && running->perGame ? running->globalVals : gameValues();
  if (running && running->perGame && !writeText(running->base + ".settings.json", gameJson(gameValues()).dump())) record("Game settings save failed");
  if (!writeText(SETTINGS(), settingsJson(g).dump())) record("Settings save failed");
}
static void applySettingsJson(const Json& v) {
  Json gv = Json::object();
  if (const Json* f = v.get("faces2")) gv.set("faces", *f);
  if (const Json* f = v.get("facesP2")) gv.set("facesP2", *f);
  for (const char* k : {"turbo", "palette", "volume", "filter", "aspect", "scale", "crop", "overscan", "corner", "cornerSoft", "vignette", "vignetteSize", "curvature", "curve", "shader", "signal", "boost", "tvBorder", "noBorderEffects"}) if (const Json* x = v.get(k)) gv.set(k, *x);
  setGameValuesJson(gv);
  if (const Json* r = v.get("recent")) if (r->isArr()) { recentGames.clear(); for (auto& x : r->a) if (x.isStr() && (int)recentGames.size() < RECENT_MAX) recentGames.push_back(x.s); }
  if (const Json* r = v.get("favourites")) if (r->isArr()) { favourites.clear(); for (auto& x : r->a) if (x.isStr()) favourites.push_back(x.s); }
  romSortByView = DEFAULT_ROM_SORT_BY_VIEW;
  if (const Json* sorts = v.get("romSortByView"); sorts && sorts->isArr()) {
    for (size_t i = 0; i < std::min(sorts->a.size(), romSortByView.size()); i++)
      romSortByView[i] = pick(&sorts->a[i], ROM_SORT_LABELS.size(), romSortByView[i]);
  }
  playHistory = recentGames;  // seed from the existing Recent tab on upgrade
  if (const Json* h = v.get("playHistory"); h && h->isArr()) {
    playHistory.clear();
    for (const auto& entry : h->a) if (entry.isStr()) playHistory.push_back(entry.s);
  }
  if (const Json* b = v.get("autoLoad")) if (b->isBool()) autoLoadState = b->b;
  if (const Json* b = v.get("resumeOnQuit")) if (b->isBool()) resumeOnQuit = b->b;
  if (const Json* b = v.get("pauseMenu")) if (b->isBool()) pauseInMenu = b->b;
  if (const Json* b = v.get("menuBackdrop")) if (b->isNum()) menuBackdrop = std::max(0, std::min(2, (int)b->n));
  statsLevel = pick(v.get("statsLevel"), STATS_LEVELS.size(), statsLevel);
  if (const Json* b = v.get("advanced")) if (b->isBool()) showAdvanced = b->b;
  // Button layouts. Settings from before the remap screen had "faces2" / "facesP2": Switch A, B, X,
  // Y, L, R each pressing a button or its turbo; those become the new layout once.
  static const int FACE_SWITCH_BIT[4] = {0, 1, 2, 3};
  for (int pl = 0; pl < 2; pl++) {
    resetPadMap(pl);
    if (const Json* m = v.get("padMap" + std::to_string(pl + 1))) {
      if (m->isArr() && (m->a.size() == NPAD || m->a.size() == GAME_PAD_BUTTONS))
        for (int i = 0; i < (int)m->a.size(); i++) if (m->a[i].isNum()) { const int b = (int)m->a[i].n; padMap[pl][i] = (b >= 0 && b < 28 && (MAPPABLE >> b & 1)) ? b : -1; }
      if (m->isArr() && m->a.size() == GAME_PAD_BUTTONS) avoidLegacyActionConflicts(padMap[pl]);
    } else if (const Json* f = v.get(pl ? "facesP2" : "faces2"); f && f->isArr() && [&] { for (size_t k = 0; k < f->a.size() && k < FACE_KEYS.size(); k++) if (!f->a[k].isNum() || (int)f->a[k].n != FACE_DEFAULT[k]) return true; return false; }() && f->a.size() == 4) {
      for (int i = 0; i < NPAD; i++) for (int k = 0; k < 4; k++) if (PAD_BUTTONS[i].def == FACE_SWITCH_BIT[k]) padMap[pl][i] = -1;
      for (int k = 0; k < 4; k++) {
        const int t = f->a[k].isNum() ? (int)f->a[k].n : k;
        for (int i = 0; i < NPAD; i++) {
          const bool turbo = t >= TURBO_FIRST && t < (int)FACE_CHOICES.size() - 1, plain = t >= 0 && t < TURBO_FIRST;  // (the last choice: None)
          const int target = plain ? FACE_TARGETS[t] : turbo ? FACE_TARGETS[t - TURBO_FIRST] : -1;
          if (target >= 0 && PAD_BUTTONS[i].target == target && PAD_BUTTONS[i].turbo == turbo && padMap[pl][i] < 0) { padMap[pl][i] = FACE_SWITCH_BIT[k]; break; }
        }
      }
    }
  }
  gamePadMaps.clear();
  if (const Json* g = v.get("gamePadMaps")) if (g->type == Json::OBJ)
    for (auto& kv : g->o) if (kv.second.isArr() && kv.second.a.size() == 2) {
      GamePadMap gm; bool ok = true;
      for (int pl = 0; pl < 2 && ok; pl++) {
        const Json& m = kv.second.a[pl]; if (!m.isArr() || (m.a.size() != NPAD && m.a.size() != GAME_PAD_BUTTONS)) { ok = false; break; }
        for (int i = 0; i < NPAD; i++) gm.m[pl][i] = defaultPadButton(pl, i);
        for (int i = 0; i < (int)m.a.size(); i++) { const int b = m.a[i].isNum() ? (int)m.a[i].n : -1; gm.m[pl][i] = (b >= 0 && b < 28 && (MAPPABLE >> b & 1)) ? b : -1; }
        if (m.a.size() == GAME_PAD_BUTTONS) avoidLegacyActionConflicts(gm.m[pl]);
      }
      if (ok) gamePadMaps[kv.first] = gm;
    }
  if (const Json* d = v.get("debugLog")) if (d->isBool()) debugLog = d->b;
  updateChannel = pick(v.get("updateChannel"), 2, -1);
  if (const Json* a = v.get("autoUpdateCheck")) if (a->isNum() && a->n >= -1 && a->n <= 1) autoUpdateCheck = (int)a->n;
  if (const Json* a = v.get("updateAnnounced")) if (a->isStr()) updateAnnounced = a->s;
  if (const Json* d = v.get("touch")) if (d->isBool()) touchControls = d->b;
  menuButtonMode = pick(v.get("menuButton"), MENU_BUTTON_MODES.size(), menuButtonMode);
  if (const Json* d = v.get("detailsPanel")) if (d->isBool()) detailsPanel = d->b;
  if (const Json* d = v.get("gridView")) if (d->isBool()) gridView = d->b;
  if (const Json* d = v.get("artAsked")) if (d->isBool()) artAsked = d->b;
  if (const Json* d = v.get("gameTitles")) if (d->isBool()) gameTitles = d->b;
  applyTheme(themeFromSettings(v.get("themeName"), v.get("theme")));
  ROW_H = touchControls ? 72 : 40;
  if (const Json* r = v.get("romDir")) if (r->isStr() && !r->s.empty()) romDir = r->s;
  coreSel = pick(v.get("core"), CORES.size(), coreSel);
  runAhead = pick(v.get("runAhead"), RUN_AHEADS.size(), runAhead); frameDelay = pick(v.get("frameDelay"), FRAME_DELAYS.size(), frameDelay);
  audioBuffer = pick(v.get("audioBuffer"), AUDIO_BUFFERS.size(), audioBuffer); displayMode = pick(v.get("display"), DISPLAY_MODES.size(), displayMode);
  // Accept the saved Motion values from the earlier experimental builds.
  const Json* motion = v.get("motion");
  motionMode = pick(motion ? motion : v.get("beam"), MotionCount, motionMode);
  ffMode = pick(v.get("ffMode"), FF_MODES.size(), ffMode); ffSpeed = pick(v.get("ffSpeed"), FF_SPEEDS.size(), ffSpeed);
  if (v.get("rewindMode")) rewindMode = pick(v.get("rewindMode"), REWIND_MODES.size(), rewindMode);
  else if (const Json* b = v.get("rewind")) if (b->isBool()) rewindMode = b->b ? 1 : 0;
  rewindSpeed = pick(v.get("rewindSpeed"), REWIND_SPEEDS.size(), rewindSpeed);
  // ("crt": the CRT strip styles were replaced by shaders in 2.5.0; old values are ignored.)
}
static Json defaultSettings;  // the built-in defaults, captured before the settings file is read
static bool displaySaved = false;  // the file chose a display mode (otherwise 120 Hz only where available)
// Whether the console is online now (the system's own connection status; no request is made).
static bool internetConnected() {
  if (R_FAILED(nifmInitialize(NifmServiceType_User))) return false;
  NifmInternetConnectionType type; u32 strength = 0; NifmInternetConnectionStatus status;
  const bool ok = R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &strength, &status)) && status == NifmInternetConnectionStatus_Connected;
  nifmExit();
  return ok;
}
static void loadSettings() {
  applyTheme(themeIndex);  // Apply the default even when no settings file exists.
  for (int pl = 0; pl < 2; pl++) resetPadMap(pl);  // the standard layout, before the defaults are captured
  defaultSettings = settingsJson(gameValues());
  string t; Json v;
  // the game list view, when not set yet: the grid of covers if the console is online (box art can be
  // downloaded), else the list (offline players would only see empty covers)
  if (!readText(SETTINGS(), t) || !Json::parse(t, v) || v.type != Json::OBJ) { gridView = internetConnected(); return; }
  applySettingsJson(v);
  if (!v.get("gridView")) gridView = internetConnected();
  if (const Json* dates = v.get("lastPlayedDates"); dates && dates->type == Json::OBJ)
    lastPlayedDates = *dates;
  displaySaved = v.get("display") != nullptr;
  if (const Json* d = v.get("frameDelay")) if (d->isNum() && d->n >= FRAME_DELAYS.size()) frameDelay = (int)FRAME_DELAYS.size() - 1;  // 12 ms -> 8 ms cap
  useDefaultsForHidden();
}
// Settings -> Reset all settings: back to the built-in defaults (recent games,
// favourites and per-game settings files are kept).
static void orderRoms();
static void resetAllSettings() {
  vector<string> rec = recentGames, fav = favourites, history = playHistory;
  applySettingsJson(defaultSettings);
  recentGames = rec; favourites = fav; playHistory = history;
  orderRoms();
  saveSettings();
}

#include "romlist.inc"  // (shared: sw2ui/source)
static string PLAYTIME() { return string(DATA_DIR) + "/playtime.json"; }
static void loadPlaytime() {
  string t; Json j;
  if (readText(PLAYTIME(), t) && Json::parse(t, j) && j.type == Json::OBJ) playtime = j;
}
static double playSeconds(const string& name) { const Json* v = playtime.get(name); return v && v->isNum() ? v->n : 0; }
static string dateFormat = "%Y-%m-%d";
static std::map<string, string> lastPlayedLabels;
// The console language's short date order (romfs:/date-patterns.tsv, generated from CLDR by
// tools/make_date_patterns.cpp), falling back from e.g. "en-GB" to "en".
static void loadDateFormat() {
  u64 code = 0;
  if (R_FAILED(setInitialize())) return;
  const Result rc = setGetSystemLanguage(&code);
  setExit();
  if (R_FAILED(rc)) return;
  char language[sizeof code + 1]{};
  memcpy(language, &code, sizeof code);
  string patterns;
  if (!readText("romfs:/date-patterns.tsv", patterns)) return;
  patterns.insert(0, 1, '\n');
  for (string locale = language; !locale.empty();) {
    const string key = "\n" + locale + "\t";
    const size_t match = patterns.find(key);
    if (match != string::npos) {
      const size_t start = match + key.size();
      dateFormat = patterns.substr(start, patterns.find('\n', start) - start);
      return;
    }
    const size_t parent = locale.rfind('-');
    if (parent == string::npos) break;
    locale.resize(parent);
  }
}
// A last-played time (seconds since 1970) as a date in the console's time zone and language.
static string formatLastPlayedDate(const Json* saved) {
  if (!saved || !saved->isNum() || saved->n <= 0 || saved->n >= 253402300800.0) return "";
  struct tm date{};
  TimeCalendarTime local{};
  TimeCalendarAdditionalInfo info{};
  if (R_SUCCEEDED(timeToCalendarTimeWithMyRule((u64)saved->n, &local, &info))) {
    date.tm_year = local.year - 1900;
    date.tm_mon = local.month - 1;
    date.tm_mday = local.day;
  } else {
    const time_t when = (time_t)saved->n;
    if (!gmtime_r(&when, &date)) return "";
  }
  char label[64];
  return strftime(label, sizeof label, dateFormat.c_str(), &date) ? label : "";
}
static const string& lastPlayedLabel(const string& name) {
  auto [it, inserted] = lastPlayedLabels.try_emplace(name);
  if (inserted) it->second = formatLastPlayedDate(lastPlayedDates.get(name));
  return it->second;
}
static string playLabel(const string& name) {
  double sec = playSeconds(name);
  if (sec <= 0) return "";
  if (sec < 3600) return "< 1 hour";
  int h = (int)(sec / 3600);
  return h == 1 ? "1 hour" : std::to_string(h) + " hours";
}
static void flushPlaytime(const string& name) {
  if (autoTest) { playAccumSec = 0; return; }
  if (playAccumSec <= 0 || name.empty()) return;
  playtime.set(name, Json::number(round(playSeconds(name) + playAccumSec)));
  playAccumSec = 0;
  if (!writeText(PLAYTIME(), playtime.dump())) record("Play time save failed");
}
static u64 romAddedTime(const string& path) {
  FsFileSystem* fs = nullptr;
  char translated[FS_MAX_PATH];
  FsTimeStampRaw stamp{};
  if (fsdevTranslatePath(path.c_str(), &fs, translated) != 0 ||
      R_FAILED(fsFsGetFileTimeStampRaw(fs, translated, &stamp)) || !stamp.is_valid) return 0;
  return stamp.created;
}
// Each file's added time, read once (a file's time stamp is a slow call on a big folder).
static std::map<string, u64> addedTimes;
static u64 romAddedTimeCached(const string& path) {
  auto it = addedTimes.find(path);
  if (it == addedTimes.end()) it = addedTimes.emplace(path, romAddedTime(path)).first;
  return it->second;
}
// Games in dir and its subfolders (hidden folders skipped; at most 6 levels; from the SD card's
// root the app and system folders are left out).
static void scanGames(const string& dir, int depth, vector<Rom>& found) {
  DIR* d = opendir(dir.c_str());
  if (!d) return;
  vector<string> subdirs;
  while (struct dirent* e = readdir(d)) {
    string n = e->d_name;
    if (n.empty() || n[0] == '.') continue;
    bool isDir = e->d_type == DT_DIR;
    if (e->d_type == DT_UNKNOWN) { struct stat st; isDir = stat((dir + "/" + n).c_str(), &st) == 0 && S_ISDIR(st.st_mode); }
    if (isDir) subdirs.push_back(n);
    else if (isRomExt(n) || hasExt(n, ".zip")) found.push_back(Rom{n, dir});  // (its added time: read only when sorting by it)
  }
  closedir(d);
  if (depth >= 6) return;
  const bool root = dir == "sdmc:" || dir == "sdmc:/";
  std::sort(subdirs.begin(), subdirs.end(), [](const string& a, const string& b) { return naturalLess(a, b); });
  for (const string& n : subdirs) {
    if (root && (lower(n) == "switch" || lower(n) == "atmosphere")) continue;
    scanGames((root ? string("sdmc:") : dir) + "/" + n, depth + 1, found);
  }
}
static void showToast(const string& t, double ms = 1800);
// The game list's footer buttons (Play, Favourite, Search, Settings, Refresh, Exit): one flashes in
// the accent colour when used -- by its button, by moving to it and pressing A, or by a tap -- and
// its action runs once the flash has shown.
static int footFlash = -1, footPending = -1;  // 0-5 the footer buttons, 6 the search field, 7 sort
static int headIndex = -1;  // the header row: -1 the current tab, then (tabs = 3) 3 the search field, 4 its clear button (while searching), 5 sort
static double footFlashUntil = 0, footActAt = 0;
// A button press flashes first, then acts; a tap acts at once (it was lit while the finger was on it).
static void pressFooter(int i) { footFlash = footPending = i; footFlashUntil = nowMs() + 140; footActAt = tapThisFrame ? 0 : footFlashUntil; }
// ---- Box art (boxart.h): found on the console, shown on a 3D box beside the game list ----
static boxart::System artSystem() {
  boxart::System s;
  s.softname = "SW2NES";
  s.ssSystemId = 3;  // ScreenScraper's system ID
  s.dataDir = DATA_DIR;
  // ScreenScraper's NES checksums leave out the 16-byte iNES header: with it the lookup misses and the server
  // falls back to a search by name (about 15 s a game instead of about 2)
  s.crcRange = [](const std::vector<uint8_t>& f, size_t& off, size_t& len) { if (f.size() > 16 && f[0] == 'N' && f[1] == 'E' && f[2] == 'S' && f[3] == 0x1A) { off = 16; len = f.size() - 16; } };
  return s;
}
// This app, for the shared front end (sw2ui): its name, the games it wants, how far down its covers a favourite's
// star sits (below a header strip on the cover: the PS2's).
static const char* APP_NAME = "SW2NES";
static const char* APP_CREDITS = "Emulation: Nestopia UE (GPL-2.0-or-later) and QuickNES by Shay Green (LGPL-2.1-or-later).\nRetro Red font: Kenney Mini by Kenney (kenney.nl, public domain).\nInterface fonts: Roboto and Source Code Pro.";
static const char* ROM_HINT = ".nes (or zipped) games";
static const float STAR_TOP = 0;
static const float GRID_ASPECT = 0.72f;  // a cover slot's width against its height (NES boxes are portrait)
#include "art.inc"  // (shared: sw2ui/source)
static float boxDepthRatio(const string& region) { return region == "jp" ? 0.18f : 0.24f; }
static void openSearch() {
  SwkbdConfig kbd;
  if (R_FAILED(swkbdCreate(&kbd, 0))) { showToast("The keyboard could not open"); return; }
  swkbdConfigMakePresetDefault(&kbd);
  swkbdConfigSetHeaderText(&kbd, "Search games");
  swkbdConfigSetGuideText(&kbd, "Part of a game's name (empty: show all)");
  swkbdConfigSetInitialText(&kbd, searchQuery.c_str());
  swkbdConfigSetStringLenMax(&kbd, 40);
  char out[128] = "";
  const Result rc = swkbdShow(&kbd, out, sizeof out);
  swkbdClose(&kbd);
  if (R_FAILED(rc)) return;  // cancelled
  searchQuery = out;
  orderRoms();
  showToast(searchQuery.empty() ? "Showing all games" : std::to_string(roms.size()) + (roms.size() == 1 ? " game matches" : " games match"));
}
static void toggleFavourite(const string& name) {
  const bool was = contains(favourites, name);
  favourites.erase(std::remove(favourites.begin(), favourites.end(), name), favourites.end());
  if (!was) favourites.push_back(name);
  saveSettings();
  showToast(was ? "Removed from Favourites" : "Added to Favourites");
  if (listView == 1) orderRoms();
}
static bool artCheckPending = false;  // after a scan: see whether to offer the box art download (maybeAskArt)
static void scan() {
  allRoms.clear();
  // One entry per game name (a ROM file wins over a .zip of the same name; the first found wins
  // over a same-named file deeper in the tree).
  for (const string& dir : {romDir}) {
    vector<Rom> found;
    scanGames(dir, 0, found);
    std::stable_sort(found.begin(), found.end(), [](const Rom& a, const Rom& b) { return isRomExt(a.name) && !isRomExt(b.name); });
    std::set<string> seen;
    for (auto& r : found) if (seen.insert(lower(stripNes(r.name))).second) allRoms.push_back(r);
  }
  orderRoms();
  if (selected >= (int)roms.size()) selected = std::max(0, (int)roms.size() - 1);
  artCheckPending = true;
}

/* ---------------- Palettes ---------------- */
// NES composite signal -> YIQ -> RGB for all 512 colours (incl. emphasis).
static void ntscPalette(double hue, double sat, double gamma, double bright, double contrast, uint8_t* out) {
  const double black = 0.518, white = 1.962, att = 0.746, levels[8] = {0.350, 0.518, 0.962, 1.550, 1.094, 1.506, 1.962, 1.962};
  for (int px = 0; px < 512; px++) {
    int color = px & 15, level = (px >> 4) & 3, emph = px >> 6;
    if (color > 13) level = 1;
    double lo = levels[level], hi = levels[4 + level];
    if (color == 0) lo = hi;
    if (color > 12) hi = lo;
    double y = 0, i = 0, q = 0;
    for (int ph = 0; ph < 12; ph++) {
      auto inPhase = [&](int c) { return (c + ph) % 12 < 6; };
      double sig = inPhase(color) ? hi : lo;
      if (((emph & 1) && inPhase(0)) || ((emph & 2) && inPhase(4)) || ((emph & 4) && inPhase(8))) sig *= att;
      double v = (sig - black) / (white - black);
      y += v; i += v * cos(M_PI * (ph + hue) / 6); q += v * sin(M_PI * (ph + hue) / 6);
    }
    y = y / 12 * contrast + bright; i = i / 12 * sat; q = q / 12 * sat;
    double rgb[3] = {y + 0.946882 * i + 0.623557 * q, y - 0.274788 * i - 0.635691 * q, y - 1.108545 * i + 1.709007 * q};
    for (int k = 0; k < 3; k++) out[px * 3 + k] = (uint8_t)lround(255 * pow(std::max(0.0, std::min(1.0, rgb[k])), gamma));
  }
}
static void applyEmuOptions() {
  if (!running) return;
  if (paletteApplied != paletteMode) {
    if (paletteMode > 0) {
      const double* p = PALETTE_PARAMS[paletteMode];
      ntscPalette(p[0], p[1], p[2], p[3], p[4], C->palette_buffer());
      C->use_palette(1);
    } else C->use_palette(0);
    paletteApplied = paletteMode;
    C->reconvert();  // show the new colours now (the bridge skips this before the first frame)
  }
  C->set_audio((int)lround(volumeLevel * 25.6), audioFilter);
}

/* ---------------- Picture geometry and CRT ---------------- */
static gfx::Picture* picture = nullptr;
static int W = 256, H = 224;
static int picX = 0, picY = 0, picW = 0, picH = 0, picCX = 0, picCY = 0, picCW = 0, picCH = 0;
static double picSX = 0, picSY = 0;
static bool tvBorderVisible = false;
static string crtKey;
// Port of fitPicture(): Integer = whole-number pixel sizes closest to the
// aspect; Fit = largest exact aspect; crop offsets the image.
static void fitPicture() {
  int vw = gfx::SCREEN_W, vh = gfx::SCREEN_H;
  int lw = W, lh = H, kx = 1, ky = 1;
  int cx = OVERSCAN_PX[cropMode], cy = OVERSCAN_PX[cropMode], cw = lw - 2 * cx, ch = lh - 2 * cy;
  // 4:3 describes the full uncropped picture. Cropping must not alter pixel shape.
  const int effectiveAspect = tvBorder ? 2 : aspectMode;
  double par = effectiveAspect == 1 ? 8.0 / 7.0 : effectiveAspect == 2 ? (4.0 / 3.0) * lh / lw : 1, sx, sy;
  // Fit a fixed reference frame, not the selected crop, so overscan never zooms.
  // A selected border uses its own opening and ignores the stored Scale setting.
  // Test the full-screen fit first so a small picture never gets a border.
  if (tvBorder || scaleMode != 0) {
    if (effectiveAspect == 3) { sx = (double)vw / lw; sy = (double)vh / lh; }
    else { double fit = std::min(vw / (lw * par), (double)vh / lh); sy = fit; sx = fit * par; }
  } else if (vh >= lh && vw >= lw) {
    int maxX = vw / lw, maxY = vh / lh;
    if (effectiveAspect == 3) { sx = maxX; sy = maxY; }
    else { sy = maxY; sx = std::max(1, std::min(maxX, (int)lround(sy * par))); if (sx * lw > vw) sx = maxX; }
  } else if (effectiveAspect == 3) { sx = (double)vw / lw; sy = (double)vh / lh; }
  else { double fit = std::min(vw / (lw * par), (double)vh / lh); sy = fit; sx = fit * par; }
  int w = (int)lround(cw * sx), h = (int)lround(ch * sy);
  int x = (vw - w) / 2, y = (vh - h) / 2;
  tvBorderVisible = tvBorder != 0 && h >= vh * 4 / 5 && w >= vw / 2;
  if (tvBorderVisible) {
    // Largest transparent 4:3 rectangles measured in each unmodified 3840x2160
    // overlay, in image coordinates. Leave a 3-source-pixel safety margin.
    struct Aperture { int x, y, w, h; };
    static const Aperture opening[] = {
      {0, 0, 0, 0}, {794, 230, 2266, 1700}, {794, 230, 2266, 1700},
      {794, 230, 2266, 1700}, {938, 317, 1965, 1474}, {768, 360, 1918, 1439},
      {1138, 495, 1565, 1174}, {711, 167, 2434, 1826}, {794, 230, 2266, 1700},
      {794, 230, 2266, 1700}, {794, 230, 2266, 1700},
      {590, 73, 2660, 1995}, {590, 73, 2660, 1995}, {590, 73, 2660, 1995},
      {590, 73, 2660, 1995}, {590, 73, 2660, 1995}, {590, 73, 2660, 1995},
      {794, 230, 2266, 1700}, {794, 230, 2266, 1700}, {794, 230, 2266, 1700},
      {938, 317, 1965, 1474}, {768, 360, 1918, 1439}, {1138, 495, 1565, 1174},
      {711, 167, 2434, 1826}, {794, 230, 2266, 1700},
      {731, 190, 2376, 1780},  // Carbon Fibre: the curved opening at its widest and tallest (its corners cover the picture's)
      // Shelf TVs: a 4:3 rectangle centred on each TV's screen hole, widened by the
      // 3-pixel margin below. Grey, white, charcoal, grilles: the painted screen inside
      // the hole's dark recess. Black and plain have no recess: inset 20 px from the hole.
      {997, 231, 1846, 1386}, {997, 231, 1846, 1386}, {997, 220, 1845, 1385},  // grey, white: 6 above centre
      {968, 243, 1905, 1430},
      {1001, 242, 1838, 1380},  // charcoal: 6 above centre in its black hole (228-1648)
      {993, 266, 1854, 1392}
    };
    static_assert(sizeof opening / sizeof opening[0] == TV_BORDER_COUNT, "one opening per TV border");
    const Aperture& a = opening[tvBorder];
    const int left = (int)ceil((a.x + 3.0) * vw / 3840), top = (int)ceil((a.y + 3.0) * vh / 2160);
    const int right = (int)floor((a.x + a.w - 3.0) * vw / 3840), bottom = (int)floor((a.y + a.h - 3.0) * vh / 2160);
    const int maxW = right - left, maxH = bottom - top;
    // Keep the same screen rectangle for every overscan choice. Cropping
    // zooms the selected source slightly so it still fills the TV opening.
    w = maxW; h = maxH; x = left; y = top;
    sx = (double)w / cw; sy = (double)h / ch;
  }
  picX = x; picY = y; picW = w; picH = h; picSX = sx; picSY = sy;
  picCX = cx * kx; picCY = cy * ky; picCW = cw * kx; picCH = ch * ky;  // source rectangle in frame pixels
}
// NTSC: the shown frame's NES colour numbers (incl. emphasis) per pixel.
static double emuFrames = 0;
static void uploadColors() {
  if (!picture || !running) return;
  gfx::pictureUploadColors(picture, C->color_frame(), (float)emuFrames);
}
static void applyCrt() {
  if (!picture) return;
  gfx::pictureSetShader(picture, shader);
  gfx::pictureSetBoost(picture, BOOST_K[boost]);
  {
    // NTSC decode uses the chosen palette's parameters (Default = QuickNES's own decode).
    const double* pp = PALETTE_PARAMS[paletteMode];
    float dec[4] = {paletteMode ? (float)pp[0] : 4.0f, paletteMode ? (float)pp[1] : 1.55f, paletteMode ? (float)pp[3] : 0.0f, paletteMode ? (float)pp[4] : 1.0f};
    gfx::pictureSetSignal(picture, signalMode, dec, paletteMode ? (float)pp[2] : 1.0f);
    if (signalMode && running) uploadColors();
  }
  gfx::pictureSetEffects(picture, picH * CORNER_RADIUS_FRAC[cornerRadius], std::max(1.0f, picH * CORNER_SOFT_FRAC[cornerSoftness]),
                         VIGNETTE_STRENGTH[vignette], VIGNETTE_START[vignetteSize], CURVATURE[curvature]);
  char key[200];
  snprintf(key, sizeof key, "%d,%d,%d,%.6f,%.6f,%d,%d", crtStyle, picW, picH, picSX, picSY, picCX, picCY);
  if (crtKey == key) return;
  crtKey = key;
  if (crtStyle <= 0) { gfx::pictureSetCrt(picture, nullptr, 0, nullptr, 0); return; }
  vector<uint8_t> rows, cols;
  crt::strips(crtStyle, picW, picH, picSX, picSY, picCX, picCY, rows, cols);
  gfx::pictureSetCrt(picture, rows.data(), picH, cols.data(), picW);
}
// Recolours the shown frame now (palette change while paused in the menu).
static void refreshPicture() { if (running && picture) { applyEmuOptions(); gfx::pictureUpload(picture, C->video()); applyCrt(); } }
static string scaleLabel(int i) {
  if (i == 0 && scaleMode == 0 && picSX == (int)picSX && picSY == (int)picSY && picSX > 0) return SCALES[0] + " " + std::to_string((int)picSX) + "x" + std::to_string((int)picSY);
  return SCALES[i];
}

#include "toasts.inc"  // (shared: sw2ui/source)
#include "fade.inc"  // (shared: sw2ui/source)
/* ---------------- Timing and stats ---------------- */
static double shownTimes[601];
static int shownHead = 0, shownCount = 0;
static void noteShown(double t) { shownTimes[shownHead] = t; shownHead = (shownHead + 1) % 601; if (shownCount < 601) shownCount++; }
static void videoFps(double& avg, double& low) {
  avg = low = 0;
  if (shownCount < 3) return;
  int n = shownCount, L = 601;
  double first = shownTimes[(shownHead - n + L) % L], last = shownTimes[(shownHead - 1 + L) % L];
  int k = std::max(1, (n - 1) / 100);
  vector<double> gaps;
  for (int i = 1; i < n; i++) gaps.push_back(shownTimes[(shownHead - n + i + L) % L] - shownTimes[(shownHead - n + i - 1 + L) % L]);
  std::partial_sort(gaps.begin(), gaps.begin() + k, gaps.end(), std::greater<double>());
  double worst = 0; for (int i = 0; i < k; i++) worst += gaps[i];
  avg = (n - 1) * 1000 / (last - first); low = 1000 / (worst / k);
}
// Frame-time graph: 240 frames, 2 px each, scrolling left; 16.7 ms in the middle.
enum { GRAPH_STEP = 2, GRAPH_FRAMES = 240, GRAPH_W = GRAPH_STEP * GRAPH_FRAMES, GRAPH_H = 40 };
static const double GRAPH_MAX_MS = 33.4;
static uint32_t graphPix[GRAPH_W * GRAPH_H];
static gfx::Image* graphImage = nullptr;
static int graphPrevY = -1;
static void resetGraph() {
  graphPrevY = -1;
  int mid = GRAPH_H - (int)lround(16.7 / GRAPH_MAX_MS * GRAPH_H);
  for (int i = 0; i < GRAPH_W * GRAPH_H; i++) graphPix[i] = 0;
  for (int x = 0; x < GRAPH_W; x++) graphPix[mid * GRAPH_W + x] = 0x4dffffff;
}
static void drawGraph(double ms) {
  int S = GRAPH_STEP, mid = GRAPH_H - (int)lround(16.7 / GRAPH_MAX_MS * GRAPH_H);
  int y = GRAPH_H - 1 - (int)lround(std::min(ms, GRAPH_MAX_MS) / GRAPH_MAX_MS * (GRAPH_H - 2));
  int y0 = graphPrevY < 0 ? y : graphPrevY, lo = std::min(y0, y), hi = std::max(y0, y);
  for (int r = 0; r < GRAPH_H; r++) {
    uint32_t* row = graphPix + r * GRAPH_W;
    memmove(row, row + S, (GRAPH_W - S) * 4);
    for (int x = GRAPH_W - S; x < GRAPH_W; x++) row[x] = (r >= lo && r <= hi) ? 0xff6ee26e : r == mid ? 0x4dffffff : 0;
  }
  graphPrevY = y;
  if (graphImage) gfx::imageUpload(graphImage, graphPix);
}

static double phase[5] = {0, 0, 0, 0, 0};  // per-second sums: fence wait, frame start (display wait), emulation, drawing, swap
static int phaseN = 0, sessionLog = 0;
static double swapAcc = 0, waitAcc = 0, swapMax = 0;
static int swapN = 0;
static double lastSwap = 0, tickMs = 1000.0 / 60, audioRatio = 1, pendEma = 2, statsAt = 0, workMs = 0, startedAt = 0;
static int emuCount = 0, ratioTicks = 0;
static string statsText;
static bool comboLatch = false, frameDrawn = false;

// Rewind history: a snapshot every frame (slots 1..REWIND_CAP, 20 s), stepped
// back one per refresh (real-time speed backwards). Slot 0 is unused.
enum { REWIND_CAP = 1200, REWIND_EVERY = 1 };
static bool snapsReady = false;
static int rewindHead = 0, rewindCount = 0, rewindTick = 0;
static bool ffLatched = false, ffPrevHeld = false, rwLatched = false, rwPrevHeld = false, rewinding = false, fastForward = false;
static double rwAcc = 0;
static double emuAcc = 0, ffAcc = 0, audioInteg = 0, loopGapMs = 16.69, loopStartPrev = 0, vrrNext = 0;
// The screen's refresh period when the loop is not paced by the game (menus):
// 120 Hz / VRR timing is used only when the screen really runs faster than 60 Hz.
static double freeTickMs = 0;
// VI2's report of the display (polled about once a second): the 120 Hz / VRR
// timing is used only while the display really is at 120 Hz or has VRR active.
static unsigned dispHz = 0;
static bool dispVrr = false, dispCan120 = false, dispKnown = false;
static double dispPolled = 0;
static void pollDisplay(double t) {
  if (dispPolled && t - dispPolled < 1000) return;
  dispPolled = t;
  unsigned hz; bool vrr, can;
  bool ok = gfx::displayInfo(hz, vrr, can);
  if (ok && (!dispKnown || hz != dispHz || vrr != dispVrr || can != dispCan120)) record("display: %u Hz, VRR %s, 120 Hz modes %s", hz, vrr ? "on" : "off", can ? "yes" : "no");
  if (ok) { dispHz = hz; dispVrr = vrr; dispCan120 = can; }
  dispKnown = ok;
}
static bool fixedMotionRequested() { return displayMode == 1 && motionMode != MotionOff; }
static bool fixedMotion120() { return fixedMotionRequested() && dispKnown && dispHz == 120 && !dispVrr; }
static bool highRefresh() {
  if (displayMode != 1 || fixedMotionRequested()) return false;
  if (dispKnown) return dispHz >= 120 || dispVrr;
  return freeTickMs > 0 && freeTickMs < 12;  // fallback: measured refresh in menus
}
static void applyDisplayMode() {
  if (fixedMotionRequested()) nwindowSetFrameRates(nwindowGetDefault(), 0, 0, false);
  else gfx::setHighRefresh(displayMode == 1);
  vrrNext = 0;
  dispPolled = 0;
  dispKnown = false;
}
static bool docked() { return appletGetOperationMode() == AppletOperationMode_Console; }
static vector<string> motionChoices() {
  vector<string> choices = {"Off", "CRT beam (LCD)", "CRT beam (OLED)", "BFI", "Framegen"};
  const char* unavailable = displayMode != 1 ? " (needs Display at 120 Hz)" :
                            dispKnown && dispHz < 120 && !dispCan120 ? " (screen does not support 120 Hz)" : "";
  for (size_t i = 1; i < choices.size(); ++i) choices[i] += unavailable;
  if (!docked()) {
    choices[MotionBeamOled] += " (LCD beam undocked)";
    choices[MotionBfi] += " (docked only)";
  }
  return choices;
}
static void setMotion(int value) {
  if (motionMode == value) return;
  motionMode = value;
  applyDisplayMode();
}
static void resetRewind() { rewindHead = rewindCount = rewindTick = 0; }
static void setAudioRatio(double r) { if (r != audioRatio) { audioRatio = r; C->set_audio_ratio(r); } }
static void resetClock() { shownHead = shownCount = 0; resetGraph(); lastSwap = 0; }

/* ---------------- Battery saves and save states ---------------- */
static uint32_t hashSram() {
  uint32_t h = 2166136261u; uint8_t* p = C->sram(); int n = C->sram_size();
  for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}
static void writeSram(uint32_t h) {
  if (writeFile(running->base + ".srm", C->sram(), C->sram_size())) running->sramHash = h;
  else { record("SRAM save failed"); showToast("Could not save game data"); }
}
static void saveSram(bool force) {
  if (!running || !running->battery) return;
  uint32_t h = hashSram();
  if (!force && h == running->sramHash) return;
  writeSram(h);
}
// Save states are per core (their formats differ): QuickNES <game>.state[N], Nestopia <game>.nst.state[N].
static string statePath(int n) { return running->base + C->stateTag + (n == 1 ? ".state" : ".state" + std::to_string(n)); }
static string slotsPath() { return running->base + C->stateTag + ".slots.json"; }
static double slotTime(int n) { const Json* t = running ? running->slots.get(std::to_string(n)) : nullptr; return t && t->isNum() ? t->n : 0; }
static string slotLabel(int n) {
  double t = slotTime(n);
  if (!exists(statePath(n))) return std::to_string(n) + "  (empty)";
  if (!t) { struct stat st; if (stat(statePath(n).c_str(), &st) == 0) t = (double)st.st_mtime * 1000; }
  if (!t) return std::to_string(n) + "  (date unknown)";
  time_t s = (time_t)(t / 1000), nowT = time(nullptr);
  struct tm d = *localtime(&s), today = *localtime(&nowT);
  char buf[40];
  if (d.tm_year == today.tm_year && d.tm_yday == today.tm_yday) snprintf(buf, sizeof buf, "%02d:%02d", d.tm_hour, d.tm_min);
  else snprintf(buf, sizeof buf, "%02d/%02d %02d:%02d", d.tm_mday, d.tm_mon + 1, d.tm_hour, d.tm_min);
  return std::to_string(n) + "  " + buf;
}
static string pendingStatePreview;
static void saveState() {
  long len = C->state_save();
  if (!len) { showToast("State save failed: Emulator could not create a save state."); return; }
  if (!writeFile(statePath(stateSlot), C->state_buffer(len), len)) { showToast("State save failed"); return; }
  pendingStatePreview = statePath(stateSlot) + ".png";
  remove(pendingStatePreview.c_str());  // An old image must never describe the new state.
  running->slots.set(std::to_string(stateSlot), Json::number((double)time(nullptr) * 1000));
  writeText(slotsPath(), running->slots.dump());
  showToast("Saved to slot " + std::to_string(stateSlot));
}
static void loadState(bool quietIfNone, int n) {
  vector<uint8_t> d;
  if (!readFile(statePath(n), d, 1024 * 1024)) { if (!quietIfNone) showToast("Slot " + std::to_string(n) + " is empty"); return; }
  char* buf = C->state_buffer((long)d.size());
  if (!buf) { showToast("State load failed"); return; }
  memcpy(buf, d.data(), d.size());
  if (!C->state_load((long)d.size())) { showToast("State load failed"); return; }
  C->audio_reset();
  // (no message: the game is visibly back where it was)
}
static int newestSlot() {
  int best = 0; double bestT = 0;
  for (int n = 1; n <= SLOT_COUNT; n++) { double t = slotTime(n); if (t > bestT) { bestT = t; best = n; } }
  return best ? best : 1;
}

/* ---------------- Game Genie ---------------- */
static const char* GG_LETTERS = "APZLGITYEOXUKSVN";
struct GG { string code; int addr, value, compare; };
static bool ggDecode(const string& in, GG& g) {
  string code;
  for (char c : in) if (isalpha((unsigned char)c)) code += (char)toupper((unsigned char)c);
  if (code.size() != 6 && code.size() != 8) return false;
  int n[8];
  for (size_t i = 0; i < code.size(); i++) { const char* p = strchr(GG_LETTERS, code[i]); if (!p) return false; n[i] = (int)(p - GG_LETTERS); }
  g.code = code;
  g.addr = 0x8000 + (((n[3] & 7) << 12) | ((n[5] & 7) << 8) | ((n[4] & 8) << 8) | ((n[2] & 7) << 4) | ((n[1] & 8) << 4) | (n[4] & 7) | (n[3] & 8));
  if (code.size() == 6) { g.value = ((n[1] & 7) << 4) | ((n[0] & 8) << 4) | (n[0] & 7) | (n[5] & 8); g.compare = -1; }
  else {
    g.value = ((n[1] & 7) << 4) | ((n[0] & 8) << 4) | (n[0] & 7) | (n[7] & 8);
    g.compare = ((n[7] & 7) << 4) | ((n[6] & 8) << 4) | (n[6] & 7) | (n[5] & 8);
  }
  return true;
}
static int applyCheats() {
  if (!running) return 0;
  if (C->set_cheats) {  // Nestopia: its own cheat engine, codes decoded here
    vector<int> a, v, c;
    for (auto& ch : running->cheats) { GG g; if (ch.on && ggDecode(ch.code, g)) { a.push_back(g.addr); v.push_back(g.value); c.push_back(g.compare); } }
    return C->set_cheats(a.data(), v.data(), c.data(), (int)a.size());
  }
  uint8_t* prg = C->prg(); long size = C->prg_size();
  if (!prg || !size) return 0;
  for (auto& p : running->patches) prg[p.offset] = p.orig;
  running->patches.clear();
  int applied = 0;
  for (auto& c : running->cheats) {
    if (!c.on) continue;
    GG g; if (!ggDecode(c.code, g)) continue;
    vector<long> offs;
    if (g.compare < 0 && size <= 0x8000) offs.push_back((g.addr - 0x8000) % size);
    else for (long o = g.addr & 0x1fff; o < size; o += 0x2000) offs.push_back(o);
    for (long o : offs) {
      if (g.compare >= 0 && prg[o] != g.compare) continue;
      running->patches.push_back(Patch{o, prg[o]}); prg[o] = (uint8_t)g.value; applied++;
    }
  }
  return applied;
}
static void saveCheats() {
  Json a = Json::array();
  for (auto& c : running->cheats) { Json o = Json::object(); o.set("code", Json::string(c.code)); o.set("desc", Json::string(c.desc)); o.set("on", Json::boolean(c.on)); a.a.push_back(o); }
  if (!writeText(running->base + ".cheats.json", a.dump())) record("Cheats save failed");
}
static void loadCheats(const string& romName, const string& romDir) {
  running->cheats.clear(); running->patches.clear();
  string t; Json j; GG g;
  if (readText(running->base + ".cheats.json", t) && Json::parse(t, j) && j.isArr())
    for (auto& c : j.a) {
      const Json* code = c.get("code");
      if (!code || !code->isStr() || !ggDecode(code->s, g)) continue;
      const Json* d = c.get("desc"); const Json* on = c.get("on");
      running->cheats.push_back(Cheat{code->s, d && d->isStr() ? d->s : "", on && on->isBool() && on->b});
    }
  // Codes next to the ROM: nes/<game>.gg, one "CODE description" per line.
  if (readText(romDir + "/" + stripNes(romName) + ".gg", t)) {
    size_t pos = 0;
    while (pos <= t.size()) {
      size_t e = t.find('\n', pos); if (e == string::npos) e = t.size();
      string line = t.substr(pos, e - pos); pos = e + 1;
      while (!line.empty() && isspace((unsigned char)line.back())) line.pop_back();
      size_t s = 0; while (s < line.size() && isspace((unsigned char)line[s])) s++;
      size_t k = s; while (k < line.size() && isalpha((unsigned char)line[k])) k++;
      if (k - s != 6 && k - s != 8) continue;
      if (!ggDecode(line.substr(s, k - s), g)) continue;
      string desc = line.substr(k); size_t ds = desc.find_first_not_of(" \t"); desc = ds == string::npos ? "" : desc.substr(ds);
      if (desc.size() > 40) desc.resize(40);
      bool have = false; for (auto& c : running->cheats) if (c.code == g.code) have = true;
      if (!have) running->cheats.push_back(Cheat{g.code, desc, false});
    }
  }
}

/* ---------------- ROM errors ---------------- */
static const vector<int> SUPPORTED_MAPPERS = {0, 1, 2, 3, 4, 5, 7, 9, 10, 11, 15, 19, 21, 22, 23, 24, 25, 26, 30, 32, 33, 34, 60, 66, 69, 70, 71, 73, 75, 78, 79, 85, 86, 87, 88, 89, 93, 94, 97, 113, 140, 152, 154, 156, 180, 184, 190, 193, 206, 207, 232, 240, 241, 244, 246};
static string mapperName(int m) {
  switch (m) {
    case 16: return "Bandai FCG"; case 18: return "Jaleco SS88006"; case 64: return "Tengen RAMBO-1"; case 65: return "Irem H3001";
    case 67: return "Sunsoft-3"; case 68: return "Sunsoft-4"; case 76: return "Namco 3446"; case 80: return "Taito X1-005";
    case 82: return "Taito X1-017"; case 105: return "NES-EVENT"; case 118: return "TxSROM"; case 119: return "TQROM";
    case 159: return "Bandai LZ93D50"; case 185: return "CNROM with protection"; case 228: return "Action 52";
  }
  return "";
}
// Checks a ROM before loading: iNES header and that the file holds everything
// the header promises. Returns "" when it looks complete.
static string romCheck(const vector<uint8_t>& d) {
  if (d.size() < 16 || d[0] != 0x4e || d[1] != 0x45 || d[2] != 0x53 || d[3] != 0x1a)
    return "This file is not a standard NES ROM (no iNES header).\n\nOnly .nes cartridge images are supported; Famicom Disk System (.fds) and other formats are not.";
  bool nes2 = (d[7] & 0x0c) == 0x08;
  long prgUnits = d[4] | (nes2 ? (d[9] & 0x0f) << 8 : 0), chrUnits = d[5] | (nes2 ? (d[9] & 0xf0) << 4 : 0);
  if (nes2 && ((d[9] & 0x0f) == 0x0f || (d[9] & 0xf0) == 0xf0)) return "";  // exponent sizes: leave the check to the core
  long need = 16 + ((d[6] & 4) ? 512 : 0) + prgUnits * 16384 + chrUnits * 8192;
  if (prgUnits == 0) return "This ROM's header says it has no program data, so it cannot run.\n\nThe file may be damaged or a bad dump.";
  if ((long)d.size() < need)
    return "This file is incomplete: it should be " + std::to_string((need + 1023) / 1024) + " KB but is only " + std::to_string(((long)d.size() + 1023) / 1024) +
           " KB.\n\nCopy it to the SD card again (an interrupted upload leaves a partial file).";
  return "";
}
static string romError(const vector<uint8_t>& h, const string& err) {
  string e = lower(err);
  int mapper = h.size() >= 9 ? ((h[6] >> 4) | (h[7] & 0xf0) | ((h[7] & 0x0c) == 0x08 ? (h[8] & 0x0f) << 8 : 0)) : -1;
  if (e.find("mapper") != string::npos) {
    string n = mapperName(mapper);
    string msg = "This game uses mapper " + std::to_string(mapper) + (n.empty() ? "" : " (" + n + ")") + ", which the " + C->name + " core does not support, so it cannot run.";
    if (C == &QUICKNES_CORE) msg += "\n\nThe Nestopia core supports nearly all mappers: Settings > Core (shown with advanced options).";
    return msg;
  }
  if (e.find("truncated") != string::npos || e.find("corrupt") != string::npos)
    return "This ROM file is damaged or incomplete, so it cannot run.\n\nCopy it to the SD card again, or try a different dump.";
  return "This ROM could not be loaded (" + err + ").\n\nThe file may be damaged or a bad dump.";
}

/* ---------------- Game lifecycle ---------------- */
static void quitGame(bool keepPlace = true);  // keepPlace: save the Resume state (not after an emulation error)
// Reads a .nes file, or the first .nes file inside a .zip.
static bool readRom(const Rom& rom, vector<uint8_t>& data, string& err) {
  string path = rom.dir + "/" + rom.name;
  if (!hasExt(rom.name, ".zip")) { if (!readFile(path, data)) { err = "The file could not be read."; return false; } return true; }
  unzFile z = unzOpen(path.c_str());
  if (!z) { err = "This zip file could not be opened. It may be damaged."; return false; }
  bool found = false;
  for (int r = unzGoToFirstFile(z); r == UNZ_OK; r = unzGoToNextFile(z)) {
    char name[512]; unz_file_info info;
    if (unzGetCurrentFileInfo(z, &info, name, sizeof name, NULL, 0, NULL, 0) != UNZ_OK) continue;
    if (!hasExt(name, ".nes")) continue;
    if (info.uncompressed_size > 8 * 1024 * 1024) { err = "The game inside this zip is too large."; unzClose(z); return false; }
    data.resize(info.uncompressed_size);
    if (unzOpenCurrentFile(z) != UNZ_OK) break;
    int got = data.empty() ? 0 : unzReadCurrentFile(z, data.data(), (unsigned)data.size());
    unzCloseCurrentFile(z);
    found = got == (int)data.size();
    if (!found) { err = "The game inside this zip could not be unpacked. The zip may be damaged."; unzClose(z); return false; }
    break;
  }
  unzClose(z);
  if (!found) { err = "This zip file has no .nes game inside."; return false; }
  return true;
}
static void startGame(const Rom& rom) {
  C = coreSel == 1 ? &NESTOPIA_CORE : &QUICKNES_CORE;
  vector<uint8_t> data;
  string readErr;
  if (!readRom(rom, data, readErr)) { showMessage(readErr, [] { mode = "browser"; }); return; }
  if (string bad = romCheck(data); !bad.empty()) { record("ROM check %s: %s", rom.name.c_str(), bad.c_str()); showMessage(bad, [] { mode = "browser"; }); return; }
  uint8_t* p = C->rom_alloc((long)data.size());
  if (!p) { showMessage("Not enough memory to load this game.", [] { mode = "browser"; }); return; }
  memcpy(p, data.data(), data.size());
  if (const char* err = C->load()) {
    vector<uint8_t> head(data.begin(), data.begin() + std::min<size_t>(16, data.size()));
    C->unload();
    showMessage(romError(head, err), [] { mode = "browser"; });
    return;
  }
  running = new Running();
  running->name = rom.name;
  running->base = string(DATA_DIR) + "/" + sanitize(rom.name);
  running->battery = C->has_battery() != 0;
  if (running->battery) {
    vector<uint8_t> s;
    if (readFile(running->base + ".srm", s, 65536)) {
      if ((int)s.size() <= C->sram_size()) memcpy(C->sram(), s.data(), s.size());
      else record("Save file has the wrong size");
    }
    running->sramHash = hashSram();
  }
  C->power();
  snapsReady = C->snap_alloc(1 + REWIND_CAP) > 0;
  record("Core %s, battery %d (%d bytes)", C->name, running->battery ? 1 : 0, C->sram_size());
  string t; Json j;
  if (readText(slotsPath(), t) && Json::parse(t, j) && j.type == Json::OBJ) running->slots = j;
  stateSlot = autoLoadState ? newestSlot() : 1;
  running->globalVals = gameValues(); running->perGame = false;
  if (readText(running->base + ".settings.json", t) && Json::parse(t, j) && j.type == Json::OBJ) { setGameValuesJson(j); running->perGame = true; }
  recentGames.erase(std::remove(recentGames.begin(), recentGames.end(), rom.name), recentGames.end());
  recentGames.insert(recentGames.begin(), rom.name);
  playHistory.erase(std::remove(playHistory.begin(), playHistory.end(), rom.name), playHistory.end());
  playHistory.insert(playHistory.begin(), rom.name);
  if (const time_t playedAt = time(nullptr); playedAt > 0) {
    lastPlayedDates.set(rom.name, Json::number((double)playedAt));
    lastPlayedLabels.erase(rom.name);
  }
  if ((int)recentGames.size() > RECENT_MAX) recentGames.resize(RECENT_MAX);
  saveSettings();
  paletteApplied = -1; applyEmuOptions();
  loadCheats(rom.name, rom.dir);
  if (applyCheats()) showToast("Cheats active");
  fitPicture(); crtKey.clear(); applyCrt();
  hintUntil = nowMs() + 6000;
  if (autoLoadState) if (resumeOnQuit && exists(statePath(RESUME_SLOT))) loadState(true, RESUME_SLOT);  // Auto-load Quick-resume save
  resetClock(); mode = "running"; comboLatch = true;
  resetRewind(); emuAcc = 0; ffLatched = false; ffPrevHeld = false; rwLatched = false; rwPrevHeld = false; rwAcc = 0; rewinding = false; fastForward = false;
  setAudioRatio(1); audioInteg = 0; pendEma = AUDIO_TARGET_FRAMES[audioBuffer];
  audio::prefill(AUDIO_TARGET_FRAMES[audioBuffer]); ratioTicks = 0; emuCount = 0; workMs = 0; statsAt = nowMs(); startedAt = statsAt;
  frameDrawn = false; statsText.clear(); sessionLog = 0;
  running->sramCheck = nowMs();
  playSavedAt = nowMs(); playAccumSec = 0;
  record("Started %s", rom.name.c_str());
}
// Quick-resume save: the game as it is, saved as the Resume state with its preview, when it is quit.
static void saveResumeState() {
  if (!resumeOnQuit || !running || autoTest) return;
  const string path = statePath(RESUME_SLOT), png = path + ".png";
  remove(png.c_str());  // (an old image must never describe a new state)
  gfx::beginFrame(gfx::Color{0, 0, 0, 1});  // the preview: the last frame without effects, never shown
  gfx::pictureDrawClean(picture, picX, picY, picW, picH, picCX, picCY, picCW, picCH);
  const bool shot = gfx::screenshotThumbnail((png + ".new").c_str());
  gfx::beginFrame(gfx::Color{0, 0, 0, 1}); gfx::endFrame(0);  // (black, as the fade out left it; no message)
  const long len = C->state_save();
  if (!len || !writeFile(path + ".new", C->state_buffer(len), len)) { remove((path + ".new").c_str()); remove((png + ".new").c_str()); return; }
  remove(path.c_str());
  if (rename((path + ".new").c_str(), path.c_str()) != 0) { remove((path + ".new").c_str()); remove((png + ".new").c_str()); return; }
  if (shot && rename((png + ".new").c_str(), png.c_str()) != 0) remove((png + ".new").c_str());
}
static void quitGame(bool keepPlace) {
  if (!running) return;
  if (keepPlace) saveResumeState();
  flushPlaytime(running->name);
  saveSram(true);
  C->unload();
  if (running->perGame) setGameValues(running->globalVals);
  delete running; running = nullptr;
  orderRoms();
  mode = "browser";
}

/* ---------------- Input ---------------- */
static PadState* padStates[2];  // players 1-2
// An input's name as the player holds the controller: a single Joy-Con held sideways names its four
// buttons and stick directions by where they are now (its upright names would point elsewhere).
static string inputName(int bit, u32 style) {
  if (style == HidNpadStyleTag_NpadJoyLeft) {
    switch (bit) {
      case 15: return "Right button"; case 12: return "Bottom button"; case 14: return "Top button"; case 13: return "Left button";
      case 19: return "Stick right"; case 17: return "Stick left"; case 16: return "Stick down"; case 18: return "Stick up";
      case 4: return "Stick press"; case 24: return "SL"; case 25: return "SR";
    }
  } else if (style == HidNpadStyleTag_NpadJoyRight) {
    switch (bit) {
      case 2: return "Right button"; case 0: return "Bottom button"; case 3: return "Top button"; case 1: return "Left button";
      case 21: return "Stick right"; case 23: return "Stick left"; case 20: return "Stick up"; case 22: return "Stick down";
      case 5: return "Stick press"; case 26: return "SL"; case 27: return "SR";
    }
  }
  return switchButtonName(bit);
}
// A player's controller as the console's pad: the player's layout (this game's own if it has one;
// a single Joy-Con on the standard layout gets the Joy-Con one), turbo buttons pulsing at the turbo
// rate. On a two-handed controller the left stick is also the D-pad.
static int nesPad(int player, u64 b) {
  const int* map = padMap[player];
  bool custom = !padMapIsDefault(player);
  if (running) { auto g = gamePadMaps.find(running->name); if (g != gamePadMaps.end()) { map = g->second.m[player]; custom = true; } }
  const u32 st = padStates[player] ? padGetStyleSet(padStates[player]) : 0;
  const bool single = st == HidNpadStyleTag_NpadJoyLeft || st == HidNpadStyleTag_NpadJoyRight;
  if (!custom && st == HidNpadStyleTag_NpadJoyLeft) map = JOY_LEFT_MAP;
  else if (!custom && st == HidNpadStyleTag_NpadJoyRight) map = JOY_RIGHT_MAP;
  int p = 0;
  const bool turboOn = (turbo % TURBO_PERIOD[turboRate]) * 2 < TURBO_PERIOD[turboRate];
  for (int i = 0; i < NPAD; i++) {
    const int bit = map[i];
    if (bit < 0 || !(b & (1ull << bit))) continue;
    if (!PAD_BUTTONS[i].turbo || turboOn) p |= PAD_BUTTONS[i].target;
  }
  if (!custom && single && (b & (1ull << (st == HidNpadStyleTag_NpadJoyLeft ? JOY_LEFT_START2 : JOY_RIGHT_START2)))) p |= N_START;
  if (!single) {
    if (b & B_SU) p |= N_UP;
    if (b & B_SD) p |= N_DOWN;
    if (b & B_SL) p |= N_LEFT;
    if (b & B_SR) p |= N_RIGHT;
  }
  if ((p & (N_UP | N_DOWN)) == (N_UP | N_DOWN)) p &= ~(N_UP | N_DOWN);
  if ((p & (N_LEFT | N_RIGHT)) == (N_LEFT | N_RIGHT)) p &= ~(N_LEFT | N_RIGHT);
  return p;
}
// In-game menu: L + R with a stick pressed in (either stick).
static const u64 MENU_COMBO = HidNpadButton_L | HidNpadButton_R | HidNpadButton_StickL | HidNpadButton_StickR;
// The menu combo, or on a single Joy-Con held sideways: SL + SR + its stick press.
static bool menuCombo(u64 bits) {
  const u64 left = HidNpadButton_LeftSL | HidNpadButton_LeftSR | HidNpadButton_StickL, right = HidNpadButton_RightSL | HidNpadButton_RightSR | HidNpadButton_StickR;
  const u64 lr = HidNpadButton_L | HidNpadButton_R;
  return ((bits & lr) == lr && (bits & (HidNpadButton_StickL | HidNpadButton_StickR))) || (bits & left) == left || (bits & right) == right;
}
// A controller's buttons as the menus read them. A single Joy-Con held sideways gets the layout by
// position: its four buttons are A (right), B (bottom), X (top), Y (left), its stick moves the
// cursor, SL / SR are L / R (tabs); + / - as they are.
static u64 uiBits(PadState* p, u64 raw) {
  const u32 st = padGetStyleSet(p);
  if (st == HidNpadStyleTag_NpadJoyLeft) {
    u64 b = raw & ~(u64)(HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right | B_SL | B_SU | B_SR | B_SD);
    if (raw & HidNpadButton_StickLDown) b |= B_SR;
    if (raw & HidNpadButton_StickLUp) b |= B_SL;
    if (raw & HidNpadButton_StickLLeft) b |= B_SD;
    if (raw & HidNpadButton_StickLRight) b |= B_SU;
    if (raw & HidNpadButton_Down) b |= B_A;
    if (raw & HidNpadButton_Left) b |= B_B;
    if (raw & HidNpadButton_Right) b |= B_X;
    if (raw & HidNpadButton_Up) b |= B_Y;
    if (raw & HidNpadButton_LeftSL) b |= B_L;
    if (raw & HidNpadButton_LeftSR) b |= B_R;
    return b;
  }
  if (st == HidNpadStyleTag_NpadJoyRight) {
    u64 b = raw & ~(u64)(HidNpadButton_A | HidNpadButton_B | HidNpadButton_X | HidNpadButton_Y);
    if (raw & HidNpadButton_X) b |= B_A;
    if (raw & HidNpadButton_A) b |= B_B;
    if (raw & HidNpadButton_Y) b |= B_X;
    if (raw & HidNpadButton_B) b |= B_Y;
    if (raw & HidNpadButton_RightSL) b |= B_L;
    if (raw & HidNpadButton_RightSR) b |= B_R;
    if (raw & HidNpadButton_StickRUp) b |= B_SR;
    if (raw & HidNpadButton_StickRDown) b |= B_SL;
    if (raw & HidNpadButton_StickRLeft) b |= B_SU;
    if (raw & HidNpadButton_StickRRight) b |= B_SD;
    return b;
  }
  return raw;
}
static u64 lastBits = 0;
static int heldDirs = 0;
static double repeatAt = 0;
struct Nav { u64 pressed; bool up, down; };
static Nav navEvents(u64 bits) {
  Nav ev; ev.pressed = bits & ~lastBits;
  double t = nowMs(); int out = 0;
  int dirs = (bits & (B_UP | B_SU) ? 1 : 0) | (bits & (B_DOWN | B_SD) ? 2 : 0);
  if (dirs != heldDirs) { heldDirs = dirs; repeatAt = t + 380; out |= dirs; }
  else if (dirs && t >= repeatAt) { repeatAt = t + 110; out |= dirs; }
  lastBits = bits;
  ev.up = out & 1; ev.down = out & 2;
  return ev;
}

/* ---------------- In-game menu ---------------- */
struct MenuItem {
  string label;
  std::function<void()> action;                  // plain action (A)
  std::function<vector<string>()> choices;       // option: choices, get, set, after
  std::function<int()> get;
  std::function<void(int)> set;
  std::function<void()> after;
  bool option() const { return (bool)choices; }
};
static vector<MenuItem> menuItems;
static string menuTitle;
static int menuIndex = 0, menuTop = 0;
static MenuItem act(const string& l, std::function<void()> f) { MenuItem m; m.label = l; m.action = f; return m; }
static MenuItem opt(const string& l, std::function<vector<string>()> c, std::function<int()> g, std::function<void(int)> s, std::function<void()> a = nullptr) {
  MenuItem m; m.label = l; m.choices = c; m.get = g; m.set = s; m.after = a; return m;
}
static bool settingsOnBack = false, menuOnBack = false;  // the cursor is on the tab row's Back button
static bool menuHasTabs = false;  // the main in-game menu: its categories show as tabs (L / R)
static const vector<string> MENU_CATS = {"Game", "Emulation", "Picture", "Effects", "Controls"};
static int menuCat = 0;  // menuIndex -1: the cursor is on the category tabs
static void showMenuItems(const string& title, const vector<MenuItem>& items) { menuItems = items; menuTitle = title; menuIndex = 0; menuTop = 0; menuHasTabs = false; }
static bool captureRequested = false;
static string captureName;  // (tests: the file name, else the time)
static void closeMenu() { if (tvBorderDirty) saveSettings(); if (running) { mode = "running"; if (pauseInMenu) resetClock(); } }
static void pictureChanged() { fitPicture(); applyCrt(); saveSettings(); }
static void borderPictureChanged() { fitPicture(); applyCrt(); tvBorderDirty = true; }
static void borderSelectionChanged() { if (pendingTvBorder < 0) borderPictureChanged(); }
static void setPerGame(bool on) {
  if (on == running->perGame) return;
  if (on) { running->perGame = true; saveSettings(); showToast("Settings saved for this game"); }
  else { running->perGame = false; remove((running->base + ".settings.json").c_str()); setGameValues(running->globalVals); showToast("Using settings for all games"); }
}
static int crtChoiceIndex() { for (size_t i = 0; i < CRT_CHOICES.size(); i++) if (CRT_CHOICES[i] == crtStyle) return (int)i; return 0; }
static vector<string> crtChoiceNames() { vector<string> v; for (int id : CRT_CHOICES) v.push_back(CRT_STYLES[id]); return v; }

static void openMenu();
static void rebuildSettings();
static void openCodeEditor();
static void openCheatsMenu() {
  vector<MenuItem> items;
  for (size_t i = 0; i < running->cheats.size(); i++) {
    Cheat& c = running->cheats[i];
    items.push_back(opt(c.code + (c.desc.empty() ? "" : "  " + c.desc), [] { return OFF_ON; },
                        [i] { return running->cheats[i].on ? 1 : 0; }, [i](int v) { running->cheats[i].on = v != 0; },
                        [] { applyCheats(); saveCheats(); }));
  }
  items.push_back(act("Add code", [] { openCodeEditor(); }));
  if (!running->cheats.empty()) items.push_back(act("Remove last code", [] { running->cheats.pop_back(); applyCheats(); saveCheats(); openCheatsMenu(); }));
  items.push_back(act("Back", [] { openMenu(); }));
  showMenuItems("Cheats (Game Genie)", items);
}
static void openRemap(int player, bool forGame);
static void pairControllers();
// The main in-game menu's rows for one category (adv: with the advanced ones).
#include "menuorder.inc"

static void openStateSlots(bool saving);
static void resetGameSettings() {
  showQuestion("Reset this game's settings and button mappings to the defaults?\n\nSave states and memory card saves will be untouched.", "Reset", "Cancel", [] {
    if (!running) { mode = "browser"; return; }
    const string file = running->base + ".settings.json";
    if (exists(file) && remove(file.c_str()) != 0) { mode = "menu"; showToast("Could not reset game settings"); return; }
    if (running->perGame) { running->perGame = false; setGameValues(running->globalVals); }
    gamePadMaps.erase(running->name);
    pictureChanged(); saveSettings(); mode = "menu"; openMenu();
    showToast("Game settings reset", 2500);
  }, [] { mode = "menu"; });
}
static vector<MenuItem> menuItemsFor(int cat, bool adv) {
  vector<MenuItem> items = {
      act("Resume", [] { closeMenu(); }),
      act("Reset game settings", [] { resetGameSettings(); }),
      act("Save state", [] { openStateSlots(true); }),
      act("Load state", [] { openStateSlots(false); }),
      act("Reset", [] { C->reset(0); closeMenu(); showToast("Reset"); }),
      act("Quit game", [] { closeMenu(); fadeThen([] { if (running) quitGame(); }); }),  // (the menu goes first: the game fades)
      opt("Run-ahead", [] { return RUN_AHEADS; }, [] { return runAhead; }, [](int v) { runAhead = v; }, saveSettings),
      opt("Stats", [] { return STATS_LEVELS; }, [] { return statsLevel; }, [](int v) { statsLevel = v; }, [] { resetGraph(); saveSettings(); }),
      opt("TV border", [] { return tvBorderChoices(); }, [] { return tvBorderChoice(requestedTvBorder()); }, [](int v) { selectTvBorder(TV_BORDER_ORDER[v]); }, borderSelectionChanged),
      opt("Aspect", [] { return tvBorder ? vector<string>{"4:3 (TV border)"} : ASPECTS; }, [] { return tvBorder ? 0 : aspectMode; }, [](int v) { if (!tvBorder) aspectMode = v; }, pictureChanged),
      opt("Scale", [] { return tvBorder ? vector<string>{"Automatic (TV border)"} : vector<string>{scaleLabel(0), scaleLabel(1)}; }, [] { return tvBorder ? 0 : scaleMode; }, [](int v) { if (!tvBorder) scaleMode = v; }, pictureChanged),
      opt("Overscan", [] { return CROPS; }, [] { return cropMode; }, [](int v) { cropMode = v; }, pictureChanged),
      opt("Signal", [] { return SIGNALS; }, [] { return signalMode; }, [](int v) { signalMode = v; }, pictureChanged),
      opt("Shader", [] { return shaderChoices(); }, [] { return shaderChoice(shader); }, [](int v) { shader = SHADER_ORDER[v]; }, pictureChanged),
      opt("Brightness boost", [] { return BOOSTS; }, [] { return boost; }, [](int v) { boost = v; }, pictureChanged),
      opt("Curvature", [] { return borderEffectChoices(CURVATURES, curvature); }, [] { return borderEffectIndex(curvature); }, [](int v) { if (!tvBorder) curvature = v; }, pictureChanged),
      opt("Corner radius", [] { return borderEffectChoices(CORNER_RADII, cornerRadiusChoice(cornerRadius)); }, [] { return borderEffectIndex(cornerRadiusChoice(cornerRadius)); }, [](int v) { if (!tvBorder) cornerRadius = cornerRadiusValue(v); }, pictureChanged),
      opt("Corner softness", [] { return borderEffectChoices(CORNER_SOFTNESS, cornerSoftness); }, [] { return borderEffectIndex(cornerSoftness); }, [](int v) { if (!tvBorder) cornerSoftness = v; }, pictureChanged),
      opt("Vignette strength", [] { return borderEffectChoices(VIGNETTES, vignette); }, [] { return borderEffectIndex(vignette); }, [](int v) { if (!tvBorder) vignette = v; }, pictureChanged),
      opt("Vignette size", [] { return borderEffectChoices(VIGNETTE_SIZES, vignetteSize); }, [] { return borderEffectIndex(vignetteSize); }, [](int v) { if (!tvBorder) vignetteSize = v; }, pictureChanged),
      opt("Motion", motionChoices, [] { return motionMode; }, setMotion, saveSettings),
      opt("Palette", [] { return PALETTES; }, [] { return paletteMode; }, [](int v) { paletteMode = v; }, [] { refreshPicture(); saveSettings(); }),
      opt("Settings for", [] { return vector<string>{"All games", "This game"}; }, [] { return running->perGame ? 1 : 0; }, [](int v) { setPerGame(v != 0); },
          [] { pictureChanged(); refreshPicture(); }),
      act("Save screenshot", [] { closeMenu(); captureRequested = true; }),
      act("Cheats...", [] { openCheatsMenu(); }),
      opt("Rewind", [] { return REWIND_MODES; }, [] { return rewindMode; }, [](int v) { rewindMode = v; }, saveSettings),
      opt("Fast-forward", [] { return FF_MODES; }, [] { return ffMode; }, [](int v) { ffMode = v; }, saveSettings),
      opt("Rewind speed", [] { return REWIND_SPEEDS; }, [] { return rewindSpeed; }, [](int v) { rewindSpeed = v; }, saveSettings),
      opt("Fast-forward speed", [] { return FF_SPEEDS; }, [] { return ffSpeed; }, [](int v) { ffSpeed = v; }, saveSettings),
      opt("Turbo speed", [] { return TURBO_RATES; }, [] { return turboRate; }, [](int v) { turboRate = v; }, saveSettings),
      act("Pair controllers", [] { pairControllers(); }),
      act("Player 1 buttons", [] { openRemap(0, true); }),
      act("Player 2 buttons", [] { openRemap(1, true); }),
      act("Reset buttons to standard", [] {  // a second A within 4 s confirms
        static double armedUntil = 0;
        if (nowMs() > armedUntil) { armedUntil = nowMs() + 4000; showToast("Press {A} again to put both players' buttons back to standard", 4000); return; }
        armedUntil = 0; gamePadMaps.erase(running->name); for (int pl = 0; pl < 2; pl++) resetPadMap(pl); saveSettings();
        showToast("Both players' buttons are back to standard (single Joy-Cons: their own default)", 3500); openMenu();
      }),
      opt("Advanced options", [] { return vector<string>{"Hidden", "Shown"}; }, [] { return showAdvanced ? 1 : 0; }, [](int v) { showAdvanced = v != 0; },
          [] {  // the menu's own rows change: rebuild it, the cursor staying on this row
            useDefaultsForHidden(); pictureChanged(); refreshPicture();
            saveSettings(); rebuildSettings();
            openMenu();
            for (int i = 0; i < (int)menuItems.size(); i++) if (menuItems[i].label == "Advanced options") menuIndex = i;
          }),
  };
  vector<MenuItem> kept;
  static const vector<string> EMU = {"Run-ahead", "Rewind speed", "Fast-forward speed", "Turbo speed", "Stats"};
  static const vector<string> PIC = {"TV border", "Aspect", "Scale", "Overscan", "Motion", "Settings for", "Palette"};
  static const vector<string> EFFECTS = {"Signal", "Shader", "Brightness boost", "Curvature", "Corner radius", "Corner softness", "Vignette strength", "Vignette size"};
  static const vector<string> CTL = {"Rewind", "Fast-forward", "Pair controllers", "Player 1 buttons", "Player 2 buttons", "Reset buttons to standard"};
  auto catOf = [](const string& l) { return contains(EMU, l) ? 1 : contains(PIC, l) ? 2 : contains(EFFECTS, l) ? 3 : contains(CTL, l) ? 4 : 0; };
  // "Settings for" heads both Picture and Effects (the same choice), with TV border next in Picture.
  for (auto& m : items) if ((adv || !contains(ADVANCED_MENU, m.label)) && (catOf(m.label) == cat || (cat == 3 && m.label == "Settings for"))) kept.push_back(m);
  orderMenuItems(kept, menuPriority(cat, false));
  for (const char* first : {"TV border", "Settings for"}) {
    auto it = std::find_if(kept.begin(), kept.end(), [&](const MenuItem& item) { return item.label == first; });
    if (it != kept.end()) std::rotate(kept.begin(), it, it + 1);
  }
  return kept;
}
static int menuFixedRows() {
  static int rows = 0;
  if (!rows) for (int c = 0; c < (int)MENU_CATS.size(); c++) rows = std::max(rows, (int)menuItemsFor(c, true).size());
  return rows;
}
static void openMenu() {
  showMenuItems(stripNes(running->name), menuItemsFor(menuCat, showAdvanced));
  menuHasTabs = true; menuOnBack = false;
  mode = "menu";
  saveSram(false);
}
// Picture options which visibly change the game; actions and per-game scope stay in the menu.
// A value is unavailable when a border fixes it or its parent effect is off.
static bool unavailableSetting(const string& label) {
  if (tvBorder && (label == "Aspect" || label == "Scale" || label == "Curvature" || label == "Corner radius" || label == "Corner softness" || label == "Vignette strength" || label == "Vignette size")) return true;
  return (label == "Corner softness" && cornerRadius == 0) || (label == "Vignette size" && vignette == 0);
}
static bool opensCycleMenu(const MenuItem& item) {
  if (!menuHasTabs || (menuCat != 2 && menuCat != 3) || !item.option() || item.label == "Settings for") return false;
  if (unavailableSetting(item.label)) return false;
  return item.choices().size() > 1;
}
static void cycleMenuOption(int dir) {
  MenuItem& o = menuItems[menuIndex];
  if (!o.option() || unavailableSetting(o.label)) return;
  int n = (int)o.choices().size();
  o.set((o.get() + dir + n) % n);
  auto after = o.after;  // a copy: it may rebuild the menu (Advanced options), freeing o
  if (after) after();
}

/* ---------------- Game Genie editor ---------------- */
static int ggLetters[8], ggPos = 0;
static void openCodeEditor() { for (int i = 0; i < 8; i++) ggLetters[i] = i < 6 ? 0 : -1; ggPos = 0; mode = "ggedit"; }
static string ggEditCode() { string s; for (int i = 0; i < 8; i++) if (ggLetters[i] >= 0) s += GG_LETTERS[ggLetters[i]]; return s; }
static void closeCodeEditor() { mode = "menu"; openCheatsMenu(); }
static void handleCodeEditor(const Nav& ev) {
  int minV = ggPos >= 6 ? -1 : 0, maxV = 15;
  if (ev.pressed & B_LEFT) ggPos = std::max(0, ggPos - 1);
  if (ev.pressed & B_RIGHT) ggPos = std::min(7, ggPos + 1);
  if (ev.up) { int v = ggLetters[ggPos] + 1; ggLetters[ggPos] = v > maxV ? minV : v; }
  if (ev.down) { int w = ggLetters[ggPos] - 1; ggLetters[ggPos] = w < minV ? maxV : w; }
  if (ggPos == 6 && ggLetters[6] < 0) ggLetters[7] = -1;
  if (ev.pressed & B_A) {
    GG g; string code = ggEditCode();
    if (!ggDecode(code, g)) { showToast("A code needs 6 or 8 letters"); return; }
    running->cheats.push_back(Cheat{code, "", true}); applyCheats(); saveCheats(); showToast("Code " + code + " added");
    closeCodeEditor();
  } else if (ev.pressed & B_B) closeCodeEditor();
}

/* ---------------- ROM folder picker ---------------- */
static string pickPath;
static vector<string> pickDirs;
static int pickSel = 0, pickTop = 0, pickGames = 0;
static string parentDir(const string& p) {
  size_t k = p.find_last_of('/');
  if (k == string::npos || k <= 5) return "sdmc:/";
  return p.substr(0, k);
}
static void pickLoad(const string& path) {
  pickPath = path; pickDirs.clear(); pickSel = 0; pickTop = 0; pickGames = 0;
  string open = path == "sdmc:" ? "sdmc:/" : path;
  if (DIR* d = opendir(open.c_str())) {
    while (struct dirent* e = readdir(d)) {
      string n = e->d_name;
      if (n.empty() || n[0] == '.') continue;
      if (e->d_type == DT_DIR) pickDirs.push_back(n);
      else if (hasExt(n, ".nes") || hasExt(n, ".zip")) pickGames++;
    }
    closedir(d);
  }
  std::sort(pickDirs.begin(), pickDirs.end(), [](const string& a, const string& b) { return naturalLess(a, b); });
}
static bool pickAtRoot() { return pickPath == "sdmc:/" || pickPath == "sdmc:"; }
// Rows: "Use this folder", then ".." (unless at the root), then subfolders.
static int pickRows() { return 1 + (pickAtRoot() ? 0 : 1) + (int)pickDirs.size(); }
static void openFolderPicker() {
  struct stat st;
  pickLoad(stat(romDir.c_str(), &st) == 0 ? romDir : "sdmc:/");
  mode = "folders";
}

/* ---------------- Button remapping ---------------- */
static const double REMAP_WAIT_MS = 4000;
static int remapWho = 0, remapStep = 0, remapPick = 0, remapNew[NPAD];
static bool remapForGame = false;  // opened from the in-game menu: saves this game's own layout, returns to the menu
static double remapDeadline = 0;
static bool remapWaitRelease = true;
static void openRemap(int player, bool forGame) {
  remapForGame = forGame && running;
  remapWho = player; remapStep = 0; remapPick = 0; remapWaitRelease = true;
  for (int i = 0; i < NPAD; i++) remapNew[i] = -1;
  remapDeadline = nowMs() + REMAP_WAIT_MS;
  mode = "remap";
}
static bool padConnected(int player) { return padStates[player] && padIsConnected(padStates[player]); }
static void pairControllers() {
  HidLaControllerSupportArg arg; hidLaCreateControllerSupportArg(&arg);
  arg.hdr.player_count_min = 0; arg.hdr.player_count_max = 2;
  HidLaControllerSupportResultInfo info{};
  Result rc = hidLaShowControllerSupport(&info, &arg), rc2 = 0;
  const bool triedSystem = R_FAILED(rc);
  if (triedSystem) rc2 = hidLaShowControllerSupportForSystem(&info, &arg, false);
  record("controllers: support applet rc 0x%x, system variant rc 0x%x, players %d", rc, rc2, (int)info.player_count);
  char msg[160];
  if (R_SUCCEEDED(rc) || (triedSystem && R_SUCCEEDED(rc2))) snprintf(msg, sizeof msg, "Controllers updated");
  else snprintf(msg, sizeof msg, "The controller screen could not open (0x%x / 0x%x)", rc, rc2);
  showToast(msg, 6000);
}
static bool resetMapArmed = false;
static void openCredits();  // (credits.inc)
static bool settingsByA = false;  // the row's action came from A (not left/right): for rows that do something

/* ---------------- Settings screen ---------------- */
struct SettingItem { string label; std::function<vector<string>()> choices; std::function<int()> get; std::function<void(int)> set; };
// Self-update (Settings -> App): the chosen channel, or this build's own kind.
static int effectiveUpdateChannel() { return updateChannel >= 0 ? updateChannel : (strstr(APP_VERSION, "-") ? 1 : 0); }
static const char* channelName(int c) { return c == 1 ? "Preview" : "Stable"; }
static bool updateScreen = false;  // the update's boxes are showing (from the check to the end), over the game list
static string updateReturnMode = "settings";  // where the update's boxes go back to (the game list for the check at start)
static bool quietUpdateCheck = false;  // the check at start: nothing is shown unless there is a new version to offer
static void leaveUpdate() { updateScreen = false; mode = updateReturnMode; }
static string updateRowValue() {
  const updater::Status u = updater::status();
  if (u.phase == updater::CHECKING) return "Checking...";
  if (u.phase == updater::DOWNLOADING) return u.size ? "Downloading " + std::to_string((int)(u.got * 100 / u.size)) + "%" : "Downloading...";
  return "Press {A}";
}
static vector<SettingItem> settingsItems() {
  return {
      {"ROM folder", [] { return vector<string>{romDir.rfind("sdmc:", 0) == 0 ? romDir.substr(5) : romDir}; }, [] { return 0; }, [](int) { openFolderPicker(); }},
      {"Debug logging", [] { return OFF_ON; }, [] { return debugLog ? 1 : 0; }, [](int v) {
        debugLog = v != 0;
        if (debugLog && !logFile) { openLog(); record("SW2NES %s: debug logging turned on", APP_VERSION); }
        else if (!debugLog && logFile) { fclose(logFile); logFile = nullptr; }
      }},
      {"Theme", [] { vector<string> v; for (const Theme& t : THEMES) v.push_back(t.name); return v; }, [] { return themeIndex; }, [](int v) { applyTheme(v); }},
      {"Game list view", [] { return vector<string>{"List", "Grid"}; }, [] { return gridView ? 1 : 0; }, [](int v) { gridView = v == 1; }},
      {"Game details panel", [] { return OFF_ON; }, [] { return detailsPanel ? 1 : 0; }, [](int v) { detailsPanel = v != 0; }},
      {"Game names", [] { return vector<string>{"Title", "File name"}; }, [] { return gameTitles ? 0 : 1; }, [](int v) { gameTitles = v == 0; orderRoms(); }},
      {"Download missing box art and descriptions", [] { return vector<string>{boxart::status().running && boxArtRow == 0 ? boxArtProgress() : string("Press {A}")}; }, [] { return 0; },
       [](int) { if (settingsByA && !boxart::status().running) startBoxArt(false); }},
      {"Download all box art and descriptions", [] { return vector<string>{boxart::status().running && boxArtRow == 1 ? boxArtProgress() : string("Press {A}")}; }, [] { return 0; },
       [](int) { if (settingsByA && !boxart::status().running) startBoxArt(true); }},
      {"On-screen Menu button", [] { return MENU_BUTTON_MODES; }, [] { return menuButtonMode; }, [](int v) { menuButtonMode = v; }},
      {"Check for updates at start", [] { return OFF_ON; }, [] { return autoUpdateCheck != 0 ? 1 : 0; }, [](int v) { autoUpdateCheck = v; }},
      {"Updates", [] { return vector<string>{"Stable", "Preview"}; }, [] { return effectiveUpdateChannel(); },
       [](int v) { updateChannel = v;
                   showToast(v == 1 ? "Preview: new features as soon as they are ready; less tested" : "Stable: tested versions only", 3500); }},
      {"Check for updates", [] { return vector<string>{updateRowValue()}; }, [] { return 0; },
       [](int) { if (!settingsByA) return; if (updater::check((updater::Channel)effectiveUpdateChannel())) { quietUpdateCheck = false; updateReturnMode = "settings"; updateScreen = true; mode = "updating"; } }},
      {"UI size", [] { return vector<string>{"Compact", "Normal"}; }, [] { return touchControls ? 1 : 0; }, [](int v) { touchControls = v != 0; ROW_H = touchControls ? 72 : 40; }},
      {"Pair controllers", [] { return vector<string>{"Press {A}"}; }, [] { return 0; }, [](int) { if (settingsByA) pairControllers(); }},
      {"Player 1 buttons", [] { return vector<string>{padMapIsDefault(0) ? "Standard - {A} to remap" : "Custom - {A} to remap"}; }, [] { return 0; }, [](int) { if (settingsByA) openRemap(0, false); }},
      {"Player 2 buttons", [] { return vector<string>{padMapIsDefault(1) ? "Standard - {A} to remap" : "Custom - {A} to remap"}; }, [] { return 0; }, [](int) { if (settingsByA) openRemap(1, false); }},
      {"Reset button mapping", [] { return vector<string>{resetMapArmed ? "Press {A} again to confirm" : "Press {A}"}; }, [] { return 0; },
       [](int) { if (!settingsByA) return; if (!resetMapArmed) { resetMapArmed = true; return; }
                 resetMapArmed = false; for (int pl = 0; pl < 2; pl++) resetPadMap(pl); saveSettings(); showToast("Both players back on the standard layout", 2500); }},
      {"TV border", [] { return tvBorderChoices(); }, [] { return tvBorderChoice(requestedTvBorder()); }, [](int v) { selectTvBorder(TV_BORDER_ORDER[v]); }},
      {"Aspect", [] { return tvBorder ? vector<string>{"4:3 (TV border)"} : ASPECTS; }, [] { return tvBorder ? 0 : aspectMode; }, [](int v) { if (!tvBorder) aspectMode = v; }},
      {"Scale", [] { return tvBorder ? vector<string>{"Automatic (TV border)"} : SCALES; }, [] { return tvBorder ? 0 : scaleMode; }, [](int v) { if (!tvBorder) scaleMode = v; }},
      {"Overscan", [] { return CROPS; }, [] { return cropMode; }, [](int v) { cropMode = v; }},
      {"Signal", [] { return SIGNALS; }, [] { return signalMode; }, [](int v) { signalMode = v; }},
      {"Shader", [] { return shaderChoices(); }, [] { return shaderChoice(shader); }, [](int v) { shader = SHADER_ORDER[v]; }},
      {"Brightness boost", [] { return BOOSTS; }, [] { return boost; }, [](int v) { boost = v; }},
      {"Curvature", [] { return borderEffectChoices(CURVATURES, curvature); }, [] { return borderEffectIndex(curvature); }, [](int v) { if (!tvBorder) curvature = v; }},
      {"Corner radius", [] { return borderEffectChoices(CORNER_RADII, cornerRadiusChoice(cornerRadius)); }, [] { return borderEffectIndex(cornerRadiusChoice(cornerRadius)); }, [](int v) { if (!tvBorder) cornerRadius = cornerRadiusValue(v); }},
      {"Corner softness", [] { return borderEffectChoices(CORNER_SOFTNESS, cornerSoftness); }, [] { return borderEffectIndex(cornerSoftness); }, [](int v) { if (!tvBorder) cornerSoftness = v; }},
      {"Vignette strength", [] { return borderEffectChoices(VIGNETTES, vignette); }, [] { return borderEffectIndex(vignette); }, [](int v) { if (!tvBorder) vignette = v; }},
      {"Vignette size", [] { return borderEffectChoices(VIGNETTE_SIZES, vignetteSize); }, [] { return borderEffectIndex(vignetteSize); }, [](int v) { if (!tvBorder) vignetteSize = v; }},
      {"Palette", [] { return PALETTES; }, [] { return paletteMode; }, [](int v) { paletteMode = v; }},
      {"Stats", [] { return STATS_LEVELS; }, [] { return statsLevel; }, [](int v) { statsLevel = v; }},
      {"Core", [] { return CORES; }, [] { return coreSel; }, [](int v) { coreSel = v; }},
      {"Run-ahead", [] { return RUN_AHEADS; }, [] { return runAhead; }, [](int v) { runAhead = v; }},
      {"Frame delay (60 Hz)", [] { return FRAME_DELAYS; }, [] { return frameDelay; }, [](int v) { frameDelay = v; }},
      {"Audio buffer", [] { return AUDIO_BUFFERS; }, [] { return audioBuffer; }, [](int v) { audioBuffer = v; }},
      {"Display", [] { return DISPLAY_MODES; }, [] { return displayMode; }, [](int v) { displayMode = v; applyDisplayMode(); }},
      {"Motion", motionChoices, [] { return motionMode; }, setMotion},
      {"Rewind", [] { return REWIND_MODES; }, [] { return rewindMode; }, [](int v) { rewindMode = v; }},
      {"Rewind speed", [] { return REWIND_SPEEDS; }, [] { return rewindSpeed; }, [](int v) { rewindSpeed = v; }},
      {"Fast-forward", [] { return FF_MODES; }, [] { return ffMode; }, [](int v) { ffMode = v; }},
      {"Fast-forward speed", [] { return FF_SPEEDS; }, [] { return ffSpeed; }, [](int v) { ffSpeed = v; }},
      {"Quick-resume save", [] { return OFF_ON; }, [] { return resumeOnQuit ? 1 : 0; }, [](int v) { resumeOnQuit = v != 0; }},
      {"Auto-load Quick-resume save", [] { return OFF_ON; }, [] { return autoLoadState ? 1 : 0; }, [](int v) { autoLoadState = v != 0; }},
      {"Pause in menu", [] { return OFF_ON; }, [] { return pauseInMenu ? 1 : 0; }, [](int v) { pauseInMenu = v != 0; }},
      {"In-game menu background", [] { return MENU_BACKDROPS; }, [] { return menuBackdrop; }, [](int v) { menuBackdrop = v; }},
      {"Volume", [] { return VOLUMES; }, [] { return volumeLevel; }, [](int v) { volumeLevel = v; }},
      {"Audio filter", [] { return FILTERS; }, [] { return audioFilter; }, [](int v) { audioFilter = v; }},
      {"Turbo speed", [] { return TURBO_RATES; }, [] { return turboRate; }, [](int v) { turboRate = v; }},
  };
}
static vector<SettingItem> SETTINGS_ITEMS;
static bool resetArmed = false;
static void rebuildSettings();
// Settings come in categories, cycled with L / R like the game list's tabs.
static const vector<string> SETTINGS_CATS = {"Emulation", "Picture", "Effects", "Controls", "Library", "App"};
static int settingsCat = 0;
static int settingsCatOf(const string& label) {
  static const vector<string> EMU = {"Core", "Run-ahead", "Rewind speed", "Fast-forward speed", "Turbo speed", "Quick-resume save", "Auto-load Quick-resume save", "Frame delay (60 Hz)"};
  static const vector<string> PIC = {"TV border", "Aspect", "Scale", "Overscan", "Motion", "Display", "Palette"};
  static const vector<string> EFFECTS = {"Signal", "Shader", "Brightness boost", "Curvature", "Corner radius", "Corner softness", "Vignette strength", "Vignette size"};
  static const vector<string> CTL = {"Rewind", "Fast-forward", "Volume", "Audio filter", "Audio buffer", "Pair controllers", "Player 1 buttons", "Player 2 buttons", "Reset button mapping"};
  static const vector<string> LIBRARY = {"ROM folder", "Game list view", "Game details panel", "Game names", "Download missing box art and descriptions", "Download all box art and descriptions"};
  return contains(EMU,label) ? 0 : contains(PIC,label) ? 1 : contains(EFFECTS,label) ? 2 : contains(CTL,label) ? 3 : contains(LIBRARY,label) ? 4 : 5;
}
static vector<SettingItem> settingsFor(int cat, bool adv) {
  vector<SettingItem> items;
  if (cat == 5) for (auto& it : settingsItems()) if (it.label == "Theme") items.push_back(it);  // App's first rows
  if (cat == 5) items.push_back({"Advanced options", [] { return vector<string>{"Hidden", "Shown"}; }, [] { return showAdvanced ? 1 : 0; },
                                 [](int v) { showAdvanced = v != 0; useDefaultsForHidden(); rebuildSettings(); }});
  for (auto& it : settingsItems())
    if ((adv || !contains(ADVANCED_SETTINGS, it.label)) && settingsCatOf(it.label) == cat && it.label != "Theme" && it.label != "Debug logging") items.push_back(it);
  if (adv && cat == 5) for (auto& it : settingsItems()) if (it.label == "Debug logging") items.push_back(it);
  if (adv && cat == 5)
    items.push_back({"Reset all settings", [] { return vector<string>{"Press {A}", "Press {A} again to confirm"}; }, [] { return resetArmed ? 1 : 0; },
                     [](int v) { if (resetArmed) { resetArmed = false; resetAllSettings(); applyDisplayMode(); rebuildSettings(); settingsIndex = 0; settingsTop = 0; showToast("All settings reset to defaults"); } else resetArmed = true; }});
  if (cat == 5) items.push_back({"Licences & credits", [] { return vector<string>{"Press {A}"}; }, [] { return 0; }, [](int) { if (settingsByA) openCredits(); }});
  if (cat == 5) items.push_back({"Version", [] { return vector<string>{"v" APP_VERSION}; }, [] { return 0; }, nullptr});  // shown, not changeable
  orderMenuItems(items, menuPriority(cat, true));
  if (cat == 1) { auto it = std::find_if(items.begin(), items.end(), [](const SettingItem& item) { return item.label == "TV border"; }); if (it != items.end()) std::rotate(items.begin(), it, it + 1); }
  return items;
}
static void rebuildSettings();
static void rebuildSettings() {
  SETTINGS_ITEMS = settingsFor(settingsCat, showAdvanced);
  if (settingsIndex > (int)SETTINGS_ITEMS.size()) settingsIndex = (int)SETTINGS_ITEMS.size();
}
// The fixed number of rows Settings is sized for: its largest category with every advanced row
// shown, plus Back, so switching category or showing / hiding advanced never resizes it.
static int settingsFixedRows() {
  static int rows = 0;
  if (!rows) for (int c = 0; c < (int)SETTINGS_CATS.size(); c++) rows = std::max(rows, (int)settingsFor(c, true).size() + 1);
  return rows;
}

#include "widgets.inc"  // (shared: sw2ui/source)
#include "artpanel.inc"  // (shared: sw2ui/source)
#include "browser.inc"  // (shared: sw2ui/source)
#define SET_ROW_H ROW_H  // as the game list's rows
static void drawFolderPicker() {
  const float winW = 960, padX = 20, padY = 18, rowH = touchControls ? 72 : 34;
  int total = pickRows();
  int vis = std::max(5, std::min(total, (int)((gfx::UI_H * 0.9 - 36 - 50 - 40 - 14) / rowH)));
  if (!touchScrolled) {
    if (pickSel < pickTop) pickTop = pickSel;
    if (pickSel >= pickTop + vis) pickTop = pickSel - vis + 1;
  }
  pickTop = std::max(0, std::min(std::max(0, total - vis), pickTop));
  bool scroll = total > vis;
  float listW = winW - 2 * padX - (scroll ? 16 : 0), listH = vis * rowH + 12;
  float winH = padY * 2 + 34 + 12 + 30 + listH;
  float x = (gfx::UI_W - winW) / 2, y = roundf((gfx::UI_H - winH) / 2);
  gfx::rect(x, y, winW, winH, col(C_PANEL), 14, 1, col(C_LINE));
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });  // outside: cancel
  addHit(x, y, winW, winH, [] {});
  float cx = x + padX, cy = y + padY;
  panelHeader(cx, cy, "ROM folder", "{A}: open   {B}: cancel");
  cy += 34 + 12;
  string shown = pickPath.rfind("sdmc:", 0) == 0 ? pickPath.substr(5) : pickPath;
  if (shown.empty()) shown = "/";
  string note = std::to_string(pickGames) + (pickGames == 1 ? " game here" : " games here");
  textMid(gfx::ellipsize(shown, winW - 2 * padX - 200, 18, gfx::MONO), cx + 4, cy, 26, 18, col(C_TEXT), gfx::MONO);
  textMid(note, cx + winW - 2 * padX - gfx::textWidth(note, 16) - 4, cy, 26, 16, col(C_DIM));
  cy += 30;
  gfx::rect(cx, cy, listW, listH, col(C_BG), 10, 1, col(C_LINE));
  for (int k = 0; k < vis && pickTop + k < total; k++) {
    int i = pickTop + k;
    bool active = i == pickSel || touchHolding(cx + 6, cy + 6 + k * rowH, listW - 12, rowH);
    float rx = cx + 6, ry = cy + 6 + k * rowH, rw = listW - 12;
    if (active) { gfx::rect(rx, ry, rw, rowH, col(C_SEL), 6); gfx::rect(rx, ry, 4, rowH, col(C_ACCENT), 2); }
    addHit(rx, ry, rw, rowH, [i] { if (pickSel == i) touchPress |= B_A; else pickSel = i; });
    string label; Color c = col(C_TEXT);
    int up = pickAtRoot() ? 0 : 1;
    if (i == 0) { label = "Use this folder"; c = col(C_ACCENT); }
    else if (up && i == 1) label = ".. (up one level)";
    else label = pickDirs[i - 1 - up] + "/";
    textMid(gfx::ellipsize(label, rw - 32, touchControls ? 22 : 18), rx + 16, ry, rowH, touchControls ? 22 : 18, c, i == 0 ? gfx::BOLD : gfx::REGULAR);
  }
  addHit(cx, cy, listW, listH, nullptr, [total, vis](int rows) { pickTop = std::max(0, std::min(std::max(0, total - vis), pickTop + rows)); touchScrolled = true; });
  scrollbar(cx + listW + 8 - (barW() - 8) / 2, cy, listH, total, vis, pickTop, &pickTop);
}
static void drawRemap() {
  const float winW = 640, padX = 20, padY = 18, innerW = winW - 2 * padX, rowH = 34;
  const bool done = remapStep >= NPAD, connected = padConnected(remapWho);
  const float listH = NPAD * rowH + 12;
  const float winH = padY * 2 + 34 + 12 + 30 + listH + 12 + btnH();
  const float x = (gfx::UI_W - winW) / 2, y = roundf((gfx::UI_H - winH) / 2);
  gfx::rect(x, y, winW, winH, col(C_PANEL), 14, 1, col(C_LINE));
  float cx = x + padX, cy = y + padY;
  panelHeader(cx, cy, "Player " + std::to_string(remapWho + 1) + " buttons", remapForGame ? "for this game" : "for all games");
  cy += 34 + 12;
  string hint;
  if (!connected) addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });
  if (!connected) hint = "No controller for player " + std::to_string(remapWho + 1) + " (connect one with Pair controllers). {B}: back";
  else if (!done && remapWaitRelease) hint = "Let go of all buttons...";
  else if (!done) hint = "Press the button for " + string(PAD_BUTTONS[remapStep].name) + ", or wait " +
                         std::to_string(std::max(1, (int)ceil((remapDeadline - nowMs()) / 1000))) + " s to leave it unmapped";
  else hint = "Save this layout?";
  textMid(gfx::ellipsize(hint, innerW, 18), cx, cy, 26, 18, col(C_TEXT));
  cy += 30;
  gfx::rect(cx, cy, innerW, listH, col(C_BG), 10, 1, col(C_LINE));
  for (int i = 0; i < NPAD; i++) {
    const float rx = cx + 6, ry = cy + 6 + i * rowH, rw = innerW - 12;
    const bool current = connected && !done && i == remapStep;
    if (current) { gfx::rect(rx, ry, rw, rowH, col(C_SEL), 6); gfx::rect(rx, ry, 4, rowH, col(C_ACCENT), 2); }
    textMid(PAD_BUTTONS[i].name, rx + 16, ry, rowH, 18, col(C_TEXT));
    const u32 style = connected ? padGetStyleSet(padStates[remapWho]) : 0;
    string v = i < remapStep ? (remapNew[i] >= 0 ? inputName(remapNew[i], style) : "Not mapped") : current ? "..." : "";
    if (!v.empty()) { float w = gfx::textWidth(v, 18); textMid(v, rx + rw - 12 - w, ry, rowH, 18, col(i < remapStep && remapNew[i] < 0 ? C_DIM : C_TEXT)); }
  }
  cy += listH + 12;
  static const char* OPTS[3] = {"Save", "Start again", "Cancel"};
  const float bw = (innerW - 20) / 3;
  for (int i = 0; i < 3; i++) {
    const bool on = (done && i == remapPick) || (done && touchHolding(cx + i * (bw + 10), cy - 6, bw, btnH() + 12));
    const float bx = cx + i * (bw + 10);
    if (done) addHit(bx, cy - 6, bw, btnH() + 12, [i] { remapPick = i; touchPress |= B_A; });
    gfx::rect(bx, cy, bw, btnH(), col(on ? C_SEL : C_BG), BTN_RADIUS, 1, col(on ? C_ACCENT : C_LINE));
    const float tw = gfx::textWidth(OPTS[i], BTN_TEXT);
    textMid(OPTS[i], bx + (bw - tw) / 2, cy, btnH(), BTN_TEXT, col(done ? C_TEXT : C_DIM));
  }
}
#include "settingsdraw.inc"  // (shared: sw2ui/source)
#include "credits.inc"  // (shared: sw2ui/source)
// A game's save-state files (without ".state"), for the question when it is opened.
static string stateBaseFor(const Rom& rom) {
  const CoreApi* c = coreSel == 1 ? &NESTOPIA_CORE : &QUICKNES_CORE;  // (the core startGame will use: its own state files)
  return string(DATA_DIR) + "/" + sanitize(rom.name) + c->stateTag;
}
#include "savestates.inc"  // (shared: sw2ui/source)
static void drawStatsBar() {
  if (statsLevel <= 0 || !running) return;
  string t = statsText.empty() ? " " : statsText;
  float tw = gfx::textWidth(t, 18, gfx::MONO), gw = statsLevel == 3 ? GRAPH_W + 12 : 0;
  float h = std::max(18 * LH, statsLevel == 3 ? (float)GRAPH_H : 0) + 8;
  gfx::rect(16, 12, tw + gw + 20, h, gfx::Color{0, 0, 0, 0.6f}, 6);
  textMid(t, 26, 12, h, 18, gfx::rgb(0x9dfc9d), gfx::MONO);
  if (statsLevel == 3 && graphImage) gfx::imageDraw(graphImage, 26 + tw + 12, 12 + (h - GRAPH_H) / 2, GRAPH_W, GRAPH_H);
}

static void openMenu();

// Draw zfast at square pixel proportions, then apply horizontal aspect
// correction to the filtered picture. The UI is drawn at its usual size
// after the blit, and the following BFI refresh is cleared separately.
static GLuint bfiAspectFbo = 0, bfiAspectBuffer = 0;
static int bfiAspectW = 0, bfiAspectH = 0;
static bool bfiAspectReady = false;
static bool drawBfiAspectPicture() {
  if (picCH <= 0 || picH <= 0) return false;
  const int width = (int)lround((double)picCW * picH / picCH);
  if (width == picW || width < 1 || width > gfx::SCREEN_W) return false;
  if (bfiAspectW != width || bfiAspectH != picH) {
    if (!bfiAspectFbo) glGenFramebuffers(1, &bfiAspectFbo);
    if (!bfiAspectBuffer) glGenRenderbuffers(1, &bfiAspectBuffer);
    if (!bfiAspectFbo || !bfiAspectBuffer) return false;
    glBindRenderbuffer(GL_RENDERBUFFER, bfiAspectBuffer);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, picH);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, bfiAspectFbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, bfiAspectBuffer);
    bfiAspectReady = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    bfiAspectW = width;
    bfiAspectH = picH;
  }
  if (!bfiAspectReady) return false;

  const int x = (gfx::SCREEN_W - width) / 2;
  const int bottom = gfx::SCREEN_H - picY - picH;
  gfx::pictureDraw(picture, x, picY, width, picH, picCX, picCY, picCW, picCH);
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  glDisable(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, bfiAspectFbo);
  glBlitFramebuffer(x, bottom, x + width, bottom + picH,
                    0, 0, width, picH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, bfiAspectFbo);
  glBlitFramebuffer(0, 0, width, picH, picX, bottom, picX + picW, bottom + picH,
                    GL_COLOR_BUFFER_BIT, GL_LINEAR);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  if (scissor) glEnable(GL_SCISSOR_TEST);
  return true;
}

#include "tvborder.inc"
static void drawGame(bool dim, bool filterBeforeAspect) {
  if (running && !pendingStatePreview.empty() && mode == "running") {
    gfx::pictureDrawClean(picture, picX, picY, picW, picH, picCX, picCY, picCW, picCH);
    const string temporary = pendingStatePreview + ".new";
    if (gfx::screenshotThumbnail(temporary.c_str())) {
      if (rename(temporary.c_str(), pendingStatePreview.c_str()) != 0) remove(temporary.c_str());
    } else remove(temporary.c_str());
    pendingStatePreview.clear();
    gfx::beginFrame(gfx::Color{0, 0, 0, 1});
  }
  if (running) {
    drawTvBorder(true);
    if (!filterBeforeAspect || !drawBfiAspectPicture()) {
      gfx::pictureDraw(picture, picX, picY, picW, picH, picCX, picCY, picCW, picCH);
    }
  }
  if (running) drawTvBorder(false);
  drawStatsBar();
  if (hintUntil && !dim) {
    const char* hint = singleJoyConConnected ? "SL + SR + stick press: Menu" : "L + R + stick press: Menu";
    float w = gfx::textWidth(hint, 16);
    gfx::text(hint, gfx::UI_W - 16 - w, gfx::UI_H - 12 - 20, 16, gfx::rgb(0x8891a4));
  }
  static double menuBtnUntil = 0;
  if (running && mode == "running" && menuButtonMode == 0) addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { menuBtnUntil = nowMs() + 3000; });  // a touch on the game shows the Menu button
  if (running && mode == "running" && (menuButtonMode == 1 || (menuButtonMode == 0 && nowMs() < menuBtnUntil))) {  // a Menu button to tap
    const float w = 132, h = 64, x = gfx::UI_W - 16 - w, y = 12;
    const bool held = touchHolding(x - 8, y - 8, w + 16, h + 16);
    gfx::rect(x, y, w, h, held ? col(C_ACCENT, 0.7f) : gfx::Color{0, 0, 0, 0.45f}, BTN_RADIUS, 1, gfx::rgb(0xffffff, held ? 0.8f : 0.35f));
    textMid("Menu", x + (w - gfx::textWidth("Menu", 18)) / 2, y, h, 18, gfx::rgb(0xffffff, 0.8f));
    addHit(x - 8, y - 8, w + 16, h + 16, [] { if (mode == "running") openMenu(); });
  }
}

// Compact picture-adjustment panel. The selected menu row remains intact for Back.
static void drawCycleMenu() {
  if (menuIndex < 0 || menuIndex >= (int)menuItems.size()) return;
  const MenuItem& item = menuItems[menuIndex];
  if (!item.option()) return;
  vector<string> choices = item.choices();
  if (choices.empty()) return;
  const int value = std::max(0, std::min((int)choices.size() - 1, item.get()));
  const float w = 560, h = 64, x = (gfx::UI_W - w) / 2, y = gfx::UI_H - h - 18;
  gfx::rect(x, y, w, h, col(C_PANEL, 0.95f), 10, 1, col(C_LINE));
  const float backW = 94, gap = 12, selectorRight = x + w - backW - gap - 12;
  const float selectorW = valueBox(choices[value], selectorRight, y, h, 20, true);
  textMid(gfx::ellipsize(item.label, std::max(80.0f, selectorRight - selectorW - x - 30), 20), x + 16, y, h, 20, col(C_TEXT));
  gfx::rect(x + w - backW - 8, y + 9, backW, h - 18, col(C_BG), 7, 1, col(C_LINE));
  const float kx = x + w - backW + 2, ky = y + (h - 26) / 2;
  const Color fill = keyFillOf(1), ink = keyInkOf(1);
  if (singleJoyConConnected) { gfx::rect(kx, ky, 26, 26, fill, 13); drawFaceGlyph(1, kx + (26 - glyphWidth(18)) / 2, ky + (26 - 18 * 1.25f) / 2, 18, ink); }
  else gfx::badge("B", kx, ky, 26, 26, 13, fill, 15, ink, gfx::BOLD);
  buttonTextMid("Back", kx + 32, y + 9, h - 18, 18, col(C_TEXT));
  if (mode == "cycle") {
    addHit(selectorRight - selectorW - 12, y, selectorW / 2 + 12, h, [] { touchPress |= B_LEFT; });
    addHit(selectorRight - selectorW / 2, y, selectorW / 2 + 12, h, [] { touchPress |= B_RIGHT; });
    addHit(x + w - backW - 8, y + 9, backW, h - 18, [] { touchPress |= B_B; });
  }
}

static void drawMenu() {
  if (!(menuHasTabs && (MENU_CATS[menuCat] == "Picture" || MENU_CATS[menuCat] == "Effects"))) drawMenuBackdrop();
  // The game list's and Settings' layout: accent-bar title, tabs, rows of ROW_H in a list box.
  // The tabbed menu is as wide as Settings and keeps one size (its largest category); other menus
  // (cheats) fit their rows.
  const float padX = 20, padY = 18, panelW = menuHasTabs ? std::max(640.0f, equalTabsWidth(MENU_CATS) + BACK_GAP + BACK_W + 2 * (SHOULDER_W + SHOULDER_GAP) + 2 * padX + 16) : 460, innerW = panelW - 2 * padX;
  const float tabsH = menuHasTabs ? tabRowH() + 10 : 0;
  int n = (int)menuItems.size();
  const int fit = (int)((gfx::UI_H * 0.94f - padY * 2 - 34 - 12 - tabsH - 12) / ROW_H);
  int vis = std::max(4, std::min(menuHasTabs ? std::max(n, menuFixedRows()) : n, fit));
  if (!touchScrolled) {
    if (menuIndex >= 0 && menuIndex < menuTop) menuTop = menuIndex;
    if (menuIndex < 0) menuTop = 0;
    if (menuIndex >= menuTop + vis) menuTop = menuIndex - vis + 1;
  }
  if (menuTop > n - vis) menuTop = std::max(0, n - vis);
  const bool gutter = menuHasTabs || n > vis;  // (tabbed: the scrollbar's gutter always kept)
  float listW = innerW - (gutter ? 16 : 0), listH = vis * ROW_H + 12;
  float h = padY * 2 + 34 + 12 + tabsH + listH;
  float x = (gfx::UI_W - panelW) / 2, y = roundf((gfx::UI_H - h) / 2);
  gfx::rect(x, y, panelW, h, col(C_PANEL), 14, 1, col(C_LINE));
  float cx = x + padX, cy = y + padY;
  panelHeader(cx, cy, gfx::ellipsize(menuTitle, innerW - 20, 26, gfx::BOLD), "");
  cy += 34 + 12;
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });  // outside the panel: close / back
  addHit(x, y, panelW, h, [] {});
  if (menuHasTabs) {
    drawTabBar(cx + SHOULDER_W + SHOULDER_GAP, cy, MENU_CATS, menuCat, menuIndex < 0 && !menuOnBack ? menuCat : -1, [](int i) { if (i != menuCat) { menuCat = i; openMenu(); } menuIndex = -1; menuOnBack = false; }, false,
               tabRowTabsW(listW));
    drawTabBack(cx, listW - SHOULDER_GAP - SHOULDER_W, cy, menuIndex < 0 && menuOnBack, [] { touchPress |= B_B; });
    drawRowShoulders(cx, listW, cy, [](int d) { menuStep(d); });
    cy += tabsH;
  }
  addHit(cx, cy, listW, listH, nullptr, [n, vis](int rows) { menuTop = std::max(0, std::min(std::max(0, n - vis), menuTop + rows)); touchScrolled = true; });
  gfx::rect(cx, cy, listW, listH, col(C_BG), 10, 1, col(C_LINE));
  for (int k = 0; k < vis && menuTop + k < n; k++) {
    int i = menuTop + k;
    bool active = i == menuIndex || touchHolding(cx + 6, cy + 6 + k * ROW_H, listW - 12, ROW_H);
    float rx = cx + 6, ry = cy + 6 + k * ROW_H, rw = listW - 12;
    if (active) { gfx::rect(rx, ry, rw, ROW_H, col(C_SEL), 6); gfx::rect(rx, ry, 4, ROW_H, col(C_ACCENT), 2); }
    const MenuItem& m = menuItems[i];
    float vw = 0;
    addHit(rx, ry, rw, ROW_H, [i] { if (menuIndex == i) touchPress |= B_A; else menuIndex = i; });
    if (m.option()) {
      vector<string> ch = m.choices(); int v = m.get(); const float opacity = gfx::opacity; if (unavailableSetting(m.label)) gfx::opacity *= 0.4f; vw = valueBox(ch[std::max(0, std::min((int)ch.size() - 1, v))], rx + rw - 12, ry, ROW_H, rowText(), active) + 16; gfx::opacity = opacity;
      addHit(rx + rw - 12 - vw - 4, ry, vw + 16, ROW_H, [i] { menuIndex = i; touchPress |= B_RIGHT; });  // a tap: the next choice (a cycle)
    }
    textMid(gfx::ellipsize(m.label, rw - 28 - vw, rowText()), rx + 16, ry, ROW_H, rowText(), col(C_TEXT));
  }
  scrollbar(cx + listW + 8 - (barW() - 8) / 2, cy, listH, n, vis, menuTop, &menuTop);
}

static void drawCodeEditor() {
  gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, gfx::Color{0, 0, 0, 0.6f});
  GG g; bool ok = ggDecode(ggEditCode(), g);
  char info[80];
  if (ok) {
    if (g.compare >= 0) snprintf(info, sizeof info, "$%04X = %02X if %02X", g.addr, g.value, g.compare);
    else snprintf(info, sizeof info, "$%04X = %02X", g.addr, g.value);
  } else snprintf(info, sizeof info, "Codes have 6 or 8 letters");
  string help = "Left/Right: move   Up/Down: letter   {A}: save   {B}: cancel";
  float cellsW = 8 * 52, w = std::max(cellsW, gfx::textWidth(help, 16)) + 56, h = 24 + 24 * LH + 16 + 54 + 14 + 2 * 16 * LH + 24;
  float x = (gfx::UI_W - w) / 2, y = roundf((gfx::UI_H - h) / 2);
  gfx::rect(x, y, w, h, col(C_PANEL), 14, 1, col(C_LINE));
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });  // outside: cancel
  addHit(x, y, w, h, [] { touchPress |= B_A; });  // the panel (below the cells): save
  string title = "Enter Game Genie code";
  gfx::text(title, x + (w - gfx::textWidth(title, 24, gfx::BOLD)) / 2, y + 22, 24, col(C_TEXT), gfx::BOLD);
  float cy = y + 24 + 24 * LH + 16, cx = x + (w - cellsW) / 2;
  for (int i = 0; i < 8; i++) {
    float bx = cx + i * 52 + 4;
    addHit(bx, cy, 44, 27, [i] { ggPos = i; touchUp = true; }); addHit(bx, cy + 27, 44, 27, [i] { ggPos = i; touchDown = true; });  // top half: up, bottom: down
    gfx::rect(bx, cy, 44, 54, col(C_BG), 6, 2, col(i == ggPos ? C_ACCENT : C_LINE));
    string s(1, ggLetters[i] >= 0 ? GG_LETTERS[ggLetters[i]] : '-');
    textMid(s, bx + (44 - gfx::textWidth(s, 30, gfx::MONO)) / 2, cy, 54, 30, col(ggLetters[i] >= 0 ? C_TEXT : C_DIM), gfx::MONO);
  }
  cy += 54 + 14;
  gfx::text(info, x + (w - gfx::textWidth(info, 16)) / 2, cy, 16, col(C_DIM));
  gfx::text(help, x + (w - gfx::textWidth(help, 16)) / 2, cy + 16 * LH, 16, col(C_DIM));
}

#include "overlays.inc"  // (shared: sw2ui/source)
/* ---------------- Main loop ---------------- */

// One real (shown) NES frame with input p/p2, run-ahead applied: the real frame
// runs without drawing and keeps its audio; then `ahead` frames run from a
// snapshot with the same input, the last one drawn, audio discarded, and the
// snapshot is restored. The picture shows the game `ahead` frames early.
// One real (shown) NES frame. With run-ahead, the real frame runs without
// drawing (its audio kept) and a second emulator instance runs `ahead` frames
// from it with the same input; the picture comes from that instance.
static bool emulateShown(int p, int p2, int ahead, bool keepAudio) {
  if (!keepAudio) C->set_audio_discard(1);
  bool ok = C->frame(p, p2, ahead > 0 ? 0 : 1) >= 0;
  C->set_audio_discard(0);
  int n = C->audio_take();
  if (n && keepAudio) audio::push(C->audio(), n);
  if (ok && ahead > 0 && C->runahead(p, p2, ahead) < 0) { C->reconvert(); }
  return ok;
}

static bool mappedActionHeld(int player, u64 bits, int action) {
  const int* map = padMap[player];
  if (running) { auto it = gamePadMaps.find(running->name); if (it != gamePadMaps.end()) map = it->second.m[player]; }
  const int bit = map[action];
  return bit >= 0 && (bits & (1ull << bit));
}

static void runFrame(u64 bits, u64 bits2, bool behindMenu) {
  double t0 = nowMs();
  if (!behindMenu) {
    bool combo = menuCombo(bits) || menuCombo(bits2);
    if (combo && !comboLatch) { comboLatch = true; lastBits = bits; openMenu(); return; }
    if (!combo) comboLatch = false;
  }
  // Rewind and fast-forward use the active player mappings.
  bool zr = !behindMenu && (mappedActionHeld(0, bits, FAST_FORWARD_BUTTON) || mappedActionHeld(1, bits2, FAST_FORWARD_BUTTON));
  bool zl = !behindMenu && (mappedActionHeld(0, bits, REWIND_BUTTON) || mappedActionHeld(1, bits2, REWIND_BUTTON));
  if (ffMode == 2 && zr && !ffPrevHeld) ffLatched = !ffLatched;
  ffPrevHeld = zr;
  if (ffMode != 2) ffLatched = false;
  bool wasFast = fastForward;
  fastForward = ffMode == 1 ? zr : ffMode == 2 ? ffLatched : false;
  if (wasFast != fastForward && !fastForward) emuAcc = 0;
  bool wasRewinding = rewinding;
  if (rewindMode == 2 && zl && !rwPrevHeld) rwLatched = !rwLatched;
  rwPrevHeld = zl;
  if (rewindMode != 2) rwLatched = false;
  if (zl && rewindMode != 0) ffLatched = false;
  if (zr && ffMode != 0) rwLatched = false;
  rewinding = !behindMenu && snapsReady && (rewindMode == 1 ? zl : rewindMode == 2 ? rwLatched : false);
  if (rewinding) fastForward = false;
  if (!rewinding) rwAcc = 0;
  if (wasRewinding && !rewinding) C->audio_reset();  // resume sound cleanly from the rewound point

  if (rewinding) {
    // Step back through snapshots at the selected speed, showing the last one.
    rwAcc += REWIND_FACTOR[rewindSpeed] * ((!fixedMotion120() && !highRefresh() && (tickMs < 15.5 || tickMs > 18)) ? std::min(loopGapMs, 50.0) * NES_RATE / 1000 : 1);
    int steps = std::min((int)rwAcc, rewindCount); rwAcc -= (int)rwAcc;
    if (steps > 0) {
      rewindHead = (rewindHead - steps + REWIND_CAP) % REWIND_CAP; rewindCount -= steps;
      C->snap_load(1 + rewindHead);
      C->set_audio_discard(1);
      C->frame(0, 0, 1);
      C->audio_take();
      C->set_audio_discard(0);
      C->snap_load(1 + rewindHead);  // resume exactly from the snapshot
      gfx::pictureUpload(picture, C->video());
      if (signalMode) uploadColors();
      frameDrawn = true;
    }
    workMs += nowMs() - t0;
    return;
  }

  // How many NES frames this refresh: one at 60 Hz (locked to the display, audio
  // stretched by the rate difference); by the clock at 120 Hz / VRR.
  // At 120 Hz / VRR the display does not tick at the NES rate, so emulation
  // follows the clock: the exact time since the previous refresh (no
  // smoothing; with VRR long and short refreshes alternate and a smoothed
  // average ran games too fast).
  // 120 Hz / VRR: the main loop already waits for each NES frame's time slot
  // (see vrrWait), so exactly one frame per loop. A 60 Hz display that is
  // not ticking near 60 Hz falls back to following the clock.
  int due = 1;
  bool hz120 = !fixedMotion120() && !highRefresh() && (tickMs < 15.5 || tickMs > 18);
  if (hz120) {
    emuAcc += std::min(loopGapMs, 50.0) * NES_RATE / 1000;
    due = (int)emuAcc; emuAcc -= due;
    if (due > 3) { due = 3; emuAcc = 0; }
  }
  if (fastForward) {
    ffAcc += FF_FACTOR[ffSpeed] * (hz120 ? std::min(loopGapMs, 50.0) * NES_RATE / 1000 : 1);  // per shown frame
    due = (int)ffAcc; ffAcc -= due;
  }
  if (due <= 0) { workMs += nowMs() - t0; return; }

  int p = 0, p2 = 0;
  for (int i = 0; i < due; i++) {
    turbo++;
    p = nesPad(0, bits); p2 = behindMenu ? 0 : nesPad(1, bits2);
    bool last = i == due - 1;
    bool ok;
    if (last) ok = emulateShown(p, p2, fastForward ? 0 : runAhead, !fastForward);
    else { C->set_audio_discard(1); ok = C->frame(p, p2, 0) >= 0; C->audio_take(); C->set_audio_discard(0); }
    if (!ok) { quitGame(false); showMessage("Something went wrong:\nEmulation stopped.", [] { mode = "browser"; }); return; }
    emuCount++;
    // Rewind history: a snapshot every REWIND_EVERY frames.
    if (rewindMode != 0 && snapsReady && ++rewindTick >= REWIND_EVERY) {
      rewindTick = 0;
      C->snap_save(1 + rewindHead);
      rewindHead = (rewindHead + 1) % REWIND_CAP;
      if (rewindCount < REWIND_CAP) rewindCount++;
    }
  }
  {
    // Audio rate control (every frame): the queued amount, measured to the
    // sample and smoothed, is steered to the target by a PI loop around the
    // base ratio (60 Hz: display/NES rate difference; 120 Hz: 1, emulation
    // follows the clock). Corrections stay within +-0.5%, inaudible as pitch.
    double target = AUDIO_TARGET_FRAMES[audioBuffer];
    pendEma += (audio::queuedFrames() - pendEma) * 0.05;
    double err = (target - pendEma) / target;
    audioInteg = std::max(-0.004, std::min(0.004, audioInteg + err * 0.00002));
    double base = (hz120 || highRefresh()) ? 1.0 : NES_RATE / std::max(59.5, std::min(60.5, 1000.0 / tickMs));
    double r = base * (1 + std::max(-0.005, std::min(0.005, err * 0.004 + audioInteg)));
    if (++ratioTicks >= 4) { ratioTicks = 0; setAudioRatio(round(r * 1e5) / 1e5); }
    // Ran dry (a long stall): refill with a little silence instead of crackling.
    if (audio::queuedFrames() < 200) { audio::prefill((int)target / 2); pendEma = target / 2; }
  }
  gfx::pictureUpload(picture, C->video());
  emuFrames += 1;
  if (signalMode) uploadColors();
  frameDrawn = true;
  double t1 = nowMs();
  workMs += t1 - t0;
  // Battery save: every 4 s, write when the save RAM changed.
  if (running && running->battery && t1 - running->sramCheck >= 4000) { running->sramCheck = t1; saveSram(false); }
}

static string dispLabel() {
  char b[48];
  if (dispKnown) snprintf(b, sizeof b, "%u Hz%s", dispHz, dispVrr ? " VRR" : "");
  else snprintf(b, sizeof b, "%.0f Hz", 1000.0 / tickMs);
  return b;
}
// CPU load of the core this thread runs on, from the kernel's idle-tick
// counter (all work on that core, not only ours); -1 if unavailable.
static u64 idleLast = 0, tickLast = 0;
static double coreLoad() {
  u64 idle = 0, tick = armGetSystemTick();
  if (R_FAILED(svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE, svcGetCurrentProcessorNumber()))) return -1;
  double load = -1;
  if (tickLast && tick > tickLast && idle >= idleLast) load = 1.0 - (double)(idle - idleLast) / (double)(tick - tickLast);
  idleLast = idle; tickLast = tick;
  return load < 0 ? -1 : std::min(1.0, load);
}
static void updateStats(double t) {
  if (!running || t - statsAt < 1000) return;
  double secs = (t - statsAt) / 1000, avg, low;
  videoFps(avg, low);
  char buf[200];
  // The same as SW2PS2: the game's frame rate, then the load and the display (the details go to the log).
  if (statsLevel == 1) snprintf(buf, sizeof buf, "%.0f fps", emuCount / secs);
  else {
    double cpu = coreLoad(), gpu = gfx::gpuMs();
    char cpuS[24], gpuS[24];
    if (cpu >= 0) snprintf(cpuS, sizeof cpuS, "%d%%", (int)lround(cpu * 100)); else snprintf(cpuS, sizeof cpuS, "%d%%", (int)lround(100 * workMs / (t - statsAt)));
    if (gpu >= 0) snprintf(gpuS, sizeof gpuS, "%d%% (%.1f ms)", (int)lround(100 * gpu / tickMs), gpu); else snprintf(gpuS, sizeof gpuS, "n/a");
    snprintf(buf, sizeof buf, "Game %.0f fps   CPU %s   GPU %s   %s", emuCount / secs, cpuS, gpuS, dispLabel().c_str());
  }
  char detail[120];
  snprintf(detail, sizeof detail, "emu %.1f fps, video avg %.1f fps, 1%% low %.1f fps", emuCount / secs, avg, low);
  if (sessionLog < 120) { sessionLog++; record("t%d %s | %s | wait %.2f block %.2f emu %.2f draw %.2f swap %.2f ms, delay %.1f ms, audio q %.0f ms ratio %.4f", sessionLog, buf, detail,
                                               phase[0] / phaseN, phase[1] / phaseN, phase[2] / phaseN, phase[3] / phaseN, phase[4] / phaseN, (double)FRAME_DELAY_MS[frameDelay], pendEma / 48.0, audioRatio); }
  for (double& x : phase) x = 0; phaseN = 0;
  swapAcc = waitAcc = swapMax = 0; swapN = 0;
  statsText = buf;
  emuCount = 0; workMs = 0; statsAt = t;
}

// Touches: a tap (lifted within ~20 px of where it went down) calls the topmost hit under it; a
// drag that starts on a hit with a drag action moves it by rows. Touch is in 1280 x 720 panel
// points, the interface in UI_W x UI_H.
static std::function<void(int)> flingDrag;  // a swipe's scroll going on after the finger lifted
static float flingV = 0, flingAcc = 0;
#include "touch.inc"  // (shared: sw2ui/source)
static void handleUi(u64 bits) {
  if (fadeBusy()) { touchPress = 0; touchUp = touchDown = false; return; }  // (fading to black: buttons wait)
  Nav ev = navEvents(bits);
  if (ev.up || ev.down || (ev.pressed & (B_A | B_B | B_LEFT | B_RIGHT | B_L | B_R))) touchScrolled = false;
  if (ev.up || ev.down || ev.pressed) stopFling();  // a button stops a swipe's scroll
  ev.pressed |= touchPress; ev.up |= touchUp; ev.down |= touchDown;
  touchPress = 0; touchUp = touchDown = false;
  struct ClearTap { ~ClearTap() { tapThisFrame = false; } } clearTap;  // (whichever way handleUi returns)
  u64 pressed = ev.pressed;
  double t = nowMs();
  if (mode == "browser") {
    if (bits & HidNpadButton_StickRDown) bioScroll += 6;   // the right stick scrolls the description
    if (bits & HidNpadButton_StickRUp) bioScroll -= 6;
    if (footPending >= 0) {  // a footer button was used: its action runs when its flash has shown
      if (t < footActAt) return;
      const int i = footPending; footPending = -1;
      const bool game = selected < (int)roms.size();
      switch (i) {
        case 0: if (game) playGame(roms[selected]); break;  // (asks first if it has save states)
        case 1: if (game) toggleFavourite(roms[selected].name); break;
        case 2: openSearch(); if (focusArea == "list" && roms.empty()) focusArea = "tabs"; break;
        case 3: mode = "settings"; settingsIndex = 0; settingsTop = 0; break;
        case 4: scan(); showToast("List refreshed"); break;
        case 6: openSearch(); if (focusArea == "list" && roms.empty()) focusArea = "tabs"; break;
        case 7: { int& rs = romSortByView[listView]; rs = (rs + 1) % ROM_SORT_LABELS.size(); orderRoms(); saveSettings(); showToast("Sort: " + ROM_SORT_LABELS[rs]); break; }
        case 8: searchQuery.clear(); orderRoms(); showToast("Search cleared"); headIndex = (int)LIST_VIEWS.size(); break;
        case 9: cycleView(); break;
        case 5:
          if (exitArmed) quitApp = true;
          else { exitArmed = t + 3000; showToast("Press Exit again to exit", 3000); }
          break;
      }
      return;
    }
    // the left stick press: the next sort order; the right stick press: the next of the four views
    // (a single Joy-Con's stick press is its own side's: a left Joy-Con sorts, a right one changes the view)
    if (pressed & HidNpadButton_StickL) { exitArmed = 0; pressFooter(7); return; }
    if (pressed & HidNpadButton_StickR) { exitArmed = 0; pressFooter(9); return; }
    // L/ZL and R/ZR cycle the All/Favourites/Recent tabs from anywhere.
    // L / R the tabs (ZL / ZR page); on a single Joy-Con, SL cycles the tabs and SR pages down
    int tabStep = singleJoyConConnected ? ((pressed & B_L) ? 1 : 0) : ((pressed & B_R) ? 1 : 0) - ((pressed & B_L) ? 1 : 0);
    {  // ZL / ZR: a page up / down of the list or the grid
      // held for 0.7 s, it keeps paging (every 0.15 s) until let go
      static double pageHeldSince = 0, pageRepeatAt = 0;
      const u64 pgDown = HidNpadButton_ZR | (singleJoyConConnected ? (u64)B_R : 0);  // (a single Joy-Con: SR)
      const int heldDir = ((bits & pgDown) ? 1 : 0) - ((bits & HidNpadButton_ZL) ? 1 : 0);
      int pageStep = ((pressed & pgDown) ? 1 : 0) - ((pressed & HidNpadButton_ZL) ? 1 : 0);
      if (pageStep) { pageHeldSince = t; pageRepeatAt = t + 700; }
      else if (heldDir && pageHeldSince && t >= pageRepeatAt) { pageStep = heldDir; pageRepeatAt = t + 150; }
      if (!heldDir) pageHeldSince = 0;
      if (pageStep && !roms.empty()) {
        const int page = gridView ? std::max(1, gridCols * gridRowsShown) : std::max(1, std::min((int)roms.size(), maxRows()));
        const int last = (int)roms.size() - 1, fresh = (pressed & (HidNpadButton_ZL | pgDown)) != 0;
        if (fresh && pageStep < 0 && selected == 0) selected = last;           // round: the first page, then the last
        else if (fresh && pageStep > 0 && selected == last) selected = 0;     // and the last, then the first
        else selected = std::max(0, std::min(last, selected + pageStep * page));
        focusArea = "list"; touchScrolled = false;
      }
    }
    if (tabStep) {
      int n = (int)LIST_VIEWS.size();
      listView = (listView + tabStep + n) % n; roms.clear(); orderRoms(); selected = 0;
      if (headIndex >= 0 && headIndex < n) headIndex = listView;
      if (focusArea == "list" && roms.empty()) focusArea = "tabs";
    }
    {  // anything but Exit again (B, or A on the Exit button) disarms it
      const u64 again = B_B | (focusArea == "buttons" && btnIndex == FOOT_EXIT ? (u64)B_A : 0);
      if (exitArmed && (t > exitArmed || (pressed & ~again) || ev.up || ev.down)) exitArmed = 0;
    }
    // The footer buttons' own shortcuts: - Favourite, X Search, Y Refresh, + Settings, B Exit
    // (A plays the highlighted game from the list, or presses the footer button the cursor is on).
    const bool game = selected < (int)roms.size();
    if (pressed & B_MINUS) { if (game) pressFooter(1); return; }
    if (pressed & B_PLUS) { pressFooter(3); return; }
    if (pressed & B_Y) { pressFooter(4); return; }  // Refresh
    if (pressed & B_X) { pressFooter(2); return; }  // Search
    if (pressed & B_B) { pressFooter(5); return; }
    if (focusArea == "list" && roms.empty()) focusArea = "tabs";
    if (focusArea != "list" && focusArea != "buttons") focusArea = "tabs";
    int VIS = std::max(1, std::min((int)roms.size(), maxRows()));
    if (focusArea == "tabs") {  // the header row: tabs, search, sort. Up: the buttons (wrapping round), down: the list
      const int nTabs = (int)LIST_VIEWS.size(), SEARCH = nTabs, CLEAR = nTabs + 1, SORT = nTabs + 2;
      const bool searching = !searchQuery.empty();
      int h = headIndex < 0 ? listView : headIndex;
      if (h == CLEAR && !searching) h = SEARCH;
      if (pressed & B_LEFT) { h = std::max(0, h - 1); if (h == CLEAR && !searching) h = SEARCH; }
      if (pressed & B_RIGHT) { h = std::min(SORT, h + 1); if (h == CLEAR && !searching) h = SORT; }
      headIndex = h;  // moving only highlights: A switches to a tab (L / R and taps switch at once)
      if ((pressed & B_A) && h < nTabs) { if (h != listView) { listView = h; roms.clear(); orderRoms(); } }
      else if ((pressed & B_A) && headIndex == SEARCH) pressFooter(6);
      else if ((pressed & B_A) && headIndex == CLEAR) pressFooter(8);
      else if ((pressed & B_A) && headIndex == SORT) pressFooter(7);
      else if (ev.down) { if (roms.empty()) focusArea = "buttons"; else { focusArea = "list"; selected = 0; } }
      else if (ev.up) { if (roms.empty()) focusArea = "buttons"; else { focusArea = "list"; selected = (int)roms.size() - 1; } }  // round: the last game
    } else if (focusArea == "list" && gridView) {  // the grid: left / right a game, up / down a row
      const int n = (int)roms.size(), c = std::max(1, gridCols);
      if (pressed & B_LEFT) selected = std::max(0, selected - 1);
      if (pressed & B_RIGHT) selected = std::min(n - 1, selected + 1);
      // round: up from the top row to the bottom one, down from the bottom row to the top one (a fresh press;
      // held, it stops at the end)
      const bool freshV = (pressed & (B_UP | B_DOWN | B_SU | B_SD)) != 0;
      if (ev.up) {
        if (selected >= c) selected -= c;
        else if (freshV) focusArea = "tabs";  // the header row first; up again goes round to the bottom row
      }
      if (ev.down) {
        if (selected + c < n) selected += c;
        else if (selected / c < (n - 1) / c) selected = n - 1;  // the last row is short: its last game
        else if (freshV) focusArea = "buttons";  // the footer first; down again goes round to the top row
      }
      if (ev.up || ev.down || (pressed & (B_LEFT | B_RIGHT))) touchScrolled = false;
      if ((pressed & B_A) && game) pressFooter(0);
    } else if (focusArea == "list") {
      // round: up from the first game to the last, down from the last to the first (a fresh press; held, it stops)
      const bool freshV = (pressed & (B_UP | B_DOWN | B_SU | B_SD)) != 0;
      // (the header row first at the top, the footer first at the bottom; one more press goes round)
      if (ev.up) { if (selected > 0) selected--; else if (freshV) focusArea = "tabs"; }
      if (ev.down) { if (selected < (int)roms.size() - 1) selected++; else if (freshV) focusArea = "buttons"; }
      if (pressed & B_LEFT) selected = std::max(0, selected - VIS);
      if (pressed & B_RIGHT) selected = std::min((int)roms.size() - 1, selected + VIS);
      if ((pressed & B_A) && game) pressFooter(0);
    } else {  // the footer buttons: left / right move along them, A presses one
      if (pressed & B_LEFT) btnIndex = (btnIndex + FOOT_N - 1) % FOOT_N;
      if (pressed & B_RIGHT) btnIndex = (btnIndex + 1) % FOOT_N;
      if (ev.up) { if (roms.empty()) focusArea = "tabs"; else { focusArea = "list"; selected = std::min(selected, (int)roms.size() - 1); } }
      if (ev.down) { if (roms.empty()) focusArea = "tabs"; else { focusArea = "list"; selected = 0; } }  // round: the first game
      if ((pressed & B_A) && (game || btnIndex > 1)) pressFooter(FOOT_IDS[btnIndex]);
    }
  } else if (mode == "folders") {
    int total = pickRows(), up = pickAtRoot() ? 0 : 1;
    if (ev.up) pickSel = (pickSel - 1 + total) % total;
    if (ev.down) pickSel = (pickSel + 1) % total;
    if (pressed & B_A) {
      if (pickSel == 0) {
        romDir = pickAtRoot() ? "sdmc:" : pickPath;
        saveSettings(); scan(); mode = "settings";
        showToast(std::to_string(allRoms.size()) + (allRoms.size() == 1 ? " game in " : " games in ") + (romDir.size() > 5 ? romDir.substr(5) : string("/")));
      } else if (up && pickSel == 1) pickLoad(parentDir(pickPath));
      else pickLoad((pickAtRoot() ? string("sdmc:") : pickPath) + "/" + pickDirs[pickSel - 1 - up]);
    } else if (pressed & B_B) mode = "settings";
  } else if (mode == "remap") {
    if (remapStep < NPAD) {  // listening to the player's own controller
      if (!padConnected(remapWho)) { if (pressed & B_B) mode = remapForGame ? "menu" : "settings"; return; }
      const u64 held = padGetButtons(padStates[remapWho]) & MAPPABLE;
      if (remapWaitRelease) { if (!held) { remapWaitRelease = false; remapDeadline = t + REMAP_WAIT_MS; } return; }
      if (held) {  // this input now presses this button (and no other)
        const int b = __builtin_ctzll(held);
        for (int i = 0; i < NPAD; i++) if (remapNew[i] == b) remapNew[i] = -1;
        remapNew[remapStep++] = b; remapWaitRelease = true;
      } else if (t >= remapDeadline) { remapNew[remapStep++] = -1; remapDeadline = t + REMAP_WAIT_MS; }  // skipped: unmapped
      return;
    }
    if (ev.up) remapPick = (remapPick + 2) % 3;
    if (ev.down) remapPick = (remapPick + 1) % 3;
    if (pressed & B_LEFT) remapPick = std::max(0, remapPick - 1);
    if (pressed & B_RIGHT) remapPick = std::min(2, remapPick + 1);
    if (pressed & B_A) {
      if (remapPick == 0) {
        if (remapForGame) {  // this game's own layout (the other player's starts as the Settings one)
          auto it = gamePadMaps.find(running->name);
          if (it == gamePadMaps.end()) { GamePadMap gm; memcpy(gm.m, padMap, sizeof gm.m); it = gamePadMaps.emplace(running->name, gm).first; }
          memcpy(it->second.m[remapWho], remapNew, sizeof remapNew);
        } else memcpy(padMap[remapWho], remapNew, sizeof remapNew);
        saveSettings();
        showToast("Player " + std::to_string(remapWho + 1) + (remapForGame ? " buttons saved for this game" : " buttons saved"), 2500);
        mode = remapForGame ? "menu" : "settings";
      }
      else if (remapPick == 1) openRemap(remapWho, remapForGame);
      else mode = remapForGame ? "menu" : "settings";
    } else if (pressed & B_B) mode = remapForGame ? "menu" : "settings";
  } else if (mode == "stateslots") {
    stateSlotsInput(ev.up, ev.down, pressed);
  } else if (mode == "continue") {
    continueInput(ev.up, ev.down, pressed);
  } else if (mode == "credits") {
    creditsInput(ev.up, ev.down, pressed);
  } else if (mode == "settings") {
    {  // L / R (or ZL / ZR): the next / previous category
      int step = ((pressed & (B_R | HidNpadButton_ZR)) ? 1 : 0) - ((pressed & (B_L | HidNpadButton_ZL)) ? 1 : 0);
      if (step) { settingsStep(step); return; }  // (the tabs, then Back)
    }
    int nItems = (int)SETTINGS_ITEMS.size();
    if (ev.up || ev.down || (pressed & B_B)) { resetArmed = false; resetMapArmed = false; }
    if (settingsIndex < 0) {  // on the category tabs, as the game list's: left / right switch straight away, down to the list
      int last = (int)SETTINGS_CATS.size() - 1;
      if (settingsOnBack) {  // the row's Back button: left back to the tabs, A goes back
        if (pressed & B_LEFT) settingsOnBack = false;
        if (pressed & B_A) { settingsOnBack = false; saveSettings(); mode = "browser"; return; }
      } else if ((pressed & B_RIGHT) && settingsCat == last) settingsOnBack = true;
      else {
        int v = (pressed & B_LEFT) ? std::max(0, settingsCat - 1) : (pressed & B_RIGHT) ? std::min(last, settingsCat + 1) : settingsCat;
        if (v != settingsCat) { settingsCat = v; rebuildSettings(); settingsTop = 0; }
      }
      if (ev.down) { settingsIndex = 0; settingsOnBack = false; }
      else if (ev.up) { settingsIndex = nItems; settingsOnBack = false; return; }  // wraps round to the bottom
      if (pressed & B_B) { saveSettings(); mode = "browser"; }
      return;
    }
    if (ev.up) { if (settingsIndex == 0) { settingsIndex = -1; settingsOnBack = false; return; } settingsIndex--; }
    if (ev.down) { if (settingsIndex >= nItems) { settingsIndex = -1; settingsOnBack = false; return; } settingsIndex++; }  // wraps round to the tabs
    if (settingsIndex < nItems) {
      SettingItem it = SETTINGS_ITEMS[settingsIndex];  // copy: the advanced toggle rebuilds the list
      if (!it.set || unavailableSetting(it.label)) { if (pressed & B_B) { saveSettings(); mode = "browser"; } return; }  // information only (Version)
      int n = (int)it.choices().size();
      settingsByA = (pressed & B_A) != 0;
      if (pressed & B_LEFT) it.set((it.get() - 1 + n) % n);
      else if (pressed & (B_RIGHT | B_A)) it.set((it.get() + 1) % n);
    } else if (pressed & B_A) { saveSettings(); mode = "browser"; return; }
    if (pressed & B_B) { saveSettings(); mode = "browser"; }
  } else if (mode == "cycle") {
    if (pressed & B_B) { mode = "menu"; return; }
    if (pressed & B_LEFT) cycleMenuOption(-1);
    else if (pressed & B_RIGHT) cycleMenuOption(1);
  } else if (mode == "menu") {
    bool lr = menuCombo(bits);
    if (lr && !comboLatch) { comboLatch = true; closeMenu(); return; }
    if (!lr) comboLatch = false;
    {  // L / R: the next / previous category -- on release, and only for a lone tap, so starting
       // the close combo never switches category first
      static int tapStep = 0; static bool tapSpoilt = false;
      if (pressed & (B_L | B_R)) { tapStep = (pressed & B_R) ? 1 : -1; tapSpoilt = (pressed & B_L) && (pressed & B_R); }
      if (tapStep && ((bits & (MENU_COMBO & ~(u64)(B_L | B_R))) || ((bits & B_L) && (bits & B_R)))) tapSpoilt = true;
      if (tapStep && !(bits & (B_L | B_R))) {
        const int step = tapSpoilt ? 0 : tapStep; tapStep = 0;
        if (step && menuHasTabs) { menuStep(step); return; }  // (the tabs, then Back)
      }
    }
    int n = (int)menuItems.size();
    if (menuIndex < 0) {  // on the category tabs, as the game list's: left / right switch straight away, down to the list
      int last = (int)MENU_CATS.size() - 1;
      if (menuOnBack) {  // the row's Back button: left back to the tabs, A closes the menu
        if (pressed & B_LEFT) menuOnBack = false;
        if (pressed & B_A) { menuOnBack = false; closeMenu(); return; }
      } else if ((pressed & B_RIGHT) && menuCat == last) menuOnBack = true;
      else {
        int v = (pressed & B_LEFT) ? std::max(0, menuCat - 1) : (pressed & B_RIGHT) ? std::min(last, menuCat + 1) : menuCat;
        if (v != menuCat) { menuCat = v; openMenu(); menuIndex = -1; return; }
      }
      if (ev.down && n > 0) { menuIndex = 0; menuOnBack = false; }
      else if (ev.up && n > 0) { menuIndex = n - 1; menuOnBack = false; return; }  // wraps round to the bottom
      if ((pressed & B_B) && mode == "menu") closeMenu();
      return;
    }
    if (menuHasTabs) {  // as the game list: up from the first row reaches the tabs, down from the last wraps to them
      if (ev.up) { if (menuIndex == 0) { menuIndex = -1; menuOnBack = false; return; } menuIndex--; }
      if (ev.down) { if (menuIndex >= n - 1) { menuIndex = -1; menuOnBack = false; return; } menuIndex++; }
    } else {
      if (ev.up) menuIndex = (menuIndex - 1 + n) % n;
      if (ev.down) menuIndex = (menuIndex + 1) % n;
    }
    MenuItem item = menuItems[menuIndex];  // copy: actions may replace the list
    if (item.option()) {
      if (pressed & (B_LEFT | B_RIGHT)) {
        const bool cycle = opensCycleMenu(item);
        cycleMenuOption((pressed & B_LEFT) ? -1 : 1);
        if (cycle) { mode = "cycle"; return; }
      } else if (pressed & B_A) cycleMenuOption(1);
    } else if (pressed & B_A) item.action();
    if ((pressed & B_B) && mode == "menu") {
      if (menuHasTabs) closeMenu();
      else openMenu();  // a sub-menu (cheats): back to the main menu
    }
  } else if (mode == "ggedit") {
    handleCodeEditor(ev);
  } else if (mode == "updating") {  // the progress box: B cancels
    if (pressed & B_B) { updater::abort(); leaveUpdate(); showToast("Update cancelled", 2500); }
  } else if (mode == "message") {
    if (messageAsk) {
      if (pressed & B_LEFT) messageChoice = 0;
      if (pressed & B_RIGHT) messageChoice = 1;
    }
    if (pressed & (B_A | B_B)) {
      mode = "browser";
      auto then = messageAsk && ((pressed & B_B) || messageChoice == 1) ? messageNo : messageThen;
      messageThen = nullptr; messageNo = nullptr; messageAsk = false;
      if (then) then();
    }
  }
}

// The first time there are games without box art (and the console is online): offer to download it. Asked once.
static void maybeAskArt() {
  if (artAsked || allRoms.empty() || boxart::status().running) return;
  const boxart::System sys = artSystem();
  bool missing = false;
  for (const Rom& r : allRoms) if (!hasInfoFile(r.name)) { missing = true; break; }  // (from the folder's listing)
  if (!missing || !internetConnected()) return;
  artAsked = true; saveSettings();
  showQuestion("Some of your games have no box art or description yet.\n\nDownload them now from ScreenScraper? It needs an internet connection and takes a few seconds a game. You can also do it later in Settings > App.",
               "Download", "Not now", [] { startBoxArt(false); }, nullptr);
}

// Self-update's boxes, from the check to the end (questions included), are drawn over the game list; the
// progress box (mode "updating"): checking, then the download's bar. Settings comes back when it is over.
static void drawUpdating() {
  const updater::Status u = updater::status();
  gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, gfx::Color{0, 0, 0, 0.75f});
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] {});  // the game list behind it takes no taps
  const float w = 760, h = 230, x = (gfx::UI_W - w) / 2, y = roundf((gfx::UI_H - h) / 2);
  gfx::rect(x, y, w, h, col(C_PANEL), 14, 1, col(C_LINE));
  const bool dl = u.phase == updater::DOWNLOADING || u.phase == updater::DOWNLOADED;
  const string title = u.phase == updater::DOWNLOADED ? "Installing " + updater::friendlyVersion(u.latestVersion) + "..." :
                       dl ? "Downloading " + updater::friendlyVersion(u.latestVersion) : "Checking for updates...";
  textMid(title, x + 30, y + 24, 40, 24, col(C_TEXT), gfx::BOLD);
  const float bx = x + 30, by = y + 86, bw = w - 60, bh = 26;
  gfx::rect(bx, by, bw, bh, col(C_BG), bh / 2, 1, col(C_LINE));
  if (dl && u.size) {
    const float f = std::min(1.0f, (float)u.got / (float)u.size);
    if (f > 0) gfx::rect(bx, by, std::max(bh, bw * f), bh, col(C_ACCENT), bh / 2);
    char info[64]; snprintf(info, sizeof info, "%.1f of %.1f MB  (%d%%)", u.got / 1048576.0, u.size / 1048576.0, (int)(f * 100));
    textMid(info, bx, by + bh + 10, 30, 20, col(C_DIM));
  }
  if (u.phase != updater::DOWNLOADED) {
    glyphText("{B} Cancel", x + 30, y + h - 46, 20, col(C_DIM));
    addHit(x + 20, y + h - 56, 200, 46, [] { touchPress |= B_B; });
  }
}
// Installing replaces this app's file and restarts it through the homebrew loader. It starts from Settings,
// so nothing is left unsaved.
static void installUpdate() {
  saveSettings();
  updater::stop();
  romfsExit();  // romfs holds the running file open
  string err;
  if (!updater::install(err)) {
    romfsInit();
    record("update: install failed: %s", err.c_str());
    updater::reset(); showMessage("The update could not be installed: " + err + "\n\nYour current version is unchanged.", [] { leaveUpdate(); });
    return;
  }
  record("update: installed %s over %s", updater::status().latestVersion.c_str(), appSelfPath.c_str());
  if (envHasNextLoad()) envSetNextLoad(appSelfPath.c_str(), ("\"" + appSelfPath + "\"").c_str());  // starts again, updated
  quitApp = true;
}
// Answers the updater's results with questions, in the menus (never over a game).
// Check for updates at start (on by default): a quiet check at each start, with internet.
static bool updateStartPending = true;
static void startQuietUpdateCheck() {
  if (!internetConnected()) return;
  quietUpdateCheck = true; updateReturnMode = "browser";
  if (!updater::check((updater::Channel)effectiveUpdateChannel())) quietUpdateCheck = false;
}
static void maybeStartUpdateCheck() { if (autoUpdateCheck != 0) startQuietUpdateCheck(); }  // (on unless turned off)
static void pollUpdater() {
  static updater::Phase shown = updater::IDLE;
  const updater::Status u = updater::status();
  if (u.phase == shown) return;
  if (running || (mode != "settings" && mode != "browser" && mode != "updating")) return;
  shown = u.phase;
  if (quietUpdateCheck) {  // the check at start: silent unless a version not offered before is out
    if (u.phase == updater::CHECKING) return;
    quietUpdateCheck = false;
    if (u.phase == updater::CHECKED && u.compare > 0 && u.hasAsset && u.latestVersion != updateAnnounced && !running && mode == "browser") {
      updateAnnounced = u.latestVersion; saveSettings();
      record("update: offered %s at start (running %s)", u.latestVersion.c_str(), APP_VERSION);
      updateReturnMode = "browser"; updateScreen = true;
      const string mb = std::to_string((int)((u.size + 524288) / 1048576)) + " MB";
      showQuestion("Version " + updater::friendlyVersion(u.latestVersion) + " of SW2NES is available (you have " + updater::friendlyVersion(APP_VERSION) + ").\n\nDownload it now? It is " + mb + ".",
                   "Download", "Not now", [] { if (updater::download()) mode = "updating"; else leaveUpdate(); }, [] { updater::reset(); leaveUpdate(); });
    } else { updater::reset(); shown = updater::IDLE; }
    return;
  }
  const string have = updater::friendlyVersion(APP_VERSION), latest = updater::friendlyVersion(u.latestVersion);
  const string ch = channelName(effectiveUpdateChannel());
  if (u.phase == updater::FAILED) { record("update: %s", u.message.c_str()); showMessage(u.message, [] { updater::reset(); leaveUpdate(); }); }
  else if (u.phase == updater::CHECKED) {
    record("update: %s channel: %s (running %s)", ch.c_str(), u.latestVersion.c_str(), APP_VERSION);
    const string mb = std::to_string((int)((u.size + 524288) / 1048576)) + " MB";
    if (u.compare == 0) { leaveUpdate(); showToast("You have the newest " + ch + " version (" + have + ")", 3500); updater::reset(); shown = updater::IDLE; }
    else if (!u.hasAsset) { showMessage("Version " + latest + " has no download for this app yet. Try again later.", [] { updater::reset(); leaveUpdate(); }); }
    else if (u.compare > 0)
      showQuestion("Version " + latest + " is available (you have " + have + ").\n\nDownload it now? It is " + mb + ".",
                   "Download", "Not now", [] { if (updater::download()) mode = "updating"; else leaveUpdate(); }, [] { updater::reset(); leaveUpdate(); });
    else
      showQuestion("The newest " + ch + " version is " + latest + ", older than the version you have (" + have + ").\n\nInstall " + latest + " instead? It is " + mb + ".",
                   "Install", "Keep mine", [] { if (updater::download()) mode = "updating"; else leaveUpdate(); }, [] { updater::reset(); leaveUpdate(); });
  } else if (u.phase == updater::DOWNLOADED) {  // installs at once
    record("update: %s downloaded", u.latestVersion.c_str());
    installUpdate();
  } else if (u.phase == updater::IDLE) shown = updater::IDLE;
}

static PanelFade menuFade, settingsFade, cycleFade;  // (fade.inc)

/* ---------------- Automated test ---------------- */
// /switch/sw2nes/autotest.json = {"testId": "...", "game": "<ROM file name>", "slot": 99, "agent": true,
//   "nro": "<file in /switch/sw2nes>", "runs": [{"shader": 3, "tvBorder": 19, "curve": 2, "shot": 1.0, "seconds": 4}, ...]}.
// Each run reloads the save state in "slot", applies its picture settings (in memory only; "curve" and the
// other effects after the border's own), takes a screenshot "shot" seconds later (screenshots/test-<id>-runN.png)
// and then measures the GPU time and frame pacing for "seconds". Results go to log.txt. "agent": true then
// waits for the next autotest.json; one naming another "nro" starts that build in this one's place.
static bool autoAgent = false, autoWaiting = false;
static Json autoJson;
static int autoRun = 0, autoStage = 0;
static double autoStageAt = 0, autoPollAt = 0, autoGpuSum = 0, autoGpuMax = 0, autoGapMax = 0, autoLastAt = 0;
static int autoGpuN = 0, autoFrames = 0, autoLate = 0;
static unsigned autoHeartbeat = 0;
static string autoId() { const Json* t = autoJson.get("testId"); return t && t->isStr() ? t->s : string("test"); }
static double autoNum(const Json& r, const char* k, double d) {
  const Json* x = r.get(k); if (!x) x = autoJson.get(k);
  return x && x->isNum() ? x->n : d;
}
static const Json* autoRunJson() {
  const Json* runs = autoJson.get("runs");
  return runs && runs->isArr() && autoRun < (int)runs->a.size() ? &runs->a[autoRun] : nullptr;
}
static bool autoStartRun() {
  const Json* r = autoRunJson();
  if (!r) return false;
  if (!running) {
    const Json* g = autoJson.get("game");
    const string want = g && g->isStr() ? g->s : "";
    const Rom* rom = nullptr;
    for (const Rom& x : allRoms) if (x.name == want) { rom = &x; break; }
    if (!rom) for (const Rom& x : allRoms) if (!want.empty() && x.name.find(want) != string::npos) { rom = &x; break; }
    if (!rom) { record("autotest: game '%s' NOT FOUND", want.c_str()); return false; }
    startGame(*rom);
    if (!running) { record("autotest: the game did not start: %s", messageText.c_str()); return false; }
  }
  mode = "running";
  auto pickNum = [&](const char* k, int cur, int n) { const int v = (int)autoNum(*r, k, cur); return v >= 0 && v < n ? v : cur; };
  shader = liveShader(pickNum("shader", shader, (int)SHADERS.size()));
  signalMode = pickNum("signal", signalMode, (int)SIGNALS.size());
  cropMode = pickNum("crop", cropMode, (int)CROPS.size());
  aspectMode = pickNum("aspect", aspectMode, (int)ASPECTS.size());
  scaleMode = pickNum("scale", scaleMode, (int)SCALES.size());
  motionMode = pickNum("motion", motionMode, (int)MotionCount);
  statsLevel = pickNum("stats", statsLevel, (int)STATS_LEVELS.size());
  boost = pickNum("boost", boost, (int)BOOSTS.size());
  selectTvBorder(pickNum("tvBorder", tvBorder, (int)TV_BORDERS.size()));
  autoStage = 0; autoStageAt = nowMs();
  record("autotest: run %d: %s", autoRun, r->dump().c_str());
  return true;
}
static void autoFinish() {
  record("autotest: all done");
  if (logFile) { fclose(logFile); logFile = nullptr; }
  writeText(string(DATA_DIR) + "/autotest.finished", "done " + autoId() + "\n");
  if (autoAgent) { autoWaiting = true; autoPollAt = 0; } else quitApp = true;
}
// Called once a frame (after drawing) while a test runs.
static void autoStep(double t) {
  const Json* r = autoRunJson();
  if (!r || !running) { autoFinish(); return; }
  if (autoStage == 0) {  // the border (and its own effects) first, then the run's effects on top
    if (requestedTvBorder() != tvBorder && t - autoStageAt < 15000) return;
    auto pickNum = [&](const char* k, int cur, int n) { const int v = (int)autoNum(*r, k, cur); return v >= 0 && v < n ? v : cur; };
    curvature = pickNum("curve", curvature, (int)CURVATURES.size());
    cornerRadius = pickNum("corner", cornerRadius, (int)CORNER_RADII.size());
    vignette = pickNum("vignette", vignette, (int)VIGNETTES.size());
    fitPicture(); crtKey.clear(); applyCrt();
    const int slot = (int)autoNum(*r, "slot", 0);
    if (slot) loadState(true, slot);
    hintUntil = 0; toastUntil = 0;
    record("autotest: picture shader %s, border %d, curve %s, crop %s, signal %s, rect %dx%d at %d,%d", SHADERS[shader].c_str(), tvBorder, CURVATURES[curvature].c_str(),
           CROPS[cropMode].c_str(), SIGNALS[signalMode].c_str(), picW, picH, picX, picY);
    // "menuShot": true takes it as a player does: the in-game menu's Save screenshot (it must not show the menu).
    if (const Json* ms = r->get("menuShot"); ms && ms->isBool() && ms->b) openMenu();
    autoStage = 1; autoStageAt = t;
  } else if (autoStage == 1) {  // the screenshot, a fixed time after the state loaded
    if (t - autoStageAt < autoNum(*r, "shot", 1.0) * 1000) return;
    char nm[96]; snprintf(nm, sizeof nm, "test-%s-run%02d", autoId().c_str(), autoRun);
    hintUntil = 0; toastUntil = 0;
    if (mode == "menu") closeMenu();
    captureName = nm; captureRequested = true;
    autoStage = 2; autoStageAt = t; autoLastAt = t; autoGapMax = 0;
  } else if (autoStage == 2) {  // (the longest frame gap while the screenshot is taken and written)
    autoGapMax = std::max(autoGapMax, t - autoLastAt); autoLastAt = t;
    if (captureRequested || gfx::screenshotBusy()) return;
    record("autotest: run %d screenshot written after %.0f ms, longest frame gap meanwhile %.1f ms", autoRun, t - autoStageAt, autoGapMax);
    toastUntil = 0;
    autoGpuSum = autoGpuMax = autoGapMax = 0; autoGpuN = autoFrames = autoLate = 0; autoLastAt = 0;
    autoStage = 3; autoStageAt = t;
  } else if (autoStage == 3) {  // measure
    if (t - autoStageAt < 1000) return;  // (the screenshot's read-back settles out of the smoothed GPU time first)
    const double g = gfx::gpuMs();
    if (g >= 0) { autoGpuSum += g; autoGpuN++; autoGpuMax = std::max(autoGpuMax, g); }
    if (frameDrawn) {
      if (autoLastAt) { const double gap = t - autoLastAt; autoGapMax = std::max(autoGapMax, gap); if (gap > 1000.0 / NES_RATE * 1.5) autoLate++; }
      autoLastAt = t; autoFrames++;
    }
    const double secs = autoNum(*r, "seconds", 4);
    if (t - autoStageAt < secs * 1000 + 1000) return;
    record("autotest: run %d result: shader %s curve %s | GPU avg %.3f ms max %.3f ms | game frames %d in %.1f s (%.2f fps), late %d, longest gap %.1f ms",
           autoRun, SHADERS[shader].c_str(), CURVATURES[curvature].c_str(), autoGpuN ? autoGpuSum / autoGpuN : -1.0, autoGpuMax, autoFrames, secs,
           autoFrames / secs, autoLate, autoGapMax);
    record("autotest: run %d done", autoRun);
    autoRun++;
    if (!autoStartRun()) autoFinish();
  }
}
static Result autoHandOver(const string& want) {
  for (int i = 0; i < 40; i++) {  // (SW2Transfer can hold a new file open for a moment)
    FILE* f = fopen(want.c_str(), "rb");
    if (f) { const bool ok = fgetc(f) != EOF; fclose(f); if (ok) break; }
    svcSleepThread(250000000ull);
  }
  return envHasNextLoad() ? envSetNextLoad(want.c_str(), ("\"" + want + "\"").c_str()) : (Result)-1;
}
// A test request: true when this build runs it (false: it was handed to another build, or there is none).
static bool autoBegin(bool atStart) {
  const string path = string(DATA_DIR) + "/autotest.json";
  string t; Json j;
  if (!readText(path, t) || !Json::parse(t, j) || j.type != Json::OBJ) return false;
  const Json* nro = j.get("nro");
  const string self = appSelfPath, name = nro && nro->isStr() ? nro->s : "", want = name.empty() ? "" : string(DATA_DIR) + "/" + name;
  const bool other = !want.empty() && !(self.size() >= name.size() && self.compare(self.size() - name.size(), name.size(), name) == 0);
  if (other) {
    if (!exists(want)) { writeText(string(DATA_DIR) + "/autotest.finished", "cannot restart: requested NRO does not exist\n"); remove(path.c_str()); return false; }
    const Result rc = autoHandOver(want);
    if (R_SUCCEEDED(rc)) { remove((string(DATA_DIR) + "/autotest.heartbeat").c_str()); quitApp = true; return false; }
    char rcText[16]; snprintf(rcText, sizeof rcText, "%08x", rc);
    writeText(string(DATA_DIR) + "/autotest.finished", string("cannot restart: next-load request failed (rc ") + rcText + ")\n");
    remove(path.c_str()); return false;
  }
  remove((string(DATA_DIR) + "/autotest.done.json").c_str());
  rename(path.c_str(), (string(DATA_DIR) + "/autotest.done.json").c_str());
  remove((string(DATA_DIR) + "/autotest.finished").c_str());
  autoJson = std::move(j);
  if (!logFile) openLog();
  const Json* ag = autoJson.get("agent");
  autoTest = true; autoAgent = ag && ag->isBool() && ag->b; autoWaiting = false; autoRun = 0;
  // No screen dimming or auto-sleep while tests run or the agent waits (no one touches the console):
  // reported as media playback, which the system ends with the program.
  if (R_FAILED(appletSetMediaPlaybackState(true))) record("autotest: could not keep the screen awake");
  record("autotest: request %s, running as '%s'%s (%s), built %s %s", autoId().c_str(), self.c_str(), autoAgent ? " (agent)" : "", atStart ? "at start" : "in place", __DATE__, __TIME__);
  record("SW2NES %s", APP_VERSION);
  if (!autoStartRun()) autoFinish();
  return true;
}
// Waiting for the next request: a heartbeat the host can see change, and a short message on screen.
static void autoWait() {
  const double t = nowMs();
  if (t >= autoPollAt) {
    autoPollAt = t + 700;
    writeText(string(DATA_DIR) + "/autotest.heartbeat", std::to_string(++autoHeartbeat) + " " + appSelfPath + "\n");
    if (autoBegin(false)) return;
  }
}
// Settings over the game list, blurred and dark behind, at its fade's opacity.
static void drawSettingsFaded() {
  const size_t h0 = hits.size();
  gfx::opacity = settingsFade.alpha(); gfx::blurBackdrop(0.45f); drawSettings(); gfx::opacity = 1;
  if (mode != "settings") hits.resize(h0);  // (closed: its touch targets went with it)
}
int main(int argc, char** argv) {
  if (argc > 0 && argv[0]) appSelfPath = argv[0];
  updater::configure({"Rodpad/SW2NES", "sw2nes.nro", APP_VERSION, appSelfPath.empty() ? string(DATA_DIR) + "/sw2nes.nro" : appSelfPath, "SW2NES-updater"});
  updater::cleanup();  // a previous update's old file
  romfsInit();
  mkdir("sdmc:/switch", 0777); mkdir(DATA_DIR, 0777);
  // First launch only (no settings file yet): create the default ROM folder.
  // Later launches leave the SD card alone, so people who keep ROMs elsewhere
  // (and removed roms/nes) don't get it back.
  bool firstLaunch = !exists(SETTINGS());
  if (firstLaunch) { mkdir("sdmc:/roms", 0777); mkdir(DEFAULT_ROM_DIR, 0777); saveSettings(); }
  { string t; Json v; if (readText(SETTINGS(), t) && Json::parse(t, v) && v.type == Json::OBJ) if (const Json* d = v.get("debugLog")) debugLog = d->isBool() && d->b; }
  if (debugLog) openLog();  // otherwise no log at all (Settings -> App -> Debug logging)
  record("SW2NES %s", APP_VERSION);

  string error;
  if (!gfx::init(error)) { record("gfx: %s", error.c_str()); if (logFile) fclose(logFile); romfsExit(); return 1; }
  string audioError;
  bool sound = audio::init(audioError);
  if (!sound) record("audio: %s", audioError.c_str());

  padConfigureInput(2, HidNpadStyleSet_NpadStandard);
  PadState pad1, pad2;
  padInitialize(&pad1, HidNpadIdType_No1, HidNpadIdType_Handheld);
  padInitialize(&pad2, HidNpadIdType_No2);
  padStates[0] = &pad1; padStates[1] = &pad2;
  hidInitializeTouchScreen();

  W = C->width(); H = C->height();
  picture = gfx::pictureCreate(W, H);
  {
    string slog;
    int n = gfx::loadShaders(SHADER_FILES, slog);
    record("gpu timer: %s", gfx::gpuTimerAvailable() ? "yes" : "no");
    record("anisotropic filtering: %.0fx", gfx::textureAnisotropy());
  record("shaders: %d/%d compiled%s%s", n, (int)SHADER_FILES.size(), slog.empty() ? "" : " - ", slog.c_str());
  }
  graphImage = gfx::imageCreate(GRAPH_W, GRAPH_H);
  resetGraph();
  // (built after loading settings: the advanced toggle decides which are shown)

  loadSettings();
  loadPlaytime();
  boxart::cleanOldArt(artSystem());  // (once: the art of earlier builds, from other sources)
  loadDateFormat();
  rebuildSettings();
  scan();
  if (!sound) showToast("Audio unavailable", 4000);
  padUpdate(&pad1);
  lastBits = padGetButtons(&pad1);  // ignore the A press that launched the app

  applyDisplayMode();
  autoBegin(true);  // (a test request: see autoBegin)

  while (appletMainLoop() && !quitApp) {
    if (autoWaiting) {
      autoWait();
      if (quitApp) break;
      if (autoWaiting) {
        padUpdate(&pad1);
        if (padGetButtons(&pad1) & HidNpadButton_Plus) break;
        gfx::beginFrame(col(C_BG));
        gfx::text("SW2NES tests complete", 60, 60, 34, col(C_TEXT), gfx::BOLD);
        gfx::text("Waiting for another test request. Press + to exit.", 60, 120, 22, col(C_DIM));
        gfx::endFrame(0);
        continue;
      }
    }
    // Order for low latency: wait for the previous frame, start this frame
    // (the display wait happens here), optional frame delay, THEN read input
    // and emulate, so the picture shows input read as late as possible.
    double ta = nowMs();
    if (frameQueue == 1) gfx::waitPrevious();
    double tb = nowMs();
    loopGapMs = loopStartPrev ? tb - loopStartPrev : 16.69;  // time since the previous refresh
    loopStartPrev = tb;
    bool gameView = running && (mode == "running" || mode == "menu" || mode == "cycle" || mode == "ggedit" || mode == "remap" || mode == "message" || mode == "stateslots");
    gfx::beginFrame(gameView ? gfx::Color{0, 0, 0, 1} : col(C_BG));
    double tc = nowMs();
    // 120 Hz / VRR: present once per NES frame (60.0988 Hz) on a clock, so a
    // VRR screen refreshes exactly with the game (even frame times, no audio
    // stretch); input is read right after the wait (late, like frame delay).
    if (highRefresh() && running && (mode == "running" || ((mode == "menu" || mode == "cycle") && !pauseInMenu))) {
      double period = 1000.0 / NES_RATE, tnow = nowMs();
      if (!vrrNext || tnow - vrrNext > period * 2) vrrNext = tnow;  // start or resync after a stall
      while (nowMs() < vrrNext - 0.25) svcSleepThread(250000);
      vrrNext += period;
    } else vrrNext = 0;
    if (mode == "running" && !fixedMotion120() && !highRefresh() && FRAME_DELAY_MS[frameDelay] && tickMs > 12) {
      double until = tc + FRAME_DELAY_MS[frameDelay];
      while (nowMs() < until) svcSleepThread(200000);
    }
    padUpdate(&pad1); padUpdate(&pad2);
    singleJoyConConnected = false;
    for (PadState* p : {&pad1, &pad2})
      if (padIsConnected(p)) { const u32 st = padGetStyleSet(p); if (st == HidNpadStyleTag_NpadJoyLeft || st == HidNpadStyleTag_NpadJoyRight) singleJoyConConnected = true; }
    u64 bits = padGetButtons(&pad1), bits2 = padGetButtons(&pad2);
    {  // the right stick's left-right turns the box art (not with a single Joy-Con: its stick moves the cursor)
      const HidAnalogStickState r1 = padGetStickPos(&pad1, 1), r2 = padGetStickPos(&pad2, 1);
      const HidAnalogStickState& r = abs(r2.x) + abs(r2.y) > abs(r1.x) + abs(r1.y) ? r2 : r1;
      artStickX = singleJoyConConnected ? 0 : std::max(-1.0f, std::min(1.0f, r.x / (float)JOYSTICK_MAX));
      artStickY = singleJoyConConnected ? 0 : std::max(-1.0f, std::min(1.0f, r.y / (float)JOYSTICK_MAX));
    }
    touchUpdate();
    frameDrawn = false;
    // Buttons still held from a menu (the A that chose Resume or Quit game, the one that started the
    // game) do not reach the game until they are let go.
    static u64 heldFromMenu = 0, heldFromMenu2 = 0; static bool wasRunning = false;
    if (mode == "running" && !wasRunning) { heldFromMenu = bits; heldFromMenu2 = bits2; }
    heldFromMenu &= bits; heldFromMenu2 &= bits2;
    wasRunning = mode == "running";
    if (mode == "running") runFrame(bits & ~heldFromMenu, bits2 & ~heldFromMenu2, false);
    else {
      if ((mode == "menu" || mode == "cycle") && running && !pauseInMenu) runFrame(0, 0, true);
      handleUi(uiBits(&pad1, bits) | uiBits(&pad2, bits2));  // both players' controllers drive the menus
    }
    double t = nowMs();
    pollUpdater();
    pollTvBorder();
    hits.clear();  // drawing below registers this frame's touch targets
    {  // Settings and the in-game menu fade in and out quickly (from and back to the game list or the game only)
      static string drawnMode;
      if (mode != drawnMode) {
        if (mode == "menu" && running) menuFade.open(drawnMode == "running" || drawnMode == "cycle");
        else if (drawnMode == "menu") menuFade.close(mode == "running" || mode == "cycle");
        if (mode == "cycle") cycleFade.open(true);
        else if (drawnMode == "cycle") cycleFade.close(true);
        if (mode == "settings") settingsFade.open(drawnMode == "browser");
        else if (drawnMode == "settings") settingsFade.close(mode == "browser");
        drawnMode = mode;
      }
    }
    {  // box art: reload as it arrives; say how it went when the run ends
      static bool artWasRunning = false; static int artSeen = 0;
      auto& b = boxart::status();
      if (b.running && b.found != artSeen) { artSeen = b.found; clearArtCache(); staleCovers(false); }
      if (mode == "browser" && artCheckPending) { artCheckPending = false; maybeAskArt(); }
      if (mode == "browser" && updateStartPending) { updateStartPending = false; maybeStartUpdateCheck(); }  // (after the box art question, if any)
      if (artWasRunning && !b.running) { clearArtCache(); staleCovers(true); resetTitles(); orderRoms(); artSeen = 0; showToast(b.message, 4000); }
      artWasRunning = b.running;
      if (titleIndexDirty && !b.running) saveTitleIndex();  // (new titles read: kept for the next start)
    }
    if (toastUntil && t > toastUntil) toastUntil = 0;
    if (hintUntil && t > hintUntil) hintUntil = 0;
    if (gameView != (running && (mode == "running" || mode == "menu" || mode == "cycle" || mode == "ggedit" || mode == "remap" || mode == "message" || mode == "stateslots"))) gfx::beginFrame(running ? gfx::Color{0, 0, 0, 1} : col(C_BG));
    // Keep stable 60 fps emulation on a fixed 120 Hz output by presenting a pair
    // for each game frame, including while a game runs behind the menu.
    const bool paired = fixedMotion120() && running && (mode == "running" || frameDrawn);
    const bool useMotion = paired && mode == "running" && menuFade.alpha() <= 0 && !captureRequested;
    const bool bfi = useMotion && motionMode == MotionBfi && docked();
    const bool bfiCrtAspect = bfi && (aspectMode == 1 || aspectMode == 2)
                                  && (shader == ZFAST_CRT_SHADER || shader == CRT_ROYALE_SHADER);
    const bool beam = useMotion && frameDrawn && (motionMode == MotionBeamLcd || motionMode == MotionBeamOled);
    const bool lcd = motionMode == MotionBeamLcd || !docked();
    const bool interp = useMotion && frameDrawn && motionMode == MotionFramegen;
    if (interp) gfx::pictureSetInterp(picture, 0);
    else gfx::pictureSetBeam(picture, beam ? 2 : 1, 0, lcd, false);
    const auto drawScene = [&] {
      if (running && (mode == "running" || mode == "menu" || mode == "cycle" || mode == "ggedit" || mode == "remap" || mode == "message" || mode == "stateslots")) {
        drawGame(mode != "running", bfiCrtAspect && shader == ZFAST_CRT_SHADER);
        if (mode == "menu" || ((mode == "running" || mode == "cycle") && menuFade.alpha() > 0)) {  // (closed: it fades out over the game)
          const size_t h0 = hits.size();
          gfx::opacity = menuFade.alpha(); drawMenu(); gfx::opacity = 1;
          if (mode != "menu") hits.resize(h0);  // (its touch targets went with it)
        }
        if (mode == "cycle" || ((mode == "menu" || mode == "running") && cycleFade.alpha() > 0)) {
          const size_t h0 = hits.size(); gfx::opacity = cycleFade.alpha(); drawCycleMenu(); gfx::opacity = 1; if (mode != "cycle") hits.resize(h0);
        }
        if (mode == "remap") { drawMenuBackdrop(); drawRemap(); }
        if (mode == "ggedit") drawCodeEditor();
      } else if (updateScreen && (mode == "updating" || mode == "message")) drawBrowser();  // the update's boxes: over the game list
      else if (mode == "settings") { drawBrowser(); drawSettingsFaded(); }  // (the game list behind, blurred and dark)
      else if (mode == "credits") drawCredits();
      else if (mode == "remap") drawRemap();
      else if (mode == "folders") drawFolderPicker();
      else { drawBrowser(); if (mode == "browser" && settingsFade.alpha() > 0) drawSettingsFaded(); }  // (closed: it fades out)
      if (mode == "message") drawMessage();
      if (mode == "updating") drawUpdating();
      if (mode == "continue") drawContinue();
      if (mode == "stateslots") drawStateSlots();
      if (running && mode == "running" && (rewinding || fastForward)) {
        string tag = rewinding ? (rewindCount ? "<< Rewind" : "<< Rewind (start)") : ">> " + FF_SPEEDS[ffSpeed];
        float w = gfx::textWidth(tag, 22, gfx::BOLD) + 28;
        gfx::rect(gfx::UI_W - 16 - w, 12, w, 40, gfx::Color{0, 0, 0, 0.6f}, 8);
        textMid(tag, gfx::UI_W - 16 - w + 14, 12, 40, 22, col(C_TEXT), gfx::BOLD);
      }
    };
    // Save screenshot: only once the in-game and cycle menus have fully faded out,
    // so the capture shows the game alone (checked before drawing this frame).
    const bool overlaysGone = menuFade.alpha() <= 0 && cycleFade.alpha() <= 0;
    toastRaise = mode == "cycle" || cycleFade.alpha() > 0 ? 72 : 0;  // (messages go above the cycle menu, not over it)
    drawScene();
    if (captureRequested && mode == "running" && overlaysGone) {
      captureRequested = false;
      char name[64]; time_t tt = time(nullptr); struct tm lt = *localtime(&tt);
      snprintf(name, sizeof name, "%04d%02d%02d-%02d%02d%02d.png", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
      if (!captureName.empty()) { snprintf(name, sizeof name, "%s.png", captureName.c_str()); captureName.clear(); }
      string dir = string(DATA_DIR) + "/screenshots";
      mkdir(dir.c_str(), 0777);
      bool ok = gfx::screenshot((dir + "/" + name).c_str());
      record("screenshot %s: %s", name, ok ? "saved" : "failed");
      showToast(ok ? string("Screenshot saved: ") + name : "Screenshot failed");
    }
    drawToast();
    drawFade();  // (over everything)
    double td = nowMs();
    gfx::endFrame(frameQueue);
    double te = nowMs();
    if (paired) {
      // A uniform near-black refresh avoids the flicker observed with full black
      // at these aspects and filters while retaining the 120 Hz BFI cadence.
      const float darkLevel = bfiCrtAspect ? 1.0f / 255.0f : 0.0f;
      gfx::beginFrame(gfx::Color{darkLevel, darkLevel, darkLevel, 1});
      if (!bfi) {
        hits.clear();
        if (beam) gfx::pictureSetBeam(picture, 2, 1, lcd, false);
        if (interp) gfx::pictureSetInterp(picture, 1);
        drawScene();
        drawToast();
        drawFade();
      }
      gfx::endFrame(frameQueue);
    }
    fadeStep();  // (black on screen: start or quit the game now)
    if (autoTest && !autoWaiting) autoStep(nowMs());
    phase[0] += tb - ta; phase[1] += tc - tb; phase[2] += t - tc; phase[3] += td - t; phase[4] += te - td; phaseN++;

    double after = nowMs();
    double lastGapForFree = lastSwap ? after - lastSwap : 0;
    if (lastSwap) {
      double gap = after - lastSwap;
      if (gap > 5 && gap < 21) tickMs += (gap - tickMs) * 0.01;
      if (frameDrawn) { noteShown(after); if (statsLevel == 3 && shownCount >= 2) drawGraph(gap); }
    } else if (frameDrawn) noteShown(after);
    lastSwap = after;
    if (!vrrNext && lastGapForFree > 3 && lastGapForFree < 40) freeTickMs = freeTickMs ? freeTickMs + (lastGapForFree - freeTickMs) * 0.05 : lastGapForFree;
    pollDisplay(after);
    if (running && (mode == "running" || (mode == "menu" && !pauseInMenu))) playAccumSec += std::min(loopGapMs, 100.0) / 1000.0;
    if (running && after - playSavedAt >= 300000) { playSavedAt = after; flushPlaytime(running->name); }
    swapAcc += gfx::swapMs; waitAcc += gfx::waitMs; swapN++; if (gfx::swapMs > swapMax) swapMax = gfx::swapMs;
    updateStats(after);
  }

  if (running) quitGame();
  if (autoAgent) remove((string(DATA_DIR) + "/autotest.heartbeat").c_str());
  coverLoaderStop();  // the cover decoding thread ends too
  updater::stop();  // a check or download in progress: cancelled, its thread ended
  boxart::stop();  // a download in progress: cancelled, its thread ended before the program is (its game is redone next time)
  saveSettings();
  clearStatePreview();
  if (bfiAspectFbo) glDeleteFramebuffers(1, &bfiAspectFbo);
  if (bfiAspectBuffer) glDeleteRenderbuffers(1, &bfiAspectBuffer);
  gfx::imageDestroy(graphImage);
  gfx::pictureDestroy(picture);
  audio::shutdown();
  stopTvBorderWorker();
  gfx::shutdown();
  record("exit");
  if (logFile) fclose(logFile);
  romfsExit();
  return 0;
}
