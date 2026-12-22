/* K_Clump_CollectMaterialFlags (retail 0x001a7370): per3TrnsWall marks the node transWall and raises per3MatAlpha values below 2 to kind 2;
 * the atomic keeps the highest-ranked kind across its materials and records per3FogDisable. Retail looks the three names up one after the
 * other; the port reads them in one walk of the material's arrays. Battle flip 1193 collects 626 materials. */
void* K_Clump_CollectMaterialFlags(void* material, void* flags)
{
    u32* state = flags;
    s32 count = RpMaterialGetUserDataArrayCount((RpMaterial*)material);
    RpUserDataArray* userData = RpMaterialGetUserDataArray((RpMaterial*)material, 0);
    RpUserDataArray* alpha = NULL;
    s32 transWall = 0;
    s32 fogDisable = 0;
    s32 kind;
    s32 bestRank;
    s32 materialRank;

    for (; count > 0; count--, userData++)
    {
        const char* name = userData->name;

        if (name[0] != 'p' || name[1] != 'e' || name[2] != 'r' || name[3] != '3')
        {
            continue;
        }
        switch (name[4])
        {
        case 'M':
            if (alpha == NULL && userData->format == rpINTUSERDATA && strcmp(name, "per3MatAlpha") == 0)
            {
                alpha = userData;
            }
            break;
        case 'T':
            transWall |= strcmp(name, "per3TrnsWall") == 0;
            break;
        case 'F':
            fogDisable |= strcmp(name, "per3FogDisable") == 0;
            break;
        }
    }

    kind = alpha != NULL ? RpUserDataArrayGetInt(alpha, 0) : 0;
    if (transWall)
    {
        if (kind < 2)
        {
            kind = 2;
        }
        state[2] = 1;
    }
    for (bestRank = 0; bestRank < 10; bestRank++)
    {
        if (state[0] == sClumpKindRank[bestRank])
        {
            break;
        }
    }
    for (materialRank = 0; materialRank < 10; materialRank++)
    {
        if (kind == sClumpKindRank[materialRank])
        {
            break;
        }
    }
    if (bestRank < materialRank)
    {
        state[0] = sClumpKindRank[materialRank];
    }
    if (fogDisable)
    {
        state[1] = 1;
    }
    return material;
}
