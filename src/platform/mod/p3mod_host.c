/* Orpheus mod API host, ABI 0 (docs/p3/MODAPI.md): the explicit opt-in package, its digest, the linked provider it names,
 * the exclusive decision owners, the Config leaf and the out-of-band log.
 *
 * Hard off is the default and the only state without P4PC_MODS_PACKAGE: p3mod_boot() then returns after one getenv(),
 * g_p3mod_on stays 0 and every site's p3m_on() test is false. Nothing is read, registered or allocated. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "p3mod_host.h"
#include "p4pc/content_digest.h"
#include "p4pc/settings.h"
#include "p3mod/site_bridge.h"
#include "modcaps.h"

P3ModActive g_p3mod;
unsigned g_p3mod_on;
P3MEpoch g_p3mod_epoch = {sizeof(P3MEpoch), 0, 0, 0};
int g_p3mod_trace;
int g_p3mod_tracelog;               /* the package observes `trace`: the E0a lines are written (the sites may run for the broker too) */
int g_p3mod_state;                 /* P3MOD_STATE_*: never enabled, refused attempt, active */
static FILE *gLog;

/* The capability catalogue of this build (docs/p3/MODAPI-CONTRACTS.md "Capability catalogue"): the ONE table of decision and event names.
 * The package parser, the launch planner's catalogue (modgate.c p3gate_catalogue) and the gate's admission (p3mod_admit) all read it. */
static const char *const kDecisionNames[P3M_DEC_COUNT] = {"damage.before_clamp", "fixture.order_hold"};
static const unsigned kDecisionOnBit[P3M_DEC_COUNT] = {P3M_ON_DAMAGE, P3M_ON_FIXTURE};
/* index = the event BIT (P3M_EV_BIT), never P3M_EV_COUNT: "trace" (bit 2) is the diagnostic flag P3M_DIAG_TRACE_BIT, not a delivered
 * event, rand is bit 3 although P3M_EV_COUNT is 2, facts (bit 4) the published facts of the capture-only broker (p3mod_broker.c) */
static const char *const kEventNames[] = {"battle.begin", "battle.end", "trace", "rand", "facts"};
#define EVENT_NAME_COUNT (sizeof kEventNames / sizeof kEventNames[0])
typedef char p3mod_event_names_by_bit[(P3M_EV_BATTLE_BEGIN == 0 && P3M_EV_BATTLE_END == 1 && P3M_DIAG_TRACE_BIT == 2 && P3M_EV_RAND == 3 &&
                                       P3M_EV_FACT == 4 && EVENT_NAME_COUNT == P3M_EV_FACT + 1) ? 1 : -1];
int g_p3mod_fixtures_allowed = 0;  /* derived from the profile by p3mod_set_profile: proof (and stub) only */
unsigned g_p3mod_profile = MC_P_PLAYER; /* the run's profile (docs/p3/MODAPI-CONTRACTS.md §2.1): the gate sets it from P4PC_MODS_PROFILE */
#ifdef P3MOD_TEST_PROVIDERS
int g_p3mod_test_skip_caps;        /* host tests only: the faulty provider is in no profile of the catalogue */
#endif

void p3mod_set_profile(unsigned profile)
{
    /* one profile, a game's or the test client's; anything else is the player profile (never a wider one) */
    if (profile != MC_P_PLAYER && profile != MC_P_DEV && profile != MC_P_PROOF && profile != MC_P_STUB) profile = MC_P_PLAYER;
    g_p3mod_profile = profile;
    g_p3mod_fixtures_allowed = (profile & (MC_P_PROOF | MC_P_STUB)) != 0;
}

/* the catalogue target of this executable (config/modapi/capabilities.tsv `targets`) */
unsigned p3mod_target(void)
{
#if defined(__ANDROID__)
    return MC_T_ANDROID;
#elif defined(_WIN64)
    return MC_T_W64;
#elif defined(_WIN32)
    return MC_T_W32;
#elif UINTPTR_MAX > 0xffffffffu
    return MC_T_L64;
#else
    return MC_T_LX;
#endif
}
static char gFrozen[P3MOD_PACKAGE_MAX + 1];
static size_t gFrozenSize;
static int gFrozenSet;

const char *p3mod_decision_name(uint32_t decision) { return decision < P3M_DEC_COUNT ? kDecisionNames[decision] : NULL; }
const char *p3mod_event_name(uint32_t bit) { return bit < EVENT_NAME_COUNT ? kEventNames[bit] : NULL; }

void p3mod_mask_names(uint64_t mask, int events, char *out, size_t cap)
{
    size_t used = 0;
    unsigned count = events ? (unsigned)EVENT_NAME_COUNT : (unsigned)P3M_DEC_COUNT;

    if (cap) out[0] = '\0';
    for (unsigned b = 0; b < count && cap; b++) {
        int w;
        if (!(mask & (UINT64_C(1) << b))) continue;
        w = snprintf(out + used, cap - used, "%s%s", used ? "," : "", events ? kEventNames[b] : kDecisionNames[b]);
        if (w < 0 || (size_t)w >= cap - used) { out[used] = '\0'; return; }
        used += (size_t)w;
    }
}

/* the gate's approval: the planned bytes, single use (p3mod_boot consumes them); NULL revokes (a refused plan) */
void p3mod_set_package(const char *text, size_t size)
{
    if (text == NULL || size > P3MOD_PACKAGE_MAX) { gFrozenSet = 0; gFrozenSize = 0; return; }
    memcpy(gFrozen, text, size);
    gFrozen[size] = '\0';
    gFrozenSize = size;
    gFrozenSet = 1;
}

void p3mod_log(const char *fmt, ...)
{
    char line[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(gLog ? gLog : stderr, "p3mod: %s\n", line);
    if (gLog) fflush(gLog);
}

static void hostLog(const char *line)
{
    char bounded[256];

    snprintf(bounded, sizeof bounded, "%s", line ? line : "");
    p3mod_log("[%s] %s", g_p3mod.id, bounded);
}

static int32_t hostSetting(uint32_t index)
{
    return g_p3mod.provider && index < g_p3mod.provider->setting_count && index < P3MOD_SETTINGS_MAX ? g_p3mod.settings[index] : 0;
}

/* ABI 0.3: test fixtures only (the broker refuses a provider without P3M_PROVIDER_FIXTURE) */
static int32_t hostRaiseFact(uint32_t site, int32_t a)
{
    int32_t r = p3mod_facts_raise(site, a);

    if (r == 1) p3mod_log("[%s] raise_fact refused: not a test fixture", g_p3mod.id);
    return r;
}

static const P3MHostV0 kHost = {sizeof(P3MHostV0), P3M_ABI_MAJOR, P3M_ABI_MINOR, 0, hostLog, hostSetting, hostRaiseFact};

void p3mod_withdraw(uint32_t decision, const char *why)
{
    if (decision >= P3M_DEC_COUNT || !(g_p3mod.owns & P3M_DEC_BIT(decision))) return;
    g_p3mod.owns &= ~P3M_DEC_BIT(decision);
    g_p3mod_on &= ~kDecisionOnBit[decision];
    p3mod_log("%s: %s withdrawn from %s (fail closed: the game's own code runs from now on)", why, kDecisionNames[decision], g_p3mod.id);
#if P3MOD_ERROR_EXITS
    exit(4);
#endif
}

void p3mod_emit(uint32_t event, const P3MValue *values, uint32_t count)
{
    const P3MProviderV0 *p = g_p3mod.provider;

    /* the battle events go to the log whenever the decision log (P4PC_MODS_TRACE=1) or the E0a trace (observes=trace) is on:
     * the trace checker needs both to delimit battles */
    if ((g_p3mod_trace || g_p3mod_tracelog) && event != P3M_EV_RAND && event != P3M_EV_FACT) {   /* draws and facts have their own lines */
        char text[384];
        size_t n = 0;

        text[0] = '\0';
        for (uint32_t i = 0; i < count && n < sizeof text - 32; i++)
            n += (size_t)snprintf(text + n, sizeof text - n, " %u=%lld", (unsigned)values[i].key, (long long)values[i].v);
        p3mod_log("ev %s b=%u%s", event < EVENT_NAME_COUNT ? kEventNames[event] : "?", (unsigned)g_p3mod_epoch.battle, text);
    }
    if (p && p->event && event < 64 && (g_p3mod.observes & P3M_EV_BIT(event))) {
        p->event(g_p3mod.state, event, &g_p3mod_epoch, values, count);
        /* the DELIVERY witness: logged after the provider's callback returned, only for a subscribed event (the `ev` line above is a
         * capture diagnostic: it is written before the subscription test and proves no delivery; docs/p3/MODPROOF.md "Witnesses") */
        if (g_p3mod_trace || (g_p3mod_on & P3M_ON_TRACE))
            p3mod_log("ret ev %s b=%u", event < EVENT_NAME_COUNT ? kEventNames[event] : "?", (unsigned)g_p3mod_epoch.battle);
    }
}

/* ---- the package ---- */

static int nameBit(const char *const *names, unsigned count, const char *name, size_t len)
{
    for (unsigned i = 0; i < count; i++)
        if (strlen(names[i]) == len && !memcmp(names[i], name, len)) return (int)i;
    return -1;
}

static int parseList(const char *v, const char *const *names, unsigned count, uint64_t *out, char *why, size_t why_size)
{
    *out = 0;
    while (*v) {
        const char *e = strchr(v, ',');
        size_t len = e ? (size_t)(e - v) : strlen(v);
        int bit;

        if (len) {
            bit = nameBit(names, count, v, len);
            if (bit < 0) {
                snprintf(why, why_size, "unknown name '%.*s'", (int)(len > 40 ? 40 : len), v);
                return -1;
            }
            *out |= UINT64_C(1) << bit;
        }
        if (!e) break;
        v = e + 1;
    }
    return 0;
}

/* A canonical decimal: 1..10 digits, no sign, no space, no leading zero (except "0"), at most 4294967295. The same answer on
 * every target (no strtoul: its sign handling and overflow differ between 32-bit and 64-bit `unsigned long`). */
int p3mod_parse_u32(const char *s, uint32_t *out)
{
    uint64_t n = 0;
    size_t len = strlen(s);

    if (len == 0 || len > 10 || (len > 1 && s[0] == '0')) return -1;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        n = n * 10 + (uint64_t)(s[i] - '0');
    }
    if (n > 0xffffffffu) return -1;
    *out = (uint32_t)n;
    return 0;
}

/* An id (package or provider): 1..63 of a-z 0-9 . - _, starting and ending with a letter or digit, no "..", and not a name
 * that is reserved as a file name on Windows (con, prn, aux, nul, com1-9, lpt1-9, also before a '.'): ids may become folder names. */
int p3mod_check_id(const char *v, char *why, size_t why_size)
{
    static const char *const reserved[] = {"con", "prn", "aux", "nul"};
    size_t n = strlen(v), stem = strcspn(v, ".");

    if (n == 0 || n >= 64) { snprintf(why, why_size, "an id must be 1..63 characters"); return -1; }
    for (size_t i = 0; i < n; i++)
        if (!((v[i] >= 'a' && v[i] <= 'z') || (v[i] >= '0' && v[i] <= '9') || v[i] == '.' || v[i] == '-' || v[i] == '_')) {
            snprintf(why, why_size, "an id has only a-z 0-9 . - _");
            return -1;
        }
    if (!((v[0] >= 'a' && v[0] <= 'z') || (v[0] >= '0' && v[0] <= '9')) ||
        !((v[n - 1] >= 'a' && v[n - 1] <= 'z') || (v[n - 1] >= '0' && v[n - 1] <= '9')) || strstr(v, "..")) {
        snprintf(why, why_size, "an id starts and ends with a letter or digit and has no '..'");
        return -1;
    }
    for (unsigned i = 0; i < sizeof reserved / sizeof reserved[0]; i++)
        if (stem == 3 && !memcmp(v, reserved[i], 3)) { snprintf(why, why_size, "'%s' is a reserved file name", reserved[i]); return -1; }
    if (stem == 4 && (!memcmp(v, "com", 3) || !memcmp(v, "lpt", 3)) && v[3] >= '1' && v[3] <= '9') {
        snprintf(why, why_size, "'%.4s' is a reserved file name", v);
        return -1;
    }
    return 0;
}

/* `key=value` lines (or `;` separated), first `orpheus-mod=0`; unknown keys, duplicates and missing keys refuse.
 * A line that starts with `#` is a comment; there are no comments after a value (a `#` there is part of the value). */
int p3mod_parse_package(const char *text, size_t size, P3ModPackage *out, char *why, size_t why_size)
{
    char buf[P3MOD_PACKAGE_MAX + 1];
    unsigned seen = 0, line = 0;
    char *next;

    memset(out, 0, sizeof *out);
    if (size == 0 || size > P3MOD_PACKAGE_MAX || memchr(text, '\0', size)) {
        snprintf(why, why_size, "package text must be 1..%d bytes without NUL", P3MOD_PACKAGE_MAX);
        return -1;
    }
    memcpy(buf, text, size);
    buf[size] = '\0';
    for (char *l = buf; l; l = next) {
        char *eq, *k, *v, *end;
        unsigned bit;

        next = strpbrk(l, "\n;");
        if (next) *next++ = '\0';
        while (*l == ' ' || *l == '\t' || *l == '\r') l++;
        end = l + strlen(l);
        while (end > l && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = '\0';
        if (!*l || *l == '#') continue;
        line++;
        eq = strchr(l, '=');
        if (!eq) { snprintf(why, why_size, "line %u: expected key=value", line); return -1; }
        *eq = '\0';
        k = l;
        v = eq + 1;
        if (!strcmp(k, "orpheus-mod")) bit = 1;
        else if (!strcmp(k, "id")) bit = 2;
        else if (!strcmp(k, "version")) bit = 4;
        else if (!strcmp(k, "provider")) bit = 8;
        else if (!strcmp(k, "owns")) bit = 16;
        else if (!strcmp(k, "observes")) bit = 32;
        else { snprintf(why, why_size, "unknown key '%.32s'", k); return -1; }
        if (seen & bit) { snprintf(why, why_size, "duplicate key '%s'", k); return -1; }
        if (line == 1 && bit != 1) { snprintf(why, why_size, "the first line must be orpheus-mod=0"); return -1; }
        seen |= bit;
        switch (bit) {
        case 1:
            if (strcmp(v, "0")) { snprintf(why, why_size, "orpheus-mod=%.16s: this build has ABI 0 only", v); return -1; }
            break;
        case 2: case 8: {
            char *dst = bit == 2 ? out->id : out->provider;
            size_t n = strlen(v);

            if (p3mod_check_id(v, why, why_size)) return -1;
            memcpy(dst, v, n + 1);
            break;
        }
        case 4:
            if (p3mod_parse_u32(v, &out->version) || out->version == 0) {
                snprintf(why, why_size, "version must be a positive decimal integer below 2^32 (digits only, no sign, no leading zero)");
                return -1;
            }
            break;
        case 16:
            if (parseList(v, kDecisionNames, P3M_DEC_COUNT, &out->owns, why, why_size)) return -1;
            break;
        case 32:
            if (parseList(v, kEventNames, (unsigned)EVENT_NAME_COUNT, &out->observes, why, why_size)) return -1;
            break;
        }
    }
    if ((seen & 15) != 15) { snprintf(why, why_size, "orpheus-mod, id, version and provider are required"); return -1; }
    return 0;
}

/* ---- the Config leaf: one row per provider setting, only while a package is active ---- */

static void settingFormat(char *value, size_t capacity, void *userdata)
{
    int32_t *slot = userdata;

    snprintf(value, capacity, "%s", *slot ? "On" : "Off");
}

static void settingAdjust(int direction, void *userdata)
{
    int32_t *slot = userdata;

    (void)direction;
    *slot = !*slot;
    p3mod_log("setting %s = %d (session only)", g_p3mod.provider->settings[slot - g_p3mod.settings].key, (int)*slot);
}

/* every descriptor is checked before the provider's init runs: a package whose Config rows cannot all exist is refused whole */
static int validateSettings(const P3MProviderV0 *p, char *why, size_t why_size)
{
    if (p->setting_count > P3MOD_SETTINGS_MAX || (p->setting_count && !p->settings)) {
        snprintf(why, why_size, "provider '%s': %u settings (at most %d)", p->id, (unsigned)p->setting_count, P3MOD_SETTINGS_MAX);
        return -1;
    }
    for (uint32_t i = 0; i < p->setting_count; i++) {
        const P3MSettingV0 *s = &p->settings[i];

        if (s->size < sizeof(P3MSettingV0) || s->kind != 1 || !s->key || !s->label || !memchr(s->label, '\0', P4_SETTINGS_PAGE_LABEL_MAX) ||
            (s->description && !memchr(s->description, '\0', P4_SETTINGS_PAGE_HELP_MAX)) || (s->default_value != 0 && s->default_value != 1)) {
            snprintf(why, why_size, "provider '%s': setting %u is not a valid toggle descriptor", p->id, (unsigned)i);
            return -1;
        }
    }
    return 0;
}

static int registerSettings(const P3MProviderV0 *p)
{
    for (uint32_t i = 0; i < p->setting_count; i++) {
        const P3MSettingV0 *s = &p->settings[i];
        P4SettingsEntry e;

        g_p3mod.settings[i] = s->default_value;
        memset(&e, 0, sizeof e);
        e.label = s->label;
        e.format = settingFormat;
        e.adjust = settingAdjust;
        e.userdata = &g_p3mod.settings[i];
        e.flags = P4_SETTINGS_TOGGLE;
        e.description = s->description;
        if (p4_settings_register(&e) != 0) {
            p3mod_log("setting %s: the settings model refused the Config row", s->key);
            return -1;
        }
    }
    return 0;
}

/* Every check of a package that needs no game state, in the order the boot applies them: the gate (modgate.c add_rules, the CLI
 * `--orpheus-mods check`) calls the SAME function at plan time, so a plan the gate arms is never refused here for a reason the plan
 * could have seen (check = arm). What only boot can fail: the provider's init and the Config rows (p3gate_after_rules disarms then). */
int p3mod_admit(const char *text, size_t size, P3ModPackage *pkg, const P3MProviderV0 **out, char *why, size_t why_size)
{
    const P3MProviderV0 *p;

    *out = NULL;
    if (p3mod_parse_package(text, size, pkg, why, why_size)) return -1;
    p = p3mod_registry_find(pkg->provider);
    if (!p) { snprintf(why, why_size, "provider '%s' is not linked into this build", pkg->provider); return -1; }
    if (p->size < sizeof(P3MProviderV0) || p->abi_major != P3M_ABI_MAJOR || p->abi_minor > P3M_ABI_MINOR) {
        snprintf(why, why_size, "provider '%s' has ABI %u.%u, the host %u.%u", p->id, (unsigned)p->abi_major, (unsigned)p->abi_minor,
                 (unsigned)P3M_ABI_MAJOR, (unsigned)P3M_ABI_MINOR);
        return -1;
    }
    /* the capability catalogue of the run's profile (modcaps.h mc_check, the same function the stubs and the CLI use): the provider, every
     * claimed decision and every observed event must be AVAILABLE for this target and profile (contracts 1.1) */
#ifdef P3MOD_TEST_PROVIDERS
    if (!g_p3mod_test_skip_caps)
#endif
    {
        McRequest req;
        P3Refusal r;
        char text[300];
        memset(&req, 0, sizeof req);
        snprintf(req.client, sizeof req.client, "%s", pkg->id);
        req.major = MC_CONTRACT_MAJOR;
        req.minor = MC_CONTRACT_MINOR;
        req.wire = MW_FORMAT;
        snprintf(req.needs[req.count++].id, sizeof req.needs[0].id, "%s", p->id);
        for (uint32_t d = 0; d < P3M_DEC_COUNT; d++)
            if (pkg->owns & P3M_DEC_BIT(d)) snprintf(req.needs[req.count++].id, sizeof req.needs[0].id, "%s", kDecisionNames[d]);
        for (uint32_t e = 0; e < EVENT_NAME_COUNT; e++)
            if (pkg->observes & P3M_EV_BIT(e)) snprintf(req.needs[req.count++].id, sizeof req.needs[0].id, "%s", kEventNames[e]);
        for (unsigned i = 0; i < req.count; i++) req.needs[i].minRevision = 1;
        if (mc_check(&req, p3mod_target(), g_p3mod_profile, NULL, &r) != 0) {
            p3_refusal_text(&r, text, sizeof text);
            snprintf(why, why_size, "not available in the %s profile on %s: %s", mc_profile_name(g_p3mod_profile), mc_target_name(p3mod_target()), text);
            return -1;
        }
    }
    if ((p->flags & P3M_PROVIDER_FIXTURE) && !g_p3mod_fixtures_allowed) {
        snprintf(why, why_size, "provider '%s' is a test fixture, not a mod: a player run never admits it", p->id);
        return -1;
    }
    if (pkg->owns & ~p->decisions) { snprintf(why, why_size, "the package claims a decision provider '%s' cannot own", p->id); return -1; }
    if ((pkg->owns & P3M_DEC_BIT(P3M_DEC_DAMAGE_BEFORE_CLAMP)) && !p->damage_before_clamp) { snprintf(why, why_size, "damage.before_clamp claimed without a callback"); return -1; }
    if ((pkg->owns & P3M_DEC_BIT(P3M_DEC_FIXTURE_ORDER_HOLD)) && !p->order_hold) { snprintf(why, why_size, "fixture.order_hold claimed without a callback"); return -1; }
    if (pkg->observes & ~p->events) { snprintf(why, why_size, "the package observes an event provider '%s' does not take", p->id); return -1; }
    if (validateSettings(p, why, why_size)) return -1;
    *out = p;
    return 0;
}

static void refuse(const char *why)
{
    /* a refused ATTEMPT (a package was named): one diagnostic line on stderr, never the mod log (not opened before admission) */
    p3mod_log("package refused: %s; running hard off (no mod is active)", why);
    memset(&g_p3mod, 0, sizeof g_p3mod);
    g_p3mod_on = 0;
    g_p3mod_tracelog = 0;
    p3mod_facts_disarm();
    g_p3mod_state = P3MOD_STATE_REFUSED;
#if P3MOD_REFUSAL_EXITS
    exit(3);
#endif
}

static void reachAtExit(void)
{
    p3mod_reach_log("exit");
}

static void factsAtExit(void)
{
    p3mod_facts_summary();
}

void p3mod_boot(void)
{
    const char *spec = getenv("P4PC_MODS_PACKAGE");
    char text[P3MOD_PACKAGE_MAX + 1], digest[P4_CONTENT_DIGEST_HEX + 1], why[160];
    const char *want, *logPath;
    const P3MProviderV0 *p;
    P3ModPackage pkg;
    size_t size = 0;

    if (!spec || !*spec) return;   /* hard off, never enabled: the only work is the getenv above (g_p3mod_state stays OFF) */
    if (!gFrozenSet) {
        /* only a package the gate planned arms (its approval, consumed once): never the environment's text read again */
        refuse("no package was approved by the launch plan (the mods gate)");
        return;
    }
    /* the bytes the gate planned (and hashed) are the bytes that arm: the package file is not opened a second time */
    memcpy(text, gFrozen, gFrozenSize);
    size = gFrozenSize;
    gFrozenSet = 0;
    p4_content_digest(text, size, digest);
    want = getenv("P4PC_MODS_SHA256");
    if (!want || strlen(want) != P4_CONTENT_DIGEST_HEX) { refuse("P4PC_MODS_SHA256 (the package's sha256, 64 hex) is required"); return; }
    for (int i = 0; i < P4_CONTENT_DIGEST_HEX; i++) {
        char c = want[i];

        if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
        if (c != digest[i]) {
            snprintf(why, sizeof why, "digest mismatch: the package is %.64s", digest);
            refuse(why);
            return;
        }
    }
    if (p3mod_admit(text, size, &pkg, &p, why, sizeof why)) { refuse(why); return; }
    /* exclusive owners: one package in ABI 0, so every claimed decision has exactly this owner */
    memset(&g_p3mod, 0, sizeof g_p3mod);
    g_p3mod.provider = p;
    g_p3mod.owns = pkg.owns;
    g_p3mod.observes = pkg.observes;
    snprintf(g_p3mod.id, sizeof g_p3mod.id, "%s", pkg.id);
    memcpy(g_p3mod.digest, digest, sizeof g_p3mod.digest);
    if (p->init && p->init(&kHost, &g_p3mod.state) != 0) { refuse("the provider's init failed"); return; }
    if (registerSettings(p)) { refuse("a Config row of the provider could not be added"); return; }
    /* admitted: only now the out-of-band log is opened (never a file of the save directory) and the decision log switched on */
    logPath = getenv("P4PC_MODS_LOG");
    if (logPath && *logPath && g_p3mod_profile == MC_P_PLAYER) {
        p3mod_log("P4PC_MODS_LOG is a dev / proof diagnostic: not opened in a player run");
    } else if (logPath && *logPath) {
        const char *saves = getenv("P4PC_SAVE_DIR");

        if (saves && *saves && !strncmp(logPath, saves, strlen(saves)))
            p3mod_log("P4PC_MODS_LOG is inside the save directory: not used, the lines go to stderr");
        else if (!(gLog = fopen(logPath, "w")))
            p3mod_log("P4PC_MODS_LOG cannot be opened: the lines go to stderr");
    }
    /* the decision log is a diagnostic of the dev and proof profiles: never a player's */
    g_p3mod_trace = g_p3mod_profile != MC_P_PLAYER && getenv("P4PC_MODS_TRACE") && !strcmp(getenv("P4PC_MODS_TRACE"), "1");
    g_p3mod_state = P3MOD_STATE_ACTIVE;
    g_p3mod_epoch.run = 1;
    g_p3mod_on = P3M_ON_ANY;
    for (uint32_t d = 0; d < P3M_DEC_COUNT; d++)
        if (g_p3mod.owns & P3M_DEC_BIT(d)) g_p3mod_on |= kDecisionOnBit[d];
    /* the trace needs the consumer identity of every draw; a `rand` observer needs only that */
    if (g_p3mod.observes & P3M_EV_BIT(P3M_DIAG_TRACE_BIT)) g_p3mod_on |= P3M_ON_TRACE | P3M_ON_RAND;
    if (g_p3mod.observes & P3M_EV_BIT(P3M_EV_RAND)) g_p3mod_on |= P3M_ON_RAND;
    g_p3mod_tracelog = (g_p3mod.observes & P3M_EV_BIT(P3M_DIAG_TRACE_BIT)) != 0;
    /* the capture-only broker: its own sites (barriers, calendar, field) and the trace and consumer-identity sites it settles the battle
     * facts from; the trace sites write lines only when `trace` is observed too */
    p3mod_facts_disarm();
    if (g_p3mod.observes & P3M_EV_BIT(P3M_EV_FACT)) {
        g_p3mod_on |= P3M_ON_FACTS | P3M_ON_TRACE | P3M_ON_RAND;
        p3mod_facts_arm(p3mod_target(), g_p3mod_profile);
        atexit(factsAtExit);
    }
    /* (the reach counters at exit: registered after the bits are known; before 12/14 this test ran while g_p3mod_on was still 0) */
    if (g_p3mod_tracelog) atexit(reachAtExit);
    p3mod_log("package %s v%u active (sha256 %.16s...), provider %s v%u, owns 0x%llx, observes 0x%llx, on 0x%x",
              g_p3mod.id, (unsigned)pkg.version, digest, p->id, (unsigned)p->version, (unsigned long long)g_p3mod.owns,
              (unsigned long long)g_p3mod.observes, g_p3mod_on);
}

int p3mod_selftest(void)
{
    P3ModPackage pkg;
    char why[160];
    static const char good[] = "orpheus-mod=0\nid=example.demo\nversion=2\nprovider=orpheus.noop\nowns=damage.before_clamp\nobserves=battle.begin,battle.end\n";
    static const char *const bad[] = {
        "id=x\norpheus-mod=0\nversion=1\nprovider=p",            /* order */
        "orpheus-mod=1\nid=x\nversion=1\nprovider=p",            /* ABI */
        "orpheus-mod=0\nid=x\nversion=1\nprovider=p\nowns=raw.write", /* unknown decision */
        "orpheus-mod=0\nid=x\nid=y\nversion=1\nprovider=p",       /* duplicate */
        "orpheus-mod=0\nid=X\nversion=1\nprovider=p",            /* charset */
        "orpheus-mod=0\nid=x\nversion=0\nprovider=p",            /* version */
        "orpheus-mod=0\nid=x\nversion=1",                        /* missing */
        "orpheus-mod=0\nid=x\nversion=1\nprovider=p\nlibrary=evil.dll", /* unknown key */
    };

    if (p3mod_parse_package(good, sizeof good - 1, &pkg, why, sizeof why) || pkg.version != 2 ||
        pkg.owns != P3M_DEC_BIT(0) || pkg.observes != 3 || strcmp(pkg.provider, "orpheus.noop")) return 1;
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++)
        if (!p3mod_parse_package(bad[i], strlen(bad[i]), &pkg, why, sizeof why)) return 2 + (int)i;
    if (!p3mod_registry_find("orpheus.noop") || p3mod_registry_find("orpheus.absent")) return 20;
    return 0;
}
