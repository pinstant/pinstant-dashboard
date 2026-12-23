/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DASH_SHADER_BG_H
#define DASH_SHADER_BG_H
/* Shader wallpapers run through pgl (pgl/pgl_shader.h): the host runs the package on its
 * GPU, so every CPU slice has them where the host does (docs/graphics-architecture.md). */
#include "ui/ui.h"
int shader_bg_frame(const char *id, unsigned texture, float *u, float *v, ui_shader_size_t *sz);
#endif
