/* logos.c - the logos of the stations, fetched by the car itself: only if the user has switched that on (station_logos). A package has none: they are the stations' trade marks.
 *
 * Stations lay them out for radios in cars, by RadioDNS (ETSI TS 103 270 and TS 102 818): a list with the names and codes of their stations and, for each, its logo in several sizes. Whose list is where
 * is in the names of the internet: <frequency in 10 kHz>.<PI>.<country>.fm.radiodns.org is another name for the broadcaster, and _radiospi._tcp. of that one tells its server. The country is the first
 * digit of the PI and the ECC, which the unit does not tell: in Europe it is one of e0 to e4, and the one that has an answer is right, as the frequency has to fit too. It is the same for every station with
 * that digit. The unit's own gethostbyname tells no such names, so they are asked of dns.google over TLS. DAB stations would need the number of their ensemble, which the unit does not tell either: they
 * are found if their broadcaster is on FM too. In the Netherlands some are not, so there the lists of the national ones are written down here and fetched whole (seen on 2 January 2027).
 *
 * From another broadcaster's list only the logos of stations that this radio knows are fetched. A list that says one agrees to terms by using it (the BBC's) is left alone: a program cannot agree for
 * its user. So is a server that wants to know its clients (Radioplayer's). A logo is fetched once and kept beside the settings. logos.txt has, with the number of its file, each code (#e383c7) and each
 * name, as web_key makes it; ?83c7 is a station that has none, and &8 the ECC of the stations that begin with 8. The code goes first: two stations of one list may have the same short name, and on FM
 * many call themselves otherwise. All goes over TLS with the certificate checked (core/web.c). Without internet the letters stay, and it is tried again. */
#include "unit.h"
#include "../ihu/thread.h"
#include "../core/web.h"
#include "roots.h"

enum { LIST = 1024 * 1024, LOGO = 48 * 1024, MOST = 80, TEXT = 24000, FIRST = 20000, AGAIN = 60000, TRIES = 10 };
static const char *const lists[] = { "npo", "talpa_network_radio", "qmusic", "radio_corp", "business_nieuws_holding_b_v", "kink", "sublime" };
enum { LISTS = sizeof lists / sizeof *lists };
typedef struct { char keys[WEB_KEYS][40]; char host[100], path[200]; int n; } logo;
static logo *todo;
static int todo_n;
static char text[TEXT], shown[TEXT];                   /* "|qmusic=3|qmusicnonstop=4|": the shell looks at `shown` */
static int text_n, done, files;                        /* done: a bit for each list that is here as a whole */
static volatile int tired;                             /* it did not work so often that it is left for the next run */
static volatile int news, runs, now;                   /* now: 1 it is being fetched, 2 it did not work, 3 it has been done */
static lock lk;
static volatile int lk_made;

void *web_room(u32 n) { return ihu_alloc(n); }
void web_room_back(void *p) { ihu_free(p); }

static void file_name(wchar_t *w, int i) { if (i) wsprintfW(w, L"%slogo%03d.png", g_data, i); else wsprintfW(w, L"%slogos.txt", g_data); }
static int put_file(int i, const void *p, u32 n)
{
  wchar_t w[320];
  DWORD put = 0;
  file_name(w, i);
  HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (f == INVALID_HANDLE_VALUE) return 0;
  WriteFile(f, p, n, &put, 0);
  CloseHandle(f);
  return put == n;
}
static void show(void)
{
  lock_in(&lk); memcpy(shown, text, (u32)text_n + 1); lock_out(&lk);
  __atomic_add_fetch(&news, 1, __ATOMIC_RELEASE);
}
static void keep(void)                                 /* "<done> <files> |name=number|..." */
{
  static char b[TEXT + 40];
  put_file(0, b, (u32)fmt(b, sizeof b, "3 %d %d %s", done, files, text));
}
static void take(void)
{
  wchar_t w[320];
  DWORD n = 0;
  text[0] = '|'; text[1] = 0; text_n = 1; done = files = 0;
  file_name(w, 0);
  char *b = ihu_file_exists(w) ? (char *)ihu_read_file(w, &n) : 0;
  if (b && n > 7 && n < TEXT + 30 && b[0] == '3' && b[1] == ' ') {
    u32 i = 2; int v[2] = { 0, 0 };
    for (int k = 0; k < 2; k++, i++) for (; i < n && b[i] >= '0' && b[i] <= '9'; i++) v[k] = v[k] * 10 + b[i] - '0';
    if (i < n && b[i] == '|' && n - i < TEXT && v[1] >= 0 && v[1] < 1000) { done = v[0]; files = v[1]; text_n = (int)(n - i); memcpy(text, b + i, n - i); text[text_n] = 0; }
  }
  if (b) ihu_free(b);
}
static int value(const char *in, const char *key)      /* the number behind it, -1: it is not there */
{
  u32 n = (u32)strlen(key);
  for (const char *p = in; *p; p++) if (*p == '|') {
    u32 i = 0;
    while (i < n && p[1 + i] == key[i]) i++;
    if (i < n || p[1 + n] != '=') continue;
    int v = 0;
    for (p += n + 2; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0';
    return v;
  }
  return -1;
}
static int add(const char *key, int v)
{
  if (text_n + 60 > TEXT || value(text, key) >= 0) return 0;
  text_n += fmt(text + text_n, TEXT - text_n, "%s=%d|", key, v);
  return 1;
}
static void none(u32 code) { char key[16]; fmt(key, sizeof key, "?%04x", code); add(key, 0); }
static int code_key(const char *in, u32 code, char *key, int cap)      /* 0: its country is not known. With DAB some have the ECC in front */
{
  char digit[4];
  fmt(digit, sizeof digit, "&%x", code >> 12 & 15);
  int ecc = code > 0xFFFF ? (int)(code >> 16) : value(in, digit);
  if (!code || ecc < 0) return 0;
  fmt(key, cap, "#%02x%04x", ecc, code & 0xFFFF);
  return 1;
}
static int is_open(const char *in, u32 code, u32 khz)  /* 1: an FM station that has not been looked for */
{
  char key[16];
  if (!khz || !code || code > 0xFFFF) return 0;
  if (code_key(in, code, key, sizeof key) && value(in, key) >= 0) return 0;
  fmt(key, sizeof key, "?%04x", code);
  return value(in, key) < 0;
}

static int only_ours;                                  /* of this list only the stations that the radio knows */
static void found(void *unused, const char keys[][40], int n, const char *at)
{
  (void)unused;
  if (todo_n >= MOST) return;
  logo *l = &todo[todo_n];
  int ours = !only_ours;
  u32 code, khz, h = 0;
  char name[56], key[16];
  for (int i = 0; !ours && tuner_code(i, &code, &khz, name, sizeof name); i++) if (code_key(text, code, key, sizeof key)) for (int k = 0; k < n && !ours; k++) ours = str_eq(key, keys[k]);
  l->n = 0;
  for (int i = 0; i < n && ours; i++) if (value(text, keys[i]) < 0) fmt(l->keys[l->n++], 40, "%s", keys[i]);
  if (!l->n) return;
  while (at[h] != '/') h++;
  if (h >= sizeof l->host) return;
  memcpy(l->host, at, h); l->host[h] = 0;
  fmt(l->path, sizeof l->path, "%s", at + h);
  todo_n++;
}

static int s_send(void *c, const u8 *p, u32 n) { return net_web_send(*(u32 *)c, p, n); }
static int s_recv(void *c, u8 *p, u32 n) { return net_web_recv(*(u32 *)c, p, n); }
static int get(const char *host, const char *path, u8 *out, u32 cap)
{
  char why[100];
  u32 s;
  WORD t[8];                                           /* year, month, day of the week, day, hour, minute, second, ms. UTC */
  GetSystemTime(t);
  if (!net_web_open(host, &s, why, sizeof why)) { LOG("[logos] %s: %s", host, why); return -1; }
  u32 y = t[0] - (t[1] < 3), m = (t[1] + 9u) % 12u, days = y * 365 + y / 4 - y / 100 + y / 400 + (m * 153 + 2) / 5 + t[3] + 59;      /* since 1 January of the year 0 */
  web_io io = { &s, s_send, s_recv, roots, sizeof roots / sizeof *roots, days, t[4] * 3600u + t[5] * 60u + t[6], { 0 } };
  random_bytes(io.seed, sizeof io.seed);
  int n = web_get(&io, host, path, out, cap, why, sizeof why);
  net_web_close(s);
  if (n < 0) LOG("[logos] %s: %s", host, why);
  return n;
}

static int wanted(void) { return g_set.station_logos && g_set.station_bar && !old_unit(); }
/* One list and its logos. 1: it is done; 0: some did not come; -1: it could not be fetched; -2: it is not for us */
static int fetch_list(const char *host, int ours, u8 *b)
{
  int got = 0, bad = 0, n = get(host, "/radiodns/spi/3.1/SI.xml", b, LIST);
  if (n < 0) return n;
  todo_n = 0; only_ours = ours;
  int all = web_stations((const char *)b, (u32)n, found, 0);
  if (all < 0) { LOG("[logos] %s: who uses it agrees to its terms. It is left alone", host); return -2; }
  for (int k = 0; k < todo_n && wanted(); k++) {
    logo *l = &todo[k];
    n = get(l->host, l->path, b, LOGO);
    if (n == -2) continue;
    if (n >= 0 && !web_png(b, (u32)n, 128)) { LOG("[logos] %s: not a PNG of that size", l->host); continue; }
    if (n < 0 || text_n + WEB_KEYS * 46 > TEXT || files >= 999 || !put_file(files + 1, b, (u32)n)) { if (++bad > 2) break; continue; }
    files++; got++;
    for (int j = 0; j < l->n; j++) add(l->keys[j], files);
    keep(); show();
    Sleep(50);
  }
  LOG("[logos] %s: %d stations with a logo, %d fetched, %d not", host, all, got, bad);
  return !bad && wanted();
}
static int ask_name(const char *name, int type, char *out, int cap, u8 *b)      /* as web_answer */
{
  char path[200];
  fmt(path, sizeof path, "/resolve?name=%s&type=%d", name, type);
  int n = get("dns.google", path, b, LOGO);
  return n < 0 ? -1 : web_answer((const char *)b, (u32)n, type, out, cap);
}
static int find_server(u32 code, u32 khz, char *host, int cap, u8 *b)      /* 1; 0: it has none; -1: no answer */
{
  char name[160], owner[100], digit[4];
  fmt(digit, sizeof digit, "&%x", code >> 12 & 15);
  int ecc = value(text, digit), r = 0;
  for (int e = ecc < 0 ? 0xE0 : ecc; e <= (ecc < 0 ? 0xE4 : ecc) && !r && wanted(); e++) {
    fmt(name, sizeof name, "%05u.%04x.%x%02x.fm.radiodns.org", khz / 10, code, code >> 12 & 15, e);
    r = ask_name(name, 5, owner, sizeof owner, b);
    if (r > 0 && ecc < 0) add(digit, e);
  }
  if (r <= 0) return wanted() ? r : -1;
  for (int i = 0; i < 2; i++) {
    fmt(name, sizeof name, "%s._tcp.%s", i ? "_radioepg" : "_radiospi", owner);
    r = ask_name(name, 33, host, cap, b);
    if (r) return r;
    if (!i && strlen(owner) > 24 && str_eq(owner + strlen(owner) - 24, ".radiodns.metadata.radio")) { fmt(host, cap, "%s", owner); return 1; }      /* these name port 80 only, and have 443 too */
  }
  return 0;
}
#define DUTCH 0xE3                                     /* of the stations that begin with 8 */
static int dutch_due(const char *in) { return value(in, "&8") == DUTCH && done != (1 << LISTS) - 1; }

static int round_of_it(u8 *b, int try)                 /* 1: nothing is left to look for */
{
  static char been[12][100];
  int been_n = 0, lost = 0, left = 0, fm = 0, seen = 0;
  char host[100], name[56];
  u32 code, khz;
  for (int i = 0; wanted() && tuner_code(i, &code, &khz, name, sizeof name); i++) {
    if (dutch_due(text) && !seen) {
      seen = 1;
      for (int k = 0; k < LISTS && wanted(); k++) {
        if (done >> k & 1) continue;
        fmt(host, sizeof host, "%s.radiodns.metadata.radio", lists[k]);
        int r = fetch_list(host, 0, b);
        if (r > 0 || r == -2 || (!r && try == TRIES - 1)) done |= 1 << k; else left = 1;
        if (r >= 0) lost = -99;
        if (r == -1 && ++lost > 1) return 0;           /* the internet is gone, most likely */
        keep();
      }
    }
    fm += khz && code;
    if (!is_open(text, code, khz)) continue;
    int r = find_server(code, khz, host, sizeof host, b), k = 0;
    if (r < 0) { left = 1; if (++lost > 1) return 0; continue; }
    lost = -99;
    if (r) {
      if (dutch_due(text) && !seen) { i--; continue; } /* this was the first one: now those lists, and then it again */
      for (k = 0; k < LISTS; k++) { char of[100]; fmt(of, sizeof of, "%s.radiodns.metadata.radio", lists[k]); if (str_eq(of, host)) break; }
      if (k == LISTS) {
        for (k = 0; k < been_n && !str_eq(been[k], host); k++) { }
        if (k == been_n) {
          r = fetch_list(host, 1, b);
          if (been_n < 12) fmt(been[been_n++], 100, "%s", host);
          if ((r == -1 || !r) && try < 2) { left = 1; been_n -= been_n > 0; continue; }
        }
      }
    }
    if (is_open(text, code, khz)) { none(code); keep(); }
    Sleep(50);
  }
  if (!fm && wanted()) LOG("[logos] no station of FM is known yet: the radio has not told its lists");
  return !left && fm && wanted();
}
static int is_due(const char *in)
{
  u32 code, khz;
  char name[56];
  if (dutch_due(in)) return 1;
  for (int i = 0; tuner_code(i, &code, &khz, name, sizeof name); i++) if (is_open(in, code, khz)) return 1;
  return 0;
}
static DWORD run(void *unused)
{
  (void)unused;
  u8 *b = 0;
  touch_stack(10);
  take();
  if (now) {                                           /* chosen anew: who had none may have one by now */
    int o = 1;
    for (int i = 1; i < text_n; ) { int e = i; while (e < text_n && text[e] != '|') e++; if (text[i] != '?') { memmove(text + o, text + i, (u32)(e + 1 - i)); o += e + 1 - i; } i = e + 1; }
    text[text_n = o] = 0;
  }
  show();
  int ends = 0;
  for (int i = 0; i < TRIES && wanted() && !ends; i++) {
    for (u32 t = GetTickCount(); GetTickCount() - t < (i ? AGAIN : now ? 0u : FIRST) && wanted(); ) Sleep(200);      /* the unit has enough to do as it starts; chosen just now: at once */
    if (!wanted()) break;
    if (!now && !is_due(text)) { now = text_n > 1 ? 3 : 0; ends = 1; break; }
    if (!b && !(b = ihu_alloc(LIST))) break;
    if (!todo && !(todo = ihu_alloc(MOST * sizeof *todo))) break;
    now = 1; show();
    ends = round_of_it(b, i);
    now = ends ? 3 : 2; show();
    net_web_done();
  }
  show();
  if (!ends) __atomic_store_n(&tired, 1, __ATOMIC_RELEASE);
  if (b) ihu_free(b);
  if (todo) { ihu_free(todo); todo = 0; }
  __atomic_store_n(&runs, 0, __ATOMIC_RELEASE);
  return 0;
}

void logos_start(int chosen)                           /* chosen: the switch was touched just now. Always from the window's thread */
{
  if (!lk_made) { lock_init(&lk); lk_made = 1; }
  if (!wanted()) { __atomic_add_fetch(&news, 1, __ATOMIC_RELEASE); return; }
  if (chosen) tired = 0;
  else if (tired) return;
  else { lock_in(&lk); int due = !shown[0] || is_due(shown); lock_out(&lk); if (!due) return; }
  if (__atomic_exchange_n(&runs, 1, __ATOMIC_ACQ_REL)) return;
  if (chosen || now != 2) now = chosen ? 1 : 0;
  if (!thread_start("logos", run, 0, 65536, 252)) runs = 0;
}
int logos_news(int *was) { int v = __atomic_load_n(&news, __ATOMIC_ACQUIRE); if (v == *was) return 0; *was = v; return 1; }
int logos_state(char *out, int cap)                    /* for the page, of the stations that this radio knows: "|name=number of its file|...". 1: it is being fetched, 2: it did not work (yet), 3: that is all, 0: neither */
{
  out[0] = 0;
  if (!lk_made || !wanted()) return 0;
  int o = 1, v;
  u32 code, khz;
  char name[56], key[40], of[16];
  out[0] = '|'; out[1] = 0;
  lock_in(&lk);
  for (int way = 0; way < 2; way++) for (int i = 0; tuner_code(i, &code, &khz, name, sizeof name); i++) {      /* by their codes, and then those that have none there by their names */
    if (!web_key(name, (u32)strlen(name), key, sizeof key) || o > cap - 64) continue;
    v = way ? value(shown, key) : code_key(shown, code, of, sizeof of) ? value(shown, of) : -1;
    if (v > 0 && value(out, key) < 0) o += fmt(out + o, cap - o, "%s=%d|", key, v);
  }
  lock_out(&lk);
  return now;
}
