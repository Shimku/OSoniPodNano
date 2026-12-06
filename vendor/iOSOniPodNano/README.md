# From iOSOniPodNano

Unchanged copies from nfzerox's [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano),
MIT licence (`LICENSE` here):

- `n31_touch_transport.c`, `IOS7LeoTouchTransport.h`
  (`xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/`): the touch
  controller over SPI. The build copies them into the kernel's
  `arch/arm/mach-nano7/` next to `touch.c`, which calls them.
- `xboot/pack_bundle.py`, `xboot/stub.S` (`n31/xboot/`): the bundle format
  and start stub that the iPod's loader (NanoApps' iOS app and our tiles)
  understands. `pack_linux.py` wraps the kernel in it.
