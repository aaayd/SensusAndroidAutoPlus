/* hudq.c - Zero-DLL Head-Up Display controller using dynamic FunctionDB RPC slot discovery.
 * Sits alongside src/hud.c (the DIMManager DLL helper) and runs when hud_guidance = 1 and hud_way > 0:
 *   hud_way = 0: Helper (handled by src/hud.c, default)
 *   hud_way = 1: Queue  - live Android Auto turn-by-turn via verified DIMManager slot (persists across boots)
 *   hud_way = 2: Q-Test - parked self-running RIGHT/LEFT arrow test (no phone needed, never persists)
 *
 * CRITICAL SAFETY:
 *   - Never hardcodes slot 14 (on IHU 3.0 Sensus 4.2.13 slot 14 belongs to a vehicle-data/telematics service).
 *   - Discovers DIMManager.exe's true FunctionDB slot strictly read-only (passive queue scan +
 *     UICommonLib.dll shared-memory server registry lookup), then verifies it with read-only
 *     0-arg getters (Get_HUDStatus / Get_DIMScreenSize / IsDIMConnected) before sending any TbT frame.
 *   - Never loads any custom DLL (zero DLL injection).
 *   - Never force-resets OFF_SYNC while syncWord == 2 (server actively inside DoAction). */
#include "unit.h"
#include "round.h"
#include "arrows.h"

static volatile int closing, state;                    /* state 0: thread not begun, 1: running */
static char status_line[120];

static void set_status(const char *f, ...)
{
  char t[120];
  va_list ap;
  va_start(ap, f);
  fmt_v(t, sizeof t, f, ap);
  va_end(ap);
  t[sizeof t - 1] = 0;
  int i = 0;
  for (; t[i] && i < (int)sizeof status_line - 1; i++) status_line[i] = t[i];
  status_line[i] = 0;
}

static volatile int disc_busy, disc_done;
static DWORD disc_at;

void hudq_check(void)
{
  /* Queue mode uses no DLL helper and does not touch hud.try (owned by src/hud.c). */
}
static u64 q_slots_mask, q_slot_bad;
void hudq_dare(void) { status_line[0] = 0; q_slot_bad = 0; disc_done = 0; disc_at = 0; }

/* ---- shared car config helper ---- */
static int fitted(int *missing)                        /* 2, 4, 5 are head-up displays, 0 none */
{
  u32 room[64];
  static void *(*make)(void *);
  static unsigned char (*ask)(void *);
  static void (*drop)(void *);
  static int looked;
  if (!looked) {
    looked = 1;
    HANDLE as = dll_load("AppSettingLib.dll");
    make = dll_function(as, "??0APS_SystemSetting@@QAA@XZ");
    ask = dll_function(as, "?GetHeadUpDisplay@APS_SharedMemoryCarConfigGetter@@QAAEXZ");
    drop = dll_function(as, "??1APS_SystemSetting@@UAA@XZ");
  }
  if (!make || !ask || !drop) { if (missing) *missing = 1; return 0; }
  if (missing) *missing = 0;
  make(room); int k = ask(room) & 0xFF; drop(room);
  return k;
}

/* ---- Android Auto maneuver -> DIMManager ManeuverIcon fields.
 * routeDir (word 72) drives the HUD arrow (22.5 deg/step CW);
 * crossInfoDspDir (word 76) drives the DIM cluster arrow (45 deg/step CW);
 * symbolType (word 70): 1 normal turn, 0x10 roundabout.
 * connectDir (word 71): 0 = clean arrow without fake T-crossroads. */
static int map_dir(int sign, int merge_side, int exit_angle, DWORD *sym, DWORD *rdir, DWORD *cdir, DWORD *cdsp, DWORD *kl)
{
  *sym = 1u;
  *cdir = 0u;
  *kl = 0u;
  switch (sign) {
    case AA_SIGN_SLIGHT_RIGHT: *rdir = 2u;  *cdsp = 1u; return 1;
    case AA_SIGN_RIGHT:        *rdir = 4u;  *cdsp = 2u; return 1;
    case AA_SIGN_SHARP_RIGHT:  *rdir = 6u;  *cdsp = 3u; return 1;
    case AA_SIGN_U_RIGHT:      *rdir = 6u;  *cdsp = 3u; return 1;
    case AA_SIGN_SHARP_LEFT:   *rdir = 10u; *cdsp = 5u; return 1;
    case AA_SIGN_U_LEFT:       *rdir = 10u; *cdsp = 5u; return 1;
    case AA_SIGN_LEFT:         *rdir = 12u; *cdsp = 6u; return 1;
    case AA_SIGN_SLIGHT_LEFT:  *rdir = 14u; *cdsp = 7u; return 1;
    case AA_SIGN_FORK_RIGHT:   *rdir = 2u;  *cdsp = 1u; return 1;
    case AA_SIGN_FORK_LEFT:    *rdir = 14u; *cdsp = 7u; return 1;
    case AA_SIGN_MERGE:
      if (merge_side == 1)      { *rdir = 14u; *cdsp = 7u; return 1; } /* merge-left -> slight left */
      else if (merge_side == 2) { *rdir = 2u;  *cdsp = 1u; return 1; } /* merge-right -> slight right */
      else                      { *rdir = 0u;  *cdsp = 0u; return 1; } /* generic merge -> straight up */
    case AA_SIGN_ROUND_RIGHT:
    case AA_SIGN_ROUND_LEFT: {
      int cw = (sign == AA_SIGN_ROUND_LEFT);
      int b = (exit_angle > 0) ? round_bearing(cw, exit_angle) : -1;
      *sym = 0x10u;
      *kl = cw ? 1u : 0u;
      if (b >= 0) {
        *rdir = (DWORD)(((b * 2 + 22) / 45) % 16);
        *cdsp = (DWORD)(((b * 2 + 45) / 90) % 8);
      } else {
        *rdir = cw ? 12u : 4u;
        *cdsp = cw ? 6u : 2u;
      }
      return 1;
    }
    case AA_SIGN_STRAIGHT:
    case AA_SIGN_THERE:
      *rdir = 0u; *cdsp = 0u; return 1;                /* straight-up arrow so HUD/DIM nav layout stays active */
    case AA_SIGN_FERRY:
    default:
      *rdir = 0u; *cdsp = 0u; return 0;
  }
}

/* ============================================================================
 *  FunctionDB RPC constants & captured DIMManager payloads
 * ============================================================================ */
static const wchar_t WAKE_NAME[] = L"EVHANDLER_EVNAME_DIMMANAGER.EXE";

#define OFF_WRITE      0x08u
#define OFF_READ       0x0Cu
#define OFF_SYNC       0x10u
#define OFF_DATA       0x14u
#define QMAP_BYTES     0x10410u
#define QCAP_BYTES     0x10400u
#define ALREADY_EXISTS 183u
#define FILE_MAP_READ  4u
#define MAX_SLOTS      40

#define HUD_ROUTE 0x0000B3BBu
#define HUD_CROSS 0x00000001u

/* ManeuverIcon word offsets into a guide (DimTbTCreatePicture) message */
#define W_CROSSNO   67u
#define W_ROUTESEQ  68u
#define W_SYMTYPE   70u
#define W_CONNDIR   71u
#define W_ROUTEDIR  72u
#define W_KEEPLEFT  74u
#define W_CROSSDSP  76u
/* TbTPic_LaneInfo: words 260..361.
 * ThreeImagesArea (words 85..149) MUST remain intact (imageID 6, 12) so DIMManager
 * rasterizes the HUD turn-arrow pictograph driven by routeDir. */
#define W_LANECNT    292u
#define W_LANE_AVAIL 297u   /* C[0..15]: available-arrow bitmask (white) */
#define W_LANE_ROUTE 313u   /* D[0..15]: recommended-arrow bitmask (cyan when E[i]==1) */
#define W_LANE_HIGH  329u   /* E[0..15]: on-route highlight bool (1 = cyan) */
#define W_LANE_KL    361u   /* IsKeepLeft */

static const DWORD GUIDE[] = {
  0x000E000D,0x1E37DD30,0x00000003,0x00000001,0x00000007,0x0000000A,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000001,0x00000001,0x00000001,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000001,0x0000B3BB,0xFFFFFFFF,0x00000001,0x00001011,
  0x00000004,0x00000001,0x00000000,0x00000000,0x00000002,0x00000013,0x00000001,0xFFFFFFFF,
  0x00000000,0x00000000,0x0000000F,0x00000013,0x1E37DF70,0x00000002,0x00000006,0x0000000C,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000001,0x00000001,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x1E37E030,0x00000005,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000001,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x7FFFFFFF,
  0x000000FF,0x000000FF,0x000000FF,0x000000FF,0x000000FF,0x000000FF,0x000000FF,0x000000FF,
  0x000000FF,0x00000000,0x00007FFF,0x00007FFF,0xFFFFFFFF,0x7FFFFFFF,0x000000FF,0x000000FF,
  0x000000FF,0x000000FF,0x000000FF,0x000000FF,0x7FFFFFFF,0x000000FF,0x000000FF,0x000000FF,
  0x000000FF,0x000000FF,0x000000FF,0x00000000,0x00000000,0x1E37E1A0,0x00000005,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000001,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x1E37E2A0,0x00000120,0x00000055,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000001,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000003,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000040,0x00000004,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000004,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000001,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,
};
#define GUIDE_WORDS (DWORD)(sizeof GUIDE / sizeof GUIDE[0])

static const DWORD CLEAR[] = {
  0x000E0004,0x16A416F0,0x00000001,0x00000001,0x0000000A,0x16A45A00,0x00000001,0x00000002,
  0x00000003,0x00000004,0x00000005,0x00000006,0x00000007,0x00000008,0x00000009,0x0000000A,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000001,0x00000001,
  0x00000001,0x00000000,0x00000000,0x00000000,0x00000000,0x00000001,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000001,0x00000001,0x00000001,0x00000001,0x00000001,0x00000001,0x00000001,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000001,0x00000001,
  0x00000001,0x00000001,0x00000001,0x00000001,0x00000001,0x00000001,0x00000001,0x00000001,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x0000000C,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x0000000C,
  0x00610043,0x0063006C,0x006C0075,0x00740061,0x006E0069,0x20260067,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,
  0x00000000,0x00000000,0x00000000,0x00000000,0xFFFFFFFF,0xFFFFFFFF,0x00000000,0xFFFFFFFF,
  0x00000000,
};
#define CLEAR_WORDS (DWORD)(sizeof CLEAR / sizeof CLEAR[0])

#define ITEMS 10
#define ITEMS_HUD_ONLY 3
static const DWORD IT_ID[16]               = { 1,2,3,4,5,6,7,8,9,10, 0,0,0,0,0,0 };
static const DWORD IT_ID_HUD_ONLY[16]      = { 8,9,10,0,0,0,0,0,0,0, 0,0,0,0,0,0 };
static const DWORD IT_TYPE_ARROW[16]       = { 1,1,1,0x21,0x26,0x27,0,1,0x2A,0x2C, 0,0,0,0,0,0 };
static const DWORD IT_TYPE_NEUTRAL[16]     = { 1,1,1,0,0,0,0,1,0,0,                0,0,0,0,0,0 };
static const DWORD IT_TYPE_HUD_ONLY[16]    = { 1,0x2A,0x2C,0,0,0,0,0,0,0,          0,0,0,0,0,0 };
static const DWORD IT_TYPE_HUD_NEUTRAL[16] = { 1,0,0,0,0,0,0,0,0,0,                0,0,0,0,0,0 };
static const DWORD IT_ALIGN[16]            = { 0,0,0,1,1,1,1,1,1,1, 0,0,0,0,0,0 };
static const DWORD IT_ALIGN_HUD[16]        = { 1,1,1,0,0,0,0,0,0,0, 0,0,0,0,0,0 };
static const DWORD IT_TRUN[16]             = { 1,1,1,1,1,1,1,1,1,1, 0,0,0,0,0,0 };
#define NAME_NEXT 0
#define NAME_DIST 1
#define NAME_ROAD 2
#define NAME_BOTH 7

static volatile BYTE *q_base;
static HANDLE q_map, q_mtx, q_funcwait, q_wake;
static volatile int q_ready, q_in_inject;
static int q_no_wake_streak, q_tripped;
static int q_active, q_hud_kind = -1;
static int q_slot = -1, q_ebid = -1, q_reg_slot = -1, q_passive_slot = -1;

static inline DWORD q_funcid(DWORD idx) { return ((DWORD)q_ebid << 16) | (idx & 0xFFFFu); }

#define LD(off)    (*(volatile DWORD *)(q_base + (off)))
#define ST(off, v) (*(volatile DWORD *)(q_base + (off)) = (DWORD)(v))

/* ============================================================================
 *  Read-only FunctionDB slot & UICommonLib.dll server-registry discovery
 * ============================================================================ */
typedef struct { void *base, *first; u32 first_protect, size, state, protect, type; } vmem_info;
static DWORD (*ce_vquery)(const void *, vmem_info *, DWORD);
static HANDLE (*ce_load_ex)(LPCWSTR, HANDLE, DWORD);

typedef struct {
  int exists;
  DWORD write_off, read_off, sync_word, word0;
  char tag[40];
  char reg_name[48];
  char reg_wake[64];
} slot_info;

static slot_info g_slots[MAX_SLOTS];

static void init_ce_helpers(void)
{
  static int looked;
  if (looked) return;
  looked = 1;
  HANDLE core = LoadLibraryW(L"coredll.dll");
  if (core) {
    ce_vquery = GetProcAddressW(core, L"VirtualQuery");
    ce_load_ex = GetProcAddressW(core, L"LoadLibraryExW");
  }
}

static int readable_span(const void *p, u32 *out_size)
{
  vmem_info m;
  if (!p || !ce_vquery) return 0;
  memset(&m, 0, sizeof m);
  if (ce_vquery(p, &m, sizeof m) < sizeof m) return 0;
  if (m.state != 0x1000u || (m.protect & 0x101u) || !(m.protect & 0xEEu)) return 0;
  u32 addr = (u32)(size_t)p;
  u32 base = (u32)(size_t)m.base;
  if (addr < base || addr - base >= m.size) return 0;
  if (out_size) *out_size = m.size - (addr - base);
  return 1;
}

static int gcd_int(int a, int b)
{
  if (a < 0) a = -a;
  if (b < 0) b = -b;
  while (b) { int t = a % b; a = b; b = t; }
  return a;
}

static int lowest_bit64(u64 m)
{
  for (int i = 0; i < MAX_SLOTS; i++) if (m & (1ULL << i)) return i;
  return 0;
}

static int contains_u16_ascii(const BYTE *buf, u32 len, const char *needle)
{
  u32 nlen = 0;
  while (needle[nlen]) nlen++;
  if (!nlen || len < nlen * 2) return 0;
  u32 lim = len - nlen * 2;
  for (u32 i = 0; i <= lim; i += 2) {
    u32 j = 0;
    for (; j < nlen; j++) {
      u16 c = (u16)(buf[i + j * 2] | (buf[i + j * 2 + 1] << 8));
      u16 d = (u16)(unsigned char)needle[j];
      if (c != d) break;
    }
    if (j == nlen) return 1;
  }
  return 0;
}

static int find_u16_at(const BYTE *buf, u32 len, const char *needle, u32 start_off)
{
  u32 nlen = 0;
  while (needle[nlen]) nlen++;
  if (!nlen || len < nlen * 2 || start_off > len - nlen * 2) return -1;
  u32 lim = len - nlen * 2;
  for (u32 i = (start_off + 1u) & ~1u; i <= lim; i += 2) {
    u32 j = 0;
    for (; j < nlen; j++) {
      u16 c = (u16)(buf[i + j * 2] | (buf[i + j * 2 + 1] << 8));
      u16 d = (u16)(unsigned char)needle[j];
      if (c != d) break;
    }
    if (j == nlen) return (int)i;
  }
  return -1;
}

static void copy_u16_to_ascii(char *dst, int cap, const BYTE *buf, u32 len, u32 off)
{
  int n = 0;
  if (!dst || cap <= 0) return;
  while (off + 1 < len && n < cap - 1) {
    u16 c = (u16)(buf[off] | (buf[off + 1] << 8));
    if (!c) break;
    dst[n++] = (c >= 32 && c < 127) ? (char)c : '?';
    off += 2;
  }
  dst[n] = 0;
}

static int is_reg_char(u16 c)
{
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
}

static int str_contains_ci(const char *s, const char *sub)
{
  for (int i = 0; s[i]; i++) {
    int j = 0;
    for (; sub[j] && s[i + j]; j++) {
      char a = s[i + j], b = sub[j];
      if (a >= 'a' && a <= 'z') a = (char)(a - 32);
      if (b >= 'a' && b <= 'z') b = (char)(b - 32);
      if (a != b) break;
    }
    if (!sub[j]) return 1;
  }
  return 0;
}

static int try_parse_registry_map(const wchar_t *name)
{
  HANDLE hm = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, 4, name);
  DWORD err = GetLastError();
  if (!hm) return 0;
  if (err != ALREADY_EXISTS) { CloseHandle(hm); return 0; }
  const BYTE *p = (const BYTE *)MapViewOfFile(hm, FILE_MAP_READ, 0, 0, 0);
  if (!p) p = (const BYTE *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0, 0);
  if (!p) { CloseHandle(hm); return 0; }
  u32 map_sz = 0;
  if (!readable_span(p, &map_sz)) {
    UnmapViewOfFile(p);
    CloseHandle(hm);
    return 0;
  }
  if (map_sz > 256u * 1024u) map_sz = 256u * 1024u;

  int ev_off[48];
  int nev = 0;
  u32 pos = 0;
  while (nev < 48) {
    int hit = find_u16_at(p, map_sz, "EVHANDLER_EVNAME_", pos);
    if (hit < 0) break;
    ev_off[nev++] = hit;
    pos = (u32)hit + 34u;
  }
  if (nev == 0) {
    UnmapViewOfFile(p);
    CloseHandle(hm);
    return 0;
  }


  int ev_dim = -1, dm_off = -1;
  for (int k = 0; k < nev; k++) {
    char tmp[64];
    copy_u16_to_ascii(tmp, sizeof tmp, p, map_sz, (u32)ev_off[k]);
    if (str_contains_ci(tmp, "EVHANDLER_EVNAME_DIMMANAGER.EXE")) ev_dim = ev_off[k];
  }
  /* Find exact NUL-terminated L"DIMMANAGER" */
  pos = 0;
  for (;;) {
    int hit = find_u16_at(p, map_sz, "DIMMANAGER", pos);
    if (hit < 0) break;
    int pre_ok = (hit < 2) || (p[hit - 2] == 0 && p[hit - 1] == 0);
    int post_off = hit + 20;
    int post_ok = (post_off + 1 < (int)map_sz) && (p[post_off] == 0 && p[post_off + 1] == 0);
    if (pre_ok && post_ok && (ev_dim < 0 || hit < ev_dim)) {
      dm_off = hit;
      if (ev_dim >= 0) break;
    }
    pos = (u32)hit + 20u;
  }

  int gap = (dm_off >= 0 && ev_dim > dm_off) ? (ev_dim - dm_off) : 0x1400;

  int stride = 0;
  for (int k = 1; k < nev; k++) stride = gcd_int(stride, ev_off[k] - ev_off[0]);
  if (stride > 0x80 && (stride % 0x80) == 0 && (ev_off[nev - 1] - ev_off[0]) < MAX_SLOTS * 0x80)
    stride = 0x80;

  int s0 = lowest_bit64(q_slots_mask);
  int ev0 = (stride > 0) ? (ev_off[0] - s0 * stride) : ev_off[0];
  int found_slot = -1;

  for (int k = 0; k < nev; k++) {
    int slot_k = (stride > 0) ? ((ev_off[k] - ev0) / stride) : s0;
    if (slot_k < 0 || slot_k >= MAX_SLOTS) continue;
    copy_u16_to_ascii(g_slots[slot_k].reg_wake, sizeof g_slots[slot_k].reg_wake, p, map_sz, (u32)ev_off[k]);
    int name_off = ev_off[k] - gap;
    if (name_off >= 0 && (u32)name_off < map_sz) {
      copy_u16_to_ascii(g_slots[slot_k].reg_name, sizeof g_slots[slot_k].reg_name, p, map_sz, (u32)name_off);
    }
    if (ev_off[k] == ev_dim || str_contains_ci(g_slots[slot_k].reg_wake, "DIMMANAGER.EXE")) {
      found_slot = slot_k;
    }
    LOG("[hudq] FuncDB slot %02d: %s (%s)", slot_k, g_slots[slot_k].reg_name, g_slots[slot_k].reg_wake);
  }
  LOG("[hudq] FuncDB registry %S: %d entries, stride=0x%x gap=0x%x ev0=0x%x reg_slot=%d",
      name, nev, (u32)stride, (u32)gap, (u32)ev0, found_slot);

  if (found_slot >= 0) q_reg_slot = found_slot;

  UnmapViewOfFile(p);
  CloseHandle(hm);
  return 1;
}

static void scan_uicommonlib_for_registry(void)
{
  BYTE *base = 0;
  u32 sz = 0;
  HANDLE hmod = 0;
  int we_loaded = 0;

  if (!car_module_range("uicommonlib.dll", &base, &sz)) {
    if (ce_load_ex) {
      hmod = ce_load_ex(L"UICommonLib.dll", 0, 1u /* DONT_RESOLVE_DLL_REFERENCES */);
      if (hmod) we_loaded = 1;
    }
    if (!car_module_range("uicommonlib.dll", &base, &sz)) {
      base = (BYTE *)0x43340000u;                     /* observed base on IHU 3.0 dim_modules.txt */
      sz = 0x69000u;
    }
  }
  LOGD("[hudq] Scanning UICommonLib.dll at %x (%x bytes, loaded=%d)", (u32)(size_t)base, sz, we_loaded);

  static char seen[48][64];
  int nseen = 0;
  u32 end = (u32)(size_t)base + sz;
  u32 cur = (u32)(size_t)base;
  int found = 0;

  while (cur < end && !found) {
    u32 avail = 0;
    if (!readable_span((const void *)(size_t)cur, &avail)) {
      cur = (cur + 0x1000u) & ~0xFFFu;
      continue;
    }
    if (cur + avail > end) avail = end - cur;
    const BYTE *p = (const BYTE *)(size_t)cur;
    u32 i = 0;
    while (i + 12 < avail) {
      u16 c = (u16)(p[i] | (p[i + 1] << 8));
      if (!is_reg_char(c)) { i += 2; continue; }
      u32 st = i;
      int n = 0, bad = 0;
      char tmp[64];
      while (i + 1 < avail && n < 62) {
        u16 ch = (u16)(p[i] | (p[i + 1] << 8));
        if (ch == 0) break;
        if (ch == '%') { bad = 1; break; }
        if (!is_reg_char(ch)) { bad = 1; break; }
        tmp[n++] = (char)ch;
        i += 2;
      }
      tmp[n] = 0;
      if (!bad && n >= 6 && n <= 60 && i + 1 < avail && p[i] == 0 && p[i + 1] == 0) {
        int pre_ok = (st < 2) || !is_reg_char((u16)(p[st - 2] | (p[st - 1] << 8)));
        if (pre_ok && (str_contains_ci(tmp, "UI_") || str_contains_ci(tmp, "FUNC") ||
                       str_contains_ci(tmp, "DB") || str_contains_ci(tmp, "SERVER"))) {
          int dup = 0;
          for (int k = 0; k < nseen; k++) if (str_eq(seen[k], tmp)) { dup = 1; break; }
          if (!dup && nseen < 48) {
            fmt(seen[nseen], sizeof seen[0], "%s", tmp);
            nseen++;
            if (str_contains_ci(tmp, "UI_FUNCDB")) LOGD("[hudq] UICommonLib str: %s", tmp);
            wchar_t wname[64];
            int q = 0;
            for (; tmp[q] && q < 63; q++) wname[q] = (wchar_t)(unsigned char)tmp[q];
            wname[q] = 0;
            if (try_parse_registry_map(wname)) { found = 1; break; }
          }
        }
      }
      i += 2;
    }
    cur += avail;
  }

  if (we_loaded && hmod) FreeLibrary(hmod);
}

static void q_discover_slot(void)
{
  if (disc_done) return;
  while (__atomic_exchange_n(&disc_busy, 1, __ATOMIC_ACQUIRE)) Sleep(10);
  if (disc_done) { __atomic_store_n(&disc_busy, 0, __ATOMIC_RELEASE); return; }

  init_ce_helpers();
  memset(g_slots, 0, sizeof g_slots);
  q_slots_mask = 0;
  q_reg_slot = -1;
  q_passive_slot = -1;

  /* Pass A: passive read-only inspection of UI_FUNCDB_QUEUE_FUNCTION_00..39 */
  int passive_hits = 0, passive_first = -1;
  int dimc_hits = 0, dimc_first = -1;
  for (int s = 0; s < MAX_SLOTS; s++) {
    wchar_t nm[48];
    wsprintfW(nm, L"UI_FUNCDB_QUEUE_FUNCTION_%02d", s);
    HANDLE hm = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, QMAP_BYTES, nm);
    DWORD he = GetLastError();
    if (!hm) continue;
    if (he != ALREADY_EXISTS) { CloseHandle(hm); continue; }
    q_slots_mask |= (1ULL << s);
    g_slots[s].exists = 1;

    const volatile BYTE *p = (const volatile BYTE *)MapViewOfFile(hm, FILE_MAP_READ, 0, 0, QMAP_BYTES);
    if (!p) p = (const volatile BYTE *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0, QMAP_BYTES);
    if (p) {
      static BYTE snap[QMAP_BYTES];
      DWORD woff = *(const volatile DWORD *)(p + OFF_WRITE);
      DWORD roff = *(const volatile DWORD *)(p + OFF_READ);
      DWORD sw   = *(const volatile DWORD *)(p + OFF_SYNC);
      DWORD w0   = *(const volatile DWORD *)(p + OFF_DATA);
      g_slots[s].write_off = woff;
      g_slots[s].read_off  = roff;
      g_slots[s].sync_word = sw;
      g_slots[s].word0     = w0;

      /* Copy snapshot for safe UTF-16 literal scanning */
      for (u32 i = OFF_DATA; i < QMAP_BYTES; i++) snap[i] = p[i];
      const BYTE *buf = snap + OFF_DATA;
      u32 blen = QMAP_BYTES - OFF_DATA;

      const char *tags[] = { "[DIM-C]", "TbTArea", "SoundArea", "NAVI_Full", "HUDStt", "DimSize" };
      int matched = 0, to = 0;
      for (int t = 0; t < (int)(sizeof tags / sizeof *tags); t++) {
        if (contains_u16_ascii(buf, blen, tags[t])) {
          matched = 1;
          if (t == 0) { dimc_hits++; if (dimc_first < 0) dimc_first = s; }
          to += fmt(g_slots[s].tag + to, (int)sizeof g_slots[s].tag - to, "%s%s", to ? "," : "", tags[t]);
        }
      }
      if (matched) {
        passive_hits++;
        if (passive_first < 0) passive_first = s;
        LOG("[hudq] Passive DIM match on slot %02d: w=%u r=%u sw=%u w0=%x tags=%s", s, woff, roff, sw, w0, g_slots[s].tag);
      }
      UnmapViewOfFile((const void *)p);
    }
    CloseHandle(hm);
  }
  if (passive_hits == 1) q_passive_slot = passive_first;
  else if (dimc_hits == 1) q_passive_slot = dimc_first;

  /* Pass B: UICommonLib.dll live shared-memory registry lookup (read-only) */
  static const wchar_t *const static_reg_names[] = {
    L"UI_FUNCDB_SERVER_INFO",
    L"UI_FUNCDB_SERVER_TABLE",
    L"UI_FUNCDB_SERVER_LIST",
    L"UI_FUNCDB_COMMON_MEMORY",
    L"UI_FUNCDB_SHARED_MEMORY",
    L"UI_FUNCDB_MANAGE_MEMORY",
    L"UI_FUNCDB_REGISTRY",
    L"UI_FUNCDB_INFO",
    L"UI_FUNCDB_MEMORY",
  };
  int reg_ok = 0;
  for (int i = 0; i < (int)(sizeof static_reg_names / sizeof *static_reg_names); i++) {
    if (try_parse_registry_map(static_reg_names[i])) { reg_ok = 1; break; }
  }
  if (!reg_ok) scan_uicommonlib_for_registry();

  LOG("[hudq] Discovery done: mask=%x_%08x reg_slot=%d passive_slot=%d (hits=%d dimc=%d)",
      (u32)(q_slots_mask >> 32), (u32)q_slots_mask, q_reg_slot, q_passive_slot, passive_hits, dimc_hits);

  if (q_reg_slot >= 0 || q_passive_slot >= 0) disc_done = 1;
  __atomic_store_n(&disc_busy, 0, __ATOMIC_RELEASE);
}

/* ============================================================================
 *  Safe FunctionDB RPC transport (no premature sw==2 reset)
 * ============================================================================ */
void hudq_crash_release(void)
{
  if (q_in_inject && q_base && q_funcwait) {
    DWORD sw = LD(OFF_SYNC);
    if (sw == 1 || sw == 4) {
      ST(OFF_SYNC, 0);
      if (sw == 4) SetEvent(q_funcwait);
    }
    q_in_inject = 0;
  }
}

static void q_note_miss(const char *reason)
{
  q_no_wake_streak++;
  if (q_no_wake_streak >= 2) {
    q_tripped = 1;
    q_active = 0;
    LOGE("[hudq] Queue slot %02d: DIMManager missed %d consecutive replies (%s); HUD paused until restart",
         q_slot, q_no_wake_streak, reason);
    set_status("Queue [s%02d]: paused (no reply)", q_slot);
  }
}

static int q_call(const DWORD *words, DWORD nwords, DWORD *ret_val, DWORD *ret_bytes)
{
  DWORD i, bytes = nwords * 4, sw, cur = 0;
  int released = 0;

  if (ret_val) *ret_val = 0;
  if (ret_bytes) *ret_bytes = 0;
  if (q_tripped) return 0;
  if (!q_base || !q_mtx || !q_funcwait || !q_wake) return 0;
  if (nwords == 0 || bytes > QCAP_BYTES) return 0;
  if (WaitForSingleObject(q_mtx, 2000) != 0) { LOGE("[hudq] Queue mutex held; skipped"); return 0; }
  sw = LD(OFF_SYNC);
  if (sw != 0) { ReleaseMutex(q_mtx); LOGD("[hudq] Queue busy (sync %u); skipped", sw); return 0; }

  for (i = 0; i < nwords; i++) ST(OFF_DATA + i * 4, words[i]);
  ST(OFF_WRITE, bytes);
  ST(OFF_READ, 0);
  q_in_inject = 1;
  ST(OFF_SYNC, 1);
  SetEvent(q_wake);
  ReleaseMutex(q_mtx);

  for (i = 0; i < 1000u; i++) {                        /* up to 5.0 s */
    sw = LD(OFF_SYNC);
    if (sw == 0) { q_in_inject = 0; q_no_wake_streak = 0; return 1; }
    if (sw == 4 && !released) {
      if (WaitForSingleObject(q_mtx, 2000) == 0) {
        if (LD(OFF_SYNC) == 4) {
          if (ret_bytes) *ret_bytes = LD(OFF_WRITE);
          if (ret_val)   *ret_val   = LD(OFF_DATA);
          ST(OFF_SYNC, 0);
          ReleaseMutex(q_mtx);
          SetEvent(q_funcwait);
          released = 1;
        } else {
          ReleaseMutex(q_mtx);
        }
      }
    } else if (sw == 2) {
      /* Server is actively executing inside DoAction: NEVER reset OFF_SYNC or signal q_funcwait here! */
    } else if (sw == 1 && i >= 200u) {
      if (WaitForSingleObject(q_mtx, 2000) == 0) { if (LD(OFF_SYNC) == 1) ST(OFF_SYNC, 0); ReleaseMutex(q_mtx); }
      q_in_inject = 0;
      LOGE("[hudq] Queue slot %02d: DimManager did not wake; restored sync=0", q_slot);
      set_status("Queue [s%02d]: no wake", q_slot);
      q_note_miss("no wake");
      return 0;
    }
    Sleep(5);
  }
  if (WaitForSingleObject(q_mtx, 2000) == 0) {
    cur = LD(OFF_SYNC);
    if (cur == 1) {
      ST(OFF_SYNC, 0);
      ReleaseMutex(q_mtx);
    } else if (cur == 4 && !released) {
      if (ret_bytes) *ret_bytes = LD(OFF_WRITE);
      if (ret_val)   *ret_val   = LD(OFF_DATA);
      ST(OFF_SYNC, 0);
      ReleaseMutex(q_mtx);
      SetEvent(q_funcwait);
      released = 1;
    } else {
      /* cur == 2 or 0: leave untouched so we never corrupt an in-flight RPC */
      ReleaseMutex(q_mtx);
    }
  }
  q_in_inject = 0;
  if (released) {
    q_no_wake_streak = 0;
  } else {
    LOGE("[hudq] Queue slot %02d: DimManager timed out (sync=%u)", q_slot, cur);
    q_note_miss("timeout");
  }
  return released;
}

static int q_inject(const DWORD *words, DWORD nwords)
{
  return q_call(words, nwords, 0, 0);
}

static void q_close_handles(void)
{
  if (q_mtx) { CloseHandle(q_mtx); q_mtx = 0; }
  if (q_funcwait) { CloseHandle(q_funcwait); q_funcwait = 0; }
  if (q_wake) { CloseHandle(q_wake); q_wake = 0; }
  if (q_base) { UnmapViewOfFile((void *)q_base); q_base = 0; }
  if (q_map) { CloseHandle(q_map); q_map = 0; }
  q_ready = 0;
}

static int q_open(void)
{
  if (q_ready) return 1;
  DWORD now = GetTickCount();
  if (!disc_done && (!disc_at || now - disc_at >= 3000u)) {
    disc_at = now | 1u;
    q_discover_slot();
  }

  /* Strict zero-guessing rule: only use a positively identified slot (registry > unique passive). */
  int cand = -1;
  if (q_reg_slot >= 0 && !(q_slot_bad & (1ULL << q_reg_slot))) cand = q_reg_slot;
  else if (q_passive_slot >= 0 && !(q_slot_bad & (1ULL << q_passive_slot))) cand = q_passive_slot;

  if (cand < 0) {
    set_status("Queue: DimManager slot not found");
    return 0;
  }

  wchar_t q_name[48], s_name[48], fw_name[48];
  wsprintfW(q_name, L"UI_FUNCDB_QUEUE_FUNCTION_%02d", cand);
  wsprintfW(s_name, L"UI_FUNCDB_QUEUE_SYNC_FUNCTION_%02d", cand);
  wsprintfW(fw_name, L"UI_FUNCDB_SERVER_FUNCWAIT_%02d", cand);

  q_map = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, QMAP_BYTES, q_name);
  DWORD err = GetLastError();
  if (!q_map || err != ALREADY_EXISTS) {
    if (q_map) { CloseHandle(q_map); q_map = 0; }
    q_slot_bad |= (1ULL << cand);
    LOGE("[hudq] Queue slot %02d missing (err=%u)", cand, err);
    set_status("Queue: slot %02d missing", cand);
    return 0;
  }
  q_base = (volatile BYTE *)MapViewOfFile(q_map, FILE_MAP_ALL_ACCESS, 0, 0, QMAP_BYTES);
  if (!q_base) {
    CloseHandle(q_map); q_map = 0;
    q_slot_bad |= (1ULL << cand);
    set_status("Queue [s%02d]: map err %u", cand, GetLastError());
    return 0;
  }
  q_mtx = CreateMutexW(0, 0, s_name);
  DWORD em = GetLastError();
  q_funcwait = CreateEventW(0, 0, 0, fw_name);
  DWORD ef = GetLastError();
  q_wake = CreateEventW(0, 0, 0, WAKE_NAME);
  DWORD ew = GetLastError();
  if (!q_mtx || !q_funcwait || !q_wake || ew != ALREADY_EXISTS) {
    LOGE("[hudq] Slot %02d sync objects missing (mtx=%x/%u fw=%x/%u wake=%x/%u)",
         cand, (u32)(size_t)q_mtx, em, (u32)(size_t)q_funcwait, ef, (u32)(size_t)q_wake, ew);
    q_close_handles();
    q_slot_bad |= (1ULL << cand);
    set_status("Queue [s%02d]: wake err %u", cand, ew);
    return 0;
  }

  q_slot = cand;
  q_ebid = cand;

  /* Live read-only verification using 0-arg DIMManager getters */
  int missing = 0;
  int exp_hud = fitted(&missing);
  DWORD t0 = GetTickCount();
  DWORD cmd = q_funcid(0x0009u);                       /* Get_HUDStatus */
  DWORD hud_st = 0, hud_bytes = 0;
  int ok = q_call(&cmd, 1, &hud_st, &hud_bytes);
  DWORD dt = GetTickCount() - t0;

  int match = ok && hud_bytes == 4 &&
              (hud_st == (DWORD)exp_hud || hud_st == 2u || hud_st == 4u || hud_st == 5u);
  if (!match) {
    LOGE("[hudq] Slot %02d verify FAILED (ok=%d bytes=%u val=%u exp=%d dt=%u ms)",
         cand, ok, hud_bytes, hud_st, exp_hud, dt);
    q_close_handles();
    q_slot_bad |= (1ULL << cand);
    q_slot = -1;
    q_ebid = -1;
    set_status("Queue: slot %02d verify failed", cand);
    return 0;
  }

  DWORD dim_sz = 0, dim_sz_b = 0, dim_conn = 0, dim_conn_b = 0;
  cmd = q_funcid(0x000Au);                             /* Get_DIMScreenSize */
  if (!q_call(&cmd, 1, &dim_sz, &dim_sz_b)) dim_sz = (DWORD)-1;
  cmd = q_funcid(0x000Cu);                             /* IsDIMConnected */
  if (!q_call(&cmd, 1, &dim_conn, &dim_conn_b)) dim_conn = (DWORD)-1;

  q_ready = 1;
  LOG("[hudq] Verified DimManager slot %02d (ebid 0x%02x): HUDStatus=%u/%d DIMSize=%u DIMConn=%u (%u ms)",
      q_slot, (u32)q_ebid, hud_st, exp_hud, dim_sz, dim_conn, dt);
  return 1;
}

/* ============================================================================
 *  UTF-16 string helpers & TbT message builders
 * ============================================================================ */
static int utf8_to_u16(u16 *out, int cap, const char *s)
{
  int n = 0;
  while (*s && n < cap - 1) {
    unsigned c = (unsigned char)*s++;
    if (c < 0x80) {
    } else if ((c & 0xE0) == 0xC0) {
      unsigned c2 = (unsigned char)*s;
      if ((c2 & 0xC0) == 0x80) { s++; c = ((c & 0x1F) << 6) | (c2 & 0x3F); } else c = '?';
    } else if ((c & 0xF0) == 0xE0) {
      unsigned c2 = (unsigned char)s[0], c3 = (unsigned char)s[1];
      if ((c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80) { s += 2; c = ((c & 0x0F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F); } else c = '?';
    } else if ((c & 0xF8) == 0xF0) {
      unsigned c2 = (unsigned char)s[0], c3 = (unsigned char)s[1], c4 = (unsigned char)s[2];
      if ((c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80 && (c4 & 0xC0) == 0x80) s += 3;
      c = 0xFFFD;
    } else c = '?';
    out[n++] = (u16)c;
  }
  out[n] = 0;
  return n;
}

static void put_name(DWORD *b, int *w, const u16 *s, int n)
{
  int i;
  DWORD cur = 0;
  b[(*w)++] = (DWORD)n;
  for (i = 0; i < n; i++) { if (i & 1) b[(*w)++] = cur | ((DWORD)s[i] << 16); else cur = s[i]; }
  if (n & 1) b[(*w)++] = cur;
}

/* ============================================================================
 *  HUD lane guidance, smart text formatting, and distance parsing helpers
 * ============================================================================ */
#define HUD_TEXT_BUDGET 20

static void parse_lanes(const char *lanes_s, DWORD *cnt_out, DWORD avail[16], DWORD route[16], DWORD high[16])
{
  /* AA LaneShape 0..9 -> TbTPic_LaneInfo 8-bit direction bitmask (45 deg/step CW):
   * 0x01=straight, 0x02=slight-R, 0x04=right, 0x08=sharp-R, 0x10=U-turn,
   * 0x20=sharp-L, 0x40=left, 0x80=slight-L. */
  static const DWORD LANE_BIT[10] = { 0x00u, 0x01u, 0x80u, 0x02u, 0x40u, 0x04u, 0x20u, 0x08u, 0x10u, 0x10u };
  int n = 0;
  DWORD any_bit = 0;
  const char *p = lanes_s ? lanes_s : "";

  *cnt_out = 0;
  for (int i = 0; i < 16; i++) avail[i] = route[i] = high[i] = 0;

  while (*p && n < 12) {
    while (*p == ' ') p++;
    if (!*p) break;
    while (*p && *p != ' ') {
      char c = *p++;
      if (c >= 'A' && c <= 'J') {
        DWORD bit = LANE_BIT[c - 'A'];
        avail[n] |= bit;
        route[n] |= bit;
        if (bit) high[n] = 1u;
      } else if (c >= '0' && c <= '9') {
        avail[n] |= LANE_BIT[c - '0'];
      }
    }
    any_bit |= avail[n];
    n++;
  }
  if (n > 0 && any_bit) *cnt_out = (DWORD)n;
}

static int utf8_chars(const char *s)
{
  int n = 0;
  while (*s) {
    if (((unsigned char)*s & 0xC0u) != 0x80u) n++;
    s++;
  }
  return n;
}

static char ascii_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int is_ascii_alpha(char c)
{
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static int is_ascii_digit(char c)
{
  return c >= '0' && c <= '9';
}

static int ci_prefix(const char *s, const char *pfx)
{
  int i = 0;
  for (; pfx[i]; i++) {
    if (ascii_lo(s[i]) != ascii_lo(pfx[i])) return 0;
  }
  return i;
}

static void trim_tail_spaces(char *s)
{
  int n = 0;
  while (s[n]) n++;
  while (n > 0 && s[n - 1] == ' ') n--;
  s[n] = 0;
}

static int hud_comb_len(const char *cdist, const char *road)
{
  return utf8_chars(cdist) + (cdist[0] && road[0] ? 1 : 0) + utf8_chars(road);
}

static int is_route_or_exit_tok(const char *tok, int len)
{
  if (len >= 2 && ascii_lo(tok[0]) == 's' && is_ascii_digit(tok[1])) return 1;
  if (len >= 3 && ascii_lo(tok[0]) == 'e' && ascii_lo(tok[1]) == 'x' && is_ascii_digit(tok[2])) return 1;
  int i = 0;
  while (i < len && i < 3 && is_ascii_alpha(tok[i])) i++;
  if (i >= 1 && i <= 3 && i + 1 < len && tok[i] == '-' && is_ascii_digit(tok[i + 1])) return 1;
  return 0;
}

static int is_cardinal_tok(const char *tok, int len)
{
  if (len != 1) return 0;
  char c = ascii_lo(tok[0]);
  return c == 'n' || c == 's' || c == 'e' || c == 'o' || c == 'w';
}

static void format_hud_text(char *out, int cap, const char *dist, const char *road)
{
  char cdist[64], croad[176], sroad[176], troad[176], hwy[176];
  int o = 0, i = 0;
  const char *p = dist ? dist : "";

  /* Stage 0: Compact distance ("1,7 km" -> "1,7km", "300 m" -> "300m"). */
  while (*p == ' ') p++;
  while (*p && o < (int)sizeof cdist - 1) {
    if (*p == ' ' && is_ascii_alpha(p[1])) { p++; continue; }
    cdist[o++] = *p++;
  }
  cdist[o] = 0;
  trim_tail_spaces(cdist);

  /* Stage 1: Strip noise first (always) - leading "vers "/"toward ", trailing " / ...". */
  p = road ? road : "";
  while (*p == ' ') p++;
  {
    int skip = 0;
    if ((skip = ci_prefix(p, "vers "))) p += skip;
    else if ((skip = ci_prefix(p, "towards "))) p += skip;
    else if ((skip = ci_prefix(p, "toward "))) p += skip;
    while (*p == ' ') p++;
  }
  o = 0;
  while (*p && o < (int)sizeof croad - 1) {
    if (p[0] == ' ' && p[1] == '/' && p[2] == ' ') break;
    croad[o++] = *p++;
  }
  croad[o] = 0;
  trim_tail_spaces(croad);

  /* Stage 2: Always shorten high-value prefixes at word boundaries. */
  o = 0;
  for (i = 0; croad[i] && o < (int)sizeof sroad - 1; ) {
    int wb = (i == 0 || croad[i - 1] == ' ' || croad[i - 1] == '-' || croad[i - 1] == '/');
    int m;
    if (wb && (m = ci_prefix(croad + i, "Autoroute "))) {
      if (o < (int)sizeof sroad - 2) { sroad[o++] = 'A'; sroad[o++] = '-'; }
      i += m;
      continue;
    }
    if (wb && (m = ci_prefix(croad + i, "Sortie "))) {
      i += m;
      while (croad[i] == ' ') i++;
      if (o < (int)sizeof sroad - 2) {
        sroad[o++] = 'S';
        if (!is_ascii_digit(croad[i])) sroad[o++] = ' ';
      }
      continue;
    }
    if (wb && (m = ci_prefix(croad + i, "Exit "))) {
      i += m;
      while (croad[i] == ' ') i++;
      if (o < (int)sizeof sroad - 3) {
        sroad[o++] = 'E'; sroad[o++] = 'x';
        if (!is_ascii_digit(croad[i])) sroad[o++] = ' ';
      }
      continue;
    }
    if (wb && (m = ci_prefix(croad + i, "Sainte-"))) {
      if (o < (int)sizeof sroad - 4) { sroad[o++] = 'S'; sroad[o++] = 't'; sroad[o++] = 'e'; sroad[o++] = '-'; }
      i += m;
      continue;
    }
    if (wb && (m = ci_prefix(croad + i, "Saint-"))) {
      if (o < (int)sizeof sroad - 3) { sroad[o++] = 'S'; sroad[o++] = 't'; sroad[o++] = '-'; }
      i += m;
      continue;
    }
    if (wb && (m = ci_prefix(croad + i, "Saint "))) {
      if (o < (int)sizeof sroad - 3) { sroad[o++] = 'S'; sroad[o++] = 't'; sroad[o++] = ' '; }
      i += m;
      continue;
    }
    if (croad[i] == ' ' && o > 0 && sroad[o - 1] == ' ') { i++; continue; }
    sroad[o++] = croad[i++];
  }
  sroad[o] = 0;
  trim_tail_spaces(sroad);

  const char *final_road = sroad;

  /* Stage 3: Readability guard - drop redundant street-type prefixes only if over budget. */
  if (hud_comb_len(cdist, sroad) > HUD_TEXT_BUDGET) {
    static const char *const drop_pfx[] = {
      "Rue de la ", "Rue de l'", "Rue des ", "Rue du ", "Rue ",
      "Boulevard ", "Boul. ", "Boul ",
      "Avenue ", "Ave. ", "Av. ",
      "Chemin ", "Ch. ",
      "Place ", "Pl. "
    };
    o = 0;
    for (i = 0; sroad[i] && o < (int)sizeof troad - 1; ) {
      int wb = (i == 0 || sroad[i - 1] == ' ');
      int dropped = 0;
      if (wb) {
        for (int k = 0; k < (int)(sizeof drop_pfx / sizeof drop_pfx[0]); k++) {
          int m = ci_prefix(sroad + i, drop_pfx[k]);
          if (m) {
            int rem = i + m;
            while (sroad[rem] == ' ') rem++;
            if (sroad[rem]) { i = rem; dropped = 1; break; }
          }
        }
      }
      if (dropped) continue;
      if (sroad[i] == ' ' && o > 0 && troad[o - 1] == ' ') { i++; continue; }
      troad[o++] = sroad[i++];
    }
    troad[o] = 0;
    trim_tail_spaces(troad);
    if (troad[0]) final_road = troad;
  }

  /* Stage 4: If still over budget, prefer exit/route tokens over trailing municipal street. */
  if (hud_comb_len(cdist, final_road) > HUD_TEXT_BUDGET) {
    int ho = 0, prev_was_hwy = 0;
    p = final_road;
    while (*p) {
      while (*p == ' ') p++;
      if (!*p) break;
      const char *ts = p;
      while (*p && *p != ' ') p++;
      int tl = (int)(p - ts);
      int keep_hwy = is_route_or_exit_tok(ts, tl);
      int keep_card = prev_was_hwy && is_cardinal_tok(ts, tl);
      if (keep_hwy || keep_card) {
        if (ho > 0 && ho < (int)sizeof hwy - 1) hwy[ho++] = ' ';
        for (int k = 0; k < tl && ho < (int)sizeof hwy - 1; k++) hwy[ho++] = ts[k];
        prev_was_hwy = keep_hwy;
      } else {
        prev_was_hwy = 0;
      }
    }
    hwy[ho] = 0;
    if (hwy[0]) final_road = hwy;
  }

  fmt(out, cap, "%s%s%s", cdist, (cdist[0] && final_road[0]) ? " " : "", final_road);
}

static int parse_dist_m(const char *s)
{
  const char *p = s ? s : "";
  unsigned int ip = 0, fp = 0, fdiv = 1;
  int have_digit = 0;

  while (*p == ' ') p++;
  while (is_ascii_digit(*p)) {
    if (ip < 1000000u) ip = ip * 10u + (unsigned int)(*p - '0');
    have_digit = 1;
    p++;
  }
  if (*p == '.' || *p == ',') {
    p++;
    while (is_ascii_digit(*p)) {
      if (fdiv < 1000u) { fp = fp * 10u + (unsigned int)(*p - '0'); fdiv *= 10u; }
      have_digit = 1;
      p++;
    }
  }
  if (!have_digit) return -1;
  while (*p == ' ') p++;

  int scale = 0;
  if (ci_prefix(p, "km")) scale = 10000;       /* x1000.0 m */
  else if (ci_prefix(p, "mi")) scale = 16093;  /* x1609.3 m */
  else if (ci_prefix(p, "ft")) scale = 3;      /* x0.3048 m (scaled by 10 -> 3) */
  else if (ci_prefix(p, "yd")) scale = 9;      /* x0.9144 m (scaled by 10 -> 9) */
  else if (ascii_lo(p[0]) == 'm' && !is_ascii_alpha(p[1])) scale = 10;
  else return -1;

  if (ip > 200000u) return 2000000;
  u32 total_d = ip * (u32)scale;
  u32 m = total_d / 10u + ((total_d % 10u) * fdiv + fp * (u32)scale) / (fdiv * 10u);
  if (m > 2000000u) m = 2000000u;
  return (int)m;
}

static int q_guide(DWORD sym, DWORD rdir, DWORD cdir, DWORD cdsp, DWORD kl, const char *lanes_s, DWORD route, DWORD cross)
{
  static DWORD g[GUIDE_WORDS];
  DWORD lcnt = 0, lavail[16], lroute[16], lhigh[16];
  memcpy(g, GUIDE, sizeof g);
  g[0]          = q_funcid(0x000Du);
  g[W_CROSSNO]  = cross;
  g[W_ROUTESEQ] = route;
  g[W_SYMTYPE]  = sym;
  g[W_CONNDIR]  = cdir;
  g[W_ROUTEDIR] = rdir;
  g[W_KEEPLEFT] = kl;
  g[W_CROSSDSP] = cdsp;
  /* Populate TbTPic_LaneInfo from AA lanes; preserve ThreeImagesArea (words 85..149)! */
  parse_lanes(lanes_s, &lcnt, lavail, lroute, lhigh);
  g[W_LANECNT] = lcnt;
  for (int k = 0; k < 16; k++) {
    g[W_LANE_AVAIL + k] = lavail[k];
    g[W_LANE_ROUTE + k] = lroute[k];
    g[W_LANE_HIGH + k]  = lhigh[k];
  }
  g[W_LANE_KL] = kl;
  log_flush();
  return q_inject(g, GUIDE_WORDS);
}

#define HUD_AMB_ARROW 0u
#define HUD_AMB_HIDE  2u

static int q_tbt(const char *dist, const char *road, const DWORD *it_type, DWORD route, DWORD crossNo, DWORD ambNo, int combined)
{
  static DWORD a[6 + 6 * 16 + 16 * 128 + 5];
  static u16 names16[16][180];
  static char both[240];
  int len[16], i, w = 0;
  int hud_only = (g_set.dim_tbt_mode == 1);
  const DWORD *it_id = hud_only ? IT_ID_HUD_ONLY : IT_ID;
  const DWORD *it_align = hud_only ? IT_ALIGN_HUD : IT_ALIGN;

  memset(len, 0, sizeof len);
  if (g_set.dim_tbt_mode == 0) {
    len[NAME_NEXT] = utf8_to_u16(names16[NAME_NEXT], 180, "Next:");
    len[NAME_DIST] = utf8_to_u16(names16[NAME_DIST], 180, dist);
    len[NAME_ROAD] = utf8_to_u16(names16[NAME_ROAD], 180, road);
  }
  if (combined) {
    if (g_set.hud_short_text) format_hud_text(both, sizeof both, dist, road);
    else fmt(both, sizeof both, "%s%s%s", dist, (dist[0] && road[0]) ? " " : "", road);
    int slot = hud_only ? 0 : NAME_BOTH;
    len[slot] = utf8_to_u16(names16[slot], 180, both);
  }

  a[w++] = q_funcid(0x0004u);
  a[w++] = 1;
  a[w++] = 1;
  a[w++] = 1;
  a[w++] = hud_only ? ITEMS_HUD_ONLY : ITEMS;
  a[w++] = 1;
  for (i = 0; i < 16; i++) a[w++] = it_id[i];
  for (i = 0; i < 16; i++) a[w++] = it_type[i];
  for (i = 0; i < 16; i++) a[w++] = it_align[i];
  for (i = 0; i < 16; i++) a[w++] = IT_TRUN[i];
  for (i = 0; i < 16; i++) a[w++] = 0;
  for (i = 0; i < 16; i++) a[w++] = (DWORD)len[i];
  for (i = 0; i < 16; i++) put_name(a, &w, names16[i], len[i]);
  a[w++] = route;
  a[w++] = crossNo;
  a[w++] = 0xFFFFFFFF;
  a[w++] = ambNo;
  a[w++] = 1u;
  return q_inject(a, (DWORD)w);
}

static const DWORD *q_arrow_types(void)   { return g_set.dim_tbt_mode == 1 ? IT_TYPE_HUD_ONLY    : IT_TYPE_ARROW; }
static const DWORD *q_neutral_types(void) { return g_set.dim_tbt_mode == 1 ? IT_TYPE_HUD_NEUTRAL : IT_TYPE_NEUTRAL; }
static int q_arrow(const char *dist, const char *road, DWORD route, DWORD cross)    { return q_tbt(dist, road, q_arrow_types(), route, cross, HUD_AMB_ARROW, 1); }
static int q_neutral(const char *dist, const char *road, int combined, DWORD route) { return q_tbt(dist, road, q_neutral_types(), route, 0xFFFFFFFFu, HUD_AMB_ARROW, combined); }

static int q_deactivate(void)
{
  static DWORD d[CLEAR_WORDS];
  memcpy(d, CLEAR, sizeof d);
  d[0] = q_funcid(0x0004u);
  d[2] = 0;
  d[4] = 0;
  return q_inject(d, CLEAR_WORDS);
}

static int q_delete_route(DWORD seq)
{
  DWORD d[2];
  d[0] = q_funcid(0x000Fu);
  d[1] = seq;
  return q_inject(d, 2);
}

static int cb_draw(const arrow_look *l, unsigned route, unsigned cross)
{
  return q_guide(l->sym, l->rdir, l->cdir, l->cdsp, l->kl, l->lanes, route, cross);
}
static int cb_show(const char *dist, const char *road, unsigned route, unsigned cross)
{
  return q_arrow(dist, road, route, cross);
}
static int cb_words(const char *dist, const char *road, unsigned route)
{
  return q_neutral(dist, road, 1, route);
}
static int cb_clear(void) { return q_deactivate(); }
static int cb_forget(unsigned route) { return q_delete_route(route); }
static void cb_say(int detail, const char *line)
{
  log_line(detail ? AA_DETAIL : AA_INFO, "[hudq] [s%02d] %s", q_slot, line);
}
static const arrow_out HUD_ARROWS = { cb_draw, cb_show, cb_words, cb_clear, cb_forget, cb_say };

/* ============================================================================
 *  Persistent Queue HUD thread (hud_way: 0 Helper [hud.c], 1 Queue, 2 Q-Test)
 * ============================================================================ */
static int hudq_dist_limit_m(void)
{
  if (g_set.hud_dist_mode == 1) return 1000;
  if (g_set.hud_dist_mode == 2) return 500;
  if (g_set.hud_dist_mode == 3) return -1;
  return 0;
}

static DWORD hudq_thread(void *unused)
{
  static ui_state u;
  int q_last_mode = 0, q_last_preload = -1, q_last_wait = -1, q_last_dist = -1;
  char last_status[120];
  DWORD q_test_begin = 0;
  (void)unused;
  last_status[0] = 0;

  for (u32 i = 0; ; i++, Sleep(200)) {
    int mode = (!closing && g_set.hud_guidance) ? g_set.hud_way : 0;   /* 0: off/helper, 1: Queue, 2: Q-Test */
    int preload = g_set.hud_preload != 0;
    int dist_mode = g_set.hud_dist_mode;
    DWORD wait_ms = (g_set.hud_switch_ms >= 1000 && g_set.hud_switch_ms <= 4000) ? (DWORD)g_set.hud_switch_ms : 2400u;

    if (mode != q_last_mode || preload != q_last_preload || (int)wait_ms != q_last_wait || dist_mode != q_last_dist) {
      if (mode != q_last_mode) {
        if (q_ready && !q_tripped) {
          arrows_drop(&HUD_ARROWS);
          q_active = 0;
        }
        if (mode == 2) {
          q_test_begin = GetTickCount();
          set_status("Q-Test: discovering slot...");
          LOG("[hudq] Q-Test started");
        } else if (mode == 1) {
          if (q_slot >= 0) set_status("Queue [s%02d]: waiting for route", q_slot);
          else set_status("Queue: discovering slot...");
        } else {
          status_line[0] = 0;
        }
        last_status[0] = 0;
      }
      LOG("[hudq] mode %d -> %d, preload=%d, wait=%u ms, dist_mode=%d", q_last_mode, mode, preload, (u32)wait_ms, dist_mode);
      q_last_mode = mode;
      q_last_preload = preload;
      q_last_wait = (int)wait_ms;
      q_last_dist = dist_mode;
    }

    if (mode != 1 && mode != 2) continue;

    if (q_tripped) {
      char pst[120];
      if (q_slot >= 0) fmt(pst, sizeof pst, "Queue [s%02d]: paused (no reply)", q_slot);
      else fmt(pst, sizeof pst, "Queue: paused (no reply)");
      if (!str_eq(pst, last_status)) {
        fmt(last_status, sizeof last_status, "%s", pst);
        set_status("%s", pst);
      }
      continue;
    }

    if (q_hud_kind < 0 && i % 10 == 0) {
      int missing = 0;
      int k = fitted(&missing);
      if (!missing) {
        q_hud_kind = k;
        LOG("[hudq] Queue: car GetHeadUpDisplay=%d", k);
      }
    }
    if (!q_open()) { Sleep(1500); continue; }

    int want = 0, sign = 0, merge_side = 0, exit_angle = 0, phone = 0;
    const char *dist_s = "", *road_s = "", *lanes_s = "";
    DWORD now = GetTickCount();

    if (mode == 1) {
      session_ui(&u);
      phone = (u.stage == AA_RUNNING);
      sign = (u.sign > 0 && u.sign < AA_SIGNS) ? u.sign : 0;
      want = (phone && u.guiding && sign);
      merge_side = u.merge_side;
      exit_angle = u.exit_angle;
      dist_s = u.distance;
      road_s = u.turn;
      lanes_s = g_set.hud_lanes ? u.lanes : "";
    } else {
      DWORD elapsed = (now - q_test_begin) % 24000u;
      phone = 1;
      if (elapsed < 12000u) {
        sign = AA_SIGN_RIGHT;
        dist_s = "300 m";
        road_s = "Right Turn Test";
        lanes_s = g_set.hud_lanes ? "1 F" : "";
      } else {
        sign = AA_SIGN_LEFT;
        dist_s = "150 m";
        road_s = "Left Turn Test";
        lanes_s = g_set.hud_lanes ? "E 1" : "";
      }
      merge_side = 0;
      exit_angle = 0;
      want = 1;
    }

    int dlim = (mode == 1) ? hudq_dist_limit_m() : 0;
    arrow_in in;
    memset(&in, 0, sizeof in);
    in.now = now;
    in.wait = wait_ms;
    in.ahead = preload && dlim >= 0;
    in.phone = phone;
    in.guiding = want;
    in.sign = sign;
    in.side = merge_side;
    in.angle = exit_angle;
    in.dist_m = parse_dist_m(dist_s);
    in.dist_limit = dlim;
    in.straight = (sign == AA_SIGN_STRAIGHT);
    in.style = (g_set.hud_short_text != 0) | (g_set.dim_tbt_mode << 1);
    in.dist = dist_s;
    in.road = road_s;
    if (want) {
      DWORD sym = 1u, rdir = 0u, cdir = 0u, cdsp = 0u, kl = 0u;
      in.has_arrow = map_dir(sign, merge_side, exit_angle, &sym, &rdir, &cdir, &cdsp, &kl);
      in.look.sym = sym;
      in.look.rdir = rdir;
      in.look.cdir = cdir;
      in.look.cdsp = cdsp;
      in.look.kl = kl;
      fmt(in.look.lanes, sizeof in.look.lanes, "%s", lanes_s);
    }

    arrows_tick(&HUD_ARROWS, &in);
    int act = arrows_active();
    int kept = arrows_kept();
    int busy = arrows_drawing();
    q_active = act != 0;

    char st[120];
    if (mode == 2) {
      const char *dir = sign == AA_SIGN_RIGHT ? "RIGHT" : "LEFT";
      if (preload && kept < ARROWS) fmt(st, sizeof st, "Q-Test [s%02d]: %s %s (%d/7)", q_slot, dir, dist_s, kept);
      else fmt(st, sizeof st, "Q-Test [s%02d]: showing %s %s", q_slot, dir, dist_s);
    } else if (act == 2) {
      if (preload) fmt(st, sizeof st, "Queue [s%02d]: active (%d/7)", q_slot, kept);
      else fmt(st, sizeof st, "Queue [s%02d]: active", q_slot);
    } else if (act == 1) {
      fmt(st, sizeof st, "Queue [s%02d]: active (words)", q_slot);
    } else if (want && dlim < 0) {
      fmt(st, sizeof st, "Queue [s%02d]: muted (Never)", q_slot);
    } else if (want && dlim > 0) {
      if (dlim >= 1000 && dlim % 1000 == 0) fmt(st, sizeof st, "Queue [s%02d]: waiting (>%d km)", q_slot, dlim / 1000);
      else fmt(st, sizeof st, "Queue [s%02d]: waiting (>%d m)", q_slot, dlim);
    } else if (preload && kept == ARROWS) {
      fmt(st, sizeof st, "Queue [s%02d]: ready (%d/7)", q_slot, kept);
    } else if (preload && (busy || kept > 0)) {
      fmt(st, sizeof st, "Queue [s%02d]: warming (%d/7)", q_slot, kept);
    } else {
      fmt(st, sizeof st, "Queue [s%02d]: waiting for route", q_slot);
    }
    if (!str_eq(st, last_status)) {
      fmt(last_status, sizeof last_status, "%s", st);
      set_status("%s", st);
    }
  }
  return 0;
}

void hudq_start(void)
{
  int none = 0;
  if (!g_set.hud_guidance || (g_set.hud_way != 1 && g_set.hud_way != 2)) return;
  if (!__atomic_compare_exchange_n(&state, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
  if (!thread_start("head-up display queue", hudq_thread, 0, 0, 252)) __atomic_store_n(&state, 0, __ATOMIC_RELEASE);
}

void hudq_end(void)
{
  closing = 1;
  if (q_ready && !q_tripped) {
    if (q_active) { q_deactivate(); q_active = 0; }
    q_delete_route(ARROW_STORE + 0xFFFFu);
  }
}

void hudq_status(char *to, int cap)
{
  if (!to || cap <= 0) return;
  if (!g_set.hud_guidance || g_set.hud_way == 0) { to[0] = 0; return; }
  const char *def = g_set.hud_way == 1 ? "Queue: waiting for route" : "Q-Test: starting...";
  const char *s = status_line[0] ? status_line : def;
  int i = 0;
  for (; s[i] && i < cap - 1; i++) to[i] = s[i];
  to[i] = 0;
}
