/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 *
 * Shader engine core: runs one shader package (shader.pshd) on any Vulkan
 * device. No window system and no OS calls: the platform layer owns the
 * device, the output images, the clock and the files (src/main_pinstant.c on
 * the console, host/host_main.c on a PC).
 */
#ifndef SE_CORE_H
#define SE_CORE_H
#include <stddef.h>
#include <stdint.h>
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include "se_format.h"

struct se_engine;

struct se_platform {
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkDevice device;
    uint32_t queue_family;
    PFN_vkGetInstanceProcAddr get_proc;
    void *ctx;
    /* An engine asset by name ("noise-rgba-256"): malloc'd .pstx file, or NULL. */
    void *(*load_asset)(void *ctx, const char *name, size_t *len);
    /* The shader's own pipeline cache (kept in the shader package's data folder, so
     * uninstalling the shader frees it). Either may be NULL. */
    void *(*cache_load)(void *ctx, size_t *len);
    int (*cache_store)(void *ctx, const void *data, size_t len);
    void (*log)(void *ctx, const char *line);
    /* Reference runs on a desktop GPU only: every target RGBA32F, filtered as the package asks
     * (what Shadertoy itself uses in a desktop browser). V3D 4.2 cannot filter RGBA32F. */
    int reference_32f;
};

#define SE_MAX_OUTPUTS 8
struct se_output {
    uint32_t count, width, height;
    VkFormat format;                 /* an 8-bit UNORM format (swapchain: B8G8R8A8_UNORM) */
    VkImageLayout final_layout;      /* PRESENT_SRC_KHR for a swapchain, TRANSFER_SRC_OPTIMAL to read back */
    VkImage image[SE_MAX_OUTPUTS];
    VkImageView view[SE_MAX_OUTPUTS];
    /* Dynamic resolution (docs/dynamic-resolution.md of the SDK): the outputs are at least the
     * internal size (normally the display's), and each frame the picture is drawn into their
     * top-left render size only (se_set_render_size; the internal size by default); the
     * caller shows that rectangle, scaled by the display. */
    int dynamic;
};

enum { SE_RESEED_NONE = 0, SE_RESEED_FROZEN = 1, SE_RESEED_NAN = 2, SE_RESEED_TIMER = 3 };
struct se_stats {
    uint32_t width, height;          /* internal resolution in use */
    uint32_t frame;                  /* iFrame of the next frame */
    uint64_t frames_total;
    float    time;                   /* iTime */
    float    activity;               /* share of probe texels that changed at the last probe */
    uint32_t reseeds[4];             /* by SE_RESEED_* */
    uint32_t probes;
    float    frame_ms;               /* running average of the real frame time */
    uint32_t render_w, render_h;     /* the image pass's size this frame (dynamic resolution) */
};

/* width/height 0 = the package's internal resolution. Returns 0 or a negative error
 * (the reason is logged). */
int  se_create(struct se_engine **out, const struct se_platform *p, const void *pshd, size_t len,
               uint32_t width, uint32_t height);
/* The images the picture goes to. When they are larger than the internal resolution the
 * engine scales up with the package's filter (nearest or linear). */
int  se_set_output(struct se_engine *e, const struct se_output *o);
/* Per frame, with the previous frame's GPU work finished: begin (clock, watchdog), record
 * into a command buffer the caller submits, end. date = year, month (0-11), day, seconds
 * since local midnight. */
void se_begin_frame(struct se_engine *e, double dt_seconds, const float date[4]);
int  se_record(struct se_engine *e, VkCommandBuffer cmd, uint32_t out_index);
void se_end_frame(struct se_engine *e);
void se_get_stats(const struct se_engine *e, struct se_stats *s);
/* Dynamic resolution. A shader without buffers is created at the full size and draws its
 * picture at se_set_render_size's size; a shader with buffers is created at the size
 * wanted, and a new size is a new engine that takes the run over with se_inherit (the
 * buffers are rescaled into it, so the picture carries on). */
int  se_has_buffers(const struct se_engine *e);
int  se_reads_pixels(const struct se_engine *e);   /* texelFetch / textureSize in any pass */
/* After se_create and se_set_output of e: continue old's run in e (clock, frame number, seed,
 * every buffer scaled to e's size). old is left as it was; destroy it afterwards. */
int  se_inherit(struct se_engine *e, const struct se_engine *old);
/* The image pass's size from the next se_record on (outputs set with .dynamic only);
 * clamped to 16 .. the internal size. */
void se_set_render_size(struct se_engine *e, uint32_t width, uint32_t height);
const struct pshd_header *se_header(const struct se_engine *e);
/* Engine v4: the music texture (PSHD_ASSET_AUDIO, Shadertoy's "music" / "mic" input).
 * se_uses_audio: some pass reads it (so the platform need only read audio then).
 * se_set_audio: this frame's bytes, between se_begin_frame and se_record: fft = 512
 * spectrum bytes, wave = 512 waveform bytes (128 = silence), NULL = silence;
 * channel_time_s = iChannelTime of the audio input (the track position; < 0 = iTime);
 * sample_rate = iSampleRate (0 keeps it). Without a call the texture stays as it was
 * (black at the start). */
#define SE_AUDIO_BINS 512
int  se_uses_audio(const struct se_engine *e);
void se_set_audio(struct se_engine *e, const uint8_t *fft, const uint8_t *wave, double channel_time_s, float sample_rate);
void se_destroy(struct se_engine *e);

#endif
