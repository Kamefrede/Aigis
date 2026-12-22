/* The material's user data array of that name, or NULL. Retail counts the arrays that hold data and visits as many from the start of the
 * list, asking for the count and for each array again on every step; the arrays are one block, so the port walks it once. */
static RpUserDataArray* K_Clump_FindMatUsrData(const RpMaterial* material, const char* name)
{
    s32 count = RpMaterialGetUserDataArrayCount(material);
    RpUserDataArray* userData;

    if (count <= 0)
    {
        return NULL;
    }
    userData = RpMaterialGetUserDataArray(material, 0);
    for (; count > 0; count--, userData++)
    {
        if (strcmp(userData->name, name) == 0)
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
