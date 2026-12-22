/* K_Clump_MatUsrDataHasData (retail 0x001a64f0): whether the material has a user data array of that name. */
u32 K_Clump_MatUsrDataHasData(const RpMaterial* material, const char* name)
{
    return K_Clump_FindMatUsrData(material, name) != NULL;
}
