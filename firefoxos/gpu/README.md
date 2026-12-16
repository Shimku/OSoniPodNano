# Firefox OS on the GPU

Firefox OS 1.0 (Gecko 18) puts its screen together from layers with OpenGL
ES 2.0 when it can, and in software when it cannot. The nano's GPU, a
PowerVR MBX Lite, has no shaders, so this is sfgl (`sailfish-real/gpu`, the
Sailfish driver) built for Android 4.0, the Gonk base under Firefox OS, with
its own EGL (`egl.c`). Gecko's few layer shaders are recognised by their
source, as Qt's are for Sailfish.

It is the same switch as Android's: an empty file `Android/gpu` on the iPod.
The image (`firefoxos/fxbuild.sh`) carries the driver as
`/system/lib/egl/libGLES_fxgl.so`; stage 1 (`android/rootfs/init`) puts it in
place of Android's software GL, in the RAM layer over the image, when the
switch is on and the kernel has `/dev/mbx`. Without it Gecko finds no OpenGL
ES 2.0 and draws in software, as before. If the GPU fails 20 frames in a row,
b2g ends, init starts it again, and it draws in software until the iPod
restarts.

How Gecko uses it:

- one window surface, the panel: Gecko's window is Android's framebuffer
  window, whose buffers are never drawn into. At `eglSwapBuffers` the GPU
  draws the frame on the panel, the same way it does for Sailfish;
- layers put together on b2g's main thread (`layers.offmainthreadcomposition`
  off): a compositor thread would keep a second copy of every layer;
- Gecko's pictures are cairo's B, G, R, A in memory, handed over as
  `GL_RGBA` and swapped back in Gecko's BGRA shaders. The MBX cannot swap
  channels, so they are kept as they are (the GPU's own order) and those
  shaders drawn as plain ones (`SF_GECKO` in `gl.c`);
- `eglCreateImageKHR` is there and always fails. Android 4.0's EGL lists only
  the extensions its driver lists, and Gecko on Gonk calls it for every
  layer's picture whether it found it or not (without it b2g ended at its
  first frame, calling a null pointer). When it fails, Gecko uploads with
  `glTexImage2D`;
- an intermediate surface larger than the screen (a layer zooming as an app
  opens, 480 x 864) is drawn smaller, to fit the GPU's 240 x 432 targets: its
  texture keeps its size to GL and is only softer while the zoom lasts.

Not drawn yet: layer masks (rounded clips are drawn unclipped), video (YCbCr),
component-alpha text.

b2g runs with Gecko's own allocator for every library in it
(`LD_PRELOAD=/system/b2g/libmozglue.so`, as Mozilla's b2g.sh does), or Android's
libraries free what Gecko allocated and bionic aborts.

Build: `sh build.sh OUT_DIR` (clang and lld, no NDK: stand-ins for bionic's
libc and liblog with their sonames; `bionic.h` declares what sfgl uses).
`sh host_test.sh b2g-18.0.en-US.eabi-arm.tar.gz` runs it on the build
machine against sfgl's fake `/dev/mbx`, with Gecko's shaders taken from the
engine's `libxul.so` (none of Gecko's text is kept here). A FX_DEBUG image
also logs where b2g crashed (`FXGL_SEGV`).

NanoEmu (12 Dec): the lock screen, home screen, its second page, Settings and
Browser drawn by the GPU look the same as in software.
