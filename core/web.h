/* web.h - one file from a server of the internet, over TLS with its certificate checked; and what a list of stations says of its logos. No Windows in it, so a PC runs the same */
#pragma once
#include "util.h"
#include "bearssl.h"

typedef struct {
  void *ctx;
  int (*send)(void *ctx, const u8 *p, u32 n);          /* how many went; -1: it is over */
  int (*recv)(void *ctx, u8 *p, u32 n);                /* waits for at least one; -1: it is over */
  const br_x509_trust_anchor *roots; u32 root_n;
  u32 days, seconds;                                   /* now, as BearSSL has it: days since the year 0, and seconds of the day (UTC) */
  u8 seed[32];
} web_io;
/* the body of GET https://host/path; its length, or -1 and `why`; -2: the server answers, but not with that */
int web_get(const web_io *io, const char *host, const char *path, u8 *out, u32 cap, char *why, int why_cap);

/* the same as logoFor() in qml/main.qml: small letters and digits, without accents. 0: nothing is left */
int web_key(const char *name, u32 n, char *out, int cap);
/* a list of stations (RadioDNS, ETSI TS 102 818): for each station with a logo of 128 x 128 its names, as keys, and where the logo is, as "host/path". How many; -1: who uses the list agrees to terms, which a program cannot do */
enum { WEB_KEYS = 11 };                                /* of one station: three names and eight codes, "#e383c7": the country (ECC) and PI or SId */
int web_stations(const char *xml, u32 n, void (*found)(void *ctx, const char keys[][40], int key_n, const char *at), void *ctx);
/* an answer of dns.google (JSON): the name that is asked for, of type 5 (CNAME) or 33 (SRV, only one at port 443). 1, 0: there is none, -1: no answer */
int web_answer(const char *json, u32 n, int type, char *name, int cap);
int web_png(const u8 *p, u32 n, u32 side);             /* 1: a PNG of side x side */
