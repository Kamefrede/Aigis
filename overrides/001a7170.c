/* K_Clump_UpdateObjects (retail 0x001A7170): one hierarchy attach per walk (overrides/001a70a0.c). */
void K_Clump_UpdateObjects(RpClump* clump, RpHAnimHierarchy* hierarchy)
{
    kClumpAttachedHierarchy = NULL;
    func_004916d0(clump, K_Clump_UpdateObjectCb, hierarchy);
}
