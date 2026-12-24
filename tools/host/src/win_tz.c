// Windows only: localtime_r and mktime by a POSIX TZ string ("CET-1CEST,M3.5.0,M10.5.0/3"), as newlib has them on the
// board. The C runtime's own read the zone's name and hours but not its rules, and named zones came out wrong.
// (win_compat.h names these in place of the runtime's; with no TZ set, the computer's own zone, the runtime's way.)
#ifdef _WIN32
#undef localtime_r
#undef mktime
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef struct { int m, w, d, at; } rule_t;             // the w-th (5: the last) weekday d of month m, at that second of the day
typedef struct { int std, dst; bool has; rule_t on, off; } zone_t;      // seconds east of UTC

static const char *skip_name(const char *s)
{
    if (*s == '<') { while (*s && *s != '>') s++; return *s ? s + 1 : s; }
    while (isalpha((unsigned char)*s)) s++;
    return s;
}
static const char *hms(const char *s, int *out)          // [+-]h[:m[:s]] in seconds
{
    const int sign = *s == '-' ? -1 : 1;
    int v = 0, unit = 3600;
    if (*s == '-' || *s == '+') s++;
    for (;; s++) {
        int n = 0;
        while (isdigit((unsigned char)*s)) n = n * 10 + *s++ - '0';
        v += n * unit; unit /= 60;
        if (*s != ':' || !unit) break;
    }
    *out = sign * v;
    return s;
}
static const char *rule(const char *s, rule_t *r)        // ,Mm.w.d[/time]
{
    int n = 0;
    r->at = 7200;
    if (sscanf(s, ",M%d.%d.%d%n", &r->m, &r->w, &r->d, &n) != 3) return NULL;
    s += n;
    return *s == '/' ? hms(s + 1, &r->at) : s;
}
static bool zone(zone_t *z)
{
    const char *s = getenv("TZ");
    int west;
    memset(z, 0, sizeof *z);
    if (!s || !*s) return false;
    s = hms(skip_name(s), &west); z->std = -west;
    if (!*s) return true;
    s = skip_name(s); z->dst = z->std + 3600;
    if (*s && *s != ',') { s = hms(s, &west); z->dst = -west; }
    if (!*s) s = ",M3.2.0,M11.1.0";
    z->has = (s = rule(s, &z->on)) && rule(s, &z->off);
    return true;
}
static long long days(int y, int m, int d)               // since 1970-01-01, of the civil date (m 1…12)
{
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = (int)(y - era * 400), doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
static long long when(int y, const rule_t *r)            // the rule's moment that year, in its own wall clock's seconds
{
    const long long first = days(y, r->m, 1), next = r->m == 12 ? days(y + 1, 1, 1) : days(y, r->m + 1, 1);
    long long d = first + (r->d - (first + 4) % 7 + 7) % 7 + 7 * (r->w - 1);     // (1970-01-01 was a Thursday)
    while (d >= next) d -= 7;
    return d * 86400 + r->at;
}
static bool summer(const zone_t *z, long long t)
{
    struct tm g;
    time_t l = (time_t)(t + z->std);
    if (!z->has || !gmtime_r(&l, &g)) return false;
    const long long a = when(g.tm_year + 1900, &z->on) - z->std, b = when(g.tm_year + 1900, &z->off) - z->dst;
    return a < b ? t >= a && t < b : !(t >= b && t < a);
}
struct tm *host_localtime_r(const time_t *t, struct tm *out)
{
    zone_t z;
    if (!zone(&z)) return localtime_r(t, out);
    const bool s = summer(&z, *t);
    const time_t l = *t + (s ? z.dst : z.std);
    if (!gmtime_r(&l, out)) return NULL;
    out->tm_isdst = s;
    return out;
}
time_t host_mktime(struct tm *tm)
{
    zone_t z;
    if (!zone(&z)) return mktime(tm);
    const int y = tm->tm_year + 1900 + (tm->tm_mon >= 0 ? tm->tm_mon / 12 : -((11 - tm->tm_mon) / 12)), m = ((tm->tm_mon % 12) + 12) % 12 + 1;
    const long long w = (days(y, m, 1) + tm->tm_mday - 1) * 86400LL + tm->tm_hour * 3600LL + tm->tm_min * 60LL + tm->tm_sec;
    const bool s = z.has && (tm->tm_isdst > 0 || (tm->tm_isdst < 0 && summer(&z, w - z.dst)));
    const time_t t = (time_t)(w - (s ? z.dst : z.std));
    host_localtime_r(&t, tm);
    return t;
}
#endif
