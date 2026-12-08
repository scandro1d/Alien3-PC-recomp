// Alien 3 Recomp - frontend: window, frame pacing, audio, input, menu, save states.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <SDL.h>
#include "rt.h"
#include "recomp_rt.h"
#include "config.h"
#include "video.h"
#include "menu.h"
#include "input_map.h"
#include "viewer.h"
#include "snes/ppu.h"
#include "snes/apu.h"
#include "snes/spc.h"
#include "snes/dsp.h"
#include "snes/statehandler.h"

static const double kFrameRate = 60.0988;  // NTSC SNES
static char s_base[1024];
static SDL_Window* s_win;
static SDL_AudioDeviceID s_audio;

static void path_join(char* out, size_t n, const char* name) { snprintf(out, n, "%s%s", s_base, name); }

// ------------------------------------------------------------------ SHA-1 (ROM check)
typedef struct { uint32_t h[5]; uint64_t len; uint8_t buf[64]; int n; } Sha1;
static uint32_t rol(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
static void sha1_block(Sha1* s, const uint8_t* p) {
  uint32_t w[80];
  for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
  for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
  for (int i = 0; i < 80; i++) {
    uint32_t f, k;
    if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
    else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
    else { f = b ^ c ^ d; k = 0xCA62C1D6; }
    uint32_t t = rol(a, 5) + f + e + k + w[i];
    e = d; d = c; c = rol(b, 30); b = a; a = t;
  }
  s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha1_hex(const uint8_t* data, size_t len, char out[41]) {
  Sha1 s = {{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}, 0, {0}, 0};
  size_t i = 0;
  for (; i + 64 <= len; i += 64) sha1_block(&s, data + i);
  uint8_t tail[128] = {0};
  size_t rem = len - i;
  memcpy(tail, data + i, rem);
  tail[rem] = 0x80;
  size_t tl = rem + 1 + 8 <= 64 ? 64 : 128;
  uint64_t bits = (uint64_t)len * 8;
  for (int k = 0; k < 8; k++) tail[tl - 1 - k] = (uint8_t)(bits >> (8 * k));
  sha1_block(&s, tail);
  if (tl == 128) sha1_block(&s, tail + 64);
  for (int k = 0; k < 5; k++) sprintf(out + k * 8, "%08x", s.h[k]);
}

// ------------------------------------------------------------------ ROM loading
static uint8_t* read_file(const char* path, int* size) {
  FILE* f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t* d = malloc(n > 0 ? n : 1);
  if (fread(d, 1, n, f) != (size_t)n) { free(d); fclose(f); return NULL; }
  fclose(f);
  *size = (int)n;
  return d;
}

static bool pick_rom(char* out, int n) {
  OPENFILENAMEA ofn;
  memset(&ofn, 0, sizeof(ofn));
  out[0] = 0;
  ofn.lStructSize = sizeof(ofn);
  ofn.lpstrFilter = "SNES ROM (*.sfc;*.smc)\0*.sfc;*.smc\0All files\0*.*\0";
  ofn.lpstrFile = out;
  ofn.nMaxFile = n;
  ofn.lpstrTitle = "Select your Alien 3 (USA) SNES ROM";
  ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  return GetOpenFileNameA(&ofn) != 0;
}

static uint8_t* load_rom(int argc, char** argv, int* size) {
  const char* cands[4];
  int nc = 0;
  char def1[1100], def2[1100];
  if (argc > 1 && strncmp(argv[1], "--", 2) != 0) cands[nc++] = argv[1];
  if (g_set.romPath[0]) cands[nc++] = g_set.romPath;
  path_join(def1, sizeof(def1), "Alien 3 (USA).sfc");
  path_join(def2, sizeof(def2), "alien3.sfc");
  cands[nc++] = def1;
  cands[nc++] = def2;
  for (int attempt = 0; attempt < 2; attempt++) {
    for (int i = 0; i < nc; i++) {
      uint8_t* d = read_file(cands[i], size);
      if (!d) continue;
      uint8_t* p = d;
      int n = *size;
      if (n % 0x8000 == 512) { p += 512; n -= 512; }
      char hex[41];
      sha1_hex(p, n, hex);
      if (strcmp(hex, g_recomp_rom_sha1) != 0) {
        char msg[1400];
        snprintf(msg, sizeof(msg), "%s\nis not the ROM this build was made from.\n\nExpected SHA-1 %s\nGot %s",
                 cands[i], g_recomp_rom_sha1, hex);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Alien 3 Recomp", msg, NULL);
        free(d);
        continue;
      }
      if (cands[i] != g_set.romPath) snprintf(g_set.romPath, sizeof(g_set.romPath), "%s", cands[i]);
      if (p != d) { memmove(d, p, n); *size = n; }
      return d;
    }
    static char picked[1024];
    if (!pick_rom(picked, sizeof(picked))) return NULL;
    cands[0] = picked;
    nc = 1;
  }
  return NULL;
}

// ------------------------------------------------------------------ helpers
static bool s_testNoMargin;  // test: keep the original object / streaming ranges
static bool s_testNoObjMargin, s_testNoStreamMargin;  // test: disable just one of them

// Fast music loading: Alien 3 sends each song to the sound CPU byte by byte, and the sound
// CPU's receive loop (around $0790 in its RAM) sets the pace, which leaves 2-3 s of silence
// (e.g. on the Get Ready screen). While the sound CPU sits in that loop with every voice
// silent, run it 8x faster so the transfer finishes sooner.
static int apu_speed(Snes* s) {
  if (!g_set.fastMusicLoad) return 1;
  Apu* ap = s->apu;
  if (ap->spc->pc < 0x0780 || ap->spc->pc >= 0x07b0) return 1;
  for (int c = 0; c < 8; c++)
    if (ap->dsp->channel[c].gain) return 1;
  return 8;
}

static void apply_enhancements(void) {
  g_snesApuSpeedHook = apu_speed;
  g_ppuEnh.ext = video_ext_for_mode(g_set.widescreen, g_set.aspect);
  // keep the game's tile streaming ahead of the wider view (tilemap is 512 px: max 96 per side)
  g_wsMargin = (g_ppuEnh.ext + 7) & ~7;
  if (g_wsMargin > 96) g_wsMargin = 96;
  g_wsObjMargin = (g_ppuEnh.ext + 7) & ~7;
  if (s_testNoMargin) g_wsMargin = g_wsObjMargin = 0;
  if (s_testNoObjMargin) g_wsObjMargin = 0;
  if (s_testNoStreamMargin) g_wsMargin = 0;
  for (int i = 0; i < 4; i++) g_ppuEnh.extBg[i] = g_set.wsBg[i] != 0;
  g_ppuEnh.extObj = g_set.wsObj != 0;
  g_ppuEnh.noSpriteLimit = g_set.noSpriteLimit != 0;
  g_ppuEnh.overlay = g_set.lightOverlay;
  g_cpuMasterPerCycle = g_set.cpuFast ? 3 : 6;
}

static void save_state(void) {
  char p[1100];
  path_join(p, sizeof(p), "alien3.state");
  uint8_t* d;
  int n = rt_save_state(&d);
  FILE* f = fopen(p, "wb");
  if (f) { fwrite(d, 1, n, f); fclose(f); menu_toast("State saved"); }
  else menu_toast("Could not write save state");
  free(d);
}

static void load_state(void) {
  char p[1100];
  path_join(p, sizeof(p), "alien3.state");
  int n;
  uint8_t* d = read_file(p, &n);
  if (!d) { menu_toast("No save state yet (F5 saves)"); return; }
  menu_toast(rt_load_state(d, n) ? "State loaded" : "Save state is from another version");
  free(d);
}

static void screenshot(int ext, int h) {
  char dir[1100], p[1200];
  path_join(dir, sizeof(dir), "screenshots");
  CreateDirectoryA(dir, NULL);
  time_t t = time(NULL);
  struct tm* tm = localtime(&t);
  snprintf(p, sizeof(p), "%s\\alien3_%04d%02d%02d_%02d%02d%02d.bmp", dir, tm->tm_year + 1900, tm->tm_mon + 1,
           tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec);
  SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(g_ppuFb + (PPU_MAX_EXT - ext), 256 + 2 * ext, h, 32,
                                                       PPU_FB_W * 4, SDL_PIXELFORMAT_XRGB8888);
  if (s && SDL_SaveBMP(s, p) == 0) menu_toast("Screenshot saved");
  if (s) SDL_FreeSurface(s);
}

static void window_size_for_scale(int scale, int* w, int* h) {
  int ext = video_ext_for_mode(g_set.widescreen, g_set.aspect);
  double par = g_set.aspect == ASPECT_4_3 ? 8.0 / 7.0 : 1.0;
  *h = 224 * scale;
  *w = (int)((256 + 2 * ext) * par * scale + 0.5);
}

static int display_refresh(void) {
  SDL_DisplayMode m;
  int idx = SDL_GetWindowDisplayIndex(s_win);
  if (SDL_GetCurrentDisplayMode(idx < 0 ? 0 : idx, &m) == 0 && m.refresh_rate > 0) return m.refresh_rate;
  return 60;
}

// ------------------------------------------------------------------ one emulated frame
static int16_t s_samples[2048 * 2];
static int s_lastExt, s_lastH = 224;

// ---------------------------------------------------------------- menu sound effects
// The menu pauses the game, so its sounds come from two scratch copies of the sound chip, both
// started from a snapshot taken when the menu opened. One of them also gets the game's own
// sound command (as 1F8008 sends it); the difference of their outputs is the sound effect alone,
// because the paused music plays identically in both and cancels out. Nothing changes in the
// game's real sound chip. Each sound is rendered once per menu opening.
#define SFX_FRAMES 40  // longest sound kept: 40 frames of 800 samples (0.67 s at 48 kHz)
static uint8_t* s_apuSnap;
static int s_apuSnapSize, s_apuSnapGen = -1;
static Apu* s_sfxApu[2];
static int16_t* s_sfxCache[256];
static int s_sfxLen[256];  // in stereo sample pairs

static void sfx_join(void);

static void sfx_take_snapshot(void) {
  sfx_join();  // a background render may still be using the cache
  StateHandler* sh = sh_init(true, NULL, 0);
  apu_handleState(g_snes->apu, sh);
  free(s_apuSnap);
  s_apuSnap = malloc(sh->offset);
  memcpy(s_apuSnap, sh->data, sh->offset);
  s_apuSnapSize = sh->offset;
  sh_free(sh);
  for (int i = 0; i < 256; i++) { free(s_sfxCache[i]); s_sfxCache[i] = NULL; s_sfxLen[i] = 0; }
}

// loads the sound-chip snapshot taken when the menu opened into a scratch APU
static void sfx_load(Apu* a) {
  StateHandler* sh = sh_init(false, s_apuSnap, s_apuSnapSize);
  apu_handleState(a, sh);
  sh_free(sh);
}

// sends one sound-driver command the way the game's JSL 1F8008 does: the command in port 0
// and the next non-zero counter in port 3
static void sfx_command(Apu* a, uint8_t cmd) {
  uint8_t counter = (uint8_t)(a->outPorts[3] + 1);
  if (!counter) counter = 1;
  a->inPorts[0] = cmd;
  a->inPorts[3] = counter;
}

// voices whose DSP registers (volume, pitch, sample, envelope) differ between the two scratch
// APUs. The DSP's internal states are not compared: handling a command delays the music driver
// by a few cycles, which can shift a music note by one DSP sample in that copy.
static uint8_t sfx_voice_diff(const Dsp* a, const Dsp* b) {
  uint8_t m = 0;
  for (int ch = 0; ch < 8; ch++)
    if (memcmp(&a->ram[ch << 4], &b->ram[ch << 4], 8)) m |= 1 << ch;
  return m;
}

// renders one sound effect without the music playing around it. Two scratch copies of the
// sound chip start from the snapshot taken when the menu opened; only one gets the effect
// command. The voices the driver then sets up differently are the ones the effect took over, so the
// effect is rendered again with only those voices heard (frame by frame) and no echo.
static int sfx_render(int id, const int16_t** out) {
  id &= 0xff;
  if (!s_sfxCache[id]) {
    static int16_t scratch[800 * 2];
    uint8_t mask[SFX_FRAMES];
    for (int k = 0; k < 2; k++)
      if (!s_sfxApu[k]) s_sfxApu[k] = apu_init(g_snes);
    Apu* a = s_sfxApu[0];
    Apu* b = s_sfxApu[1];
    sfx_load(a);
    sfx_load(b);
    sfx_command(a, (uint8_t)id);
    for (int f = 0; f < SFX_FRAMES; f++) {
      mask[f] = sfx_voice_diff(a->dsp, b->dsp);
      apu_runCycles(a, 534 * 32);
      apu_runCycles(b, 534 * 32);
      dsp_getSamples(a->dsp, scratch, 800);
      dsp_getSamples(b->dsp, scratch, 800);
      mask[f] |= sfx_voice_diff(a->dsp, b->dsp);
    }
    sfx_load(a);
    sfx_command(a, (uint8_t)id);
    a->dsp->noEcho = true;
    int16_t* buf = calloc(SFX_FRAMES * 800 * 2, sizeof(int16_t));
    int last = 0;
    for (int f = 0; f < SFX_FRAMES; f++) {
      a->dsp->voiceMask = mask[f];
      apu_runCycles(a, 534 * 32);
      dsp_getSamples(a->dsp, buf + f * 1600, 800);
      for (int i = 0; i < 1600; i++) {
        int v = buf[f * 1600 + i];
        if (v > 24 || v < -24) last = f * 1600 + i + 1;
      }
    }
    a->dsp->voiceMask = 0xff;
    a->dsp->noEcho = false;
    int n = (last + 1) / 2;
    // a sound cut at the end of the window fades out over 10 ms instead of clicking
    if (n > SFX_FRAMES * 800 - 480)
      for (int i = 0; i < 480; i++) {
        int j = n - 480 + i;
        buf[j * 2] = (int16_t)(buf[j * 2] * (480 - i) / 480);
        buf[j * 2 + 1] = (int16_t)(buf[j * 2 + 1] * (480 - i) / 480);
      }
    s_sfxCache[id] = buf;
    s_sfxLen[id] = n;
  }
  *out = s_sfxCache[id];
  return s_sfxLen[id];
}

static FILE* s_menuSndLog;  // test mode (--menu): logs each menu sound

// Menu sounds are rendered once and kept: isolated from the music (one voice, no echo) the
// effect sounds the same whenever it is rendered. It can only be rendered once the game's sound
// driver is running (not during the intro logos or a music upload), so while the game runs it
// is tried in the background every two seconds until it succeeds; the menu then has it ready.
static int16_t* s_menuSnd[256];
static int s_menuSndLen[256];
static SDL_Thread* s_sfxThread;
static SDL_atomic_t s_sfxDone;

static int sfx_thread(void* unused) {
  (void)unused;
  const int16_t* d;
  sfx_render(MENU_SND_MOVE, &d);
  SDL_AtomicSet(&s_sfxDone, 1);
  return 0;
}

// moves a successful render out of the per-snapshot cache into the permanent one
static void sfx_keep(int id) {
  if (!s_menuSnd[id] && s_sfxLen[id] > 0) {
    s_menuSnd[id] = s_sfxCache[id];
    s_menuSndLen[id] = s_sfxLen[id];
    s_sfxCache[id] = NULL;
    s_sfxLen[id] = 0;
  }
}

// the rendered menu sound is kept in menusound.bin next to the exe, so later starts have it
// before the game's sound driver is running (during the intro logos)
static const char kSndMagic[8] = "A3SND01";

static void sfx_save(int id) {
  char p[1100];
  path_join(p, sizeof(p), "menusound.bin");
  FILE* f = fopen(p, "wb");
  if (!f) return;
  int32_t n = s_menuSndLen[id];
  fwrite(kSndMagic, 1, 8, f);
  fwrite(&n, 4, 1, f);
  fwrite(s_menuSnd[id], 4, (size_t)n, f);
  fclose(f);
}

static void sfx_load_saved(void) {
  char p[1100], magic[8];
  path_join(p, sizeof(p), "menusound.bin");
  FILE* f = fopen(p, "rb");
  if (!f) return;
  int32_t n = 0;
  if (fread(magic, 1, 8, f) == 8 && !memcmp(magic, kSndMagic, 8) && fread(&n, 4, 1, f) == 1 &&
      n > 0 && n <= SFX_FRAMES * 800) {
    int16_t* d = malloc((size_t)n * 4);
    if (fread(d, 4, (size_t)n, f) == (size_t)n) {
      s_menuSnd[MENU_SND_MOVE] = d;
      s_menuSndLen[MENU_SND_MOVE] = n;
    } else free(d);
  }
  fclose(f);
}

static void sfx_join(void) {
  if (!s_sfxThread) return;
  SDL_WaitThread(s_sfxThread, NULL);
  s_sfxThread = NULL;
  sfx_keep(MENU_SND_MOVE);
  if (s_menuSnd[MENU_SND_MOVE]) sfx_save(MENU_SND_MOVE);
}

// called once per game frame on the main thread
static void sfx_prepare(void) {
  static int tick;
  if (s_menuSnd[MENU_SND_MOVE]) return;
  if (s_sfxThread) {
    if (SDL_AtomicGet(&s_sfxDone)) sfx_join();
    return;
  }
  if (++tick % 120) return;
  sfx_take_snapshot();  // the snapshot is copied here, so the thread never touches the live APU
  SDL_AtomicSet(&s_sfxDone, 0);
  s_sfxThread = SDL_CreateThread(sfx_thread, "menu sound", NULL);
}

static void menu_sound(int id) {
  id &= 0xff;
  if ((!s_audio && !s_menuSndLog) || !g_set.audio) return;
  if (!s_menuSnd[id]) {
    sfx_join();
    if (!s_menuSnd[id] && s_apuSnapGen != menu_open_count()) {
      // not prepared yet: try from the sound chip as it is now (once per menu opening)
      sfx_take_snapshot();
      s_apuSnapGen = menu_open_count();
      const int16_t* d;
      sfx_render(id, &d);
      sfx_keep(id);
      if (s_menuSnd[id] && id == MENU_SND_MOVE) sfx_save(id);
    }
  }
  int n = s_menuSndLen[id];
  if (s_menuSndLog) fprintf(s_menuSndLog, "menu sound %02X: %.2f s\n", id, n / 48000.0);
  if (n <= 0 || !s_audio) return;
  const int16_t* d = s_menuSnd[id];
  static int16_t tmp[SFX_FRAMES * 800 * 2];
  for (int i = 0; i < n * 2; i++) tmp[i] = (int16_t)(d[i] * g_set.volume / 100);
  SDL_ClearQueuedAudio(s_audio);  // a new sound replaces the one still playing
  SDL_QueueAudio(s_audio, tmp, n * 4);
}

static void run_game_frame(bool withAudio) {
  // leftover menu sound would delay the game's audio by its length: drop it on resume
  static int seenOpen;
  if (seenOpen != menu_open_count() && !menu_is_open()) {
    seenOpen = menu_open_count();
    if (s_audio) SDL_ClearQueuedAudio(s_audio);
  }
  sfx_prepare();
  apply_enhancements();
  uint16_t btn = menu_is_open() ? 0 : pad_snes_buttons();
  for (int b = 0; b < SNES_BUTTONS; b++) snes_setButtonState(g_snes, 1, b, (btn >> b) & 1);
  rt_run_frame();

  if (s_audio) {
    int queued = (int)(SDL_GetQueuedAudioSize(s_audio) / 4);
    const int target = 48000 * 45 / 1000;  // ~45 ms
    double adj = (double)(target - queued) / target * 0.005;
    if (adj > 0.005) adj = 0.005;
    if (adj < -0.005) adj = -0.005;
    int n = (int)(48000.0 / kFrameRate * (1.0 + adj) + 0.5);
    snes_setSamples(g_snes, s_samples, n);
    if (withAudio && g_set.audio && queued < target * 4) {
      int vol = g_set.volume;
      for (int i = 0; i < n * 2; i++) s_samples[i] = (int16_t)(s_samples[i] * vol / 100);
      SDL_QueueAudio(s_audio, s_samples, n * 4);
    }
  }
  s_lastExt = g_ppuEnh.ext;
  s_lastH = g_snes->ppu->frameOverscan ? 239 : 224;
  video_upload_frame(g_ppuFb, PPU_FB_W, PPU_MAX_EXT - s_lastExt, 256 + 2 * s_lastExt, s_lastH);
}

// Headless test run (no window): Alien3.exe --test --frames=N --dump=f1,f2 --press=START@100+5,B@300+2
// --ws=MODE --nosprlimit --out=prefix. Writes <prefix>_<frame>.bmp and <prefix>_log.txt.
static FILE* s_trace;
static int s_traceFrame, s_traceFrom = 1 << 30, s_traceTo = -1;
static FILE* s_delLog;
// --watchdel: log every object deletion (80B767 clears the type at $1612,X) with its
// position relative to the camera, to check enemies are not removed while visible
static void del_hook(void) {
  if (((g_cpu->k & 0x7f) << 16 | g_cpu->pc) != 0x00B767 || !s_delLog) return;
  uint16_t x = g_cpu->x;
  int ox = (int16_t)(g_wram[0x1614 + x] | g_wram[0x1615 + x] << 8), oy = (int16_t)(g_wram[0x1616 + x] | g_wram[0x1617 + x] << 8);
  int cx = (int16_t)(g_wram[0x28] | g_wram[0x29] << 8), cy = (int16_t)(g_wram[0x2a] | g_wram[0x2b] << 8);
  fprintf(s_delLog, "%d %04X type=%04X sx=%d sy=%d\n", s_traceFrame, x, g_wram[0x1612 + x] | g_wram[0x1613 + x] << 8, ox - cx, oy - cy);
}
// --watchsfx: log every sound command the game sends (1F8008 -> 1F815C, A = sound id)
static FILE* s_sfxLog;
static void sfx_hook(void) {
  if (((g_cpu->k & 0x7f) << 16 | g_cpu->pc) == 0x1F815C && s_sfxLog)
    fprintf(s_sfxLog, "%d sfx=%02X\n", s_traceFrame, g_cpu->a & 0xff);
}
// --watchobj: every frame, list game objects (slots $0000-$07D0, 0x50 apart, type at $1612,X)
// that sit in the widescreen side areas and count the OAM sprites drawn near each one.
// stats: [0] side-area object-frames, [1] of those with no sprite near, [2] frames with OAM range/time over
static void watch_objects(FILE* lf, int f, long* stats) {
  Ppu* pp = g_snes->ppu;
  int ext = g_ppuEnh.ext;
  int cx = (int16_t)(g_wram[0x28] | g_wram[0x29] << 8), cy = (int16_t)(g_wram[0x2a] | g_wram[0x2b] << 8);
  if (pp->rangeOver || pp->timeOver) stats[2]++;
  // player-attached pieces (OAM 120-127) shown far from the player have wrapped around
  int px = (int16_t)(g_wram[0x14ce] | g_wram[0x14cf] << 8) - cx;
  for (int s = 120; s < 128; s++) {
    uint16_t w0 = pp->oam[s * 2];
    int ox = (w0 & 0xff) | (((pp->highOam[s >> 2] >> ((s & 3) * 2)) & 1) << 8), oy = w0 >> 8;
    if (oy >= 224) continue;
    if (ox >= 256 + ext) ox -= 512;
    if (abs(ox - px) > 128) { stats[3]++; fprintf(lf, "%d WRAPPED oam%d x=%d player=%d\n", f, s, ox, px); }
  }
  for (int x = 0; x <= 0x7d0; x += 0x50) {
    int type = g_wram[0x1612 + x] | g_wram[0x1613 + x] << 8;
    if (!type) continue;
    int sx = (int16_t)(g_wram[0x1614 + x] | g_wram[0x1615 + x] << 8) - cx;
    int sy = (int16_t)(g_wram[0x1616 + x] | g_wram[0x1617 + x] << 8) - cy;
    bool side = (sx >= -ext && sx < 0) || (sx >= 256 && sx < 256 + ext);
    if (sx < -ext || sx >= 256 + ext || sy < 0 || sy >= 224) continue;
    int nearCnt = 0;
    for (int s = 48; s < 128; s++) {  // object pieces only: entries 0-47 are the player / HUD
      uint16_t w0 = pp->oam[s * 2];
      int ox = (w0 & 0xff) | (((pp->highOam[s >> 2] >> ((s & 3) * 2)) & 1) << 8);
      int oy = w0 >> 8;
      if (oy >= 224 && oy < 240) continue;
      if (ox >= 256 + ext) ox -= 512;  // same rule the PPU uses for the side areas
      if (abs(ox - sx) < 64 && oy > sy - 96 && oy < sy + 32) nearCnt++;
    }
    if (side) { stats[0]++; if (!nearCnt) stats[1]++; }
    fprintf(lf, "%d slot=%04X type=%04X sx=%d sy=%d oamNear=%d%s%s\n", f, x, type, sx, sy, nearCnt,
            side ? " side" : "", pp->rangeOver || pp->timeOver ? " lineLimit" : "");
  }
}

static void trace_hook(uint32_t adr, uint8_t val) {
  if (!s_trace || s_traceFrame < s_traceFrom || s_traceFrame > s_traceTo) return;
  uint16_t a = adr & 0xffff;
  if (adr & 0x400000) return;
  if ((a >= 0x2100 && a < 0x2144) || (a >= 0x4200 && a < 0x4380))
    fprintf(s_trace, "W %d %06X %04X %02X v%d\n", s_traceFrame, g_rtInsnPc, a, val, g_snes->vPos);
}

static int run_test(int argc, char** argv) {
  int frames = 600, ws = -1;
  bool watchdel = false, watchobj = false, watchsfx = false;
  int sfxWav = -1;
  FILE* wav = NULL;
  long wavSamples = 0;
  FILE* objLog = NULL;
  long objStats[4] = {0, 0, 0, 0};
  const char* dumps = "";
  const char* press = "";
  int wsAt = -1, wsAtMode = 0;  // --wsat=FRAME:MODE switches widescreen mid-run (like the menu)
  const char* poke = "";  // --poke=FRAME@ADDR=VALUE,... (hex ADDR/VALUE): 16-bit WRAM writes before that frame
  char out[1100];
  path_join(out, sizeof(out), "test");
  for (int i = 1; i < argc; i++) {
    const char* a = argv[i];
    if (!strncmp(a, "--frames=", 9)) frames = atoi(a + 9);
    else if (!strncmp(a, "--dump=", 7)) dumps = a + 7;
    else if (!strncmp(a, "--press=", 8)) press = a + 8;
    else if (!strncmp(a, "--poke=", 7)) poke = a + 7;
    else if (!strncmp(a, "--wsat=", 7)) { wsAt = atoi(a + 7); const char* c = strchr(a, ':'); wsAtMode = c ? atoi(c + 1) : 2; }
    else if (!strncmp(a, "--ws=", 5)) ws = atoi(a + 5);
    else if (!strcmp(a, "--nosprlimit")) g_set.noSpriteLimit = 1;
    else if (!strcmp(a, "--nomargin")) s_testNoMargin = true;
    else if (!strcmp(a, "--noobjmargin")) s_testNoObjMargin = true;
    else if (!strcmp(a, "--nostreammargin")) s_testNoStreamMargin = true;
    else if (!strcmp(a, "--defaults")) { char rp[sizeof(g_set.romPath)]; memcpy(rp, g_set.romPath, sizeof(rp)); settings_defaults(&g_set); memcpy(g_set.romPath, rp, sizeof(rp)); }
    else if (!strcmp(a, "--watchdel")) watchdel = true;
    else if (!strcmp(a, "--watchsfx")) watchsfx = true;
    else if (!strncmp(a, "--sfxwav=", 9)) sfxWav = !strcmp(a + 9, "all") ? 0x100 : (int)strtol(a + 9, NULL, 16);
    else if (!strcmp(a, "--watchobj")) watchobj = true;
    else if (!strncmp(a, "--fastmusic=", 12)) g_set.fastMusicLoad = atoi(a + 12);
    else if (!strcmp(a, "--wav")) wav = (FILE*)1;  // opened below, once --out is known
    else if (!strncmp(a, "--overlay=", 10)) g_set.lightOverlay = atoi(a + 10);
    else if (!strncmp(a, "--trace=", 8)) {
      // --trace=FROM-TO: interpreter-only run logging I/O writes with instruction addresses
      sscanf(a + 8, "%d-%d", &s_traceFrom, &s_traceTo);
      char tp[1200];
      snprintf(tp, sizeof(tp), "%s_trace.txt", out);
      s_trace = fopen(tp, "w");
      g_snesWriteHook = trace_hook;
      g_rtForceInterp = true;
    }
    else if (!strncmp(a, "--wsbg=", 7)) for (int k = 0; k < 4 && a[7 + k]; k++) g_set.wsBg[k] = a[7 + k] == '1';
    else if (!strncmp(a, "--out=", 6)) snprintf(out, sizeof(out), "%s", a + 6);
  }
  if (ws >= 0) g_set.widescreen = ws;
  if (wav) {
    // --wav: record the game audio (48 kHz stereo, 800 samples per frame) to <prefix>.wav
    char wp[1200];
    snprintf(wp, sizeof(wp), "%s.wav", out);
    wav = fopen(wp, "wb");
    if (wav) { static const uint8_t hdr[44] = {0}; fwrite(hdr, 1, 44, wav); }
  }
  if (watchobj) {
    char op[1200];
    snprintf(op, sizeof(op), "%s_objects.txt", out);
    objLog = fopen(op, "w");
  }
  if (watchdel) {
    char dp[1200];
    snprintf(dp, sizeof(dp), "%s_deletions.txt", out);
    s_delLog = fopen(dp, "w");
    g_rtStepHook = del_hook;
  }
  if (watchsfx) {
    char sp[1200];
    snprintf(sp, sizeof(sp), "%s_sfx.txt", out);
    s_sfxLog = fopen(sp, "w");
    g_rtStepHook = sfx_hook;
  }
  g_videoHeadless = true;
  char logp[1200];
  snprintf(logp, sizeof(logp), "%s_log.txt", out);
  FILE* log = fopen(logp, "w");
  Uint64 t0 = SDL_GetPerformanceCounter();
  for (int f = 1; f <= frames; f++) {
    uint16_t btn = 0;
    const char* p = press;
    while (*p) {
      char name[16] = {0};
      int at = 0, len = 1, k = 0;
      while (*p && *p != '@' && k < 15) name[k++] = *p++;
      if (*p == '@') { p++; at = atoi(p); while (*p >= '0' && *p <= '9') p++; }
      if (*p == '+') { p++; len = atoi(p); while (*p >= '0' && *p <= '9') p++; }
      if (*p == ',') p++;
      for (int b = 0; b < SNES_BUTTONS; b++)
        if (!SDL_strcasecmp(name, g_snesButtonNames[b]) && f >= at && f < at + len) btn |= 1 << b;
    }
    for (int b = 0; b < SNES_BUTTONS; b++) snes_setButtonState(g_snes, 1, b, (btn >> b) & 1);
    if (f == wsAt) g_set.widescreen = wsAtMode;
    for (const char* q = poke; *q;) {
      char* e;
      int pf = (int)strtol(q, &e, 10);
      unsigned adr = 0, val = 0;
      if (*e == '@') { adr = (unsigned)strtoul(e + 1, &e, 16); if (*e == '=') val = (unsigned)strtoul(e + 1, &e, 16); }
      if (pf == f && adr < 0x1ffff) { g_wram[adr] = (uint8_t)val; g_wram[adr + 1] = (uint8_t)(val >> 8); }
      if (*e != ',') break;
      q = e + 1;
    }
    sfx_prepare();
    apply_enhancements();
    s_traceFrame = f;
    rt_run_frame();
    if (objLog) watch_objects(objLog, f, objStats);
    if (wav) {
      static int16_t wbuf[800 * 2];
      snes_setSamples(g_snes, wbuf, 800);
      fwrite(wbuf, 4, 800, wav);
      wavSamples += 800;
    }
    if (s_trace && f >= s_traceFrom && f <= s_traceTo) {
      Ppu* pp = g_snes->ppu;
      fprintf(s_trace, "F %d mode=%d", f, pp->mode);
      for (int l = 0; l < 4; l++)
        fprintf(s_trace, " bg%d[map=%04X w=%d h=%d tiles=%04X hs=%d vs=%d main=%d]", l + 1, pp->bgLayer[l].tilemapAdr,
                pp->bgLayer[l].tilemapWider, pp->bgLayer[l].tilemapHigher, pp->bgLayer[l].tileAdr,
                pp->bgLayer[l].hScroll, pp->bgLayer[l].vScroll, pp->layer[l].mainScreenEnabled);
      fprintf(s_trace, "\n");
    }
    char key[16];
    snprintf(key, sizeof(key), "%d", f);
    const char* d = dumps;
    bool dump = false;
    while (*d) {
      if (atoi(d) == f) dump = true;
      while (*d && *d != ',') d++;
      if (*d == ',') d++;
    }
    if (dump) {
      int ext = g_ppuEnh.ext, h = g_snes->ppu->frameOverscan ? 239 : 224;
      char p2[1200];
      snprintf(p2, sizeof(p2), "%s_%04d.bmp", out, f);
      SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(g_ppuFb + (PPU_MAX_EXT - ext), 256 + 2 * ext, h, 32,
                                                           PPU_FB_W * 4, SDL_PIXELFORMAT_XRGB8888);
      if (s) { SDL_SaveBMP(s, p2); SDL_FreeSurface(s); }
      // raw VRAM + CGRAM for offline layer inspection
      snprintf(p2, sizeof(p2), "%s_%04d.vram", out, f);
      FILE* vf = fopen(p2, "wb");
      if (vf) { fwrite(g_snes->ppu->vram, 2, 0x8000, vf); fwrite(g_snes->ppu->cgram, 2, 0x100, vf); fwrite(g_snes->apu->ram, 1, 0x10000, vf);
                fwrite(g_snes->ppu->oam, 2, 0x100, vf); fwrite(g_snes->ppu->highOam, 1, 0x20, vf);
                uint16_t oa[3] = {g_snes->ppu->objTileAdr1, g_snes->ppu->objTileAdr2, g_snes->ppu->objSize};
                fwrite(oa, 2, 3, vf); fclose(vf); }
      // background layer state (scroll, map size and address, main/sub screen, windowing)
      if (log) {
        Ppu* pp = g_snes->ppu;
        fprintf(log, "frame %d: mode %d inLevel %d grid %d", f, pp->mode, g_ppuEnh.inLevel, g_ppuEnh.objGridWrap);
        for (int l = 0; l < 4; l++)
          fprintf(log, " | bg%d %c%c%c scroll %d,%d map %04X %s%s", l + 1, pp->layer[l].mainScreenEnabled ? 'M' : '-',
                  pp->layer[l].subScreenEnabled ? 'S' : '-', pp->layer[l].mainScreenWindowed ? 'W' : '-',
                  pp->bgLayer[l].hScroll, pp->bgLayer[l].vScroll, pp->bgLayer[l].tilemapAdr,
                  pp->bgLayer[l].tilemapWider ? "W" : "", pp->bgLayer[l].tilemapHigher ? "H" : "");
        fprintf(log, " | obj %c%c%c%c", pp->layer[4].mainScreenEnabled ? 'M' : '-', pp->layer[4].subScreenEnabled ? 'S' : '-',
                pp->layer[4].mainScreenWindowed ? 'W' : '-', pp->forcedBlank ? 'B' : '-');
        fputc(10, log);
      }
      // sprites in the widescreen extension (OAM X is 9 bits; Y 224+ is hidden)
      int inLeft = 0, inRight = 0, onScreen = 0;
      for (int sp = 0; sp < 128; sp++) {
        uint16_t w0 = g_snes->ppu->oam[sp * 2];
        int x = (w0 & 0xff) | (((g_snes->ppu->highOam[sp >> 2] >> ((sp & 3) * 2)) & 1) << 8);
        int y = w0 >> 8;
        if (y >= 224 && y < 240) continue;
        if (x >= 256 && x < 256 + ext) inRight++;
        else if (x >= 512 - ext - 16 && x <= 511 - 8) inLeft++;
        else if (x < 256) onScreen++;
      }
      if (log) fprintf(log, "frame %d: sprites screen=%d extLeft=%d extRight=%d cam=%d,%d bg1=%d,%d player=%d,%d camMax=%d,%d\n", f, onScreen, inLeft, inRight,
                       g_wram[0x28] | (g_wram[0x29] << 8), g_wram[0x2A] | (g_wram[0x2B] << 8),
                       g_wram[0x2C] | (g_wram[0x2D] << 8), g_wram[0x2E] | (g_wram[0x2F] << 8),
                       g_wram[0x14CE] | (g_wram[0x14CF] << 8), g_wram[0x14D0] | (g_wram[0x14D1] << 8),
                       g_wram[0x11A6] | (g_wram[0x11A7] << 8), g_wram[0x11A8] | (g_wram[0x11A9] << 8));
      if (log) {
        Apu* ap = g_snes->apu;
        fprintf(log, "frame %d: spc pc=%04X ports=%02X %02X %02X %02X env=", f, ap->spc->pc, ap->outPorts[0],
                ap->outPorts[1], ap->outPorts[2], ap->outPorts[3]);
        for (int c = 0; c < 8; c++) fprintf(log, "%d ", ap->dsp->channel[c].gain);
        fprintf(log, "\n");
      }
      if (log) {
        Ppu* pp = g_snes->ppu;
        fprintf(log, "frame %d: math add=%d sub=%d half=%d clip=%d prevent=%d fixed=%d,%d,%d en=", f, pp->addSubscreen,
                pp->subtractColor, pp->halfColor, pp->clipMode, pp->preventMathMode, pp->fixedColorR, pp->fixedColorG, pp->fixedColorB);
        for (int l = 0; l < 6; l++) fprintf(log, "%d", pp->mathEnabled[l]);
        fprintf(log, " win1=%d-%d win2=%d-%d\n", pp->window1left, pp->window1right, pp->window2left, pp->window2right);
        for (int l = 0; l < 5; l++)
          fprintf(log, "  layer%d main=%d sub=%d mainWin=%d subWin=%d w1=%d%d w2=%d%d logic=%d\n", l, pp->layer[l].mainScreenEnabled,
                  pp->layer[l].subScreenEnabled, pp->layer[l].mainScreenWindowed, pp->layer[l].subScreenWindowed,
                  pp->windowLayer[l].window1enabled, pp->windowLayer[l].window1inversed, pp->windowLayer[l].window2enabled,
                  pp->windowLayer[l].window2inversed, pp->windowLayer[l].maskLogic);
        fprintf(log, "  levelAge=%d inLevel=%d\n", g_wsLevelAge, g_ppuEnh.inLevel);
        for (int l = 0; l < 4; l++)
          fprintf(log, "  bg%d hs=%d vs=%d wide=%d high=%d map=%04X chr=%04X big=%d\n", l, pp->bgLayer[l].hScroll,
                  pp->bgLayer[l].vScroll, pp->bgLayer[l].tilemapWider, pp->bgLayer[l].tilemapHigher,
                  pp->bgLayer[l].tilemapAdr, pp->bgLayer[l].tileAdr, pp->bgLayer[l].bigTiles);
      }
      if (log) fprintf(log, "frame %d: pc=%02X:%04X mode=%d blocks=%u interp=%u totalBlocks=%llu totalInterp=%llu new=%d\n", f,
                       g_cpu->k, g_cpu->pc, g_snes->ppu->mode, g_rtStats.frameBlocks, g_rtStats.frameInterp,
                       (unsigned long long)g_rtStats.blocks, (unsigned long long)g_rtStats.interp, g_rtStats.newEntries);
    }
  }
  double secs = (SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
  // --render=WxH: render the last frame through every screen effect with OpenGL (hidden window)
  for (int i = 1; i < argc; i++) {
    int rw, rh;
    if (sscanf(argv[i], "--render=%dx%d", &rw, &rh) != 2) continue;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_Window* w = SDL_CreateWindow("test", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    SDL_GLContext ctx = w ? SDL_GL_CreateContext(w) : NULL;
    if (!ctx || !video_init(w)) { if (log) fprintf(log, "GL init failed: %s\n", SDL_GetError()); break; }
    int ext = g_ppuEnh.ext, h = g_snes->ppu->frameOverscan ? 239 : 224;
    video_upload_frame(g_ppuFb, PPU_FB_W, PPU_MAX_EXT - ext, 256 + 2 * ext, h);
    uint32_t* px = malloc((size_t)rw * rh * 4);
    for (int sh = 0; sh < SH_MODES; sh++) {
      g_set.shader = sh;
      g_set.curvature = sh == SH_CRT_SHADOW ? 60 : 0;
      bool ok = video_render_offscreen(rw, rh, px);
      char p2[1200];
      snprintf(p2, sizeof(p2), "%s_shader%d.bmp", out, sh);
      SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(px, rw, rh, 32, rw * 4, SDL_PIXELFORMAT_XRGB8888);
      if (s) { SDL_SaveBMP(s, p2); SDL_FreeSurface(s); }
      if (log) fprintf(log, "render shader %d: %s\n", sh, ok ? "ok" : "GL error");
    }
    free(px);
    break;
  }
  // --view=SPEC: render the 3D viewer (box|cart|manual[:ARG][@yaw,pitch,zoom][#]) into
  // <prefix>_view.bmp at --viewsize=WxH (default 1600x900) with a hidden OpenGL window
  for (int i = 1; i < argc; i++) {
    if (strncmp(argv[i], "--view=", 7)) continue;
    int vw = 1600, vh = 900;
    for (int j = 1; j < argc; j++) sscanf(argv[j], "--viewsize=%dx%d", &vw, &vh);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_Window* w = SDL_CreateWindow("test", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    SDL_GLContext ctx = w ? SDL_GL_CreateContext(w) : NULL;
    if (!ctx || !video_init(w)) { if (log) fprintf(log, "GL init failed: %s%c", SDL_GetError(), 10); break; }
    viewer_init(NULL, s_base);
    if (!viewer_debug_open(argv[i] + 7)) { if (log) fprintf(log, "bad --view spec%c", 10); break; }
    char p2[1200];
    snprintf(p2, sizeof(p2), "%s_view.bmp", out);
    double ms = 0;
    bool ok = viewer_render_to_bmp(vw, vh, p2, &ms);
    if (log) fprintf(log, "view %s: %s, first frame (with loading) %.0f ms%c", argv[i] + 7, ok ? "ok" : "GL error", ms, 10);
    viewer_close();
    break;
  }
  // --menu=Key,Key,...: open the menu, replay key presses (SDL key names, or Pad:a style gamepad
  // buttons), save the menu canvas after each step and log the resulting action
  for (int i = 1; i < argc; i++) {
    if (strncmp(argv[i], "--menu=", 7)) continue;
    // step "hint": the start-up "how to open the settings" notice, as the menu canvas shows it
    if (!strcmp(argv[i] + 7, "hint")) {
      menu_notice(7000, "Press F2 or L3 + R3 for settings");
      int w, h;
      const uint32_t* cv = menu_render(&w, &h);
      char p2[1200];
      snprintf(p2, sizeof(p2), "%s_hint.bmp", out);
      SDL_Surface* s = cv ? SDL_CreateRGBSurfaceWithFormatFrom((void*)cv, w, h, 32, w * 4, SDL_PIXELFORMAT_ABGR8888) : NULL;
      if (s) { SDL_SaveBMP(s, p2); SDL_FreeSurface(s); }
      break;
    }
    s_menuSndLog = log;
    menu_open();
    const char* p = argv[i] + 7;
    for (int step = 0;; step++) {
      int w, h;
      const uint32_t* cv = menu_render(&w, &h);
      char p2[1200];
      snprintf(p2, sizeof(p2), "%s_menu%02d.bmp", out, step);
      if (cv) {
        SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom((void*)cv, w, h, 32, w * 4, SDL_PIXELFORMAT_ABGR8888);
        if (s) { SDL_SaveBMP(s, p2); SDL_FreeSurface(s); }
      }
      int act = menu_take_action();
      if (log) fprintf(log, "menu step %d: open=%d action=%d\n", step, menu_is_open(), act);
      if (!*p) break;
      char name[32] = {0};
      int k = 0;
      while (*p && *p != ',' && k < 31) name[k++] = *p++;
      if (*p == ',') p++;
      SDL_Event ev;
      memset(&ev, 0, sizeof(ev));
      if (!strncmp(name, "Pad:", 4)) {
        ev.type = SDL_CONTROLLERBUTTONDOWN;
        ev.cbutton.button = (Uint8)SDL_GameControllerGetButtonFromString(name + 4);
      } else {
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.scancode = SDL_GetScancodeFromName(name);
      }
      if (!menu_is_open() && ev.type == SDL_KEYDOWN && menu_is_menu_key(ev.key.keysym.scancode)) menu_open();
      else menu_handle_event(&ev);
    }
  }
  if (log) {
    if (objLog) {
      fprintf(log, "objects in side areas: %ld object-frames, %ld with no sprite drawn, %ld frames hit the line limit, %ld wrapped player pieces\n",
              objStats[0], objStats[1], objStats[2], objStats[3]);
      fclose(objLog);
    }
    if (sfxWav == 0x100) {
      // --sfxwav=all: list every command id that makes a sound from this state
      sfx_take_snapshot();
      for (int id = 1; id < 256; id++) {
        const int16_t* d;
        int n = sfx_render(id, &d), peak = 0;
        for (int i = 0; i < n * 2; i++) peak = abs(d[i]) > peak ? abs(d[i]) : peak;
        if (n) fprintf(log, "sfx %02X: %.2f s peak %d\n", id, n / 48000.0, peak);
      }
    } else if (sfxWav >= 0) {
      // --sfxwav=ID: render a menu sound from the state reached at the end of the run
      Uint64 s0 = SDL_GetPerformanceCounter();
      sfx_take_snapshot();
      const int16_t* d;
      int n = sfx_render(sfxWav, &d);
      double ms = (double)(SDL_GetPerformanceCounter() - s0) * 1000.0 / SDL_GetPerformanceFrequency();
      int peak = 0;
      for (int i = 0; i < n * 2; i++) peak = abs(d[i]) > peak ? abs(d[i]) : peak;
      fprintf(log, "sfx %02X: %d samples (%.2f s) peak %d, rendered in %.1f ms\n", sfxWav, n, n / 48000.0, peak, ms);
      char sp[1200];
      snprintf(sp, sizeof(sp), "%s_sfx%02X.wav", out, sfxWav);
      FILE* sf = fopen(sp, "wb");
      if (sf) {
        uint32_t data = (uint32_t)n * 4, riff = data + 36, sr = 48000, br = 48000 * 4, fmt = 16;
        uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
        fwrite("RIFF", 1, 4, sf); fwrite(&riff, 4, 1, sf); fwrite("WAVEfmt ", 1, 8, sf); fwrite(&fmt, 4, 1, sf);
        fwrite(&pcm, 2, 1, sf); fwrite(&ch, 2, 1, sf); fwrite(&sr, 4, 1, sf); fwrite(&br, 4, 1, sf);
        fwrite(&ba, 2, 1, sf); fwrite(&bits, 2, 1, sf); fwrite("data", 1, 4, sf); fwrite(&data, 4, 1, sf);
        fwrite(d, 4, n, sf);
        fclose(sf);
      }
    }
    fprintf(log, "%d frames in %.2fs (%.0f fps)\n", frames, secs, frames / secs);
    fclose(log);
  }
  if (wav) {
    uint32_t data = (uint32_t)wavSamples * 4, riff = data + 36, sr = 48000, br = 48000 * 4, fmt = 16;
    uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
    fseek(wav, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, wav); fwrite(&riff, 4, 1, wav); fwrite("WAVEfmt ", 1, 8, wav); fwrite(&fmt, 4, 1, wav);
    fwrite(&pcm, 2, 1, wav); fwrite(&ch, 2, 1, wav); fwrite(&sr, 4, 1, wav); fwrite(&br, 4, 1, wav);
    fwrite(&ba, 2, 1, wav); fwrite(&bits, 2, 1, wav); fwrite("data", 1, 4, wav); fwrite(&data, 4, 1, wav);
    fclose(wav);
  }
  rt_flush_entries();
  return 0;
}

int main(int argc, char** argv) {
  SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
  char* bp = SDL_GetBasePath();
  snprintf(s_base, sizeof(s_base), "%s", bp ? bp : ".\\");
  SDL_free(bp);
  char iniPath[1100], entriesPath[1100];
  path_join(iniPath, sizeof(iniPath), "alien3.ini");
  path_join(entriesPath, sizeof(entriesPath), "entries_found.txt");
  settings_load(iniPath);

  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");        // window / taskbar icon from app.rc
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Alien 3 Recomp", SDL_GetError(), NULL);
    return 1;
  }
  int romSize = 0;
  uint8_t* rom = load_rom(argc, argv, &romSize);
  if (!rom) return 1;
  if (!rt_init(rom, romSize)) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Alien 3 Recomp", "Failed to load the ROM.", NULL);
    return 1;
  }
  rt_set_entries_path(entriesPath);
  menu_set_rom_font(g_rom, g_rom_mask + 1);
  g_menuSound = menu_sound;
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "--test")) return run_test(argc, argv);
  sfx_load_saved();

  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  int ww, wh;
  window_size_for_scale(g_set.windowScale, &ww, &wh);
  s_win = SDL_CreateWindow("Alien 3 Recomp", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, ww, wh,
                           SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
                           (g_set.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
  if (!s_win) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Alien 3 Recomp", SDL_GetError(), NULL); return 1; }
  SDL_GLContext ctx = SDL_GL_CreateContext(s_win);
  if (!ctx || !video_init(s_win)) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Alien 3 Recomp", "OpenGL 3.3 is required.", s_win);
    return 1;
  }
  SDL_GL_SetSwapInterval(g_set.vsync ? 1 : 0);
  pad_init();

  SDL_AudioSpec want = {0}, have;
  want.freq = 48000;
  want.format = AUDIO_S16SYS;
  want.channels = 2;
  want.samples = 512;
  s_audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
  if (s_audio) SDL_PauseAudioDevice(s_audio, 0);
  viewer_init(s_win, s_base);
  menu_notice(7000, "Press F2 or L3 + R3 for settings");

  int appliedFs = g_set.fullscreen, appliedVsync = g_set.vsync, appliedScale = g_set.windowScale;
  int appliedWs = g_set.widescreen, appliedAspect = g_set.aspect;
  const double frameDur = 1.0 / kFrameRate;
  const double freq = (double)SDL_GetPerformanceFrequency();
  Uint64 last = SDL_GetPerformanceCounter();
  double acc = 0;
  int refreshCount = 0;
  bool running = true, comboHeld = false;
  Uint32 lastEntriesFlush = SDL_GetTicks(), fpsTimer = SDL_GetTicks();
  int fpsFrames = 0, fps = 0;
  bool showImage = true;

  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      pad_handle_event(&e);
      if (e.type == SDL_QUIT) running = false;
      if (viewer_active()) {   // the 3D viewer takes the keyboard, mouse and controller
        if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.scancode == SDL_SCANCODE_RETURN && (e.key.keysym.mod & KMOD_ALT))
          g_set.fullscreen ^= 1;
        else viewer_event(&e);
        continue;
      }
      if (e.type == SDL_KEYDOWN && !e.key.repeat) {
        SDL_Scancode sc = e.key.keysym.scancode;
        if ((sc == SDL_SCANCODE_RETURN && (e.key.keysym.mod & KMOD_ALT)) || (sc == g_set.hotkey[HK_FULLSCREEN] && !menu_is_open())) {
          g_set.fullscreen ^= 1;
          continue;
        }
        if (!menu_is_open()) {
          if (menu_is_menu_key(sc)) { menu_open(); continue; }
          if (sc == g_set.hotkey[HK_SAVE]) save_state();
          if (sc == g_set.hotkey[HK_LOAD]) load_state();
          if (sc == g_set.hotkey[HK_SCREENSHOT]) screenshot(s_lastExt, s_lastH);
          continue;
        }
      }
      if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE && !menu_is_open()) {
        menu_open();
        continue;
      }
      if (menu_is_open()) menu_handle_event(&e);
    }
    bool combo = pad_menu_combo();
    if (combo && !comboHeld) { if (viewer_active()) viewer_close(); else if (menu_is_open()) menu_close(); else menu_open(); }
    comboHeld = combo;
    if (viewer_take_closed()) menu_open_extras();   // back from a viewer: to the Extras page

    int act = menu_take_action();
    switch (act) {
      case MA_SAVE: save_state(); break;
      case MA_LOAD: load_state(); break;
      case MA_RESET:
        rt_reset();
        if (s_audio) SDL_ClearQueuedAudio(s_audio);
        settings_save(iniPath);
        menu_toast("Game restarted");
        break;
      case MA_QUIT: running = false; break;
      case MA_CLOSED: settings_save(iniPath); break;
      case MA_VIEW_BOX: case MA_VIEW_CART: case MA_VIEW_MANUAL: {
        int kind = act == MA_VIEW_BOX ? VIEW_BOX : act == MA_VIEW_CART ? VIEW_CART : VIEW_MANUAL;
        if (viewer_available(kind)) viewer_open(kind);
        else { menu_open_extras(); menu_toast("Pictures not found (extras folder)"); }
        break;
      }
      default: break;
    }

    // apply display settings changed in the menu
    if (appliedFs != g_set.fullscreen) {
      SDL_SetWindowFullscreen(s_win, g_set.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
      appliedFs = g_set.fullscreen;
    }
    if (appliedVsync != g_set.vsync) { SDL_GL_SetSwapInterval(g_set.vsync ? 1 : 0); appliedVsync = g_set.vsync; }
    if (!g_set.fullscreen && (appliedScale != g_set.windowScale || appliedWs != g_set.widescreen || appliedAspect != g_set.aspect)) {
      window_size_for_scale(g_set.windowScale, &ww, &wh);
      SDL_SetWindowSize(s_win, ww, wh);
      SDL_SetWindowPosition(s_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    appliedScale = g_set.windowScale; appliedWs = g_set.widescreen; appliedAspect = g_set.aspect;

    // ---- pacing: lock to N refreshes per game frame on 60/120/180/240 Hz, otherwise run by the clock
    int refresh = display_refresh();
    int lockN = 0;
    if (g_set.syncMode == SYNC_AUTO && g_set.vsync) {
      int n = (int)floor(refresh / kFrameRate + 0.5);
      if (n >= 1 && fabs(refresh - n * kFrameRate) / refresh < 0.02) lockN = n;
    }
    Uint64 now = SDL_GetPerformanceCounter();
    double dt = (now - last) / freq;
    last = now;
    const Uint8* ks = SDL_GetKeyboardState(NULL);
    bool paused = menu_is_open() || viewer_active();
    bool fast = !paused && g_set.hotkey[HK_FAST] >= 0 && ks[g_set.hotkey[HK_FAST]];
    int framesRun = 0;
    if (!paused) {
      if (lockN) {
        if (++refreshCount >= lockN) { refreshCount = 0; run_game_frame(true); framesRun++; }
      } else {
        acc += dt;
        if (acc > 0.25) acc = frameDur;
        while (acc >= frameDur) { run_game_frame(true); acc -= frameDur; framesRun++; }
        refreshCount = framesRun ? 0 : refreshCount + 1;
      }
      if (fast) for (int i = 0; i < 4; i++) { run_game_frame(false); framesRun++; }
    }
    fpsFrames += framesRun;

    // black frame insertion: show the picture on the first refresh of each game frame only
    showImage = true;
    if (g_set.bfi && !paused && !fast && ((lockN >= 2 && refreshCount != 0) || (!lockN && refresh >= 100 && !framesRun)))
      showImage = false;

    if (SDL_GetTicks() - fpsTimer >= 1000) {
      fps = fpsFrames;
      fpsFrames = 0;
      fpsTimer = SDL_GetTicks();
    }
    if (g_set.showFps) {
      char st[160];
      uint32_t fb = g_rtStats.frameBlocks, fi = g_rtStats.frameInterp;
      snprintf(st, sizeof(st), "%d FPS  %d HZ%s  BLOCKS %u  INTERP %u  NEW %d", fps, refresh,
               lockN ? " LOCKED" : "", fb, fi, g_rtStats.newEntries);
      menu_set_status(st);
    } else {
      menu_set_status(NULL);
    }

    int dw, dh;
    SDL_GL_GetDrawableSize(s_win, &dw, &dh);
    if (viewer_active()) {
      viewer_update(dt, pad_first());
      viewer_render(dw, dh);
      SDL_GL_SwapWindow(s_win);
      if (!g_set.vsync) SDL_Delay(1);
    } else {
      int ow = 0, oh = 0;
      const uint32_t* ov = menu_render(&ow, &oh);
      video_draw(dw, dh, !showImage, ov, ow, oh);
      SDL_GL_SwapWindow(s_win);
      if (!g_set.vsync || paused) SDL_Delay(paused ? 8 : 1);
    }

    if (SDL_GetTicks() - lastEntriesFlush > 5000) { rt_flush_entries(); lastEntriesFlush = SDL_GetTicks(); }
  }
  rt_flush_entries();
  settings_save(iniPath);
  if (s_audio) SDL_CloseAudioDevice(s_audio);
  SDL_GL_DeleteContext(ctx);
  SDL_DestroyWindow(s_win);
  SDL_Quit();
  return 0;
}
