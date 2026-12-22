/* K_FldDungeon_FindPatternPlacement (retail 0x001bc630): slides a room pattern up and left over its cell to the first free place, then checks
 * that every door meets a door and every wall a wall, and that no door opens to the edge of the grid. Retail asks K_Field_Get for each of
 * the up to eight neighbour reads of a cell, 5,066 times on the floor of date94 flip 1260. */
u32 K_FldDungeon_FindPatternPlacement(const DungeonPattern* pattern, s32* x, s32* y)
{
    const FieldDungeonCell* cells = &K_Field_Get()->dungeonCells[0][0];
    const s32 width = pattern->width;
    const s32 height = pattern->height;
    const s32 left = *x;
    const s32 top = *y;
    s32 startX;
    s32 startY;
    s32 row;
    s32 col;

    for (startY = top; startY > top - height; startY--)
    {
        for (startX = left; startX > left - width; startX--)
        {
            for (row = 0; row < height; row++)
            {
                for (col = 0; col < width; col++)
                {
                    if (cells[(startY + row) * 16 + startX + col].occupied != 0)
                    {
                        goto blocked;
                    }
                }
            }
            goto found;
        blocked:;
        }
    }
    return false;
found:
    for (row = 0; row < height; row++)
    {
        const s32 gridY = startY + row;

        for (col = 0; col < width; col++)
        {
            const s32 gridX = startX + col;
            const FieldDungeonCell* cell = &cells[gridY * 16 + gridX];
            const u32 doors = pattern->cells[row][col].connections;

            if ((gridY == 0xe && (doors & DUNGEON_CELL_DOOR_DOWN)) || (gridY == 1 && (doors & DUNGEON_CELL_DOOR_UP)) ||
                (gridX == 0xe && (doors & DUNGEON_CELL_DOOR_RIGHT)) || (gridX == 1 && (doors & DUNGEON_CELL_DOOR_LEFT)))
            {
                return false;
            }
            if ((cell[-16].occupied != 0 && !(cell[-16].connections & DUNGEON_CELL_DOOR_DOWN) != !(doors & DUNGEON_CELL_DOOR_UP)) ||
                (cell[-1].occupied != 0 && !(cell[-1].connections & DUNGEON_CELL_DOOR_RIGHT) != !(doors & DUNGEON_CELL_DOOR_LEFT)) ||
                (cell[16].occupied != 0 && !(cell[16].connections & DUNGEON_CELL_DOOR_UP) != !(doors & DUNGEON_CELL_DOOR_DOWN)) ||
                (cell[1].occupied != 0 && !(cell[1].connections & DUNGEON_CELL_DOOR_LEFT) != !(doors & DUNGEON_CELL_DOOR_RIGHT)))
            {
                return false;
            }
        }
    }
    *x = startX;
    *y = startY;
    return true;
}
