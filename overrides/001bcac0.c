/* K_FldDungeon_PlaceRoomsFrom (retail 0x001bcac0), the recursive room placement of the random floor generator. Retail copies and rotates a
 * pattern on every try and looks for its place again even when the same pattern and rotation has just failed on the same cell. The
 * grid only changes once a pattern is placed, so within one cell a failure is final: the port keeps the failed ones in a mask, and
 * keeps the rotated patterns of the floor's set. Once every pattern has failed no draw can place one, so the draws of the tries left are taken in
 * one go. The draws, their order and the number of tries are retail's (tools/p3/tests/floor_generator_test.py). */
enum { DUNGEON_PATTERN_SLOTS = 10, DUNGEON_ROTATIONS = 4, DUNGEON_MAX_ATTEMPTS = 10000 };

extern void p4rw_rng_skip(u32 count); /* rng_skip beside RpRandom (config/p4rw_fixes.txt); the library's names get this prefix */

static const DungeonPattern* K_FldDungeon_RotatedPattern(u32 patternId, u32 slot, u32 rotation)
{
    static DungeonPattern rotated[DUNGEON_PATTERN_SLOTS][DUNGEON_ROTATIONS];
    static u8 ready[DUNGEON_PATTERN_SLOTS];
    static const DungeonPattern* readySet;
    const DungeonPattern* set = datGetScenarioMode() == 0 ? sDungeonPatternsJourney[patternId] : sDungeonPatternsAnswer[patternId];
    DungeonPattern* pattern = &rotated[slot][rotation];

    if (readySet != set)
    {
        memset(ready, 0, sizeof(ready));
        readySet = set;
    }
    if (!(ready[slot] & (1 << rotation)))
    {
        *pattern = set[slot];
        K_FldDungeon_RotatePattern(pattern, 1 << rotation);
        ready[slot] |= 1 << rotation;
    }
    return pattern;
}

static s32 K_FldDungeon_CountDoorsInto(const Field* field, u32 x, u32 y)
{
    const FieldDungeonCell* up = &field->dungeonCells[y - 1][x];
    const FieldDungeonCell* left = &field->dungeonCells[y][x - 1];
    const FieldDungeonCell* down = &field->dungeonCells[y + 1][x];
    const FieldDungeonCell* right = &field->dungeonCells[y][x + 1];

    return (up->occupied != 0 && (up->connections & DUNGEON_CELL_DOOR_DOWN)) +
           (left->occupied != 0 && (left->connections & DUNGEON_CELL_DOOR_RIGHT)) +
           (down->occupied != 0 && (down->connections & DUNGEON_CELL_DOOR_UP)) +
           (right->occupied != 0 && (right->connections & DUNGEON_CELL_DOOR_LEFT));
}

/* Closes the free cells beside a placed pattern that no door opens to and no other room touches. */
static void K_FldDungeon_CloseRoomMargin(Field* field, const DungeonPattern* pattern, u32 x, u32 y)
{
    u32 row;
    u32 col;

    for (row = y; row < y + pattern->height; row++)
    {
        for (col = x; col < x + pattern->width; col++)
        {
            FieldDungeonCell* cell = &field->dungeonCells[row][col];
            const u8 doors = cell->connections;

            if (cell[-16].occupied == 0 && !(doors & DUNGEON_CELL_DOOR_UP) && cell[-15].occupied != 1 && cell[-17].occupied != 1 &&
                cell[-32].occupied != 1)
            {
                cell[-16].occupied = 2;
            }
            if (cell[-1].occupied == 0 && !(doors & DUNGEON_CELL_DOOR_LEFT) && cell[-17].occupied != 1 && cell[15].occupied != 1 &&
                cell[-2].occupied != 1)
            {
                cell[-1].occupied = 2;
            }
            if (cell[16].occupied == 0 && !(doors & DUNGEON_CELL_DOOR_DOWN) && cell[17].occupied != 1 && cell[15].occupied != 1 &&
                cell[32].occupied != 1)
            {
                cell[16].occupied = 2;
            }
            if (cell[1].occupied == 0 && !(doors & DUNGEON_CELL_DOOR_RIGHT) && cell[-15].occupied != 1 && cell[17].occupied != 1 &&
                cell[2].occupied != 1)
            {
                cell[1].occupied = 2;
            }
        }
    }
}

void K_FldDungeon_PlaceRoomsFrom(u32 patternId, u32 x, u32 y, u32 fromX, u32 fromY)
{
    Field* field = K_Field_Get();
    const FieldDungeonCell* from = &field->dungeonCells[fromY][fromX];
    const DungeonPattern* pattern;
    u32 row;
    u32 col;

    if (field->dungeonCells[y][x].occupied != 0 || sDungeonGenerationFailed == 1)
    {
        return;
    }
    if (x == 0 || x == 0xf || y == 0 || y == 0xf)
    {
        return;
    }
    if (x == field->dungeonTargetX && y == field->dungeonTargetY)
    {
        pattern = K_FldDungeon_RotatedPattern(patternId, 9, field->dungeonTargetDirection);
        K_FldDungeon_PlacePattern(pattern, x, y, field->dungeonTargetDirection);
    }
    else
    {
        const u32 atStart = x == field->dungeonStartX && y == field->dungeonStartY;
        const u32 besideJunction = from->occupied != 0 && (from->patternId == 1 || from->patternId == DUNGEON_CELL_PATTERN_FOUR_WAY);
        const u32 junctionSlots = 0xfu << (DUNGEON_PATTERN_SLOT_THREE_WAY - 1) * 4 | 0xfu << (DUNGEON_PATTERN_SLOT_FOUR_WAY - 1) * 4;
        const u32 allRotations = atStart ? 0xfu << (5 - 1) * 4 : 0xffffffffu;
        u32 failed = besideJunction ? junctionSlots : 0; /* a bit per rotation of each slot from 1 */
        u32 attempts = 0;
        u32 slot;
        u32 rotation;
        s32 placeX;
        s32 placeY;

        if (atStart && K_FldDungeon_CountDoorsInto(field, x, y) >= 2)
        {
            /* Retail tries the same count until the tries run out, without a draw. */
            attempts = DUNGEON_MAX_ATTEMPTS;
        }
        for (;;)
        {
            attempts++;
            if (attempts > DUNGEON_MAX_ATTEMPTS)
            {
                sDungeonGenerationAttempts = attempts;
                sDungeonGenerationFailed = 1;
                return;
            }
            slot = atStart ? 5 : (RpRandom() & 7) + 1;
            rotation = RpRandom() & 3;
            if (failed & 1u << ((slot - 1) * 4 + rotation))
            {
                continue;
            }
            placeX = x;
            placeY = y;
            pattern = K_FldDungeon_RotatedPattern(patternId, slot, rotation);
            if (K_FldDungeon_FindPatternPlacement(pattern, &placeX, &placeY) == 1)
            {
                break;
            }
            failed |= 1u << ((slot - 1) * 4 + rotation);
            if ((failed & allRotations) == allRotations)
            {
                p4rw_rng_skip((DUNGEON_MAX_ATTEMPTS - attempts) * (atStart ? 1 : 2));
                attempts = DUNGEON_MAX_ATTEMPTS;
            }
        }
        sDungeonGenerationAttempts = attempts;
        x = placeX;
        y = placeY;
        K_FldDungeon_PlacePattern(pattern, x, y, rotation);
        if (!(field->flags38 & FIELD_FLAG_SKIP_ROOM_MARGIN))
        {
            K_FldDungeon_CloseRoomMargin(field, pattern, x, y);
        }
    }
    for (row = y; row < y + pattern->height; row++)
    {
        for (col = x; col < x + pattern->width; col++)
        {
            const u8 doors = field->dungeonCells[row][col].connections;

            if (doors & DUNGEON_CELL_DOOR_UP)
            {
                K_FldDungeon_PlaceRoomsFrom(patternId, col, row - 1, col, row);
            }
            if (doors & DUNGEON_CELL_DOOR_LEFT)
            {
                K_FldDungeon_PlaceRoomsFrom(patternId, col - 1, row, col, row);
            }
            if (doors & DUNGEON_CELL_DOOR_DOWN)
            {
                K_FldDungeon_PlaceRoomsFrom(patternId, col, row + 1, col, row);
            }
            if (doors & DUNGEON_CELL_DOOR_RIGHT)
            {
                K_FldDungeon_PlaceRoomsFrom(patternId, col + 1, row, col, row);
            }
        }
    }
}
