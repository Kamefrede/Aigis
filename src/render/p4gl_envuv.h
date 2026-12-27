/* Where the RpMatFX environment-map pass looks its texture up, for the shaders of both renderers and the test: x and y are the world normal along
 * the two rows of p4rw_env_rows (p4rw_atomic.h), which are the camera frame's right and up rows as RenderWare holds them (+x is the screen's left) for an
 * atomic without a scale. Retail's microcode (VU1 program 0x00712C30, instructions 0x59A to 0x5A3) takes 0.5 - 0.5 of both. */
#ifndef P4PC_RENDER_P4GL_ENVUV_H
#define P4PC_RENDER_P4GL_ENVUV_H

#define P4GL_ENV_UV(x, y) 0.5f - 0.5f * x, 0.5f - 0.5f * y
#define P4GL_ENV_UV_TEXT_(...) #__VA_ARGS__
#define P4GL_ENV_UV_TEXT(...) P4GL_ENV_UV_TEXT_(__VA_ARGS__)

#endif
