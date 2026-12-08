// In-game settings menu drawn into a small RGBA canvas with a built-in 5x7 font.
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include "menu.h"
#include "config.h"

#define CW 480
#define CH 270
static uint32_t s_canvas[CW * CH];
#define HUD_MAXW 800    // the 3D viewer's text canvas: window-shaped, 270 px high
static uint32_t s_hudCanvas[HUD_MAXW * CH];
static uint32_t* s_cv = s_canvas;   // canvas being drawn: the menu's or the viewer's
static int s_cw = CW;

// 5x7 glyphs for ' '..'_' (lowercase is drawn as uppercase); bit 4 = leftmost column
static const uint8_t kFont[64][7] = {
  {0,0,0,0,0,0,0},{4,4,4,4,4,0,4},{10,10,0,0,0,0,0},{10,31,10,10,31,10,0},{4,15,20,14,5,30,4},
  {24,25,2,4,8,19,3},{12,18,20,8,21,18,13},{4,4,0,0,0,0,0},{2,4,8,8,8,4,2},{8,4,2,2,2,4,8},
  {0,4,21,14,21,4,0},{0,4,4,31,4,4,0},{0,0,0,0,12,4,8},{0,0,0,31,0,0,0},{0,0,0,0,0,12,12},
  {0,1,2,4,8,16,0},{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{31,2,4,2,1,17,14},
  {2,6,10,18,31,2,2},{31,16,30,1,1,17,14},{6,8,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
  {14,17,17,15,1,2,12},{0,12,12,0,12,12,0},{0,12,12,0,12,4,8},{2,4,8,16,8,4,2},{0,0,31,0,31,0,0},
  {8,4,2,1,2,4,8},{14,17,1,2,4,0,4},{14,17,1,13,21,21,14},{14,17,17,17,31,17,17},{30,17,17,30,17,17,30},
  {14,17,16,16,16,17,14},{28,18,17,17,17,18,28},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
  {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},{7,2,2,2,2,18,12},{17,18,20,24,20,18,17},
  {16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{17,17,25,21,19,17,17},{14,17,17,17,17,17,14},
  {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},
  {31,4,4,4,4,4,4},{17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},
  {17,17,10,4,10,17,17},{17,17,17,10,4,4,4},{31,1,2,4,8,16,31},{14,8,8,8,8,8,14},{0,16,8,4,2,1,0},
  {14,2,2,2,2,2,14},{4,10,17,0,0,0,0},{0,0,0,0,0,0,31}};

static inline uint32_t rgba(int r, int g, int b, int a) { return (uint32_t)(r | (g << 8) | (b << 16) | (a << 24)); }

static void fill(int x, int y, int w, int h, uint32_t c) {
  for (int j = y; j < y + h; j++) {
    if (j < 0 || j >= CH) continue;
    for (int i = x; i < x + w; i++) if (i >= 0 && i < s_cw) s_cv[j * s_cw + i] = c;
  }
}

// The game's own 8x8 menu font, read from the ROM at start (menu_set_rom_font): 2-bit pixels,
// 1 = letter, 2 = dark edge, 3 = highlight. Characters the game has no glyph for use kFont.
#define ROM_FONT_OFS 0x2F020  // ROM file offset of tile $300 (tile $300 + ASCII code = glyph)
static uint8_t s_romGlyph[64][8][8];
static bool s_hasRomGlyph[64];

void menu_set_rom_font(const uint8_t* rom, uint32_t size) {
  memset(s_hasRomGlyph, 0, sizeof(s_hasRomGlyph));
  if (!rom || size < ROM_FONT_OFS + 0x60 * 32) return;
  for (int ch = 0x20; ch < 0x60; ch++) {
    const uint8_t* t = rom + ROM_FONT_OFS + ch * 32;
    bool any = false;
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        int v = ((t[y * 2] >> (7 - x)) & 1) | (((t[y * 2 + 1] >> (7 - x)) & 1) << 1);
        s_romGlyph[ch - 0x20][y][x] = (uint8_t)v;
        any |= v != 0;
      }
    // '&', '@' and '[' .. '_' hold other graphics in the game's character set
    s_hasRomGlyph[ch - 0x20] = any && ch != '&' && ch != '@' && ch < 0x5B;
  }
  // sanity check: a different ROM (or offset) would not have these shapes where expected
  if (!s_hasRomGlyph['A' - 0x20] || !s_hasRomGlyph['0' - 0x20] || s_romGlyph[0][3][3])
    memset(s_hasRomGlyph, 0, sizeof(s_hasRomGlyph));
}

static inline void put(int px, int py, uint32_t c) {
  if (px >= 0 && px < s_cw && py >= 0 && py < CH) s_cv[py * s_cw + px] = c;
}
static uint32_t shade(uint32_t c, int num, int den, int add) {
  int r = (int)(c & 255) * num / den + add, g = (int)((c >> 8) & 255) * num / den + add, b = (int)((c >> 16) & 255) * num / den + add;
  return rgba(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b, (int)(c >> 24));
}

// text at scale sc (1: 8x8 cells; 2 for titles)
static int text_scaled(int x, int y, uint32_t c, const char* s, int sc) {
  uint32_t edge = shade(c, 1, 3, 0), hi = shade(c, 1, 2, 128);
  for (; *s; s++) {
    int ch = toupper((unsigned char)*s);
    if (ch < 32 || ch > 95) ch = '?';
    if (s_hasRomGlyph[ch - 32]) {
      for (int r = 0; r < 8; r++)
        for (int b = 0; b < 8; b++) {
          int v = s_romGlyph[ch - 32][r][b];
          if (v)
            for (int yy = 0; yy < sc; yy++)
              for (int xx = 0; xx < sc; xx++) put(x + b * sc + xx, y + r * sc + yy, v == 1 ? c : v == 2 ? edge : hi);
        }
    } else if (ch != ' ') {
      const uint8_t* g = kFont[ch - 32];
      for (int r = 0; r < 7; r++)
        for (int b = 0; b < 5; b++)
          if (g[r] & (16 >> b))
            for (int yy = 0; yy < sc; yy++)
              for (int xx = 0; xx < sc; xx++) {
                put(x + (1 + b) * sc + xx, y + r * sc + yy, c);
                int sx = x + (2 + b) * sc + xx, sy = y + (r + 1) * sc + yy;
                if (sx >= 0 && sx < s_cw && sy >= 0 && sy < CH && (s_cv[sy * s_cw + sx] >> 24) < 200) s_cv[sy * s_cw + sx] = rgba(0, 0, 0, 220);
              }
    }
    x += 8 * sc;
  }
  return x;
}
static int text(int x, int y, uint32_t c, const char* s) { return text_scaled(x, y, c, s, 1); }
static int text_w(const char* s) { return (int)strlen(s) * 8; }
static int text_w_scaled(const char* s, int sc) { return text_w(s) * sc; }

// menu sounds: played by main.c with the game's own sound driver
void (*g_menuSound)(int id);
static int s_openCount;
int menu_open_count(void) { return s_openCount; }
static void sound(int id) { if (g_menuSound) g_menuSound(id); }

// ------------------------------------------------------------------ menu model
enum { IT_PAGE, IT_CHOICE, IT_INT, IT_BOOL, IT_ACTION, IT_CONFIRM, IT_KEY, IT_KEY2, IT_PAD, IT_HOTKEY, IT_BACK };
enum { P_MAIN, P_DISPLAY, P_EFFECTS, P_COLOR, P_WIDE, P_AUDIO, P_KEYS, P_PAD, P_HOTKEYS, P_EXTRAS, P_CONFIRM, P_COUNT };

typedef struct Item {
  const char* label;
  int type;
  int* val;
  int lo, hi, step;
  const char* const* names;
  int arg;  // page / action / button index
  const char* help;
  int onResume;  // changes how the game runs / is drawn: shows once the menu closes (game is paused)
} Item;

static const char* const kOnOff[] = {"Off", "On"};
static const char* const kWs[] = {"Off (4:3)", "16:10", "16:9"};
static const char* const kFilter[] = {"Nearest", "Sharp bilinear", "Bilinear", "Scale2x smooth"};
static const char* const kShader[] = {"Clean", "CRT aperture grille", "CRT slot mask", "CRT shadow mask",
                                      "Scanlines", "LCD grid", "Composite video"};
static const char* const kAspect[] = {"4:3 (original TV)", "Square pixels", "Stretch"};
static const char* const kSync[] = {"Auto (lock to 60/120/180/240 Hz)", "Timed (any refresh rate)"};
static const char* const kBorder[] = {"Black", "Blurred game image"};
static const char* const kColor[] = {"Raw RGB", "CRT-like"};
static const char* const kScale[] = {"", "1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
static const char* const kOverlay[] = {"Stretch to screen", "Off", "Repeat (original)"};
static const char* const kCpu[] = {"Original", "Fast (less slowdown)"};

static const char* const kPageTitle[P_COUNT] = {
  "ALIEN 3 RECOMP", "DISPLAY", "SCREEN EFFECTS", "COLOUR", "WIDESCREEN & ENHANCEMENTS", "AUDIO",
  "KEYBOARD", "GAMEPAD", "HOTKEYS", "EXTRAS", "ARE YOU SURE?"};

static Item s_items[P_COUNT][24];
static int s_count[P_COUNT];

static void add(int page, Item it) { s_items[page][s_count[page]++] = it; }
static void addr(int page, Item it) { it.onResume = 1; add(page, it); }

static void build(void) {
  if (s_count[P_MAIN]) return;
  Settings* s = &g_set;
  add(P_MAIN, (Item){"Resume", IT_ACTION, 0, 0, 0, 0, 0, MA_CLOSED, NULL});
  add(P_MAIN, (Item){"Display", IT_PAGE, 0, 0, 0, 0, 0, P_DISPLAY, "Window, refresh rate, aspect ratio"});
  add(P_MAIN, (Item){"Screen effects", IT_PAGE, 0, 0, 0, 0, 0, P_EFFECTS, "CRT shaders, filters, scanlines"});
  add(P_MAIN, (Item){"Colour", IT_PAGE, 0, 0, 0, 0, 0, P_COLOR, NULL});
  add(P_MAIN, (Item){"Widescreen & enhancements", IT_PAGE, 0, 0, 0, 0, 0, P_WIDE, NULL});
  add(P_MAIN, (Item){"Audio", IT_PAGE, 0, 0, 0, 0, 0, P_AUDIO, NULL});
  add(P_MAIN, (Item){"Keyboard controls", IT_PAGE, 0, 0, 0, 0, 0, P_KEYS, NULL});
  add(P_MAIN, (Item){"Gamepad controls", IT_PAGE, 0, 0, 0, 0, 0, P_PAD, NULL});
  add(P_MAIN, (Item){"Hotkeys", IT_PAGE, 0, 0, 0, 0, 0, P_HOTKEYS, NULL});
  add(P_MAIN, (Item){"Extras", IT_PAGE, 0, 0, 0, 0, 0, P_EXTRAS, "The box, the cartridge and the manual in 3D"});
  add(P_MAIN, (Item){"Save state", IT_ACTION, 0, 0, 0, 0, 0, MA_SAVE, NULL});
  add(P_MAIN, (Item){"Load state", IT_ACTION, 0, 0, 0, 0, 0, MA_LOAD, NULL});
  add(P_MAIN, (Item){"Restart game", IT_CONFIRM, 0, 0, 0, 0, 0, MA_RESET, "Power-cycle the console (unsaved progress is lost)"});
  add(P_MAIN, (Item){"Close game", IT_CONFIRM, 0, 0, 0, 0, 0, MA_QUIT, "Save settings and exit to the desktop"});

  // confirmation page; labels are filled in when it opens
  add(P_CONFIRM, (Item){"", IT_ACTION, 0, 0, 0, 0, 0, MA_NONE, NULL});
  add(P_CONFIRM, (Item){"Cancel", IT_BACK, 0, 0, 0, 0, 0, 0, NULL});

  add(P_DISPLAY, (Item){"Fullscreen", IT_BOOL, &s->fullscreen, 0, 1, 1, kOnOff, 0, "Borderless fullscreen (also F11 / Alt+Enter)"});
  add(P_DISPLAY, (Item){"Window size", IT_CHOICE, &s->windowScale, 1, 8, 1, kScale, 0, "Used in windowed mode"});
  add(P_DISPLAY, (Item){"VSync", IT_BOOL, &s->vsync, 0, 1, 1, kOnOff, 0, NULL});
  add(P_DISPLAY, (Item){"Frame pacing", IT_CHOICE, &s->syncMode, 0, SYNC_MODES - 1, 1, kSync, 0,
                        "Auto gives perfectly smooth motion on 60/120/180/240 Hz"});
  add(P_DISPLAY, (Item){"Black frame insertion", IT_BOOL, &s->bfi, 0, 1, 1, kOnOff, 0,
                        "CRT-like motion clarity; needs a 120 Hz+ display"});
  addr(P_DISPLAY, (Item){"Aspect ratio", IT_CHOICE, &s->aspect, 0, ASPECT_MODES - 1, 1, kAspect, 0, NULL});
  add(P_DISPLAY, (Item){"Integer scaling", IT_BOOL, &s->integerScale, 0, 1, 1, kOnOff, 0, NULL});
  add(P_DISPLAY, (Item){"Border", IT_CHOICE, &s->border, 0, 1, 1, kBorder, 0, NULL});
  add(P_DISPLAY, (Item){"Show FPS / stats", IT_BOOL, &s->showFps, 0, 1, 1, kOnOff, 0, NULL});

  add(P_EFFECTS, (Item){"Screen type", IT_CHOICE, &s->shader, 0, SH_MODES - 1, 1, kShader, 0, NULL});
  add(P_EFFECTS, (Item){"Upscaling filter", IT_CHOICE, &s->filter, 0, FILTER_MODES - 1, 1, kFilter, 0, NULL});
  add(P_EFFECTS, (Item){"Scanlines / grid", IT_INT, &s->scanlines, 0, 100, 5, 0, 0, NULL});
  add(P_EFFECTS, (Item){"Phosphor mask", IT_INT, &s->mask, 0, 100, 5, 0, 0, "Best at 1440p / 4K"});
  add(P_EFFECTS, (Item){"Curvature", IT_INT, &s->curvature, 0, 100, 5, 0, 0, NULL});
  add(P_EFFECTS, (Item){"Bloom / glow", IT_INT, &s->bloom, 0, 100, 5, 0, 0, NULL});
  add(P_EFFECTS, (Item){"Vignette", IT_INT, &s->vignette, 0, 100, 5, 0, 0, NULL});
  add(P_EFFECTS, (Item){"Frame blending", IT_INT, &s->frameBlend, 0, 100, 5, 0, 0,
                        "Phosphor persistence; smooths sprite flicker"});

  add(P_COLOR, (Item){"Colour profile", IT_CHOICE, &s->colorCorrect, 0, 1, 1, kColor, 0, NULL});
  add(P_COLOR, (Item){"Brightness", IT_INT, &s->brightness, 50, 150, 5, 0, 0, NULL});
  add(P_COLOR, (Item){"Contrast", IT_INT, &s->contrast, 50, 150, 5, 0, 0, NULL});
  add(P_COLOR, (Item){"Saturation", IT_INT, &s->saturation, 0, 200, 5, 0, 0, NULL});
  add(P_COLOR, (Item){"Gamma", IT_INT, &s->gamma, 50, 150, 5, 0, 0, NULL});

  addr(P_WIDE, (Item){"Widescreen", IT_CHOICE, &s->widescreen, 0, WS_MODES - 1, 1, kWs, 0,
                     "Renders extra level and enemies to the sides"});
  addr(P_WIDE, (Item){"  Extend BG1", IT_BOOL, &s->wsBg[0], 0, 1, 1, kOnOff, 0, NULL});
  addr(P_WIDE, (Item){"  Extend BG2", IT_BOOL, &s->wsBg[1], 0, 1, 1, kOnOff, 0, NULL});
  addr(P_WIDE, (Item){"  Extend BG3", IT_BOOL, &s->wsBg[2], 0, 1, 1, kOnOff, 0, "HUD + lighting layer: keep on in Alien 3"});
  addr(P_WIDE, (Item){"  Extend BG4", IT_BOOL, &s->wsBg[3], 0, 1, 1, kOnOff, 0, NULL});
  addr(P_WIDE, (Item){"  Extend sprites", IT_BOOL, &s->wsObj, 0, 1, 1, kOnOff, 0, NULL});
  addr(P_WIDE, (Item){"Edge darkening", IT_CHOICE, &s->lightOverlay, 0, 2, 1, kOverlay, 0,
                     "Game's lighting vignette. Stretch keeps it at the real screen edges"});
  addr(P_WIDE, (Item){"Remove sprite limit", IT_BOOL, &s->noSpriteLimit, 0, 1, 1, kOnOff, 0,
                     "No more sprite flicker / dropout"});
  addr(P_WIDE, (Item){"CPU speed", IT_CHOICE, &s->cpuFast, 0, 1, 1, kCpu, 0, "Fast reduces in-game slowdown"});

  add(P_AUDIO, (Item){"Audio", IT_BOOL, &s->audio, 0, 1, 1, kOnOff, 0, NULL});
  add(P_AUDIO, (Item){"Volume", IT_INT, &s->volume, 0, 100, 5, 0, 0, NULL});
  addr(P_AUDIO, (Item){"Fast music loading", IT_BOOL, &s->fastMusicLoad, 0, 1, 1, kOnOff, 0,
                      "Shorter silence while the game loads new music"});

  for (int b = 0; b < SNES_BUTTONS; b++) {
    add(P_KEYS, (Item){g_snesButtonNames[b], IT_KEY, &s->key[b], 0, 0, 0, 0, b,
                       "Enter: rebind primary, Del: clear. Right: secondary"});
    add(P_PAD, (Item){g_snesButtonNames[b], IT_PAD, &s->pad[b], 0, 0, 0, 0, b, "Enter / A: rebind, Del: clear"});
  }
  add(P_PAD, (Item){"Stick deadzone", IT_INT, &s->stickDeadzone, 0, 100, 5, 0, 0, NULL});
  for (int h = 0; h < HK_COUNT; h++)
    add(P_HOTKEYS, (Item){g_hotkeyNames[h], IT_HOTKEY, &s->hotkey[h], 0, 0, 0, 0, h,
                          "F2 / Esc always open the menu. Gamepad: L3+R3 or Guide"});
  add(P_EXTRAS, (Item){"View box", IT_ACTION, 0, 0, 0, 0, 0, MA_VIEW_BOX, "Turn it around, zoom in on the artwork"});
  add(P_EXTRAS, (Item){"View cartridge", IT_ACTION, 0, 0, 0, 0, 0, MA_VIEW_CART, "The Game Pak, in 3D"});
  add(P_EXTRAS, (Item){"View manual", IT_ACTION, 0, 0, 0, 0, 0, MA_VIEW_MANUAL, "Leaf through the instruction booklet"});
  for (int p = 1; p < P_CONFIRM; p++) add(p, (Item){"Back", IT_BACK, 0, 0, 0, 0, 0, 0, NULL});
}

// ------------------------------------------------------------------ state
static bool s_open;
static int s_page, s_sel[P_COUNT], s_scroll[P_COUNT];
static int s_stack[8], s_depth;
static int s_action;
static int s_capture;        // 0 none, else item type being captured
static int s_captureSecond;  // keyboard: capturing the secondary key
static char s_toast[128];
static uint32_t s_toastUntil;
static char s_status[160];
static bool s_resumeChanged;  // a "*" setting changed while the menu was open

bool menu_is_open(void) { return s_open; }
bool menu_is_menu_key(SDL_Scancode sc) {
  return sc == SDL_SCANCODE_F2 || sc == SDL_SCANCODE_ESCAPE || (g_set.hotkey[HK_MENU] >= 0 && sc == g_set.hotkey[HK_MENU]);
}
void menu_open(void) { build(); s_toast[0] = 0; s_open = true; s_page = P_MAIN; s_depth = 0; s_capture = 0; s_openCount++; }
void menu_open_extras(void) {
  menu_open();
  s_stack[s_depth++] = P_MAIN;
  s_page = P_EXTRAS;
}
void menu_toast(const char* fmt, ...);
void menu_close(void) {
  s_open = false; s_capture = 0; s_action = MA_CLOSED;
  if (s_resumeChanged) { s_resumeChanged = false; menu_toast("Settings applied"); }
}
int menu_take_action(void) { int a = s_action; s_action = MA_NONE; return a; }

void menu_toast(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(s_toast, sizeof(s_toast), fmt, ap);
  va_end(ap);
  s_toastUntil = SDL_GetTicks() + 2000;
}
void menu_notice(Uint32 ms, const char* text) {
  snprintf(s_toast, sizeof(s_toast), "%s", text);
  s_toastUntil = SDL_GetTicks() + ms;
}
void menu_set_status(const char* t) { snprintf(s_status, sizeof(s_status), "%s", t ? t : ""); }

static void change(Item* it, int dir) {
  if (!it->val) return;
  int step = it->step ? it->step : 1;
  int v = *it->val + dir * step;
  if (it->type == IT_INT) { if (v < it->lo) v = it->lo; if (v > it->hi) v = it->hi; }
  else { if (v < it->lo) v = it->hi; if (v > it->hi) v = it->lo; }
  if (*it->val != v && it->onResume) s_resumeChanged = true;
  *it->val = v;
}

static void activate(Item* it) {
  switch (it->type) {
    case IT_PAGE:
      if (s_depth < 8) s_stack[s_depth++] = s_page;
      s_page = it->arg;
      break;
    case IT_BACK:
      s_page = s_depth ? s_stack[--s_depth] : P_MAIN;
      break;
    case IT_CONFIRM:
      // ask first: "Yes, restart game" / "Cancel", with Cancel selected
      s_items[P_CONFIRM][0].arg = it->arg;
      s_items[P_CONFIRM][0].label = it->arg == MA_QUIT ? "Yes, close the game" : "Yes, restart the game";
      s_items[P_CONFIRM][0].help = s_items[P_CONFIRM][1].help = it->help;
      s_sel[P_CONFIRM] = 1;
      if (s_depth < 8) s_stack[s_depth++] = s_page;
      s_page = P_CONFIRM;
      break;
    case IT_ACTION:
      s_action = it->arg;
      if (it->arg == MA_CLOSED) menu_close();
      else if (it->arg != MA_QUIT) s_open = false;
      break;
    case IT_BOOL: case IT_CHOICE: change(it, +1); break;
    case IT_KEY: case IT_PAD: case IT_HOTKEY: s_capture = it->type; s_captureSecond = 0; break;
    default: break;
  }
}

static void nav(int dy, int dx, bool ok, bool back, bool del) {
  int n = s_count[s_page];
  int* sel = &s_sel[s_page];
  Item* it = &s_items[s_page][*sel];
  if (dy) { *sel = (*sel + dy + n) % n; sound(MENU_SND_MOVE); }
  if (dx) {
    if (it->type == IT_KEY && dx > 0) { s_capture = IT_KEY; s_captureSecond = 1; sound(MENU_SND_SELECT); }
    else if (it->val) {
      int before = *it->val;
      change(it, dx);
      if (*it->val != before) sound(MENU_SND_MOVE);
    }
  }
  if (del && it->val && (it->type == IT_KEY || it->type == IT_PAD || it->type == IT_HOTKEY)) {
    *it->val = -1;
    if (it->type == IT_KEY) g_set.key2[it->arg] = -1;
    sound(MENU_SND_MOVE);
  }
  if (ok) {
    // closing the menu stays silent: the game's own sound takes over at once
    bool closes = it->type == IT_ACTION && it->arg != MA_QUIT && it->arg < MA_VIEW_BOX;
    if (!closes) sound(it->type == IT_BOOL || it->type == IT_CHOICE ? MENU_SND_MOVE : MENU_SND_SELECT);
    activate(it);
  }
  if (back) {
    if (s_page == P_MAIN) menu_close();
    else { s_page = s_depth ? s_stack[--s_depth] : P_MAIN; sound(MENU_SND_MOVE); }
  }
}

void menu_handle_event(const SDL_Event* e) {
  if (!s_open) return;
  Item* it = &s_items[s_page][s_sel[s_page]];
  if (s_capture) {
    if (e->type == SDL_KEYDOWN && !e->key.repeat) {
      SDL_Scancode sc = e->key.keysym.scancode;
      if (sc == SDL_SCANCODE_ESCAPE && s_capture != IT_HOTKEY) { s_capture = 0; return; }
      if (s_capture == IT_KEY) {
        if (s_captureSecond) g_set.key2[it->arg] = sc; else *it->val = sc;
        s_capture = 0;
      } else if (s_capture == IT_HOTKEY) {
        *it->val = sc;
        s_capture = 0;
      } else if (sc == SDL_SCANCODE_ESCAPE) {
        s_capture = 0;
      }
    } else if (e->type == SDL_CONTROLLERBUTTONDOWN && s_capture == IT_PAD) {
      *it->val = e->cbutton.button;
      s_capture = 0;
    }
    return;
  }
  if (e->type == SDL_KEYDOWN) {
    SDL_Scancode sc = e->key.keysym.scancode;
    if (sc != SDL_SCANCODE_ESCAPE && menu_is_menu_key(sc)) { if (!e->key.repeat) menu_close(); return; }
    switch (sc) {
      case SDL_SCANCODE_UP: nav(-1, 0, false, false, false); break;
      case SDL_SCANCODE_DOWN: nav(1, 0, false, false, false); break;
      case SDL_SCANCODE_LEFT: nav(0, -1, false, false, false); break;
      case SDL_SCANCODE_RIGHT: nav(0, 1, false, false, false); break;
      case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: nav(0, 0, true, false, false); break;
      case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: nav(0, 0, false, true, false); break;
      case SDL_SCANCODE_DELETE: nav(0, 0, false, false, true); break;
      default: break;
    }
  } else if (e->type == SDL_CONTROLLERBUTTONDOWN) {
    switch (e->cbutton.button) {
      case SDL_CONTROLLER_BUTTON_DPAD_UP: nav(-1, 0, false, false, false); break;
      case SDL_CONTROLLER_BUTTON_DPAD_DOWN: nav(1, 0, false, false, false); break;
      case SDL_CONTROLLER_BUTTON_DPAD_LEFT: nav(0, -1, false, false, false); break;
      case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: nav(0, 1, false, false, false); break;
      case SDL_CONTROLLER_BUTTON_A: nav(0, 0, true, false, false); break;
      case SDL_CONTROLLER_BUTTON_B: nav(0, 0, false, true, false); break;
      case SDL_CONTROLLER_BUTTON_X: nav(0, 0, false, false, true); break;
      case SDL_CONTROLLER_BUTTON_GUIDE: case SDL_CONTROLLER_BUTTON_START: menu_close(); break;
      default: break;
    }
  }
}

static void value_text(Item* it, char* buf, int n) {
  buf[0] = 0;
  switch (it->type) {
    case IT_BOOL: case IT_CHOICE: snprintf(buf, n, "%s", it->names[*it->val]); break;
    case IT_INT: snprintf(buf, n, "%d", *it->val); break;
    case IT_PAGE: case IT_CONFIRM: snprintf(buf, n, ">"); break;
    case IT_KEY: {
      const char* a = *it->val >= 0 ? SDL_GetScancodeName(*it->val) : "-";
      const char* b = g_set.key2[it->arg] >= 0 ? SDL_GetScancodeName(g_set.key2[it->arg]) : "-";
      snprintf(buf, n, "%s  /  %s", a, b);
      break;
    }
    case IT_HOTKEY: snprintf(buf, n, "%s", *it->val >= 0 ? SDL_GetScancodeName(*it->val) : "-"); break;
    case IT_PAD: {
      const char* p = *it->val >= 0 ? SDL_GameControllerGetStringForButton(*it->val) : NULL;
      snprintf(buf, n, "%s", p ? p : "-");
      break;
    }
    default: break;
  }
}

const uint32_t* menu_render(int* w, int* h) {
  bool toast = s_toast[0] && SDL_GetTicks() < s_toastUntil;
  if (!s_open && !toast && !s_status[0]) return NULL;
  memset(s_canvas, 0, sizeof(s_canvas));
  if (s_open) {
    const uint32_t panel = rgba(8, 10, 12, 215), hi = rgba(40, 120, 70, 235);
    const uint32_t white = rgba(230, 235, 230, 255), dim = rgba(140, 150, 140, 255), accent = rgba(120, 230, 140, 255);
    int px = 16, py = 22, pw = CW - 32, ph = CH - 44;
    fill(px, py, pw, ph, panel);
    fill(px, py, pw, 1, accent);
    fill(px, py + ph - 1, pw, 1, accent);
    text(px + 10, py + 8, accent, kPageTitle[s_page]);
    int n = s_count[s_page], sel = s_sel[s_page];
    const int rows = 16, lh = 11;
    int* scroll = &s_scroll[s_page];
    if (sel < *scroll) *scroll = sel;
    if (sel >= *scroll + rows) *scroll = sel - rows + 1;
    for (int r = 0; r < rows && *scroll + r < n; r++) {
      int i = *scroll + r;
      Item* it = &s_items[s_page][i];
      int y = py + 24 + r * lh;
      if (i == sel) fill(px + 4, y - 2, pw - 8, lh, hi);
      int lx = text(px + 10, y, i == sel ? white : dim, it->label);
      if (it->onResume) text(lx + 3, y, accent, "*");
      char v[96];
      value_text(it, v, sizeof(v));
      if (i == sel && s_capture) snprintf(v, sizeof(v), "%s", s_capture == IT_PAD ? "press a button..." : "press a key...");
      if (it->type == IT_INT) {
        int bw = 80, bx = px + pw - 10 - bw - 30;
        fill(bx, y + 2, bw, 3, rgba(60, 70, 60, 255));
        fill(bx, y + 2, bw * (*it->val - it->lo) / (it->hi - it->lo ? it->hi - it->lo : 1), 3, accent);
      }
      text(px + pw - 10 - text_w(v), y, i == sel ? white : dim, v);
    }
    const char* help = s_items[s_page][sel].help;
    if (help) text(px + 10, py + ph - 12, dim, help);
    for (int i = 0; i < n; i++)
      if (s_items[s_page][i].onResume) {
        text(px + 10, py + ph - 24, accent, "* Takes effect when the menu is closed (game paused)");
        break;
      }
  }
  if (toast) {
    // a dark bar with a gold top edge (the same notice as the Pilotwings port)
    int tw = text_w(s_toast) + 12;
    fill((CW - tw) / 2, CH - 24, tw, 12, rgba(6, 10, 28, 220));
    fill((CW - tw) / 2, CH - 24, tw, 1, rgba(232, 176, 48, 255));
    text((CW - tw) / 2 + 6, CH - 22, rgba(248, 248, 248, 255), s_toast);
  }
  if (s_status[0] && !s_open) text(4, 4, rgba(200, 255, 200, 255), s_status);
  *w = CW;
  *h = CH;
  return s_canvas;
}

// ------------------------------------------------------------------ 3D viewer text
static void frame_box(int x, int y, int w, int h, uint32_t bg, uint32_t edge) {
  fill(x, y, w, h, bg);
  fill(x, y, w, 1, edge);
  fill(x, y + h - 1, w, 1, edge);
  fill(x, y, 1, h, edge);
  fill(x + w - 1, y, 1, h, edge);
}

// same layout as the menu: the game's green letters on dark panels with a green edge
const uint32_t* menu_render_viewer_hud(int winW, int winH, const ViewerHud* v, int* w, int* h, int btn[4]) {
  int cw = winH > 0 ? (int)((double)CH * winW / winH + 0.5) : CW;
  if (cw < CW) cw = CW;            // narrower windows: the canvas is fitted with bars
  if (cw > HUD_MAXW) cw = HUD_MAXW;
  s_cv = s_hudCanvas;
  s_cw = cw;
  memset(s_hudCanvas, 0, (size_t)cw * CH * 4);
  const uint32_t green = rgba(120, 230, 120, 255), edge = rgba(40, 160, 80, 255);
  const uint32_t white = rgba(235, 240, 235, 255), dim = rgba(170, 190, 175, 255);
  const uint32_t panel = rgba(8, 14, 10, 215), hi = rgba(40, 120, 70, 235);
  // title (2x) and the line under it
  int tw = text_w_scaled(v->title, 2);
  text_scaled((cw - tw) / 2, 8, green, v->title, 2);
  if (v->sub && v->sub[0]) text((cw - text_w(v->sub)) / 2, 28, white, v->sub);
  if (v->loading) {
    const char* l = "Loading...";
    text((cw - text_w(l)) / 2, CH / 2 - 4, white, l);
  }
  // the Controls button at the bottom
  const char* bl = "Controls";
  int bw = text_w(bl) + 16, bh = 14, bx = (cw - bw) / 2, by = CH - 20;
  frame_box(bx, by, bw, bh, v->hover ? hi : panel, edge);
  text(bx + 8, by + 3, v->hover ? white : dim, bl);
  btn[0] = bx; btn[1] = by; btn[2] = bw; btn[3] = bh;
  if (v->hint && !v->loading) text((cw - text_w(v->hint)) / 2, by - 14, white, v->hint);
  // the table of controls, above the button
  if (v->ctlOpen && v->nrows > 0) {
    int colw[4] = {0}, gap = 12, lh = 11;
    for (int r = 0; r < v->nrows; r++)
      for (int c = 0; c < 4; c++)
        if (v->rows[r][c] && text_w(v->rows[r][c]) > colw[c]) colw[c] = text_w(v->rows[r][c]);
    int tbw = colw[0] + colw[1] + colw[2] + colw[3] + 3 * gap + 16;
    int tbh = v->nrows * lh + 10;
    int tx = (cw - tbw) / 2, ty = by - 6 - tbh;
    frame_box(tx, ty, tbw, tbh, panel, edge);
    for (int r = 0; r < v->nrows; r++) {
      int x = tx + 8, y = ty + 6 + r * lh;
      if (r == 1) fill(tx + 6, y - 2, tbw - 12, 1, rgba(40, 160, 80, 140));
      for (int c = 0; c < 4; c++) {
        const char* t = v->rows[r][c];
        if (t && t[0]) text(x, y, r == 0 || c == 0 ? green : white, t);
        x += colw[c] + gap;
      }
    }
  }
  s_cv = s_canvas;
  s_cw = CW;
  *w = cw;
  *h = CH;
  return s_hudCanvas;
}
