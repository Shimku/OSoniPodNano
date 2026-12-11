# sfgl: Sailfish on the GPU

Sailfish OS draws with Qt Quick, which needs OpenGL ES 2.0: shaders. On the
nano that has been Mesa's softpipe, on the CPU, at about a frame a second.
The nano's GPU, a PowerVR MBX Lite, has no shaders: it is an OpenGL ES 1.1
chip with texture combiners. sfgl is EGL and OpenGL ES 2.0 for lipstick
(Sailfish's home screen and compositor) and the apps on that GPU, through `/dev/mbx`
(kernel/arch/arm/mach-nano7/mbx.c). iOSOniPodNano's `n31_gles2_mbx.c` does
the same for iOS 4.3 to 10's QuartzCore.

It is opt-in: an empty file `Sailfish/gpu` on the iPod (`sfos-gpu.sh on`).
Stage 1 (android/rootfs/init) then copies `libGLESv2.so.2` and
`libEGL.so.1` (`/usr/share/sailfish/` in linux.bin) into the RAM layer at
`/usr/lib/nano-gpu` and adds to `/etc/nano-sfreal.conf` (which Sailfish's
`/init` reads first) `LD_LIBRARY_PATH=/usr/lib/nano-gpu` for everything it
starts, and a `lipstick` shell function. Programs that draw with GL
(lipstick and the apps) get sfgl instead of Mesa; sfgl takes the variable
out again for what they start. If sfgl finds no working GPU, it starts its
program again without itself (Mesa). If the GPU fails 20 frames in a row,
the program ends with 77; for lipstick the function starts it again
without sfgl.

lipstick (Qt's eglfs: the default display) draws on the panel. An app (Qt's
Wayland client: its wl_display) draws into GPU memory of its window's size;
`wl.c` copies the frame into a shared-memory buffer and hands it to lipstick
(attach, damage, commit, waiting for the last frame's callback), as Mesa's
software path does. libwayland-client is the app's own, looked up with
dlsym.

How a frame is drawn:

- `prog.c` knows the shaders Sailfish's home screen and apps compile
  (`shaders.inc`: hashes of their source; the inventory came from Mesa's
  `MESA_GLSL=dump`, the apps' from Qt Quick's and Silica's own files):
  Qt's vertex colour, texture, distance-field and native text and smooth
  colour materials, eglfs's blit, Silica's glass (also an app window's
  wallpaper) and glow items. A shader it does
  not know is judged by what it uses and logged once.
- `draw.c` runs each vertex shader on the CPU (the same maths, in C), clips
  (near plane, viewport, scissor) and sends triangles in pixel coordinates
  with depth (Qt's batch renderer draws opaque things front to back). Each
  fragment shader becomes one or more GPU draws with the right texture
  combiner and blending: texture x opacity is a combiner; text (native
  and distance-field) a coverage texture made on the CPU as premultiplied
  white, times the colour with the iPod driver's own MODULATE (for
  distance fields one coverage copy per text size in use, so a large clock
  is as sharp as small text); the glass shaders several
  passes that use the frame's alpha channel (the panel does not show it),
  Silica's glow (a pattern from gl_FragCoord) its shader's maths per pixel
  over the item's box only, drawn as a texture (kept while the item stays
  the same), Silica's opacity ramp (fading text) the texture times a level
  in the vertices' colours, the triangles cut where the level reaches its
  bounds. Textures are padded with their edge texels, as GL_CLAMP_TO_EDGE
  reads past 1.0.
- `gl.c` keeps textures (twiddled copies in GPU memory; a CPU copy only
  for alpha textures and small ones, kept through copies from an FBO),
  buffers, programs, framebuffer objects (drawn into GPU memory, their
  texture re-made from it), state. When Qt grows a glyph cache it draws
  the old one into an FBO and copies that into the new one: that copy is
  made from the old texture's CPU copy (Qt's caches are wider than the
  screen, the largest FBO the GPU draws here).
- `mbx.c` builds the tile accelerator's words (as android/gpu/mbxs.c) and
  sends one scene per target: the panel at eglSwapBuffers, an FBO when
  another target is bound. GPU memory a scene may still read is freed
  after the scene.

NanoEmu (9 Dec), the home screen moved for a minute: 694 frames with sfgl
(median 29 ms, of which 2 ms on the CPU; the rest is NanoEmu drawing the
GPU's part on its own CPU), 139 with softpipe (median 241 ms, 236 of them
drawing). The screens match softpipe's.

Not there: stencil (the MBX here has none: clips are rectangles),
glReadPixels from the window, mipmaps (level 0 only).

The chip and NanoEmu differ in one known way: a texture combiner source
"C" (the previous stage) is the vertex colour on the first stage in
NanoEmu but not on the chip, where text drawn as C x texture alpha came
out black (kit-20, 9 Dec). sfgl uses no C; `NANO7_MBXR_C0=0` (a test
option in our NanoEmu build) makes NanoEmu's black too, and the kit-20
build then shows the same black text there.

Finding a drawing fault: `export SFGL_TRACE=1` in `Sailfish/sfreal.conf`
writes every draw of each frame (shader kinds, blending, depth, texture,
box) to `/tmp/sfgl-trace-PID-WxH.txt` (512 KB a window); the tile test's
`--trace` prints an app's.

Build: `SFOS_SYSROOT=DIR sh build.sh OUT_DIR` (sailfish-real/jcc: clang and
lld against Jolla's glibc); `make os-tiles SFOS_SYSROOT=DIR` builds it
into linux.bin. `sh ../tests/sfgl_host_test.sh` runs it on the build
machine against a fake `/dev/mbx` (Qt's calls, the scene words checked).
