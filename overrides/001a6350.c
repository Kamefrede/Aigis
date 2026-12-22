/* K_Misc_FindMaterialUserDataByName (retail 0x001a6350): the material's user data array of that name, or the last one visited without a match.
 * Retail asks for the count and for each array again on every step; the arrays are one block, so the port walks it once. */
RpUserDataArray* K_Misc_FindMaterialUserDataByName(const RpMaterial* material, const char* name)
{
    s32 count = RpMaterialGetUserDataArrayCount(material);
    RpUserDataArray* userData = NULL;

    if (count > 0)
    {
        userData = RpMaterialGetUserDataArray(material, 0);
        while (strcmp(userData->name, name) != 0 && --count > 0)
        {
            userData++;
        }
    }
    return userData;
}
