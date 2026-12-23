// SPDX-License-Identifier: MIT
// pgl_backend.h - interface between the pgl GL front-end (pgl.c: state,
// matrices, immediate mode, primitive assembly, texture objects) and a
// rasteriser back-end. In this snapshot (dashboard host preview) the
// back-end is test/support/pgl/pgl_soft.c, linked directly; in a cart it
// is the SDK's pgl_client.c (PIN_PGL_ABI).
// Copyright (c) 2026 The Pinstant SDK authors (relicensed MIT from the
// Pi400ConsoleProject, same authors).
#ifndef PGL_BACKEND_H
#define PGL_BACKEND_H

#include <stdint.h>

// One vertex as the GPU's vertex shader reads it: clip-space position (GL
// convention, z in [-w, w]), texture coordinates, RGBA colour. 40 bytes.
struct pgl_vtx {
    float x, y, z, w;
    float s, t;
    float r, g, b, a;
};

#define PGL_MAX_LEVELS 13           // up to 4096 x 4096

struct pgl_tex {
    unsigned id;
    int w[PGL_MAX_LEVELS], h[PGL_MAX_LEVELS];
    uint32_t *data[PGL_MAX_LEVELS]; // RGBA8 (byte 0 = R), CPU copy, row-major
    int levels;                     // highest level uploaded + 1
    int min_filter, mag_filter;     // GL enums
    int wrap_s, wrap_t;
    void *be;                       // back-end private
    int external;                    // borrowed image, no CPU uploads
};

// Shader variants (fixed set, precompiled for the GPU)
enum { PGL_V_TEX = 0, PGL_V_TEX_ATEST = 1, PGL_V_COLOR = 2, PGL_V_COUNT };

struct pgl_state {
    struct pgl_tex *tex;            // bound texture (variants TEX*)
    uint8_t variant;
    uint8_t blend, depth_test, depth_write;
    uint8_t cull;                   // 0 = off, else GL_FRONT / GL_BACK (with GL_CCW front)
    uint8_t color_mask;             // bit 0..3 = R G B A writes enabled
    uint16_t depth_func;            // GL compare enum
    uint16_t blend_src, blend_dst;  // GL blend factors
    float depth_n, depth_f;         // glDepthRange
    int vp_x, vp_y, vp_w, vp_h;     // glViewport (GL: origin bottom-left)
    // pgl/pgl_fx.h (all zero for ordinary draws)
    uint8_t fx;                     // PGL_FX_* program, 0 = the fixed variants
    uint8_t layer;                  // 1 + slot: this draw goes to an off-screen layer
    uint8_t unseen;                 // for backdrops only, not the frame (pgl_fx_unseen), when draws are kept
    const float *fx_params;         // the program's parameters (valid for this frame)
    struct pgl_tex *tex2;           // second texture of the program
};

// --- back-end entry points ---
int  pglb_init(int width, int height);          // render target size; 0 = ok
int  pglb_render_size(int w, int h);            // draw the frame into w x h of it from the next frame on (0, 0 = all); 0 = ok
void pglb_begin_frame(void);
// Space for n more vertices in this frame's vertex memory. Returns NULL if
// the frame is full (the draw is dropped).
struct pgl_vtx *pglb_alloc(int n);
// Draw `count` vertices (a triangle list) starting at `first` (a pointer
// previously returned by pglb_alloc, consecutive) with state `st`.
void pglb_draw(const struct pgl_state *st, struct pgl_vtx *first, int count);
// glClear: mask = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT. `st` gives the
// viewport (the clear covers the whole target, GL clears ignore viewport).
void pglb_clear(unsigned mask, const float rgba[4], float depth);
void pglb_tex_update(struct pgl_tex *t, int level, int x, int y, int w, int h);
struct pin_live_surface_api;
int pglb_live_texture(struct pgl_tex *, const struct pin_live_surface_api *, unsigned radius, uint64_t *serial);
struct pgl_tex *pgl_external_texture(unsigned id);
// host back-ends: sample a GPU image in place (V3D: its GPU address)
int pglb_import_rgba(struct pgl_tex *, uint32_t base, uint64_t bytes, unsigned w, unsigned h, int nearest);
void pglb_tex_delete(struct pgl_tex *t);         // texture object is going away
void pglb_end_frame(void);                      // finish + present
// Set to 1 by a back end when pglb_end_frame() presented a frame. pgl_swap()
// clears it first, and calls pin_yield() itself when a frame was skipped or
// dropped, so a pgl program always keeps its heartbeat (the watcher).
extern int pglb_presented;
void pglb_finish(void);                         // wait for the GPU
void pglb_shutdown(void);                       // free every back-end resource (re-init with pglb_init)

// --- effects (pgl/pgl_fx.h). A back-end without them returns 0 / NULL. ---
int  pglb_fx_supported(void);                   // has the programs and off-screen targets
void pglb_fx_arm(void);                         // effects will be used: keep what later passes need
int  pglb_fx_fault(void);                       // 0, or PGL_FX_FAULT / PGL_FX_NOMEM (sticky until init)
// Blurred copy of the draws so far inside (x, y, w, h); a back-end-owned texture or NULL.
struct pgl_tex *pglb_fx_backdrop(int slot, int x, int y, int w, int h, int reuse, int fine, float spread);
// Draws with st->layer == slot + 1 between these go to the layer, not the frame.
// full: at the frame's resolution (else half). keep (at the end): last frame's
// content is still right (PGL_FX_IF_SAME), keep it when there is one.
int  pglb_fx_layer_begin(int slot, int x, int y, int w, int h, int reuse, int full);
struct pgl_tex *pglb_fx_layer_end(int slot, int keep);
void pglb_fx_layer_free(int slot);

// front-end helpers for back-ends / the platform layer
void pgl_init(int width, int height);
void pgl_swap(void);                            // end of frame (GL_EndRendering)
// Free all textures and back-end resources (the dashboard calls this before
// a game takes the GPU over; pgl_init() brings pgl back).
void pgl_shutdown(void);
// If set, pglb_end_frame() hands finished frames here instead of the default
// default present (the host's display, vsynced).
extern void (*pgl_present_override)(const void *buf, int w, int h, int pitch);
int  pgl_width(void);
int  pgl_height(void);
#include <pgl/pgl.h>

#endif
