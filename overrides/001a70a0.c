/* K_Clump_UpdateObjectCb (retail 0x001A70A0). Retail attaches the hierarchy (func_00466640) once per atomic that is not
 * skinned, so a clump of 30 atomics attaches the same hierarchy 29 times in one RpClumpForAllAtomics. An attach is
 * idempotent: each node gets the last frame of its ID in walk order again, and RwFrameUpdateObjects (func_004cb270) links
 * the root into the dirty list only when its dirty bits are clear, then sets the same bits. Nothing between two callbacks
 * of one walk touches frames or nodes (the skinned branch writes only the atomic's own hierarchy pointer), so the port
 * attaches once per walk, at the first atomic that is not skinned, as retail's first attach. K_Clump_UpdateObjects
 * (overrides/001a7170.c) clears kClumpAttachedHierarchy before each walk. */
static void* kClumpAttachedHierarchy;

RpAtomic* K_Clump_UpdateObjectCb(RpAtomic* object, void* data)
{
    s32 state;
    if (func_0048a2c0(object->geometry) != 0)
    {
        state = func_0048a480(object);
        if (state != 0 && state != 3)
        {
            switch (state)
            {
            case 1:
                break;
            case 2:
                func_0048a3f0(object, 2);
                break;
            default:
                func_0048a3f0(object, 2);
                break;
            }
        }
        FUN_0048a2a0(object, data);
    }
    else if (data != kClumpAttachedHierarchy)
    {
        func_00466640(data);
        kClumpAttachedHierarchy = data;
    }
    return object;
}
