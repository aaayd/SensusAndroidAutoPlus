/* lyrics.c - the words of the song that plays, line by line, for the head-up display (hud.c).
 *
 * Android Auto sends the title, who plays it, how long it is and, once a second, how far it is; it sends no words. They are asked for at
 * lrclib.net, a free service that needs no account, over https: the title, the name and the length go there, and nothing else. Only with
 * hud_song = 2, and only while they would be shown. Neither the titles nor the words are in the log.
 *
 * The certificates that are trusted are in lyrics-roots.pem next to the program: those of the authorities the service's host gets its own from. */
#include "unit.h"
#include <bearssl.h>

#define HOST "lrclib.net"
enum { BODY = 1024 * 1024, LINES = 600, TEXT = 40 * 1024, ANCHORS = 32, WAIT = 15000 };

/* ---- what is there ---- */
typedef struct { int at; u32 text; } line_at;          /* at: in ms from the song's beginning */
typedef struct { int n; line_at line[LINES]; char text[TEXT]; } sheet;
typedef struct { char title[170], artist[170]; int length; } song;
static lock lk;
static song wanted, had;                               /* had: the one that `now` is for */
static u32 wanted_at, asked_for;                       /* since when it is that one; and when it was last of use to anybody */
static sheet *now_sheet, *next_sheet;
static u32 sheets;                                     /* how many there were: another number, another song's */
static volatile int state;                             /* 0: no thread yet, 1: it runs, 2: there will be none */

static int same_song(const song *a, const song *b) { return str_eq(a->title, b->title) && str_eq(a->artist, b->artist) && a->length == b->length; }

/* ---- reading what comes ---- */
static u32 hex4(const char *p) { u32 v = 0; for (int i = 0; i < 4; i++) { char c = p[i]; v = v << 4 | (u32)(c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 0); if (!c) return 0; } return v; }
static int utf8(char *to, u32 c)
{
  if (c < 0x80) { to[0] = (char)c; return 1; }
  if (c < 0x800) { to[0] = (char)(0xC0 | c >> 6); to[1] = (char)(0x80 | (c & 63)); return 2; }
  if (c < 0x10000) { to[0] = (char)(0xE0 | c >> 12); to[1] = (char)(0x80 | (c >> 6 & 63)); to[2] = (char)(0x80 | (c & 63)); return 3; }
  to[0] = (char)(0xF0 | c >> 18); to[1] = (char)(0x80 | (c >> 12 & 63)); to[2] = (char)(0x80 | (c >> 6 & 63)); to[3] = (char)(0x80 | (c & 63)); return 4;
}
static const char *over_string(const char *p) { for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++; return *p ? p + 1 : p; }      /* p: its first quote */
static void plain(char *s)                             /* a string of JSON, from its first quote on, in its own place: it only gets shorter */
{
  char *o = s, *p = s + 1;
  while (*p && *p != '"') {
    if (*p != '\\') { *o++ = *p++; continue; }
    char c = *++p;
    if (!c) break;
    p++;
    if (c == 'u') {
      u32 v = 0;
      for (int i = 0; i < 4; i++) if (!p[i]) { *o = 0; return; }
      v = hex4(p); p += 4;
      if (v >= 0xD800 && v < 0xDC00 && p[0] == '\\' && p[1] == 'u' && p[2] && p[3] && p[4] && p[5]) { v = 0x10000 + ((v - 0xD800) << 10) + ((hex4(p + 2) - 0xDC00) & 0x3FF); p += 6; }
      if (v) o += utf8(o, v);
    } else *o++ = c == 'n' ? '\n' : c == 't' ? ' ' : c == 'r' || c == 'b' || c == 'f' ? ' ' : c;
  }
  *o = 0;
}
/* One song, or a list of them: the words with times of the one whose length is nearest, no more than `most` seconds off. 0: none */
static char *pick(char *json, int length, int most)
{
  char *best = 0, *words = 0;
  int depth = 0, far = most + 1, seconds = -1;
  for (const char *p = json; *p; ) {
    if (*p == '{') { depth++; if (depth == 1) { words = 0; seconds = -1; } p++; }
    else if (*p == '}') {
      if (depth == 1 && words) {
        int off = length > 0 && seconds >= 0 ? (seconds > length ? seconds - length : length - seconds) : most;
        if (off < far) { far = off; best = words; }
      }
      depth--; p++;
    } else if (*p == '"') {
      const char *key = p + 1, *end = over_string(p);
      u32 n = end > key ? (u32)(end - key - 1) : 0;
      while (*end == ' ' || *end == '\n' || *end == '\r' || *end == '\t') end++;
      p = end;
      if (*p != ':' || depth != 1) continue;
      for (p++; *p == ' ' || *p == '\n' || *p == '\r' || *p == '\t'; p++) ;
      if (n == 8 && !memcmp(key, "duration", 8) && *p >= '0' && *p <= '9') { for (seconds = 0; *p >= '0' && *p <= '9'; p++) if (seconds < 100000) seconds = seconds * 10 + *p - '0'; }
      else if (n == 12 && !memcmp(key, "syncedLyrics", 12) && *p == '"' && p[1] != '"') { words = json + (p - json); p = over_string(p); }
      else if (*p == '"') p = over_string(p);
    } else p++;
  }
  if (best) plain(best);
  return best;
}

static int stamp(const char **t)                       /* "[mm:ss.xx]" in ms, and t is behind it; -1: none */
{
  const char *p = *t;
  int m = 0, s = 0, ms = 0, k = 100, d = 0;
  if (*p++ != '[') return -1;
  for (; *p >= '0' && *p <= '9' && d < 4; p++, d++) m = m * 10 + *p - '0';
  if (!d || *p++ != ':') return -1;
  for (d = 0; *p >= '0' && *p <= '9' && d < 2; p++, d++) s = s * 10 + *p - '0';
  if (!d) return -1;
  if (*p == '.' || *p == ':') for (p++; *p >= '0' && *p <= '9'; p++, k /= 10) ms += (*p - '0') * k;
  if (*p++ != ']') return -1;
  *t = p;
  return (m * 60 + s) * 1000 + ms;
}
static int read_lines(sheet *to, const char *p)        /* LRC; how many */
{
  u32 used = 1;
  to->n = 0; to->text[0] = 0;
  while (*p) {
    int first = to->n, at;
    while (*p == ' ') p++;
    while ((at = stamp(&p)) >= 0) { if (to->n < LINES) to->line[to->n++].at = at; while (*p == ' ') p++; }
    u32 begin = used, end;
    for (; *p && *p != '\n'; p++) {
      if (*p == '<' && p[1] >= '0' && p[1] <= '9') { const char *q = p; while (*q && *q != '\n' && *q != '>') q++; if (*q == '>') { p = q; continue; } }      /* the time of a word */
      if (used < TEXT - 1) to->text[used++] = (u8)*p < ' ' ? ' ' : *p;
    }
    if (*p) p++;
    if (used >= TEXT - 1) { to->n = first; break; }
    for (end = used; end > begin && to->text[end - 1] == ' '; ) end--;
    used = end; to->text[used++] = 0;
    for (int i = first; i < to->n; i++) to->line[i].text = begin;
  }
  for (int i = 1; i < to->n; i++) {                    /* a line that is sung more than once has all its times in front */
    line_at l = to->line[i];
    int k = i;
    for (; k && to->line[k - 1].at > l.at; k--) to->line[k] = to->line[k - 1];
    to->line[k] = l;
  }
  return to->n;
}

/* ---- the connection ---- */
static br_x509_trust_anchor anchors[ANCHORS];
static int anchor_n;
typedef struct { u8 *b; u32 n, cap; } bytes;
static void add(void *to, const void *p, size_t n) { bytes *b = to; if (b->n + n <= b->cap) memcpy(b->b + b->n, p, n); b->n += (u32)n; }
static u8 *kept(const void *p, size_t n) { u8 *q = ihu_alloc(n); if (q) memcpy(q, p, n); return q; }
static void trust(const u8 *der, u32 n)
{
  static br_x509_decoder_context x;
  static u8 room[600];
  bytes name = { room, 0, sizeof room };
  br_x509_decoder_init(&x, add, &name);
  br_x509_decoder_push(&x, der, n);
  const br_x509_pkey *k = br_x509_decoder_get_pkey(&x);
  if (!k || !name.n || name.n > name.cap || anchor_n >= ANCHORS || !br_x509_decoder_isCA(&x)) return;
  br_x509_trust_anchor *a = &anchors[anchor_n];
  a->flags = BR_X509_TA_CA; a->pkey = *k;
  a->dn.len = name.n; a->dn.data = kept(room, name.n);
  if (k->key_type == BR_KEYTYPE_RSA) { a->pkey.key.rsa.n = kept(k->key.rsa.n, k->key.rsa.nlen); a->pkey.key.rsa.e = kept(k->key.rsa.e, k->key.rsa.elen); if (!a->pkey.key.rsa.n || !a->pkey.key.rsa.e) return; }
  else if (!(a->pkey.key.ec.q = kept(k->key.ec.q, k->key.ec.qlen))) return;
  if (a->dn.data) anchor_n++;
}
static void read_roots(void)
{
  static u8 der[4096];
  static br_pem_decoder_context pc;
  wchar_t w[320];
  DWORD size = 0;
  bytes one = { der, 0, sizeof der };
  wsprintfW(w, L"%slyrics-roots.pem", g_app);
  u8 *pem = (u8 *)ihu_read_file(w, &size);
  br_pem_decoder_init(&pc);
  for (u32 at = 0; pem && at < size; ) {
    at += (u32)br_pem_decoder_push(&pc, pem + at, size - at);
    int e = br_pem_decoder_event(&pc);
    if (e == BR_PEM_BEGIN_OBJ) { one.n = 0; br_pem_decoder_setdest(&pc, add, &one); }
    else if (e == BR_PEM_END_OBJ && one.n <= one.cap) trust(der, one.n);
  }
  if (pem) ihu_free(pem);
  LOG("[lyrics] %d authorities are trusted", anchor_n);
}

typedef struct { u32 s, since; br_ssl_client_context sc; br_x509_minimal_context xc; br_sslio_context io; u8 records[BR_SSL_BUFSIZE_BIDI]; } link;
static int low_read(void *c, unsigned char *p, size_t n)
{
  link *l = c;
  for (;;) {
    u32 gone = GetTickCount() - l->since;
    if (gone >= WAIT) return -1;
    int r = net_get(l->s, p, (int)n, 500);
    if (r) return r;
  }
}
static int low_write(void *c, const unsigned char *p, size_t n)
{
  link *l = c;
  for (;;) {
    if (GetTickCount() - l->since >= WAIT) return -1;
    int r = net_put(l->s, p, (int)n, 500);
    if (r) return r;
  }
}
static u32 days(const WORD *t)                         /* since 1 January of the year 0, as BearSSL counts */
{
  static const WORD before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
  u32 y = t[0], m = t[1] >= 1 && t[1] <= 12 ? t[1] : 1, last = y ? y - 1 : 0;
  int leap = !(y % 4) && (y % 100 || !(y % 400));
  return y * 365 + (y ? last / 4 - last / 100 + last / 400 + 1 : 0) + before[m - 1] + (m > 2 && leap) + t[3] - 1;
}

/* A GET. The status, and what came as text in `body`; below 0: it is not reached, and the log says why */
static int get(link *l, const char *path, char *body)
{
  static int told;                                     /* the same trouble only once */
  static u8 seed[32];
  WORD t[8] = { 0 };                                   /* a SYSTEMTIME */
  char head[160];
  int why = 0, status = 0;
  u32 n = 0;
  l->s = net_dial(HOST, 443, 8000, &why);
  l->since = GetTickCount();
  if (l->s == 0xFFFFFFFFu) { if (told != why) LOG("[lyrics] the service is not reached, error %d", why); told = why; return -1; }
  br_ssl_client_init_full(&l->sc, &l->xc, anchors, (size_t)anchor_n);
  GetSystemTime(t);
  br_x509_minimal_set_time(&l->xc, days(t), t[4] * 3600u + t[5] * 60u + t[6]);
  br_ssl_engine_set_buffer(&l->sc.eng, l->records, sizeof l->records, 1);
  random_bytes(seed, sizeof seed);
  br_ssl_engine_inject_entropy(&l->sc.eng, seed, sizeof seed);
  if (br_ssl_client_reset(&l->sc, HOST, 0)) {
    br_sslio_init(&l->io, &l->sc.eng, low_read, l, low_write, l);
    fmt(head, sizeof head, " HTTP/1.1\r\nHost: %s\r\nUser-Agent: HeadUnitLyrics/1.0\r\nAccept: application/json\r\nConnection: close\r\n\r\n", HOST);
    if (!br_sslio_write_all(&l->io, "GET ", 4) && !br_sslio_write_all(&l->io, path, strlen(path)) && !br_sslio_write_all(&l->io, head, strlen(head)) && !br_sslio_flush(&l->io))
      for (int r; n < BODY - 1 && (r = br_sslio_read(&l->io, body + n, BODY - 1 - n)) > 0; ) n += (u32)r;
  }
  int e = br_ssl_engine_last_error(&l->sc.eng);
  net_shut(l->s);
  body[n] = 0;
  char *p = body;
  if (n > 12 && !memcmp(body, "HTTP/1.", 7)) status = str_int(body + 9, 0);
  int chunked = 0, length = -1;
  while (*p && !(p[0] == '\r' && p[1] == '\n' && p[2] == '\r' && p[3] == '\n')) {
    if (*p++ != '\n') continue;
    static const char *const names[] = { "transfer-encoding: chunked", "content-length:" };
    for (int k = 0; k < 2; k++) {
      u32 i = 0;
      while (names[k][i] && (p[i] >= 'A' && p[i] <= 'Z' ? p[i] + 32 : p[i]) == names[k][i]) i++;
      if (names[k][i]) continue;
      if (!k) chunked = 1; else { while (p[i] == ' ') i++; length = str_int(p + i, -1); }
    }
  }
  int whole = *p != 0;
  if (whole) p += 4;
  u32 left = (u32)(body + n - p), o = 0;
  if (whole && chunked) {
    for (whole = 0; left; ) {
      u32 size = 0, k = 0;
      for (; k < left && k < 7; k++) { char c = p[k]; if (c >= '0' && c <= '9') size = size << 4 | (u32)(c - '0'); else if ((c | 32) >= 'a' && (c | 32) <= 'f') size = size << 4 | (u32)((c | 32) - 'a' + 10); else break; }
      while (k < left && p[k] != '\n') k++;
      if (k >= left) break;
      p += k + 1; left -= k + 1;
      if (!size) { whole = 1; break; }
      if (size + 2 > left) break;
      memmove(body + o, p, size);                      /* it never overtakes what is still to be read */
      o += size; p += size + 2; left -= size + 2;
    }
  } else if (whole) { if (length >= 0) { whole = left >= (u32)length; if (whole) left = (u32)length; } memmove(body, p, left); o = left; }
  body[o] = 0;
  if (!status || !whole) { if (told != 1000 + e) LOG("[lyrics] the service's answer is not whole: status %d, %u bytes, TLS error %d", status, n, e); told = 1000 + e; return -1; }
  told = 0;
  return status;
}

/* ---- asking ---- */
static int quoted(char *to, int o, int cap, const char *s)
{
  static const char hex[] = "0123456789ABCDEF";
  for (; *s && o < cap - 4; s++) {
    u8 c = (u8)*s;
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '.' || c == '_' || c == '~') to[o++] = (char)c;
    else { to[o++] = '%'; to[o++] = hex[c >> 4]; to[o++] = hex[c & 15]; }
  }
  to[o] = 0;
  return o;
}
static void cut_at(char *s, const char *const *marks, int n)      /* before the first of them, unless it stands at the beginning */
{
  for (char *p = s + 1; s[0] && *p; p++) for (int i = 0; i < n; i++) {
    u32 k = (u32)strlen(marks[i]);
    if (strlen(p) >= k && !memcmp(p, marks[i], k)) { *p = 0; return; }
  }
}
static int ask(link *l, const song *s, char *body, sheet *to)      /* how many lines; 0: none are known; -1: not reached */
{
  static const char *const more[] = { " (", " [", " - ", "\xEF\xBC\x88", "\xE3\x80\x90", " feat", " ft." }, *const others[] = { " - Topic", ", ", " & ", "\xE3\x80\x81", " feat", " ft." };
  static char path[2300];
  static song bare;
  char *words;
  int o = fmt(path, sizeof path, "/api/get?track_name=");
  o = quoted(path, o, sizeof path - 80, s->title);
  o += fmt(path + o, (int)sizeof path - o, "&artist_name=");
  o = quoted(path, o, sizeof path - 40, s->artist);
  if (s->length > 0) fmt(path + o, (int)sizeof path - o, "&duration=%d", s->length);
  int status = get(l, path, body);
  if (status < 0 || status == 429 || status >= 500) return -1;
  if (status == 200 && (words = pick(body, 0, 0)) != 0 && read_lines(to, words)) return to->n;
  /* not under that name: a search, without what players add to a title, "(Official Video)", and to a name */
  bare = *s;
  cut_at(bare.title, more, 7); cut_at(bare.artist, others, 6);
  o = fmt(path, sizeof path, "/api/search?track_name=");
  o = quoted(path, o, sizeof path - 80, bare.title);
  o += fmt(path + o, (int)sizeof path - o, "&artist_name=");
  quoted(path, o, sizeof path - 40, bare.artist);
  status = get(l, path, body);
  if (status < 0 || status == 429 || status >= 500) return -1;
  return status == 200 && (words = pick(body, s->length, 3)) != 0 ? read_lines(to, words) : 0;
}

static DWORD lyrics_thread(void *unused)
{
  static song s;
  (void)unused;
  touch_stack(20);
  link *l = ihu_alloc(sizeof *l);
  char *body = ihu_alloc(BODY);
  if (!l || !body) { LOGE("[lyrics] no memory"); return 0; }
  read_roots();
  for (u32 pause = 0;; Sleep(300)) {
    static u32 tried;
    u32 now = GetTickCount();
    lock_in(&lk);
    int due = wanted.title[0] && now - asked_for < 3000 && now - wanted_at >= 1500 && !same_song(&wanted, &had);      /* the title, the name and the length do not come at once */
    if (due && !same_song(&s, &wanted)) { s = wanted; if (pause > 5000) pause = 5000; }
    lock_out(&lk);
    if (!due || (tried && now - tried < pause)) continue;
    int n = ask(l, &s, body, next_sheet);
    tried = GetTickCount();
    if (n < 0) { pause = pause < 20000 ? 20000 : 60000; continue; }      /* the same song again after a while */
    pause = 3000;
    if (n) LOG("[lyrics] %d lines", n); else LOG("[lyrics] none are known for this song");
    lock_in(&lk);
    if (!n) next_sheet->n = 0;
    sheet *was = now_sheet;
    now_sheet = next_sheet; next_sheet = was;
    had = s; sheets++;
    lock_out(&lk);
  }
}

enum { LONGEST = 10000 };                              /* what stands for longer is music without words */
/* The line that is sung. 1: `to` has it; into: for how long it has been, lasts: for how long it is there, in ms. 0: there is none just now */
int lyrics_line(const ui_state *u, char *to, int cap, int *into, int *lasts)
{
  static song s;
  int found = 0;
  if (state == 2 || !u->title[0] || !u->artist[0]) return 0;
  if (!state) {
    lock_init(&lk);
    now_sheet = ihu_alloc(sizeof *now_sheet); next_sheet = ihu_alloc(sizeof *next_sheet);
    state = now_sheet && next_sheet && thread_start("lyrics", lyrics_thread, 0, 128 * 1024, 253) ? 1 : 2;
    if (state == 2) return 0;
  }
  memset(&s, 0, sizeof s);
  fmt(s.title, sizeof s.title, "%s", u->title); fmt(s.artist, sizeof s.artist, "%s", u->artist); s.length = u->length;
  lock_in(&lk);
  asked_for = GetTickCount();
  if (!same_song(&s, &wanted)) { wanted = s; wanted_at = asked_for; }
  if (same_song(&s, &had)) {
    int k = now_sheet->n - 1, at = u->place + LYRICS_EARLY;
    while (k >= 0 && now_sheet->line[k].at > at) k--;
    if (k >= 0) {
      const char *t = now_sheet->text + now_sheet->line[k].text;
      *into = at - now_sheet->line[k].at;
      *lasts = k + 1 < now_sheet->n ? now_sheet->line[k + 1].at - now_sheet->line[k].at : LONGEST;
      if (*lasts > LONGEST) *lasts = LONGEST;
      if (t[0] && *into < *lasts) { fmt(to, cap, "%s", t); found = 1; }
    }
  }
  lock_out(&lk);
  return found;
}

/* All lines of the song that lyrics_line was asked for last, if they are there and *which is not theirs yet: each goes to `line`, with when it begins and for how long
 * it is there. 1: they are there */
int lyrics_all(const ui_state *u, u32 *which, void (*line)(int at, int lasts, const char *text))
{
  if (state != 1) return 0;
  lock_in(&lk);
  int there = same_song(&wanted, &had) && str_eq(had.title, u->title) && had.length == u->length;
  if (there && *which != sheets) {
    *which = sheets;
    for (int k = 0; k < now_sheet->n; k++) {
      int at = now_sheet->line[k].at, lasts = k + 1 < now_sheet->n ? now_sheet->line[k + 1].at - at : LONGEST;
      const char *t = now_sheet->text + now_sheet->line[k].text;
      if (t[0] && lasts > 0) line(at, lasts > LONGEST ? LONGEST : lasts, t);
    }
  }
  lock_out(&lk);
  return there;
}
