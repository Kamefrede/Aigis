/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* Retail 0x004d8320, RpSkyTextureSetMipmapK: the port keeps TEX1.K with its own raster, not in the sky raster's record. */

extern void *p4rw_texture_set_mip_k(void *texture, f32 k);

void *func_004d8320(void *texture, f32 k)
{
    return p4rw_texture_set_mip_k(texture, k);
}
