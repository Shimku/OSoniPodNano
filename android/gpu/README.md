# n7gl: SurfaceFlinger on the GPU

Android 4.0 to 4.4 draw their screen with SurfaceFlinger, which puts the
windows together with OpenGL ES 1.x. On the nano that has been Android's
own software GL (libagl), on the CPU. n7gl is EGL and OpenGL ES 1.1 for
SurfaceFlinger on the nano's GPU, a PowerVR MBX Lite, through `/dev/mbx`
(kernel/arch/arm/mach-nano7/mbx.c).

It is opt-in: an empty file `Android/gpu` on the iPod. Android's stage 1
(android/rootfs/init) then, in the RAM layer over the image (the image is
not changed):

- copies the software GL the EGL loader would load (`libGLES_android.so`,
  on 4.4 `libGLES_swagl.so`) to `/system/lib/egl/n7agl.so`;
- puts n7gl (`/usr/share/android/libGLES_n7.so` in linux.bin) under that name;
- gives `/dev/mbx` to SurfaceFlinger's user and group.

n7gl exports the same functions as libagl (`names.txt`, plus `glTexEnvi`),
each a stub (`forward.S`, made by `gen.py`) that jumps through a table
filled at the first call:

- in SurfaceFlinger, when the GPU answers: n7gl's own `egl.c` and `gl.c`;
- in every other process (or with no GPU): libagl, so apps, the boot
  animation and everything else draw exactly as before.

How a frame is drawn: SurfaceFlinger draws each window as a textured quad.
When it takes a window's new buffer (an EGLImage), n7gl copies it into
GPU memory in the GPU's twiddled order (`mbxs.c`; the CPU's only big job).
Vertices are transformed and clipped in `gl.c` and sent as triangles in
pixel coordinates. At `eglSwapBuffers` the GPU draws the whole frame into
Android's RGB565 frame buffer (the one fb565_lite already copies to the
panel), so the way to the screen is the same as with software GL. Frames
are drawn whole every time (no preserved buffers, no swap rectangle).

If the GPU fails (the kernel counts each frame it could not draw): after
20 such frames in a row n7gl ends SurfaceFlinger, init starts it again
(and the rest of Android with it), and a SurfaceFlinger that starts once
the kernel has counted 20 uses software GL, until the iPod restarts. The
log says so (`I/n7gl`, also in the kernel log).

Not there, as in libagl: framebuffer objects (so no screenshots from
SurfaceFlinger), OpenGL ES 2.0, fence sync. Not drawn: video buffers
(YUV), shown black.

## Games (app mode)

An app named in the iPod's `Android/gpu-apps` (one package a line; an
empty file names none), or Angry Birds (`com.rovio.angrybirds`) when there
is no such file, gets n7gl too, on 2.3 and on 4.0 to 5.0: stage 1 writes
the list to `/system/etc/n7gl-apps.txt` and opens `/dev/mbx` to apps. On
2.3 n7gl is there for those apps only (its SurfaceFlinger, in
system_server, keeps libagl through n7gl). In that process (`main.c`, by
its name; a child of zygote chooses again, as 4.4's zygote loads GL before
it forks):

- EGL has each config twice, without depth and with 16 bits of it, and
  they say they render OpenGL ES 2.0 too, as does a context asked for as
  2.0 (Angry Birds' port asks for 2.0 and an exact 5-6-5, depth 0 config,
  and draws with 1.x, which this one driver serves in both of Android's
  tables);
- its window is the app's own: at `eglSwapBuffers` the GPU draws the frame
  into GPU memory of the window's size and format (RGB565 or ARGB8888),
  in strips of at most 240 x 432 (the GPU's targets here) when larger (an
  old app scaled up: 576 x 320 on 4.x, 480 x 320 on 2.3), which is then
  copied into the buffer the window gives (dequeue, gralloc lock, queue);
  the frames a second go to the log every 10 s, with the GPU memory the
  app holds (its textures and that frame);
- colours are interpolated across triangles, a draw may have any number of
  vertices, buffer objects, and `GL_OES_draw_texture` (named in the
  extensions); GL's 4-4-4-4 textures stay 16-bit (ARGB4444), and a
  texture over 512 x 512 (or one there is no GPU memory for) is kept at
  half size: GPU memory is RAM that cannot be swapped out. On such a
  texture a sprite's edges (a triangle whose texture coordinates are a
  rectangle's corners) take in only the texels its full-size picture's
  own filtering reaches (its sheet's one-texel border, a copy of its
  edge): an edge on an even texel is moved in by one full-size texel.
  Before, Angry Birds' sky showed a grey line wherever two of its tiles
  met (the border averaged with what lies beyond it);
- one texture is drawn: a second texture unit (`glActiveTexture`,
  `glClientActiveTexture`) keeps its own state, which is not drawn but
  no longer changes the first unit's (Angry Birds draws a level's ground
  with two; with both on one unit its ground and birds were white from
  level 1-2 on).

A call n7gl does not have is named in the log once, then ignored. Not there
yet in app mode: depth testing, alpha testing, lighting, fog, points and
lines, framebuffer objects, compressed textures; texture modes other than
modulate, replace and SurfaceFlinger's combine.

NanoEmu (9 Dec), Angry Birds' port (an APK of one's own: it is in no kit): on
2.3 it starts, its menus and level 1 are drawn, 11 to 16 frames a second
(10 Dec: level 1 won, then level 1-2 drawn whole, ground and birds too:
`tests/android_tile_emu.py 2.3 ... --ipod-file gpu --rotation com.rovio.angrybirds
--app-taps "gap:15;120,216;153,62;120,216;55,315;gap:12;drag:112,150,90,95;gap:20;10,420;41,290;10,420"`,
play, level 1, its story, its tutorial, one flat shot, then next level);
with libagl it does not start (its config chooser finds no config). On 4.2
and 4.4 Android's low-memory killer ends it while it loads (64 MB).
