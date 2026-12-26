/* Default-off proof hooks for the message text address-translation fix (docs/port64.md).
 *
 * P4PC_TEST_HOST_TEXT=1 makes p4pc_test_host_text return its argument's encoded message text copied into a static host buffer in the
 * executable image: a guest address in the image window (0x04000000 + its offset, above the guest block), the condition f1-input's
 * Navigator:Say static MSG1 buffer had. Without the variable the function returns text unchanged. The message mirror calls it at
 * itfMesBuildPageText and the two voice-tag scans of itfMesUpdateFrames (config/mirror_fixes_late.txt). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

unsigned char *p4pc_test_host_text(unsigned char *text)
{
    static unsigned char host_text[0x1000];
    static int enabled = -1;
    unsigned int i;

    if (enabled < 0) {
        const char *v = getenv("P4PC_TEST_HOST_TEXT");
        enabled = v != 0 && v[0] != 0 && !(v[0] == '0' && v[1] == 0);
        if (enabled) {
            fprintf(stderr, "p4pc: P4PC_TEST_HOST_TEXT=1: message text in a static host buffer\n");
        }
    }
    if (!enabled || text == 0) {
        return text;
    }
    for (i = 0; i + 1 < sizeof host_text && text[i] != 0; i++) {
        host_text[i] = text[i];
    }
    host_text[i] = 0;
    return host_text;
}

#define P3_ENCOUNTERS 1024 /* rows of the retail BATTLE/ENCOUNT_F.TBL (gEncountTbl) */

/* P4PC_TEST_ENCOUNTER=<id> (docs/platform/testing.md): the encounter of every Shadow a Tartarus floor creates, in place of the one the
 * floor picked. Only a scripted run reads it. K_FldUnit_CreateEnemy calls this when it makes a Shadow, never per frame. */
int p4pc_test_encounter(int id)
{
    static int forced = -1;

    if (forced < 0) {
        const char *v = getenv("P4PC_INPUT_SCRIPT") != NULL ? getenv("P4PC_TEST_ENCOUNTER") : NULL;
        char *end = NULL;
        long n = v != NULL ? strtol(v, &end, 0) : 0;

        forced = 0;
        if (v != NULL && (end == v || *end != 0 || n <= 0 || n >= P3_ENCOUNTERS)) {
            fprintf(stderr, "p4pc: P4PC_TEST_ENCOUNTER=%s: not an encounter number, ignored\n", v);
        } else if (n > 0) {
            forced = (int)n;
            fprintf(stderr, "p4pc: P4PC_TEST_ENCOUNTER: every Shadow is encounter 0x%x\n", forced);
        }
    }
    return forced > 0 ? forced : id;
}

#define P3_ACTIVE_SKILLS 0x1d0  /* rows of the retail BATTLE/SKILL.TBL (gBtlSkillTable, SKILL_ACTIVE_COUNT) */
#define P3_SKILL_HUNG_FLIPS 1500

extern unsigned int p4pc_flip_count(void);
extern void p4pc_input_script_log_line(const char *line);

/* The ids a range of P4PC_TEST_SKILLS leaves out: the unused rows and those without an effect of their own (their skill/xxx.BED is the plain
 * hit of 0x000), the second ids of one effect, a boss's summons and changes of form, the All-Out attacks, the items, and Traesto (field only). */
static const unsigned short kSkillsLeftOut[][2] = {
    {0x8, 0x8}, {0x10, 0x11}, {0x19, 0x1a}, {0x22, 0x23}, {0x29, 0x2a}, {0x31, 0x31}, {0x37, 0x37}, {0x47, 0x48}, {0x4d, 0x59},
    {0x5b, 0x5b}, {0x5d, 0x5f}, {0x63, 0x65}, {0x68, 0x6b}, {0x8b, 0x8b}, {0x95, 0xbf}, {0xc8, 0xc8}, {0xd5, 0xd5}, {0xde, 0xde},
    {0xe4, 0xe4}, {0xe9, 0xe9}, {0xeb, 0xeb}, {0xef, 0xff}, {0x101, 0x10f}, {0x115, 0x115}, {0x122, 0x124}, {0x128, 0x133},
    {0x136, 0x13e}, {0x140, 0x144}, {0x146, 0x146}, {0x14c, 0x162}, {0x165, 0x168}, {0x16d, 0x16f}, {0x173, 0x176}, {0x178, 0x178},
    {0x17b, 0x18a}, {0x18c, 0x1cf},
};

#define P3_PERSONAS 256       /* rows of the retail PERSONA.TBL */
#define PERSONA_CAST 0x10000u /* on a persona's number; tools/p3vita/pcsx2/cast_stub.s has the same */

static unsigned sSkills[P3_ACTIVE_SKILLS];
static int sSkillCount = -1;
static int sSkillAt;
static unsigned int sSkillFlip;
static int sSkillsDone;

static int skillLeftOut(long id)
{
    size_t i;

    for (i = 0; i < sizeof kSkillsLeftOut / sizeof kSkillsLeftOut[0]; i++) {
        if (id >= kSkillsLeftOut[i][0] && id <= kSkillsLeftOut[i][1]) {
            return 1;
        }
    }
    return 0;
}

static int parseSkills(const char *v)
{
    int count = 0;

    for (;;) {
        char *end;
        const int persona = *v == 'p';
        const long first = strtol(v + persona, &end, 0);
        long last = first, id;
        int range;

        if (end == v + persona) {
            return -1;
        }
        if (persona) {
            if (first <= 0 || first >= P3_PERSONAS || (*end != 0 && *end != ',') || count == P3_ACTIVE_SKILLS) {
                return -1;
            }
            sSkills[count++] = PERSONA_CAST | (unsigned)first;
            if (*end == 0) {
                return count;
            }
            v = end + 1;
            continue;
        }
        range = *end == '-';
        if (range) {
            v = end + 1;
            last = strtol(v, &end, 0);
            if (end == v) {
                return -1;
            }
        }
        if (first < 0 || last < first || last >= P3_ACTIVE_SKILLS || (*end != 0 && *end != ',')) {
            return -1;
        }
        for (id = first; id <= last; id++) {
            if (range && skillLeftOut(id)) {
                continue;
            }
            if (count == P3_ACTIVE_SKILLS) {
                return -1;
            }
            sSkills[count++] = (unsigned)id;
        }
        if (*end == 0) {
            return count;
        }
        v = end + 1;
    }
}

/* P4PC_TEST_SKILLS=<first>-<last>[,<id>...] (docs/platform/testing.md): the hero's actions become these skills, one each, and p<id> changes his
 * persona and leaves him the turn. Only a scripted run
 * reads it. The battle code calls these functions as an action starts or resolves, and once a flip while the hero acts. */
int p4pc_test_skills_on(void)
{
    if (sSkillCount < 0) {
        const char *v = getenv("P4PC_INPUT_SCRIPT") != NULL ? getenv("P4PC_TEST_SKILLS") : NULL;
        const int count = v != NULL ? parseSkills(v) : 0;

        sSkillCount = count > 0 ? count : 0;
        if (count < 0) {
            fprintf(stderr, "p4pc: P4PC_TEST_SKILLS=%s: not a list of skill numbers below 0x%x and personas, ignored\n", v, P3_ACTIVE_SKILLS);
        } else if (count > 0) {
            fprintf(stderr, "p4pc: P4PC_TEST_SKILLS: %d skills\n", count);
        }
    }
    return sSkillCount > 0;
}

/* The skill of the hero's action that starts now, PERSONA_CAST and a persona, or -1: his own choice. */
int p4pc_test_skill_next(void)
{
    if (!p4pc_test_skills_on()) {
        return -1;
    }
    if (sSkillAt == sSkillCount) {
        fprintf(stderr, "p3 test: skills done at flip %u\n", p4pc_flip_count());
        sSkillsDone = 1;
        return -1;
    }
    sSkillFlip = p4pc_flip_count();
    fprintf(stderr, "p3 test: skill 0x%x at flip %u\n", sSkills[sSkillAt], sSkillFlip);
    return (int)sSkills[sSkillAt++];
}

/* True once when the hero's skill has run for P3_SKILL_HUNG_FLIPS. After the list it tells the route's `log=` waits, which only see a line
 * printed while they wait, that the list is done. */
int p4pc_test_skill_hung(void)
{
    if (sSkillsDone) {
        p4pc_input_script_log_line("p3_test_skills_done");
        return 0;
    }
    if (!p4pc_test_skills_on() || sSkillAt == 0 || p4pc_flip_count() - sSkillFlip < P3_SKILL_HUNG_FLIPS) {
        return 0;
    }
    sSkillFlip = p4pc_flip_count();
    fprintf(stderr, "p3 test: skill 0x%x hung, ended at flip %u\n", sSkills[sSkillAt - 1], sSkillFlip);
    return 1;
}
