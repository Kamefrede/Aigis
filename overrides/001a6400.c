/* Whether the names are the same. The arrays' names start alike ("per3modelMatColor", "per3TrnsWall"), so the fifth to eighth bytes are
 * compared before the whole: a name aligned to eight can be read that far whatever its length. */
static inline u32 K_Clump_IsUsrDataName(const char* candidate, const char* name, u32 isLong)
{
    if (isLong && ((u32)(uintptr_t)candidate & 7) == 0)
    {
        u32 middle;
        u32 wanted;

        __builtin_memcpy(&middle, candidate + 4, 4);
        __builtin_memcpy(&wanted, name + 4, 4);
        if (middle != wanted)
        {
            return 0;
        }
    }
    return strcmp(candidate, name) == 0;
}

/* The material's user data array of that name, or NULL. Retail counts the arrays that hold data and visits as many from the start of the
 * list, asking for the count and for each array again on every step; the arrays are one block, so the port walks it once. */
static inline __attribute__((always_inline)) RpUserDataArray* K_Clump_FindMatUsrData(const RpMaterial* material, const char* name)
{
    s32 count = RpMaterialGetUserDataArrayCount(material);
    RpUserDataArray* userData;
    u32 isLong;

    if (count <= 0)
    {
        return NULL;
    }
    userData = RpMaterialGetUserDataArray(material, 0);
    /* seven characters or more; the compiler resolves it for a literal, which strlen is not in this build */
    isLong = name[0] != 0 && name[1] != 0 && name[2] != 0 && name[3] != 0 && name[4] != 0 && name[5] != 0 && name[6] != 0;
    for (; count > 0; count--, userData++)
    {
        if (K_Clump_IsUsrDataName(userData->name, name, isLong))
        {
            return userData;
        }
    }
    return NULL;
}

/* K_Clump_MatUsrDataGetInt (retail 0x001a6400): the first integer of the first integer array of that name, 0 without one. */
s32 K_Clump_MatUsrDataGetInt(const RpMaterial* material, const char* name)
{
    s32 count = RpMaterialGetUserDataArrayCount(material);
    RpUserDataArray* userData;

    if (count <= 0)
    {
        return 0;
    }
    userData = RpMaterialGetUserDataArray(material, 0);
    for (; count > 0; count--, userData++)
    {
        if (userData->format == rpINTUSERDATA && strcmp(userData->name, name) == 0)
        {
            return RpUserDataArrayGetInt(userData, 0);
        }
    }
    return 0;
}
