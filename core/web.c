/* web.c - see web.h. An HTTP/1.0 request, so that the answer comes in one piece and ends with the connection */
#include "web.h"

typedef struct { const web_io *io; } way;
static int low_read(void *c, unsigned char *p, size_t n) { const web_io *io = ((way *)c)->io; return io->recv(io->ctx, p, (u32)n); }
static int low_write(void *c, const unsigned char *p, size_t n) { const web_io *io = ((way *)c)->io; return io->send(io->ctx, p, (u32)n); }

static struct { br_ssl_client_context cc; br_x509_minimal_context xc; br_sslio_context s; u8 room[BR_SSL_BUFSIZE_BIDI]; } *w;
extern void *web_room(u32 n);                          /* logos.c, and the test on a PC */
extern void web_room_back(void *p);

static int starts(const char *p, const char *end, const char *what) { for (; *what; what++, p++) if (p >= end || *p != *what) return 0; return 1; }
static u32 find(const char *p, u32 at, u32 n, const char *what) { for (; at < n; at++) if (p[at] == *what && starts(p + at, p + n, what)) return at; return n; }

int web_get(const web_io *io, const char *host, const char *path, u8 *out, u32 cap, char *why, int why_cap)
{
  char ask[400];
  way c = { io };
  u32 got = 0;
  int ask_n = fmt(ask, sizeof ask, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: AAPlusRadio/1\r\nAccept: */*\r\nConnection: close\r\n\r\n", path, host);
  if (ask_n >= (int)sizeof ask - 1) { fmt(why, why_cap, "the address is too long"); return -1; }
  if (!(w = web_room(sizeof *w))) { fmt(why, why_cap, "no memory"); return -1; }
  br_ssl_client_init_full(&w->cc, &w->xc, io->roots, io->root_n);
  br_ssl_engine_set_versions(&w->cc.eng, BR_TLS12, BR_TLS12);
  br_x509_minimal_set_time(&w->xc, io->days, io->seconds);
  br_ssl_engine_set_buffer(&w->cc.eng, w->room, sizeof w->room, 1);
  br_ssl_engine_inject_entropy(&w->cc.eng, io->seed, sizeof io->seed);
  br_ssl_client_reset(&w->cc, host, 0);
  br_sslio_init(&w->s, &w->cc.eng, low_read, &c, low_write, &c);
  int ok = !br_sslio_write_all(&w->s, ask, (size_t)ask_n) && !br_sslio_flush(&w->s);
  while (ok && got < cap) { int k = br_sslio_read(&w->s, out + got, cap - got); if (k <= 0) break; got += (u32)k; }
  int e = br_ssl_engine_last_error(&w->cc.eng);
  web_room_back(w); w = 0;
  const char *t = (const char *)out;
  u32 head = find(t, 0, got, "\r\n\r\n");
  if (!got) { fmt(why, why_cap, "no answer, error %d", e); return -1; }      /* 62: nobody we believe has signed its certificate; 54: it is out of date, or the car's clock is wrong */
  if (got >= cap) { fmt(why, why_cap, "more than %u bytes", cap); return -1; }
  if (head >= got || !starts(t, t + got, "HTTP/1.")) { fmt(why, why_cap, "not an answer"); return -1; }
  if (!starts(t + 9, t + got, "200")) { fmt(why, why_cap, "it says %c%c%c", t[9], t[10], t[11]); return t[9] == '4' ? -2 : -1; }
  /* was it cut off? The length is told */
  u32 n = got - head - 4, told = 0xFFFFFFFF;
  for (u32 i = 0; i < head; i++) {
    static const char name[] = "\ncontent-length:";
    u32 k = 0;
    while (name[k] && i + k < head && (t[i + k] | (t[i + k] >= 'A' && t[i + k] <= 'Z' ? 32 : 0)) == name[k]) k++;
    if (!name[k]) { told = 0; for (i += k; i < head && t[i] == ' '; i++) { } for (; i < head && t[i] >= '0' && t[i] <= '9' && told < 100000000; i++) told = told * 10 + (u32)(t[i] - '0'); break; }
  }
  int shut = 0;                                        /* dns.google tells no length to an HTTP/1.0 request and just hangs up: its JSON is whole if every bracket is closed */
  if (n && t[head + 4] == '{') { u32 i = head + 4; for (; i < got; i++) { shut += (t[i] == '{') - (t[i] == '}'); if (!shut) break; } shut = i < got; }
  if (told == 0xFFFFFFFF ? e != BR_ERR_OK && !shut : told != n) { fmt(why, why_cap, "cut off after %u bytes, error %d", n, e); return -1; }
  memmove(out, out + head + 4, n);
  return (int)n;
}

int web_key(const char *name, u32 n, char *out, int cap)
{
  int o = 0;
  for (u32 i = 0; i < n && o < cap - 1; i++) {
    u32 c = (u8)name[i];
    if (c == '&') { u32 k = i; while (k < n && k < i + 7 && name[k] != ';') k++; if (k < n && name[k] == ';') { i = k; continue; } }      /* &amp; */
    if (c == 0xC3 && i + 1 < n) {                      /* the letters with accents of Western Europe, in UTF-8 */
      u32 d = ((u8)name[++i] | 0x20u);
      c = d >= 0xA0 && d <= 0xA5 ? 'a' : d == 0xA7 ? 'c' : d >= 0xA8 && d <= 0xAB ? 'e' : d >= 0xAC && d <= 0xAF ? 'i' : d >= 0xB2 && d <= 0xB6 ? 'o' : d >= 0xB9 && d <= 0xBC ? 'u' : d == 0xB1 ? 'n' : 0;
    }
    if (c >= 'A' && c <= 'Z') c += 32;
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[o++] = (char)c;
  }
  out[o] = 0;
  return o;
}

static int attribute(const char *t, u32 from, u32 to, const char *what, u32 *at, u32 *n)      /* what: ` name="` */
{
  u32 a = find(t, from, to, what);
  if (a >= to) return 0;
  a += (u32)strlen(what);
  u32 e = find(t, a, to, "\"");
  if (e >= to) return 0;
  *at = a; *n = e - a;
  return 1;
}
static int host_name(const char *t, u32 n)             /* 1: such a name of the internet, and no number */
{
  int dots = 0;
  for (u32 i = 0; i < n; i++) { char c = t[i]; if (c == '.') dots++; else if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return 0; }
  return n > 3 && n < 100 && dots && t[0] != '.' && t[n - 1] >= 'a' && t[n - 1] <= 'z';
}
int web_answer(const char *t, u32 n, int type, char *name, int cap)
{
  char what[20];
  u32 s = find(t, 0, n, "\"Status\":"), at = find(t, 0, n, "\"Answer\":"), a, e;
  if (s + 10 >= n || (t[s + 9] != '0' && t[s + 9] != '3')) return -1;
  fmt(what, sizeof what, "\"type\":%d,", type);
  while ((at = find(t, at, n, what)) < n) {
    a = find(t, at, n, "\"data\":\""); at++;
    if (a >= n) return 0;
    a += 8; e = find(t, a, n, "\"");
    if (type == 33) {                                  /* priority, weight, port, name */
      a = find(t, a, e, " "); a = find(t, a + 1, e, " ");
      if (!starts(t + a, t + e, " 443 ")) continue;
      a += 5;
    }
    if (e > a && t[e - 1] == '.') e--;
    if (e >= n || e <= a || (int)(e - a) >= cap || !host_name(t + a, e - a)) continue;
    memcpy(name, t + a, e - a); name[e - a] = 0;
    return 1;
  }
  return 0;
}
int web_stations(const char *t, u32 n, void (*found)(void *, const char [][40], int, const char *), void *ctx)
{
  static const char *const names[] = { "<shortName", "<mediumName", "<longName" };
  int count = 0;
  u32 top = find(t, 0, n, "<serviceInformation"), p0, q0;
  if (attribute(t, top, find(t, top, n, ">"), " terms=\"", &p0, &q0) && q0) return -1;
  for (u32 at = 0; ; ) {
    u32 a = find(t, at, n, "<service");
    while (a < n && a + 8 < n && t[a + 8] != ' ' && t[a + 8] != '>') a = find(t, a + 8, n, "<service");      /* not <services> or <serviceProvider> */
    if (a >= n) return count;
    u32 e = find(t, a, n, "</service>");
    if (e >= n) return count;
    at = e;
    char keys[WEB_KEYS][40], path[200];
    int k = 0;
    for (int i = 0; i < 3; i++) {
      u32 b = find(t, a, e, names[i]), c = find(t, b, e, ">"), d = find(t, c, e, "<");
      if (d >= e || !web_key(t + c + 1, d - c - 1, keys[k], 40)) continue;
      int same = 0;
      for (int j = 0; j < k; j++) same |= str_eq(keys[j], keys[k]);
      k += !same;
    }
    for (u32 m = find(t, a, e, "<bearer"); m < e && k < WEB_KEYS; m = find(t, m + 1, e, "<bearer")) {      /* fm:<country>.<code>.<frequency>, dab:<country>.<ensemble>.<code>.<part> */
      u32 end = find(t, m, e, ">"), p, q;
      if (!attribute(t, m, end, " id=\"", &p, &q)) continue;
      int fm = starts(t + p, t + end, "fm:"), dots = fm ? 1 : starts(t + p, t + end, "dab:") ? 2 : 0, o = 3, same = 0;
      if (!dots) continue;
      u32 i = p + (fm ? 3 : 4);
      if (i + 4 > p + q || t[i + 3] != '.') continue;    /* gcc: a digit of the country, which is the code's first too, and its ECC */
      keys[k][1] = (char)(t[i + 1] | 32); keys[k][2] = t[i + 2];
      for (; i < p + q && dots; i++) dots -= t[i] == '.';
      keys[k][0] = '#';
      for (; i < p + q && t[i] != '.' && o < 11; i++) { char c = t[i] >= 'A' && t[i] <= 'F' ? (char)(t[i] + 32) : t[i]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) break; keys[k][o++] = c; }
      keys[k][o] = 0;
      if (i >= p + q || t[i] != '.' || o != 7) continue;
      for (int j = 0; j < k; j++) same |= str_eq(keys[j], keys[k]);
      k += !same;
    }
    path[0] = 0;
    for (u32 m = find(t, a, e, "<multimedia"); m < e && !path[0]; m = find(t, m + 1, e, "<multimedia")) {
      u32 end = find(t, m, e, ">"), p, q;
      if (!attribute(t, m, end, " width=\"", &p, &q) || q != 3 || !starts(t + p, t + end, "128")) continue;
      if (!attribute(t, m, end, " height=\"", &p, &q) || q != 3 || !starts(t + p, t + end, "128")) continue;
      if (!attribute(t, m, end, " url=\"", &p, &q) || q >= sizeof path) continue;
      u32 o = 0, i = p + (starts(t + p, t + end, "https://") ? 8 : starts(t + p, t + end, "http://") ? 7 : q), h = find(t, i, p + q, "/");      /* always over TLS, whatever it says */
      if (h >= p + q || !host_name(t + i, h - i)) continue;
      for (; i < p + q; i++) { char c = t[i]; if (c <= ' ' || c >= 127) { o = 0; break; } path[o++] = c; if (starts(t + i, t + p + q, "&amp;")) i += 4; }
      path[o] = 0;
    }
    if (k && path[0]) { found(ctx, (const char (*)[40])keys, k, path); count++; }
  }
}

int web_png(const u8 *p, u32 n, u32 side)
{
  static const u8 head[] = { 137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82 };
  if (n < 60 || memcmp(p, head, 16)) return 0;
  return (u32)(p[16] << 24 | p[17] << 16 | p[18] << 8 | p[19]) == side && (u32)(p[20] << 24 | p[21] << 16 | p[22] << 8 | p[23]) == side && !memcmp(p + n - 8, "IEND", 4);
}
