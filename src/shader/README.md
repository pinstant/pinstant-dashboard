# Dashboard shader wallpaper helpers

The shader engine itself (pass logic, SPIR-V, Vulkan) is not part of the dashboard any more:
the host runs shader packages for every cart through pgl (`pgl/pgl_shader.h`, the SDK's
`host/shaderpkg`). `idle_motion.h` (MIT, from pinstant-shader-engine) makes the stand-in audio
input when nothing is playing.
