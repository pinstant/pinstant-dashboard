// pgl_client.h - what pgl's front-end files use of pgl_client.c beyond the
// pglb_* interface (pgl_backend.h): the host renderer's names and
// capabilities, imports, and the native-program resources (pgl_modern.c).
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#ifndef PGL_CLIENT_H
#define PGL_CLIENT_H
#include <stdint.h>
#include <pinstant/pin_pgl.h>

struct pgl_tex;
struct pgl_state;

const char *pglc_renderer(void);            // GL_RENDERER / GL_VENDOR, from the host
const char *pglc_vendor(void);
unsigned pglc_caps(void);                   // PIN_PGL_CAP_* (0 before pgl_init)
unsigned pglc_program_isa(void);            // PIN_PGL_ISA_*
void pglc_flush(void);                      // submit the queued commands now

int  pglc_import_bo(struct pgl_tex *t, uint32_t handle, unsigned w, unsigned h, int nearest);

int  pglc_buf_create(uint32_t bytes, void **map);   // host buffer id, 0 = none
void pglc_buf_free(uint32_t id);
int  pglc_program_create(const void *binary);       // host program id, 0 = refused
void pglc_program_free(uint32_t id);
void pglc_program_draw(struct pin_pgl_cmd_program *d, struct pgl_tex *tex[2]);

void pglm_state(struct pgl_state *st);      // pgl.c
#endif
