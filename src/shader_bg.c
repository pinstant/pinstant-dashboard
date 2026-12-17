/* Draw the installed shader into a texture sampled directly by pgl.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define VK_NO_PROTOTYPES
#include <pinstant/pin.h>
#include <pinstant/pin_shell.h>
#include <pinstant/pin_audio_viz.h>
#include <pgl/pgl_vk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "shader/se_core.h"
#include "shader/idle_motion.h"
#include "shader_bg.h"

#define VK_FUNCS(X) \
    X(CreateDevice) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(GetDeviceQueue) X(CreateImageView) X(CreateCommandPool) X(AllocateCommandBuffers) \
    X(CreateFence) X(ResetFences) X(ResetCommandBuffer) X(BeginCommandBuffer) X(EndCommandBuffer) \
    X(QueueSubmit) X(DeviceWaitIdle) X(DestroyFence) X(DestroyCommandPool) X(DestroyImageView) \
    X(DestroyDevice) X(DestroyInstance) X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) \
    X(BindImageMemory) X(AllocateMemory) X(FreeMemory) X(GetPhysicalDeviceMemoryProperties)
#define X(name) static PFN_vk##name vk##name;
VK_FUNCS(X)
#undef X
#define TRY(call) do { VkResult r = (call); if (r) { pin_log("wallpaper: %s returned %d", #call, r); return -1; } } while (0)

static struct {
    struct se_engine *engine;
    VkInstance instance;
    VkDevice device;
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkQueue queue;
    VkFence fence;
    VkImage image;
    VkImageView view;
    VkDeviceMemory memory;
    uint32_t w, h, width, frames;
    uint64_t last, work;
    int nearest, dynamic;
} bg;

static void drop(void)
{
    VkDevice d = bg.device;
    if (d) {
        vkDeviceWaitIdle(d);
        if (bg.engine) se_destroy(bg.engine);
        if (bg.pool) vkDestroyCommandPool(d, bg.pool, NULL);
        if (bg.fence) vkDestroyFence(d, bg.fence, NULL);
        if (bg.view) vkDestroyImageView(d, bg.view, NULL);
        if (bg.image) vkDestroyImage(d, bg.image, NULL);
        if (bg.memory) vkFreeMemory(d, bg.memory, NULL);
        vkDestroyDevice(d, NULL);
    }
    if (bg.instance && vkDestroyInstance) vkDestroyInstance(bg.instance, NULL);
    memset(&bg, 0, sizeof bg);
}

static void *load_asset(void *ctx, const char *name, size_t *len)
{
    char path[152];
    snprintf(path, sizeof path, "pinstant/games/org.pinstant.engine.shader/assets/%s.pstx", name);
    return pin_shell_file_read(PIN_ROOT_CARD, path, len);
}
static void log_line(void *ctx, const char *line) { pin_log("wallpaper: %s", line); }

static int create(const struct pshd_header *hd, size_t len)
{
    if (len < sizeof *hd || hd->magic != PSHD_MAGIC || hd->version != PSHD_VERSION ||
        !hd->width || !hd->height || hd->width > 4096 || hd->height > 4096) return -1;
    PFN_vkCreateInstance make = (PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL, "vkCreateInstance");
    if (!make) return -1;
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "Dashboard wallpaper",
                             .apiVersion = VK_API_VERSION_1_1};
    VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
    TRY(make(&ici, NULL, &bg.instance));
#define X(name) vk##name = (PFN_vk##name)vkGetInstanceProcAddr(bg.instance, "vk" #name); if (!vk##name) return -1;
    VK_FUNCS(X)
#undef X
    VkPhysicalDevice gpu;
    uint32_t n = 1;
    VkResult found = vkEnumeratePhysicalDevices(bg.instance, &n, &gpu);
    if ((found != VK_SUCCESS && found != VK_INCOMPLETE) || !n) return -1;
    VkQueueFamilyProperties families[8];
    n = 8;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, families);
    uint32_t family = 0;
    while (family < n && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    if (family == n) return -1;
    float priority = 1;
    VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family,
                                    .queueCount = 1, .pQueuePriorities = &priority};
    VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci};
    TRY(vkCreateDevice(gpu, &dci, NULL, &bg.device));
    VkDevice d = bg.device;
    vkGetDeviceQueue(d, family, 0, &bg.queue);
    VkCommandPoolCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = family};
    TRY(vkCreateCommandPool(d, &pci, NULL, &bg.pool));
    VkCommandBufferAllocateInfo cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = bg.pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    TRY(vkAllocateCommandBuffers(d, &cai, &bg.cmd));
    VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    TRY(vkCreateFence(d, &fci, NULL, &bg.fence));

    /* Only frame-sized buffers require a fixed viewport. */
    int buffers = pshd_frame_buffers(hd, len);
    if (buffers < 0) return -1;
    bg.dynamic = !buffers;
    bg.nearest = hd->upscale == PSHD_UPSCALE_NEAREST;
    unsigned cap = bg.dynamic ? 960 : 384;
    bg.w = hd->width > cap ? cap : hd->width;
    bg.h = (bg.w * hd->height + hd->width / 2) / hd->width;
    if (bg.w < 32 || bg.h < 16 || bg.h > 720) return -1;
    bg.width = bg.dynamic && bg.w > 320 ? 320 : bg.w;
    const VkFormat fmt = VK_FORMAT_R8G8B8A8_UNORM;
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
        .format = fmt, .extent = {bg.w, bg.h, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    TRY(vkCreateImage(d, &ci, NULL, &bg.image));
    VkPhysicalDeviceMemoryProperties mp;
    VkMemoryRequirements req;
    vkGetPhysicalDeviceMemoryProperties(gpu, &mp);
    vkGetImageMemoryRequirements(d, bg.image, &req);
    uint32_t t = 0;
    while (t < mp.memoryTypeCount && (!(req.memoryTypeBits & (1u << t)) ||
           !(mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))) ++t;
    if (t == mp.memoryTypeCount) return -1;
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size, .memoryTypeIndex = t};
    TRY(vkAllocateMemory(d, &ai, NULL, &bg.memory));
    TRY(vkBindImageMemory(d, bg.image, bg.memory, 0));
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = bg.image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    TRY(vkCreateImageView(d, &vi, NULL, &bg.view));
    struct se_platform p = {.instance = bg.instance, .gpu = gpu, .device = d, .queue_family = family,
        .get_proc = vkGetInstanceProcAddr, .load_asset = load_asset, .log = log_line};
    if (se_create(&bg.engine, &p, hd, len, bg.w, bg.h)) return -1;
    struct se_output out = {.count = 1, .width = bg.w, .height = bg.h, .format = fmt,
        .image = {bg.image}, .view = {bg.view}, .final_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .dynamic = bg.dynamic};
    return se_set_output(bg.engine, &out);
}

static void music(void)
{
    if (!se_uses_audio(bg.engine)) return;
    struct pin_audio_viz v = {.size = sizeof v};
    int idle = pin_audio_viz_read(&v) || (v.media_state != PIN_MEDIA_PLAYING &&
               (v.flags & (PIN_AUDIO_VIZ_SILENT | PIN_AUDIO_VIZ_STALE)));
    if (idle) se_idle_motion(v.fft, v.wave, pin_time_us());
    se_set_audio(bg.engine, v.fft, v.wave, idle ? -1 : (double)v.position_ms * 1e-3, (float)v.rate);
}

int shader_bg_frame(const char *id, unsigned texture, float *u, float *v)
{
    if (!id) { drop(); return 0; }
    if (!bg.engine) {
        char path[128];
        size_t n = 0;
        snprintf(path, sizeof path, "pinstant/games/%s/shader/shader.pshd", id);
        void *bytes = pin_shell_file_read(PIN_ROOT_CARD, path, &n);
        if (!bytes) { pin_log("wallpaper: no shader bundle for %s", id); return -1; }
        int rc = create(bytes, n);
        free(bytes);
        if (rc) { pin_log("wallpaper: setup failed for %s", id); return -1; }
        pin_log("wallpaper: %s target %ux%u", id, bg.w, bg.h);
    }
    uint64_t start = pin_time_us();
    double dt = bg.last ? (double)(start - bg.last) * 1e-6 : 1.0 / 60;
    bg.last = start;
    int64_t us = 0;
    pin_utc(&us);
    time_t seconds = (time_t)(us / 1000000);
    struct tm utc = {0};
    gmtime_r(&seconds, &utc);
    float date[4] = {(float)(utc.tm_year + 1900), (float)utc.tm_mon, (float)utc.tm_mday,
                     (float)(us % 86400000000LL) * 1e-6f};
    se_begin_frame(bg.engine, dt > 0.1 ? 0.1 : dt, date);
    if (bg.dynamic) se_set_render_size(bg.engine, bg.width, (bg.width * bg.h + bg.w / 2) / bg.w);
    music();
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                  .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    TRY(vkResetCommandBuffer(bg.cmd, 0));
    TRY(vkBeginCommandBuffer(bg.cmd, &bi));
    if (se_record(bg.engine, bg.cmd, 0)) return -1;
    TRY(vkEndCommandBuffer(bg.cmd));
    TRY(vkResetFences(bg.device, 1, &bg.fence));
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &bg.cmd};
    TRY(vkQueueSubmit(bg.queue, 1, &submit, bg.fence));
    if (pgl_vk_texture(texture, bg.device, bg.fence, bg.memory, bg.w, bg.h, bg.nearest)) {
        pin_log("wallpaper: texture import failed"); return -1;
    }
    se_end_frame(bg.engine);
    struct se_stats st;
    se_get_stats(bg.engine, &st);
    *u = (float)st.render_w / bg.w;
    *v = (float)st.render_h / bg.h;
    bg.work += pin_time_us() - start;
    if (++bg.frames == 16) {
        float avg = (float)bg.work / bg.frames;
        if (st.frame <= 16 || !(st.frame % 600))
            pin_log("wallpaper: frame %u %ux%u, %u us", st.frame, st.render_w, st.render_h, (unsigned)avg);
        if (bg.dynamic && bg.w > 128 && (avg < 3000 || avg > 5000)) {
            float factor = sqrtf(4000.0f / (avg + 1));
            factor = factor < .70f ? .70f : factor > 1.2f ? 1.2f : factor;
            unsigned width = ((unsigned)(bg.width * factor) + 8) & ~15u;
            bg.width = width < 128 ? 128 : width > bg.w ? bg.w : width;
        }
        bg.frames = 0; bg.work = 0;
    }
    return 0;
}
