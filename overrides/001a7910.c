/* K_Clump_ApplyMaterialColorScale (retail 0x001a7910): tints every material of an atomic, its per3modelMatColor user colour times a
 * per-channel scale. Retail looks the colour up twice, once in K_Fldrc_EnsureMaterialColorBackup to add it when it is missing and once to
 * read it. It runs on every tinted atomic of every draw pass, and after the first the colour is there: the port reads it from the first
 * lookup and calls the backup only without it. */
void K_Clump_ApplyMaterialColorScale(RpAtomic* atomic, f32* tint)
{
    RpGeometry* geometry;
    u32 i;
    u32 packedColor;
    s32 red;
    s32 green;
    s32 blue;
    s32 alpha;
    RpMaterial* material;
    RpUserDataArray* userData;
    RwRGBA materialColor;

    geometry = atomic->geometry;
    for (i = 0; i < geometry->matList.numMaterials; i++)
    {
        material = geometry->matList.materials[i];
        userData = K_Clump_FindMatUsrData(material, "per3modelMatColor");
        if (userData != NULL && userData->format == rpINTUSERDATA)
        {
            packedColor = (u32)RpUserDataArrayGetInt(userData, 0);
        }
        else
        {
            K_Fldrc_EnsureMaterialColorBackup(material);
            packedColor = (u32)K_Clump_MatUsrDataGetInt(material, "per3modelMatColor");
        }
        red = (s32)((f32)((packedColor >> 16) & 0xff) * tint[0]);
        green = (s32)((f32)((packedColor >> 8) & 0xff) * tint[1]);
        blue = (s32)((f32)(packedColor & 0xff) * tint[2]);
        alpha = (s32)((f32)((packedColor >> 24) & 0xff) * tint[3]);
        if ((u32)red > 0xff)
        {
            red = 0xff;
        }
        materialColor.r = (u8)red;
        if ((u32)green > 0xff)
        {
            green = 0xff;
        }
        materialColor.g = (u8)green;
        if ((u32)blue > 0xff)
        {
            blue = 0xff;
        }
        materialColor.b = (u8)blue;
        if ((u32)alpha > 0xff)
        {
            alpha = 0xff;
        }
        materialColor.a = (u8)alpha;
        material->color = materialColor;
    }
}
