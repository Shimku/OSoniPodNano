# Sound

- `nanosnd.h`: the smallest ALSA client the nano's sound card needs (16-bit stereo on
  `/dev/snd/pcmC0D0p`, the headphone volume and mute switch), straight on the kernel's
  ioctls. Android's sound bridge (`android/tile/eacpipe.c`) and Bluetooth (`bt/btpcm.c`)
  play through it.
- `play` (`play.c`, `decode.c`, `mp4.c`): plays a WAV, MP3 or AAC file through the headphones.
- `music` (`music.c`, `itdb.c`): plays the songs already on the iPod from its own iTunes
  database, read-only.

`play` and `music` are in the older full bundle (`make`), not in the release's `linux.bin`.
