# The game's sound, films, disc and saves

What the port learned about the game's files, and which rules the code depends on. All of it needs your own disc. The game's numbers and addresses are
in the sources.

## The disc

The disc is an ISO 9660 image. It holds four CVM archives and `ZZZZZ.BIN`. Each of them is an ISO 9660 volume of its own that starts 0x1800 bytes in.

| Archive | Holds |
|---|---|
| `DATA.CVM` | Most of the game: fields, events, voices, sound effects, films |
| `BTL.CVM` | Fights |
| `BGM.CVM` | Music |
| `ENV.CVM` | Ambient sound |

`src/platform/files` serves all reads.

- A name is searched in DATA, BTL, BGM, ENV, ZZZZZ and then the root of the disc. A name that starts with an archive's label is searched there only.
- Names are compared in capitals, without `;1` and without a device prefix such as `cdrom0:`.
- Loose files win over the disc: first those of `P4PC_OVERRIDE_DIR`, then those of the mods folder.
- The disc image is larger than 4 GB. Every offset is 64 bits wide. One branch of the game's own code cuts it to 32 bits. It is live code and must stay.
- Writes are refused.

### When a read is done

The PS2 drive took time, and the game relies on it.

- A read can fill the buffer at once, but it must stay "busy" until the next frame, after the vertical blank. This holds for data that is already in memory too.
  A read that ends in the same update runs ahead of the calendar and loads the wrong weather.
- Only the lowest layer decides when a read is done. The layers above copy its state when their own server runs. A status call only looks, and never moves work on.
- A loop of the game that waits for a file must let the other threads run. `p4pc_poll_devices()` does that.
- Closing a file cancels its pending completion before its memory is freed.

CVFS and ADXF number their states differently:

| State | CVFS | ADXF |
|---|---|---|
| Idle, prepared | 0 | 1 |
| Reading | 2 | 2 |
| Complete | 1 | 3 |
| Error | 3 | 4 |

`VOL:NAME` is looked up in the directory that the game last chose on that volume. A directory given with one open counts for that open only. Voice archives
always use the `\SOUND\` directory. Do not search all directories for a name: some names occur more than once.

An AFS archive holds many voices without names. The game keeps the pointer to an archive's name, so the name must be in guest memory.

### On the Vita

Reads go through the disc thread (`io_worker.h`), because a read from the memory card can take several frames. The game thread must not wait for one
during play.

## Sound

All sound goes through one mixer (`p4snd_mixer.c`) at 48 kHz, stereo. Two producers feed it:

- CRI's ADX plays the music, the voices and the ambience as streams.
- The sound driver of the PS2's second processor (IOP) plays the effects as short samples.

The device's own thread only mixes. Under `P4PC_TURBO` there is no device: the game thread mixes one frame of sound for each vertical blank, not for each flip.
A fight runs at two vertical blanks for each update, so a voice would last twice as long otherwise.

### ADX streams

`src/cri` holds CRI's code. The port replaces only the part that sent samples to the PS2's sound chip (`axrna.c`).

- The game asks that part how many samples are left to play. Fights wait for the end of a voice, so the answer decides when they go on.
- On the PS2 the answer moved in blocks of 512 output samples, on a clock that runs from the start of the machine. `axrna.c` keeps that clock. Do not
  answer with the mixer's own position.
- Sofdec's and CRI's servers run once for each update of the game. In a fight this is every second vertical blank.
- A voice ends in two steps. When the decoder is done, the server adds silence until the last real sample was heard. Only then is the voice "ended".
- The decompilation has the names of the getters for channels and for bits the wrong way round. `config/native_names.txt` binds them by what they do.
  A mix-up makes the server walk past the end of a stream's list.
- Getters that return 8 or 16 bits must be declared so. Through a 32-bit prototype the upper half holds an old value.
- The end-of-fight voices are AHX: an ADX header around MPEG layer II frames. `ahx.c` decodes them.
- The game never uses the AIX player and its Pro Logic II encoder.

### Sound effects

The effects are banks in `SOUND/SPU` of DATA and in the fight archives:

| File | Holds |
|---|---|
| `.bd` | The samples, as VAG: blocks of 16 bytes for 28 samples, with flags for loop and end |
| `.hd` | For each tone its sample, volume, pan, pitch, envelope and routing |
| `.sq` | Short sequences at 1,000 ticks a second: note on, note off, pitch ramp, end |

- Some sequence slots of Persona 3 are empty (offset 0xffffffff). They are skipped and not played.
- One byte of a tone sends it to the left and right output and to the reverb. Many tones use the reverb, many do not.
- A tone's pitch is in semitones and 1/128 semitones, on top of its sample rate. A pitch ramp adds to it and stays.
- The PS2 smooths each sample with a 4-point filter when it changes the rate. The mixer does the same for effects. Streams are blended in a straight line.
- A sample is decoded just before it is heard. The whole of it at once cost a frame on the Vita.

The game talks to the driver with packets of 64 bytes, command 0x90f0: a module number, a sub-command and arguments. `sdr.c` answers them.

| Module | Work |
|---|---|
| 0 | Volume, mute, reverb, copying samples to the sound chip |
| 1 | Banks: load `.hd` and `.bd`, make an instrument |
| 4 | Sequences: load `.sq`, make a player, play, release, stop |

A result below 0 is an error. The game tests for this, so the values matter. They are in `sdr.h`. A command that the game never uses is
refused and logged once. The disc has no MIDI music and no music banks, so there is no code for them.

### Reverb

The reverb is written from the public description of the PlayStation's sound chip. The game sets it once, to "hall". The settings of the hall are in
`LIB31/LIBSD.IRX` on the disc. The port reads them there and checks the file by its hash. With another file the game plays without reverb, and the log says so.

### To test sound

Nothing needs to be audible. `SDL_AUDIODRIVER=dummy` is enough.

| Variable | What it does |
|---|---|
| `P4PC_AUDIO_DUMP=x.wav` | Writes all that the mixer makes |
| `P4PC_AUDIO_HASH=file` | Writes only the SHA-256 of the same samples |
| `P4PC_AUDIO_FLIPS=a-b` | Limits both to these flips |
| `P4PC_SOUND_LOG=1` | Logs each file, each voice and each command |
| `P4PC_AUDIO_METER=1` | Logs the level of music, effects, voices and films each second |

With sound on, a dialogue waits for its voice. A script that was timed without sound needs other times.

## Films

The films are `.SFD` files: an MPEG video of 640x448 at 29.97 pictures a second, and an ADX sound track. `src/movie` replaces CRI's player. The game's own
film task still starts, skips and ends each film.

- The sound is the clock. The player shows the picture that is due by the samples that were heard. When it is late it drops pictures, unless the game forbids it.
- Without sound the clock is real time, or under `P4PC_TURBO` a fixed step for each request. `P4PC_MOVIE_CLOCK=tick` forces the fixed step, for tests that must repeat.
- The first picture comes after 20 requests, as on the PS2.
- When the sound ends before the picture, the clock goes on from there.
- A film that ends keeps its voice until the last samples were heard.
- A picture that is not drawn is not converted.
- A texture is padded to a power of two, so a film uses 640 of 1024 by 448 of 512 texels. The game's coordinates count on this.
- Films stay 4:3 on the wide screen. Black bars that are part of a film stay too.

### On the Vita

- A thread of its own decodes, at most 8 pictures ahead (`P4PC_MOVIE_THREAD`). The pictures and their order stay the same.
- The file is read 1 MiB ahead on the disc thread. Reading it on the game thread cost a picture or two every 0.4 seconds.
- The GPU turns YUV into RGB: the picture goes to it as three planes, in one of three textures.
- FFmpeg is a build of our own (`tools/p3vita/build-ffmpeg.sh`), with its NEON code. A patch makes the NEON code give the same pixels as the ARMv6 code.
- `P4PC_MOVIE_SKIP=1` ends each film at once. `P4PC_MOVIE_LOG=1` logs which picture each flip shows.

## Saves

A memory card is a folder: `mc0` and `mc1` in the save folder. A save is `BASLUS-21621Save<N>/` with the game's data, `icon.sys` and the icon.
The data has the format of the PS2, and the game's own code makes and checks it. So saves can be copied to and from a PS2.

`src/platform/memcard/ps2_memcard.c` answers the calls of the PS2's card library.

- The work is done when the game asks. The result waits until the game fetches it, and it can fetch it once.
- While a result waits, a further call is refused as busy, before it changes any file or buffer.
- A card is always ready. The PS2's "card changed" error never comes.
- Errors are the library's own numbers, not those of the host. The game chooses its messages by them.
- A name that starts with `/` starts at the card, not at the host's root.
- A loaded game is applied when the title hands over to the field, not when "Load successful" appears.

### A save must survive a cut

A write never touches the last good file (`kept_save.c`):

1. The bytes go to `<file>.part`, and are flushed.
2. The file is renamed to `<file>.new`. From here on it is whole.
3. It takes the place of the old file.

When the card is opened, a `.part` is removed and a `.new` is put in place. On the Vita a rename removes the old file first, so for a moment only the `.new` exists.
Files of one save are replaced one after the other. The icons hold no progress, so an old icon beside new data does no harm.

To save over a file, the card needs room for both. A full card gives the library's error for it, and the game shows its own message.
`tools/p3vita/kept-save-test/run.sh` cuts the write at each step and byte. Run it after each change here.

`P4PC_MC_LOG=1` logs each call.
