# Orpheus: build on one host, run on another (rbuild.sh / rrun.sh)

The split is: **build p3pc on `<build-host>`** (8 cores, Ubuntu, podman), **run it on a run host**: `<picture-host>` (Fedora, podman, Radeon Vega iGPU, Mesa radeonsi) for a run
that needs pictures, `<shared-host>` (then `<build-host>`) for every other run ([Run hosts](#run-hosts-which-host-limits-and-why-it-is-the-same-game)), the disc image copied to each. Two commands, one each,
for any user on a Windows machine (Git Bash):

```sh
<remote>/rbuild.sh [--head] [--rev REV] [--clean] [--no-fetch] [--no-cache] [--host HOST | --any-host]   # sync the tree, build on <build-host> (or <shared-host>) through the host's compiler cache, fetch the binary -> <remote>/out/<home>/p3pc
<remote>/rrun.sh [-t SECS] [-n TAG] [--pictures|--no-pictures] [--wayland] [--software] [--save] [-e VAR=VAL]   # copy it to a run host (by need), run it, fetch log + screenshots + audio hash
```

(The same scripts are committed in `tools/p3/remote/` (with `rkey.sh`, which both source, `rrun-remote.sh` and `rrun-slot.sh`, which `rrun.sh` ships to the run host, `rbuild-remote.sh` and `rbuild-probe.sh`, which `rbuild.sh` ships to the build host, and `rsetup.sh`, which makes a host a run host); **run them from your own worktree**: the checkout is `$ORPHEUS_REPO`, else the git checkout of the
current directory (as `lbuild.sh`), else the one the script sits in, else `<repo>`. Everything that is yours follows from that checkout's key `<worktree name>-<6 hex of its path>`
(`lbuild.sh`'s key): `<home>` = `orpheus-<key>`, see [one home per checkout](#one-home-per-checkout-and-the-host-lock). Only the host aliases `<build-host>` and
`<picture-host>` of `~/.ssh/config` appear in them; `ssh -o BatchMode=yes` must work.)


## Configuration

These are the maintainers' tools for building and running the port on remote hosts. They are optional, and **they name no host and no local path of their own**: a
site's values come from the environment or from a shell file that the scripts source (`$ORPHEUS_HOSTS_CONF`, else `~/.config/orpheus/hosts.sh`; copy
`tools/p3/remote/hosts.example.sh` and edit it). Hosts are ssh aliases (`ssh -o BatchMode=yes HOST` must work) with podman; `rsetup.sh` prepares a run host, and the `p4pc-ci` image
is built from `ci/Dockerfile`. In this document the placeholders stand for those values:

| Placeholder | Meaning | Variable |
|---|---|---|
| `<build-host>` | the host `rbuild.sh` builds on | `ORPHEUS_BUILD_HOST` (and `ORPHEUS_BUILD_HOSTS` for `--any-host` and `matrix.py`) |
| `<shared-host>` | a no-GPU run (and build) host shared with another project: idle priorities, build homes under `~/orpheus/`, no job beside the other project's | `ORPHEUS_RUN_HOSTS`, `ORPHEUS_PREFIXED_HOSTS`, `ORPHEUS_BUSY_PGREP`, `ORPHEUS_BUSY_LOCKS`, `orpheus_host_cfg` |
| `<picture-host>` | the host with a GPU, for runs that need pictures | `ORPHEUS_PICTURE_HOST`, `ORPHEUS_FALLBACK_HOST` |
| `<work>` | the local work area | `ORPHEUS_WORK` (default `~/orpheus-work`): `remote/out` (fetched binaries), `orpheus-shots`, `orpheus-saves`, `orpheus-evidence`, `local/`, `toolchains/` |
| `<remote>`, `<local>`, `<shots>`, `<saves>`, `<evidence>` | the subdirectories of `<work>` that those names say | `ORPHEUS_REMOTE_OUT`, `ORPHEUS_LOCAL`, `ORPHEUS_SHOTS`, `ORPHEUS_SAVES`, `MATRIX_EVIDENCE` override each one |
| `<izanagi>`, `<p4-decomp>`, `<izanagi-rwclean>` | local checkouts of Izanagi, the Persona 4 decompilation and an Izanagi tree that has the rwclean pin | `IZ_LOCAL_GIT`, `P4_LOCAL_GIT`, `IZRWC_REPO` |
| `<izanagi-repos>`, `<izanagi-lanes>` | directories on a shared host that belong to the other project (bare repositories that `rbuild-remote.sh` may read; lock files its jobs hold) | `P4_GIT`, `IZ_GIT`; `ORPHEUS_BUSY_LOCKS` |

The busy gate: a host that another project uses refuses to begin a build or a game while that project's job runs there. `ORPHEUS_BUSY_PGREP` is a `pgrep -f` pattern (write
one letter in brackets, `[j]ob_runner`, so that it does not match the ssh command that carries it) and `ORPHEUS_BUSY_LOCKS` lists lock files (paths or globs; `$HOME` is the
host's) that the other project holds while a job runs; the scripts only test them (`flock -n` on a read-only open, released at once) and never create, write or remove them.
`orpheus_host_cfg HOST build|run` in the hosts file sets the per-host limits (slots, nice, memory, whether the gate applies). `matrix.py` and `prepush.sh` read the variables from
the environment: `. ~/.config/orpheus/hosts.sh` in the shell that runs them (the file only exports variables and defines that function).

## rbuild.sh

1. **Sync** (`osync.py`; Windows has no rsync): the working tree (tracked and untracked-but-not-ignored files, plus the `decomp` submodule's) or, with `--head`/`--rev`, the files of
   that commit (what `git archive` holds, read from the object database: other users' uncommitted edits stay out; use it when a result must be of a commit). Files are compared by SHA-1
   with the remote copy, only differing ones cross (gzip over ssh), remote-only ones are deleted, text goes out with LF line ends (`.gitattributes`), and extracted files get the
   current time, so ninja rebuilds exactly what changed. Destination: `~/<home>/src` on <build-host>. **The host lock is taken before this step** (below).
2. **Inputs** (once, re-done when the pin changes; `rbuild-remote.sh`): `~/orpheus/p4pin` = `git archive 18016afe` of the P4 decomp and `~/orpheus/izroot` = `git archive eedf6b8f` of
   Izanagi, both read-only out of Izanagi's existing bare repos on that host (`<izanagi-repos>/decomp.git`, `<izanagi-repos>/repo.git`); override with `P4_PIN_REV` / `IZANAGI_REV` (and `P4_GIT` / `IZ_GIT`).
   The commits are the ones the local WSL builds use (`<izanagi>`). The P3 decomp is the synced submodule. **The retail ELF is not needed to build** (`-DP4_RETAIL` is only a check of
   `config/retail_fnptr_words.txt`; the build says "P4_RETAIL unset"); if you ever want the check, put `SLUS_216.21` in `~/orpheus/` (never in a repo) and it is picked up.
3. **Build** in `localhost/p4pc-ci` (Debian trixie, clang 19.1.7, i386 SDL3/FFmpeg/Mesa; image id `39003e625786`, identical on both hosts): `podman run --name <home>-build --cpus=2`,
   `nice -n 15`, `ninja -j2 p3pc`, into `~/<home>/build` (mounted at `/orpheus/build` in the container, through the host's [compiler cache](#compiler-cache-2026-12-08)). One lock (`~/orpheus/.build.lock`, for the whole host) keeps two builds from running at once; `-j` is capped at 2.
4. **Fetch**: `<remote>/out/<home>/p3pc` (skipped when the sha256 is unchanged), `p3pc.info` (what it was built from: commit, "+ local changes", image), log `rbuild.log`. Exit code = the build's.

5. **More than one configuration.** `--build NAME` builds in `~/<home>/NAME` (binary `out/<home>/p3pc-NAME`, log `rbuild-NAME.log`) and `--cmake "ARGS"` adds cmake arguments each time
   (`--build clean --cmake "-DP3_RW_CLEAN=math"` next to `--build base --cmake "-DP3_RW_CLEAN=none"` gives the two binaries an A/B run needs; `rrun.sh --build NAME` runs the one it names).
6. **The Izanagi rwclean pin** (docs/p3/RWCLEAN.md): when the built tree has `config/rwclean_pin.txt`, `rbuild.sh` ships that commit's `src/rwclean`, `tools/rw_clean_bind.py` and `config/rw_clean.json`
   (a `git archive` from `IZRWC_REPO`, default `<izanagi-rwclean>`, until the commit is in the host's `<izanagi-repos>/repo.git`) to `~/orpheus/izrwc` and the build passes `-DP3_RWCLEAN_IZANAGI=/orpheus/izrwc`.
   Without it the library's math stays (a status line says so). Hosts that run an older copy of `rbuild-remote.sh` do not take the layer.
7. **Which host builds** (2026-12-06). `--host HOST` (or `ORPHEUS_BUILD_HOST`) names it, `<build-host>` by default. `--any-host` (or `--host auto`) takes the first host of `ORPHEUS_BUILD_HOSTS` (default
   `<build-host> <shared-host>`) whose `~/orpheus/.build.lock` is free **and has nobody queued**: `rbuild-probe.sh` is sent over ssh on stdin and answers `FREE`, `BUSY <why> [q=N]` or `NOSETUP <why>` per host; when every host is busy the script **takes a ticket on the host with the fewest
   waiters** (`rbuild.sh: no free build host of <build-host> <shared-host>; <build-host>: ...; <shared-host>: ...` then `rbuild.sh: queueing on <shared-host> (0 lane(s) waiting there)`; the old behaviour, rc 3 at once, is `ORPHEUS_QUEUE_WAIT_S=0`), so the retry loop of the same shape (`bash rbuild.sh --any-host ... || [ $? = 3 ]`, sleep) works unchanged. The log says
   which host took the build (`rbuild.sh: building on <shared-host> (first free of <build-host> <shared-host>); <build-host>: another Orpheus build holds ~/orpheus/.build.lock`) and the final line has `on <host>`. Everything else
   (the sync, the lock taken first, the fetch, `--build NAME`) is the same on either host; a checkout has a home on each host it has built on.
8. **<shared-host> as a build host** (a host shared with another project, "Run hosts" below; an earlier batch and an earlier batch built there by hand first). What `rbuild.sh` does for it, `host_cfg` in the script: (a) **only `~/orpheus` is written**: the checkout's home is
   `~/orpheus/orpheus-<key>` (`ORPHEUS_HOME_DIR` is prefixed with `orpheus/` there unless it already is), the build container is `orpheus-<key>-build`; (b) **the container store**: `rbuild-remote.sh` exports
   `CONTAINERS_STORAGE_CONF=$HOME/orpheus/storage.conf` when that file exists (<shared-host> was set up with `rsetup.sh --private-store`; without it podman looked in root's own store, found no `p4pc-ci` image and every call failed, the
   thing `rrun-remote.sh` already did); (c) **idle priority**: `nice -n 19` and `ionice -c3` inside the container (checked on the running `ninja`: `ionice -p` says `idle`, nice 19, the cgroup `cpu.max` is 200000 100000 = 2 CPUs; <build-host> keeps nice 15,
   `ORPHEUS_BUILD_NICE` overrides), `-j2` as everywhere; (d) **no build beside the other project's job** (the busy gate, `ORPHEUS_BUSY_PGREP` / `ORPHEUS_BUSY_LOCKS`): the rule `rrun-slot.sh` has for games, applied to the build before the sync and again once the lock is held: no process matching the pattern and no held lock file (`flock -n`, released at once, their files never written), else `rbuild.sh: <host>: another project's job is running (process matching ORPHEUS_BUSY_PGREP): nothing was synced` and rc 3. The test lives in `rbuild-probe.sh`, which comes in on **stdin** (`ssh HOST 'BUSY_GATE=1 GATE_ONLY=1 bash -s' < rbuild-probe.sh`), and the pattern is written with a bracketed letter (`[j]ob_runner`): an ssh command that carries the plain pattern is itself a process whose command line matches it (measured on a shared host: `ssh HOST 'pgrep -af "job_runner"'` prints the `bash -c pgrep ...` line, rc 0, with no job running), the bracketed one does not match itself (rc 1 over ssh, also inside `bash -c` and `sh -c`), and a script on stdin keeps the pattern off every command line anyway. Tested with a scratch lock file: held by a `flock` -> `BUSY another project's job holds <file>`, released -> `FREE`; a process whose command line matches -> `BUSY another project's job is running`; `BUSY_GATE=0` -> `FREE`; a job that matches neither is not matched.
9. **The inputs of the P4 library on a host without Izanagi's repos.** `rbuild-remote.sh` makes `<home>/p4pin` (`git archive 18016afe` of the P4 decomp) and `<home>/izroot` (`git archive eedf6b8f` of Izanagi) from, in this order: the host's bare repos
   (`<izanagi-repos>/decomp.git`, `<izanagi-repos>/repo.git`: <build-host>), **another home on the same host that has the same revision, as a hardlinked copy** (`cp -al`: <shared-host>, where the homes of an earlier batch / an earlier batch / ... hold them; no extra disk),
   else it says `rbuild-remote: need p4pin <rev>` and `rbuild.sh` **ships it from the local machine**: `git archive --format=tar.gz` of `P4_LOCAL_GIT` (default the Persona 4 decomp checkout under `<decomp-workspace>/`) or `IZ_LOCAL_GIT` (`<izanagi>`),
   cached as `out/ship/<name>-<rev>.tar.gz` (13 and 19 MB), extracted into `~/<home>/<name>` over ssh. `NEED_ONLY=1` makes `rbuild-remote.sh` only report the needs; `P4_PIN_REV` / `IZANAGI_REV` (also read by `rbuild.sh`, which passes them on) move the pins.
   Measured on <shared-host> for a new home: no bare repos -> `need p4pin` + `need izroot` -> shipped (13 MB + 19 MB tarballs), and with another home present: `p4pin at 18016afe: hardlinked copy of ~/orpheus/orpheus-o17/p4pin`, `izroot ...`, `inputs present`.

## Compiler cache (2026-12-08)

Every build of a commit used to compile all ~690 C units again in a fresh home (a Linux build 10 minutes on a loaded <build-host>, win64 11.5 minutes on <shared-host>; the matrix builds a commit and a control for three targets per run, and every new home or `--clean` pays it again). Now **each build host keeps one compiler cache,
`~/orpheus/ccache`** (inside Izanagi's 30 GB rule for `~/orpheus`; the cache is capped near 5 GB: `cc/` 1 GB, `gen/` 3.5 GB), mounted into every build container at `/ccache`, whichever home builds. A compile of the same sources, flags and compiler as an earlier build's, by **any home on that
host**, is not run again. Nothing to do: `rbuild.sh` (and so `matrix.py`) uses it; `rbuild.sh --no-cache` (or `RBUILD_NOCACHE=1`) builds without it.

| Part | What | Size |
| --- | --- | --- |
| `cc/` | **ccache 4.11.2** (the `p4pc-ci` image already has it: no derived image) as the compiler launcher of the CMake targets (`CMAKE_C_COMPILER_LAUNCHER`: `p3port`, `p3pc` and the other plain C targets, with the Linux clang and with the llvm-mingw wrappers of win32 and win64), and for the decomp mirror, the P4 RenderWare library and the rwclean layer, which compile through `tools/ee_float_cc.py` (it is the launcher there): with `P3W_CCACHE` set the launcher runs `ccache <clang> <args>` with `CCACHE_PREFIX` naming itself, so ccache hashes the real compiler, the arguments and the preprocessed unit (and `ee_float_cc.py`, `build_cache.py`, `gen_port.py`, `port64/gptr_rewrite.py` and `port64/printf_rewrite.py`, `CCACHE_EXTRAFILES`) and only on a miss runs the whole compile (printf rewrite, IR rewrite, optimised back end) once, as one entry. The x64 units, which `unit64.py` hands to the same launcher as preprocessed text, are cached the same way. | 20-25 MB per target (the objects are small; ccache compresses); `max_size` 1 GB (`ORPHEUS_CCACHE_GB`) |
| `gen/` | Izanagi's generated-output cache (`tools/build_cache.py`, the CI facility): the Clang AST, layout, ABI and rewrite passes of the **win64** build, which are Python and run on every build whatever ccache says: a win64 build with both caches warm takes 287 s, uncached 695 s. Only win64 builds use it (`RBUILD_NOGEN=1` turns it off, `ORPHEUS_CCACHE_GEN_MB=0` too); the i386 and win32 builds do not (ccache hits skip the passes that would use it, and it costs 740 MB per build for nothing). It has no size limit of its own: `rbuild-remote.sh` trims it after each build, oldest use first, to `ORPHEUS_CCACHE_GEN_MB` (3500). | 3.0 GB for one win64 tree |

**Why a second home hits the first one's entries.** ccache hashes the command line and the preprocessed text, and `-g1` puts paths into the object, so the compile has to see the same paths in every home. The container always has the sources at `/orpheus/src`, the P4 inputs at `/orpheus/p4pin`, `izroot`, `izrwc`,
and **the build directory of this run at `/orpheus/build`**, whatever it is called on the host (`~/<home>/<build name>` is mounted over `/orpheus/build`). So the path of a unit is the same for `orpheus-a-1234ab`, `orpheus-b-5678cd` and `orpheus-matrix/mx-new-lx`; no `base_dir` and no prefix map are needed. (**`base_dir` is not set: measured, it makes
ccache hand the compiler relative paths, and the objects (debug info) then differ from an uncached build's.**) A build directory that was configured under another path (every one made before 2026-12-08: `/orpheus/<name>`) is **emptied once** by the first build of the new script and compiled again (with a filled cache that is minutes, not a quarter of an hour: the matrix's `mx-*` directories and every
home's `build` go through this once). Also set: `CCACHE_COMPILERCHECK=string:<image id>` (the compiler is the image, not the mtime of its files), and `SOURCE_DATE_EPOCH=0` (the RenderWare headers spell `__DATE__`/`__TIME__`: the compiler then expands them to one value, so a build is the same bytes on any day, with the cache or without; ccache's `time_macros` sloppiness is not used).

**Byte identity, proved (commit `d214165`, p4pc-ci image `39003e625786`, the exe's sha256 of `rbuild-remote.sh`'s last line; every cache-built exe equals the uncached one of the same tree):**

| Target | Host | Builds compared | sha256 of the exe |
| --- | --- | --- | --- |
| Linux i386 | <build-host> | no cache; cache empty (first home) | **`6ef352b5ddc36178d805652e5a69626be6635b3b350851269a7e6b64de798a80`** in all 2 |
| win32 | <shared-host> | no cache; cache empty (first home); cache full, second home | **`fc96c944fa69719619acbf1e213cc0bfc20d20354b93f8944d3fe0c5e6b5387f`** in all 3 |
| win64 | <shared-host> | no cache; cache empty, generated outputs cached (first home); cache full, second home | **`4b992d8e9e6cba976c2d045b1ead80bafa01ef6c1b0f1dc30031a0ed91a5dbc0`** in all 3 |

**Times** (shared hosts: the load average of <build-host> was 8-27 and <shared-host>'s 5-12 during these builds, so a time varies by +-30%; the host lock is unchanged, one build at a time; "second home" = another home and build directory name, same host, same tree):

| Target | Host | Build | wall time of the build | ccache hits |
| --- | --- | --- | --- | --- |
| Linux i386 | <build-host> | no cache | 609 s | - |
| Linux i386 | <build-host> | cache empty (first home) | 501 s | 0 / 685 |
| win32 | <shared-host> | no cache | 326 s | - |
| win32 | <shared-host> | cache empty (first home) | 331 s | 0 / 685 |
| win32 | <shared-host> | cache full, second home | 211 s | 685 / 685 |
| win64 | <shared-host> | no cache | 695 s | - |
| win64 | <shared-host> | cache empty, generated outputs cached (first home) | 317 s | 93 / 789 |
| win64 | <shared-host> | cache full, second home | 287 s | 789 / 789 |
| win64 | <shared-host> | control-style build: the tree plus a comment in one file (same preprocessed text), a new home | 290 s | 789 / 789 |

The first win64 build on a host, with the generated outputs not cached either, took 673 s (93 of 789 ccache hits, units compiled twice in one build); the generated-output cache is what makes a win64 build fast (Python steps: abi 680, ast 175, layout 611, rewrite 611 hits in a warm build), ccache what makes the compile steps free. The win32 and Linux builds on <build-host> were run while the host's load average was 8-27 (the other project's checks and the matrix runs of other users), <shared-host>'s 5-12: compare a pair of lines of one host, not two hosts. (A Linux build of a second home with an earlier version of this script, which still set ccache's `base_dir`, took 226 s with 685 of 685 hits, but its exe differed from an uncached build's: that is why `base_dir` is not used.)

**What invalidates it.** A change to the compiler image; to a header or source a unit includes (only those units miss); and, for the ~520 units that compile through `ee_float_cc.py` (the decomp mirror, p4rw, rwclean, the x64 units), a change to `tools/ee_float_cc.py`, `build_cache.py`, `gen_port.py`, `port64/gptr_rewrite.py` or `port64/printf_rewrite.py`, which are part of every such entry's hash (they decide the bytes the unit becomes; `gen_port.py` changes often, and then those entries are cold once: the first build after it is about as long as an uncached one).

**What it does not cache.** Python generation steps that are not compiler runs and have no `gen/` entry: the mirror generation (`gen_port.py mirror`, about 100 s; in win64 builds the one `mirror` entry of `gen/` covers it), the p4rw bind, the link and the checks; so the floor of a warm build is about 4-5 minutes (Linux 233 s, win64 287 s; most of it ninja running Python). An **incremental** build in an existing directory is as before (ninja's own); the cache pays when a home or a build directory is new: a new user's first build, `--clean`, the matrix after
`MATRIX_HOME_MAX_GB` removed its directories, a control build of a commit that changed a few files (only those, and the files that include them, miss).

**Operation.** `bash tools/p3/remote/rcache.sh [--host H] stats|size|clear` (`stats`: ccache's counters, which `rbuild-remote.sh` zeroes at the start of every build, and the size of both parts; `clear`: empties both while it holds the host lock). Every build prints `rbuild-remote: ccache: N hits (D direct, P preprocessed), M misses, U not cacheable (hit rate ...)`, `rbuild-remote: generated-output cache: ...` (win64) and `rbuild-remote: compiler cache now N MB (...)`.
Environment of `rbuild.sh`: `RBUILD_NOCACHE=1` (= `--no-cache`), `RBUILD_NOGEN=1`, `ORPHEUS_CCACHE_GB` (1), `ORPHEUS_CCACHE_GEN_MB` (3500). `rdisk.sh` shows `~/orpheus/ccache` with the other directories; `rm -rf ~/orpheus/ccache` is always safe (the next build is cold). The maintainer's condition (one shared cache, no second copy per worktree) holds as follows: ccache keeps ONE store per host, not one per home; a home's build directory keeps the objects ninja needs, as before (a plain ccache directory is enough on the hosts, as agreed; the local PC, where the build directories are the big part, uses hard links: docs/p3/LOCAL-RUN.md).

## One home per checkout, and the host lock

Until 2026-12-04 every `rbuild.sh` synced its tree into the one `~/orpheus/src` and only then asked for the host lock, so a user that found the host busy (and exited with `rc=3`) had
already overwritten the sources of the build that was running: a Linux build of the 2026-12-04 import came out with another user's `tools/ee_float_cc.py` (the float adds of the mirror
not rewritten: 5,464 `addss` where the right build has 537). The same single `out/p3pc` was also written by every user. Now:

* **`<home>` = `orpheus-<key>`** (`rkey.sh`, key = `<worktree name>-<6 hex of its lower-cased path>`, the key of `lbuild.sh`; `ORPHEUS_HOME_DIR` overrides): the checkout's `src/`, its builds (`--build NAME`),
  `p4pin`, `izroot`, `izrwc` and the build container (`<home>-build`) live in `~/<home>/` on <build-host> (about 0.5 GB each: delete a home you no longer use,
  `ssh <build-host> rm -rf ~/orpheus-<key>`), and the binaries, `p3pc.info` and logs in `<remote>/out/<home>/` (`ORPHEUS_REMOTE_OUT` overrides). The old shared `~/orpheus/` (and the files
  `<remote>/out/p3pc*`) are not used by the scripts any more.
* **The host lock is taken first, through a FIFO queue** (2026-12-14; [Build queue](#build-queue-2026-12-14)). `rbuild.sh` opens an ssh session that takes a ticket for `~/orpheus/.build.lock` (still one lock
  for the host, shared with every home), waits for its turn, and keeps the lock while a heartbeat line arrives every 10 s (it lets go within a minute of the script ending, however it ended). A busy host no longer
  answers `rc=3` at once: the script **waits its turn, printing its position**, and syncs nothing before it (`rc=3` only after `ORPHEUS_QUEUE_WAIT_S`, default 4 h; `0` restores the try-once). A retry loop of your own
  (`bash rbuild.sh ... || [ $? = 3 ]`, sleep) still works unchanged, it just seldom sees 3. `rbuild-remote.sh` is told `ORPHEUS_LOCK_HELD=1` and does not take it again (run on its own it queues the same way).
* `rrun.sh` runs the binary of **this checkout** (`out/<home>/p3pc`, or `--build NAME`: `p3pc-NAME`; `ORPHEUS_BIN` overrides). On the laptop it keeps the shared `~/orpheus` (the 4.3 GB disc image lives
  there and the binaries there are named by their sha256), but a run tag is now owned: `orpheus/run-owner/<tag>` holds the key of the checkout that last used it, and another checkout's run of a
  tag less than 2 hours old is refused (`rrun.sh: the run tag '<tag>' is in use by another checkout`) instead of wiping its directory.

## rrun.sh

Picks the run host ([below](#run-hosts-which-host-limits-and-why-it-is-the-same-game)), copies `out/p3pc` to `<host>:~/orpheus/bin/p3pc-<sha12>` (the last 14 are kept; two users running different binaries do
not collide) and runs it with `podman run --network=none [--device /dev/dri] --security-opt label=disable -v ~/orpheus:/orpheus localhost/p4pc-ci`, niced, `timeout -s KILL SECS` (default 90; exit code 137 is the normal
end of a timed run). The disc image is `~/orpheus/iso/p3fes-usa.iso`; each run has its own directory `~/orpheus/run/<tag>` (12 newest kept), its own empty memory-card folder (`--save` shares one) and
`HOME=~/orpheus/home` (settings, shader cache).

* Environment: every exported `P4PC_*` variable of the caller reaches the game (`P4PC_AUTOPRESS`, `P4PC_CAPTURE_FRAMES`, `P4PC_TURBO`, `P4PC_MC_NO_CARD`, ...), plus `-e VAR=VAL`. Set by the script:
  `P4PC_ISO`, `P4PC_TRAP_CONTINUE=1`, `P4PC_DIAG=1` (the `p4diag:` header and a frame-time line per 10 s, which a scripted run does not print otherwise), `P4PC_SAVE_DIR`, `P4PC_LOG_FILE`
  (crash log only) and `P4PC_CAPTURE_PNG` (a `shot_%d.png` in the run directory).
* Fetched into `<shots>/`: `remote-<tag>_<frame>.png` (captures), `remote-<tag>.out` (stdout+stderr: GL renderer, p4diag lines, traps), `remote-<tag>.env`,
  `remote-<tag>.audio.sha256` (sha256 **of the PCM**, name, bytes and samples of the `P4PC_AUDIO_DUMP` of the run, [below](#disk-limits-2026-12-06)), `remote-<tag>.crash.log` (only after a crash). The script prints the host, the `p4gl:` renderer
  line, the last three `p4diag: perf` lines, the number of `p4pc: TRAP` lines and the audio hashes. `--no-wav` writes **no** audio dump (the game hashes the PCM as it renders it); a dump that is asked for (`--keep-wav`, or by default up to 512 MB) comes back as `remote-<tag>.<name>.wav`.
* Display: default is SDL's **offscreen** driver, which makes an EGL context on the render node `/dev/dri/renderD128` (Mesa radeonsi; nothing is shown on the laptop's screen).
  `--wayland` passes the Wayland socket of the logged-in KDE session in and opens a visible window. `--software` drops the GPU and sets `LIBGL_ALWAYS_SOFTWARE=1` (llvmpipe) for an A/B
  comparison; **do not combine `LIBGL_ALWAYS_SOFTWARE` with `--device /dev/dri`**: Mesa's i386 EGL crashes in `driCreateNewScreen`.
* Example, to the title menu (flip ~1500; `P4PC_TURBO=1` runs flat out, without it the game is paced at 30 flips/s):

```sh
P4PC_AUTOPRESS_FRAMES=1 P4PC_AUTOPRESS="start@1000:6,start@1300:6" P4PC_CAPTURE_FRAMES=1250,1700 <remote>/rrun.sh -t 100 -n title
```

  The scripts of `<work>/ap_name.txt` / `ap_scene.txt` assume `P4PC_MC_NO_CARD=1` (the "No memory card" prompt, answered by their first two presses).

## Run hosts: which host, limits, and why it is the same game

`rrun.sh` no longer runs everything on `<picture-host>` (a low-power 6-core / 12-thread laptop APU at 15 W and one iGPU, shared with Izanagi's work: load average 12-22 on 12 threads, 2 runs of other users in its 2 slots for
minutes at a time, between 11:00 and 11:50 on 2026-12-05). A run goes where it needs to:

| host | what | runs of ours at once | limits |
|---|---|---|---|
| `<picture-host>` | Radeon iGPU (radeonsi), the only host that draws on a GPU | 2 (slot locks `~/orpheus/slots/{1,2}.lock`) | nice 15 |
| `<shared-host>` | an AMD server CPU, 16 threads, 31 GB, root, podman, no GPU (QEMU VGA); **a host shared with another project** (that project's job runner and checks live there; a trial host that may go away around 12/24) | **4** | nice 19, idle I/O class, 2 GB and 2 CPUs per game, **never started beside a the other project's check**, only `~/orpheus` |
| `<build-host>` | the build host 7742, 8 threads, 23 GB, podman, no GPU; also the build host (`rbuild.sh`, `-j2`) and runs land game shards | **3** (overflow of <shared-host>) | the same as <shared-host> |

`<shared-host>`, `<shared-host>`, `p3-permuter` / `<shared-host>` and `fates-vps` are not run hosts (other lanes' and the maintainer's).

**Which host (`rrun.sh`):**

* **Pictures -> <picture-host>.** A run needs pictures when `--pictures` or `--wayland` is given, when `P4PC_CAPTURE_FRAMES`, `P4PC_CAPTURE_STATE`, `P4PC_CAPTURE_REF`, `P4PC_CAPTURE_RGB`, `P4PC_DRAW_LOG`,
  `P4PC_DRAW_UPTO`, `P4PC_DRAW_SKIP`, `P4PC_GS_LOG`, `P4PC_GS_SKIP` or `P4PC_GLSTATS` is set (exported or `-e`), or when the flattened input script has a `shot` step. It waits for one of the 2 slots.
* **Everything else -> <shared-host>, else <build-host>**: the first of `ORPHEUS_RUN_HOSTS` (default `<shared-host> <build-host>`) that is usable and has a free slot; when all are busy the run waits (a line every minute says why:
  `all 4 slots in use`, or `another project's job ...`). `--no-pictures` forces this for a run that would go to <picture-host> (its `shot` and captures are then drawn by llvmpipe: see below).
* `ORPHEUS_RUN_HOST=HOST` (or `--host HOST`) runs there and nowhere else (it waits for a slot). `rrun.sh --where` says where a run would go, without running it.
* **A host that is gone does not stop anything.** A host that does not answer ssh within 8 s, or has no disc image or no `p4pc-ci` image (`NOSETUP`), is skipped; when none of the no-picture hosts is usable the run goes to
  `<picture-host>` (`ORPHEUS_FALLBACK_HOST`) with a message. (Measured: `ORPHEUS_RUN_HOSTS="nohost1 upc9" ORPHEUS_FALLBACK_HOST=<build-host>` -> `no usable run host of nohost1 upc9; nohost1: no answer; upc9: no answer: running on <build-host>`;
  a host whose slots are full -> the next one: with <shared-host> held to 1 slot by `~/orpheus/slots.max` and that slot taken, `ORPHEUS_RUN_HOSTS="<shared-host> <build-host>"` ran on <build-host>.)
* On a no-GPU host a run with no picture use and `P4PC_TURBO=1` is run with `P4PC_TURBO=2` (a line says so; `--draw` keeps 1): draws are skipped, the game does the same (below) and is 10-20 times as fast.

**What `rrun-slot.sh` does on the host** (shipped with the run, `bash -s -- probe N` to ask, `run` to take a slot): (1) **the busy gate**, for a host shared with another project: no game is *started* while `pgrep -f "$ORPHEUS_BUSY_PGREP"` finds a process or while a lock file of `ORPHEUS_BUSY_LOCKS` is held, tested with `flock -n` on a read-only open that is released at once (their lock files are never created, written or removed); a game that is already running is left alone, and the run waits (or takes the next host); (2) the slots, `flock` on `~/orpheus/slots/<n>.lock` for `n` up to the host's count (`~/orpheus/slots.max` on the host can lower it, `RRUN_SLOTS` lowers it for one run), held until the game exits. Whether the gate applies is per host (`orpheus_host_cfg HOST run` sets `H_GATE`; on by default): the maintainers' picture host has it too, so a picture run waits there while the other project's job is active. Tested with a scratch lock file: lock free -> `FREE`; lock held by another process -> `BUSY another project's job holds <file>`; released -> `FREE`; a process whose command line matches -> `BUSY another project's job is running`; the lock file was left as it was (empty, same mtime).
Per game on <shared-host> / <build-host>: `nice -n 19`, `ionice -c3` inside the container, `podman run --memory 2g --memory-swap 2g --cpus 2` (llvmpipe gets `LP_NUM_THREADS=2`), the run directory removed after the fetch (`--keep` keeps it), the 14 newest
binaries kept in `~/orpheus/bin` (5 until the proof matrix, which has six in play on a host at once). **Memory**: a game's peak resident set (sampled every 2 s, printed as `peak RSS`) is 140-230 MB on both hosts (4 runs = under 1 GB, the limit is about 8 GB for all).

**Setting up a host** (`tools/p3/remote/rsetup.sh HOST [--private-store]`, re-creatable, everything under `~/orpheus`): the directories, `localhost/p4pc-ci` (`podman save | zstd` from <build-host> through the local machine, `zstd -d | podman load`; same image id
`39003e625786` as on the other hosts), the disc image (`p3fes-usa.iso`, SHA-1 `0c596450c0fd021bde3120748ba448a25ffe5fa7`, from the local machine's copy, verified, never in a repo), a smoke test and the probe. `--private-store` writes `~/orpheus/storage.conf` (container
store `~/orpheus/podman/graph`, which `rrun-remote.sh` / `rrun-slot.sh` use when it exists) so that nothing is written outside `~/orpheus` and `rm -rf ~/orpheus` removes everything: **<shared-host> was set up with it** (root's own podman store is untouched; image copy 108 s,
disc image 96 s, 11:09-11:12). <build-host> got the disc image (`~/orpheus/iso/`, 143 s from the PC's D: drive, SHA-1 verified) and keeps the image it already had. To remove <shared-host> later (no game running): `ssh <shared-host> 'rm -rf ~/orpheus'` (the container store is inside; the disc image and the image are about 8.5 GB of its disk).

### Neutrality: the same game on the GPU, on llvmpipe, with and without draws

The question: does moving a run to a host without a GPU (Mesa llvmpipe, `--software`) or skipping its draws (`P4PC_TURBO=2`) change what the game does? Two routes, each run with `P4PC_INPUT_STATE_LOG=1`, an audio dump (`P4PC_AUDIO_DUMP`, the hash is taken on the
host) and the same binary (`p3pc-cb2f31562902`, commit `345190e`, built by `rbuild.sh --head`), on <picture-host> (Radeon, radeonsi) and <shared-host> / <build-host> (llvmpipe, 2 CPUs):

* `newgame-4-18-exit.route` (New Game -> 4/18 Evening in the lounge, 53,482 flips, 74 step lines, 1,733 state lines), no memory card fixture;
* `monorail-5-9.route` from the fixture `dorm-5-8-evening` (the 5/9 operation, 36,918 flips, 369 step lines, 1,816 state lines).

Result (`compare.py` against the GPU run with `P4PC_TURBO=1`, the state-log lines and the `p4pc: TRAP` lines diffed, the audio hashes; the outputs are in `<evidence>/remote-r2-*`):

| route | run (tag `r2-...`) | host, GL | `P4PC_TURBO` | game time (`rrun-remote: ran`) | vs the GPU run: step flips (largest difference) / state-log lines differing / TRAP lines / audio sha256 |
|---|---|---|---|---|---|
| New Game -> 4/18 | `a-g1` (reference) | <picture-host>, Radeon radeonsi | 1 | 159.3 s | - (74 steps, 1,733 state lines, 0 TRAP) |
| | `a-g2` | <picture-host>, Radeon | **2** | 103.2 s | 0 / 0 / 0 = 0 / identical |
| | `a-u1` | <shared-host>, llvmpipe (draws every frame) | 1 | 702.8 s | 0 / 0 / 0 = 0 / identical |
| | `a-u2` | <shared-host>, llvmpipe | **2** | 30.9 s | 0 / 0 / 0 = 0 / identical |
| | `a-l2` | <build-host>, llvmpipe | **2** | 58.8 s | 0 / 0 / 0 = 0 / identical |
| Monorail 5/9 | `m-g1` (reference) | <picture-host>, Radeon | 1 | 321.1 s | - (369 steps, 1,816 state lines, 0 TRAP) |
| | `m-g2` | <picture-host>, Radeon | **2** | 79.5 s | 0 / 0 / 0 = 0 / identical |
| | `m-u1` | <shared-host>, llvmpipe (draws every frame) | 1 | 1,473.3 s | 0 / 0 / 0 = 0 / identical |
| | `m-u2` | <shared-host>, llvmpipe | **2** | 28.6 s | 0 / 0 / 0 = 0 / identical |
| | `m-l2` | <build-host>, llvmpipe | **2** | 47.7 s | 0 / 0 / 0 = 0 / identical |

**`P4PC_TURBO=2` and llvmpipe change nothing the game does**: largest flip difference 0 on every step of both routes, every state-log line equal, **0 `TRAP` lines** in all of them, and the audio of a route is **bit-identical** on all five configurations
(sha256 `5d825b40d7cf...` for the New Game route, 343,658,556 bytes; `4223a0b49e8c...` for the Monorail route, 237,523,728 bytes), also between <shared-host> and <build-host>. What does change:

* **Pictures.** Under `P4PC_TURBO=2` a `shot` step of an input script (and a capture outside `P4PC_TURBO_WINDOW` flips before a `P4PC_CAPTURE_FRAMES` frame) is a **black image** (1,819-byte PNGs, one colour): nothing was drawn. So a route with `shot` steps that must show
  something runs on <picture-host> (or with `P4PC_TURBO=1`). The llvmpipe pictures of the same flips (`P4PC_TURBO=1`, <shared-host>) are **not** the Radeon's: 111,000-166,000 of the 286,720 pixels of a 640x448 shot differ, nearly all by a level or two, 6-18 pixels by more than 8
  levels (up to 214 on one hall shot): fine to look at, not for a pixel comparison with a GPU reference. That is why pictures stay on the GPU.
* **Speed** (the same binary; flips per second, <shared-host> `p4diag: perf`): llvmpipe with draws 24-160 (the 3D scenes 24-50), llvmpipe without draws 1,100-2,200, Radeon with draws 340 on the loaded laptop.

### Timings, and how many runs <shared-host> sustains

The New Game -> 4/18 route (`newgame-4-18-exit.route`, 53,482 flips), the same binary, three runs each, `rrun-remote: ran` = the container's life (start, game, hash of the 344 MB audio dump); "whole" = `rrun.sh` from start to the fetched files:

| where, how | runs (s) | median | whole `rrun.sh` |
|---|---|---|---|
| <picture-host>, Radeon, `P4PC_TURBO=1` (what a logic run did until now) | 159.3, 277.8, 284.9 | **277.8 s** | 283 s, 291 s (the two later runs) |
| <picture-host>, Radeon, `P4PC_TURBO=2` | 103.2, 125.9, 140.0 | 125.9 s | 132 s (the 2nd) |
| **<shared-host>, llvmpipe, `P4PC_TURBO=2` (nodraw)** | 31.1, 30.8, 31.1 (a 4th, `a-u2`: 30.9) | **31.1 s** | 37.2, 36.7, 36.4 s (copy 0.9-1.3 s, fetch 2.3-3.0 s) |
| <build-host>, llvmpipe, `P4PC_TURBO=2` | 58.8 | (one run; the host's load average was 3-6 from other work) | 66 s |
| <shared-host>, llvmpipe with draws, `P4PC_TURBO=1` | 702.8 | (one run) | |

So a New Game -> 4/18 run is **8.9 times as fast on <shared-host> (31 s) as on the laptop's GPU at `P4PC_TURBO=1` (278 s)**, and 4.0 times as fast as the laptop at `P4PC_TURBO=2` (125.9 s), while it takes no core of the laptop. The laptop's own time varied 1.8 times between its runs (159 -> 285 s, load average 12-17 on 12 threads); <shared-host>'s did not vary (30.8-31.1 s, also with other games beside it). The Monorail route (36,918 flips): laptop Radeon `P4PC_TURBO=1` 321.1 s, `P4PC_TURBO=2` 79.5 s; <shared-host> `P4PC_TURBO=2` 28.6 s (28.7 s through the automatic `P4PC_TURBO=1` -> 2 of `rrun.sh`, `r2-auto1`, same audio hash), <build-host> 47.7 s; llvmpipe with draws 1,473.3 s (24.6 min: 15-25 flips/s in the 3D carriages).

**How many runs <shared-host> sustains.** One `P4PC_TURBO=2` game is **one core** (100 % in `top`: the game thread; llvmpipe has nothing to draw), 150-230 MB resident; a game that draws (`P4PC_TURBO=1`) is 1.85 cores (the `--cpus 2` cap) and 210-230 MB. Measured with **4 games at once**
(the slot limit; 3 New Game nodraw runs, started together, beside the 4th, a Monorail run with draws, 11:31 EST): the three took **31.8, 31.8, 32.0 s** (alone: 30.8-31.1 s: no measurable slowdown), <shared-host>'s load average was 4.5 of 16 threads, the 4 games used about 4.8 cores (`top`) and
about 0.7 GB of the 31 GB. The 4-run limit of Izanagi's is the binding one, not the machine: by this load the hardware has room for about 10 nodraw games (10 cores of 16), which was **not tried** (it
would exceed the limit). Games waiting for a slot (a fifth) sit in `rrun.sh` on the local machine, not on <shared-host>. `nice 19` and the idle I/O class were checked on the running game (`ps`: NI 19; `ionice -p`: idle), the 2 GB / 2 CPUs per game in the container's cgroup (`memory.max 2147483648`, `cpu.max 200000 100000`).

## Windows exes under Wine (`rrun.sh --win64` / `--win32`, 2026-12-06)

The win32 and win64 exes of Orpheus run **headless on <shared-host> / <build-host>**, in the same `p4pc-ci` image (Wine 10.0 Debian, `wine32:i386` and `wine64`; Xvfb; Mesa llvmpipe), with no GPU and nothing on the local machine. Izanagi's recipe
(`tools/ci_shard.sh`, `tools/p4pc_ci_run.sh`: `WINEDEBUG=-all`, `LANG=C.UTF-8`, `WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml="`, a prefix of the run's own, `wineboot --init` first) is the base; his CI does not run the GL tests
under container Wine ("not qualified"): the game does run, with two changes.

```sh
# the x64 exe: cross-built on <build-host> (the build is p3pc.exe: rbuild.sh fetches it as out/<home>/p3pc-x64.exe), or any p3pc.exe (lbuild.sh's, a kept one) with --bin
<remote>/rbuild.sh --build x64 --cmake "-DCMAKE_TOOLCHAIN_FILE=/orpheus/src/cmake/toolchain-win64.cmake -DP4_WIN64_PREFIX=/opt/p4win64 -DCMAKE_C_COMPILER=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang ..."
P4PC_INPUT_STATE_LOG=1 P4PC_TURBO=2 P4PC_INPUT_SCRIPT=tools/p3/routes/newgame-4-18-exit.route P4PC_AUDIO_DUMP=dump.wav <remote>/rrun.sh --win64 --no-wav -t 600 -n mytag        # or --win32, --bin FILE.exe
```

What `rrun-wine.sh` (inside the container; started by `rrun-remote.sh` when the binary's name ends in `.exe`) does: copies the exe and the image's SDL3 / FFmpeg DLLs (`/opt/p4win64/bin` or `/opt/p4win32/bin`, by the exe's machine type) to `/orpheus/wine/<tag>`,
starts an Xvfb (`:99`, GLX, in the container's own network namespace), makes the prefix (6-11 s; 1.4 GB, removed at the end), and runs `wine p3pc.exe` in the run directory with `timeout -s KILL SECS` counted from the start of the game. Everything else of
`rrun.sh` is as for the Linux exe: run host (always a no-GPU host, never <picture-host>: a pictures-only host is of no use here), slots, busy gate, nice 19 / 2 GB / 2 CPUs, `P4PC_TURBO=1` -> 2 when the run needs no pictures, `P4PC_*` forwarding, the fixtures
(`--save-in`), the fetched files, the audio hash. The two differences from the Linux run, set by `rrun.sh` for a Wine run (a `-e` / exported value of the caller wins): **`P4PC_GL_API=gl`** (Wine's WGL has no OpenGL ES profile: with the build's default ES the
window cannot be made, `SDL_CreateWindow failed: Could not initialize OpenGL / GLES library`; the game then renders through desktop OpenGL 3.3 core on llvmpipe, the renderer of `P4PC_GL_API=gl`) and `P4PC_HIDDEN_WINDOW=1` (the window stays unmapped on the Xvfb).
Pictures are llvmpipe's (not the Radeon's or the NVIDIA's: compare them with each other, not with a GPU run); under `P4PC_TURBO=2` they are black outside the capture windows, as everywhere.

**Is the output deterministic, and is it the same game?** (`<evidence>/wine-vs-native.txt`, `remote-batch-*`, `local-batch-w64nat.*`; route `newgame-4-18-exit.route`, 53,529 flips, `P4PC_INPUT_STATE_LOG=1`, `P4PC_TURBO=2`, audio dump hashed on the host; the exes are an earlier batch's kept
`<work>/batch-work/n64/p3pc-42c49b9dd1a9.exe` and `n32/p3pc-0e538140b27e.exe`):

| pair | steps / largest flip difference / state-log lines differing | audio (343,959,660 bytes each) |
|---|---|---|
| win64 under Wine on <shared-host> (`w64a`) vs on <build-host> (`w64e`) | 74 / **0** / - | sha256 `25435ad8e8db...` **identical** (a third run on <build-host>, `w64f`: the same) |
| win64 under Wine (`w64a`) vs **native Windows x64** on the local machine (`local-batch-w64nat`, a recent NVIDIA desktop GPU) | 74 / **0** / **0 of 1,732** | differ in **1 sample** of 85,989,904 frames (`audio_cmp.py`: frame 44,169,047, 920.19 s); native `33367929eb82...` |
| win32 under Wine on <build-host> (`w32a`) vs **native Windows i386** (`<evidence>/local-sb1-w32-ng-ref`) | 74 / **0** / - | sha256 `b5ccf270aaab...` **identical** |

**Since 2026-12-06 (`docs/p3/bug-classes.md` class 21) the audio of a route is also the same file on Linux, win32 and win64**: the hashes of the table above and the 1-sample difference of the native x64 run were the host libm (the output limiter's `tanhf`, the mixer's `pow` / `powf` / `log`) and the movie decoder's coefficients computed in the game thread's rounding mode; the New Game route's audio is now sha256 `890935c5492c...` on all three, the Thebel route's `8071bd387dc2...`.

So a Wine run repeats itself bit for bit across the two hosts, the i386 exe is bit-identical to the native one, and the x64 exe differs from the native one by one audio sample (not examined: the library maths of Wine's `ucrtbase` against Microsoft's is the candidate;
the state, flips and every other sample are equal). A run takes about the same wall time as on Linux: New Game -> 4/18 66-111 s on <build-host> and 41 s on <shared-host> at `P4PC_TURBO=2` (the first Wine run's prefix included), against 74 s on the local machine. Use it for every logic / audio comparison of
a Windows build; the GPU-dependent ones (pictures against a GPU reference) stay on `lrun.sh` / <picture-host>. `WINEDEBUG=+loaddll,...` in `-e` reaches Wine (default `-all`).

## Differential builds on the same hosts (2026-12-06)

`tools/p3/diffbuild/` (`run.sh`, `runset.sh`, `cmp.py`, `lines.py`, `ubsan_report.py`, `heapwalk.py`; docs/p3/bug-classes.md class 22) runs the ten routes of `tools/p3/routes/` on any binary through `rrun.sh --no-pictures` and compares two binaries' state logs, step flips and audio hashes. The variants it was built for: `-ftrivial-auto-var-init=zero|pattern` (`P3_DECOMP_EXTRA_FLAGS`, optionally `-DCMAKE_C_FLAGS=` for the whole tree), UBSan and ASan with the Debian i386 runtime archives (`apt-get download libclang-rt-19-dev:i386` in a podman container of <build-host>, `dpkg -x` into `~/<home>/rt`: the p4pc-ci image has no compiler-rt), `P4PC_HEAP_CHECK=1|2`, `P4PC_HEAP_CHECK_CONTINUE=1`, `P4PC_HEAP_PAD=<bytes>`, `P4PC_HEAP_ZERO=0` (**the heap fill is the default since 2026-12-07**: every block of the game's heaps is zero-filled unless this is `0`; a game that plays differently with the fill off has read memory it never wrote, and with it Linux, win32 and win64 play `gc` and the whole story set identically, docs/p3/bug-classes.md class 26 "Status"; the cmake option `-DP3_AUTO_INIT=none` builds the mirror without `-ftrivial-auto-var-init=zero`). Numbers: ten routes take 2-3 minutes on <shared-host> (4 slots); an ASan run of the long ones does not finish in 900 s on a loaded <build-host>. One lock holds the host for every build (another user's builds queue yours for many minutes: a driver that retries `rbuild.sh` on rc 3, 4 and 255 (a dropped ssh session) is needed; `ps`-style listing of your own loops by `/proc/<pid>/cmdline`).

## Proof matrix (`matrix.sh`), the pre-push guard (`prepush.sh`) and the nightly (`nightly.sh`) (2026-12-06)

Every change used to be proved by hand the same way: build Linux, win32, win64 and Linux x86-64, run the story routes, `compare.py` across the targets and against a control, hash the audio. `tools/p3/matrix.sh` (`matrix.py`) does that, from the local machine, with the remote tools above (nothing is built or run locally).

```sh
tools/p3/matrix.sh [--commit REV] [--control REV|none] [--set smoke|story|pictures|all] [--routes ng,visit] [--targets lx,w32,w64,l64] [--jobs 3] [--strict] [--clean-homes] [--no-cache] [--out DIR]
# exit code: 0 PASS, 1 FAIL, 2 INCOMPLETE (a build or run did not happen)
```

* **Builds** (`rbuild.sh --head --rev REV --any-host`, the first free of <build-host> / <shared-host>, retried every 30 s while both are busy; two at a time): Linux i386 (`lx`), win32 (`w32`), win64 (`w64`) and Linux x86-64 (`l64`: `-DP3_LINUX64=ON`, docs/platform/linux.md; a control from before that target is not built for it: the summary says so) (the cmake arguments of "Windows exes under Wine") of the commit and of the control (default `origin/main`; `none`, and by default when the commit *is* `origin/main`). The build home is the matrix's own, `~/orpheus-matrix` (<shared-host> `~/orpheus/orpheus-matrix`), with the build directories `mx-new-<target>` / `mx-ctl-<target>`, so the builds after the first are incremental. The binaries are cached by **git tree** (`<evidence>/cache/bins/<tree>/<target>/`, the 10 newest kept): a commit that has the tree of one built before (a no-op commit, a rebase that changes nothing) is not built again.
* **Runs** (`rrun.sh --no-pictures`, <shared-host> / <build-host>; `--win32` / `--win64` under Wine; so every host rule above holds: slots, nice 19, 2 GB, never beside another project's job, a run waits for a free host) with `P4PC_TURBO=2 P4PC_INPUT_STATE_LOG=1 P4PC_AUDIO_DUMP=a.wav` (the audio is hashed on the host, `--no-wav`), `--jobs 3` at once, the run of a (commit, target) starting as soon as its binary is there. The limit of a Wine run is twice the Linux one. The route texts are those of each commit (`git archive REV tools/p3/routes`: a commit that changes a route is proved with it; `--routes-from new` makes the control run the commit's routes), the fixtures are `<saves>/<name>.save.tar` (never in the repo). A route without `exit` (`hall`, `nl47`, `e420`, `l421t422`, `s2425`, `fnb`: `DONE` and the game plays on) runs through a one-line wrapper `include ROUTE` + `exit 0`. A run that produced no output at all (a dropped ssh, a host that lost its binary) is repeated up to three times.
* **The route sets** are `tools/p3/matrix-routes.tsv`, one row per route: name, sets, route file, fixture, Linux time limit, **how it must end** (`exit N`: `gc` ends with `exit 6` by design), whether it needs the `exit` wrapper, `ROUTE_PARAMS`, targets, a note, and (optional columns) `known` failures and `env`, the environment variables of the game for that route's runs (`@RUN@` = the run's directory: `P4PC_CONFIG=@RUN@/cfg.ini`). `smoke` = `ng` (New Game -> 4/18 with the first battle) and `visit` (the Tartarus visit): the pre-push guard. `story` = every route of `tools/p3/routes/README.md` that ends by itself (32 routes; the probes, `lib/` and the routes that only the tables name are not in it), run on all four targets. `pictures` = `pic1` (`pictures-first-battle.route`: New Game to the first battle with shots of its first wheel and its result screens), Linux only, **on <picture-host>'s Radeon at `P4PC_TURBO=1`** (`rrun.sh --pictures`: a `shot` under `P4PC_TURBO=2` is black), the shots compared pixel for pixel with the control's (the same GPU, so equal unless the picture changed). `facility` = the nine facility routes of the Velvet Room (`velvet-fuse`, `-compendium`, `-special`, `-requests`), the shops (`shops-police`, `shops-mall`), `camp-menus`, `item-use` and `weapon-fusion`, on all four targets (a decomp bump adds it: `--set story,pictures,facility`; the gate 554 bump's 27 runs took 296 s, identical to the control). `daily` = the eighteen daily-life routes of w3routes (`sl-kenji-fri`, `sl-fuuka-sat`, `sl-hierophant-fri`, `sl-council-fri`, `sl-mitsuru-thu`, `sl-chihiro-sat`: Social Link rank-ups; `lounge-tv`, `evening-study`, `school-afterschool`, `tanaka-sunday`; `shuffle-picks` with `PICK=0|1|2|L`; `days-loop` with `N=16|18|24` on three fixtures: 16-24 school days / holidays / Sundays each, 57k-95k flips; `sl-kenji-repair`, the reversed Kenji link: **ends with `exit 3` by design**, his NPC is not in the classroom), on all four targets (`--set daily`; the set is not part of `story`, a change of the day flow, the calendar or the social code is proved with `--set story,daily`). A new route that should be proved on every change gets a row. `field` = the seventeen field / event routes of w4routes (`story-kyoto`, `kyoto-hotspring`, `kyoto-hotspring-hide`, `story-ending`, `school-explore`, `dorm-explore`, `town-explore`, `town-leisure`, `tartarus-blocks`, `tartarus-reaper`, `tartarus-party-talk`, `tartarus-orders`, `field-title-town`, `field-title-tartarus`, `answer-abyss` and six `story-days` runs from community saves: `tools/p3/routes/README.md`; the table of the traced runs and the wave-4 coverage: names/trace/w4/README.md), all ending with `exit 0` on all four targets (run it for a decomp bump or after a change of the field, the event player or Tartarus: `--set story,pictures,facility,daily,field`). `ui` = the fourteen UI routes of w5routes (`ui-camp-system`, `-skill`, `-item`, `-persona`, `-equip`, `-status`, `-slink`, `-answer`, `ui-party-status`, `ui-save`, `ui-load`, `ui-title`, `ui-newgame`, `ui-name`: the COMMAND menu's pages, the System page and Config, the memory card screens, the title's menus and its CONFIG, NEW GAME's questions, the name entry; `ui-load` starts from the card `ui-save` leaves, fixture `w5-ui3slots`; `ui-nocard.route` needs `P4PC_MC_NO_CARD=1` and is not in the set; tools/p3/routes/README.md; the traced runs and the wave-5 coverage: names/trace/w5/README.md), all ending with `exit 0` on all four targets (run it after a change of the camp, the message windows or the memory card code: `--set story,pictures,facility,daily,field,ui`). `cfg` = the six Config-screen routes (`P4PC_SETTINGS_TEST=1`, a `P4PC_CONFIG` file in the run directory), `fps` = `fps60` (`fps-walk2.route` with `P4PC_FRAMERATE=60`, the experimental field mode) and `wide` = `ng169` (New Game with `P4PC_ASPECT=16:9`): the options that are not the game's defaults, run on every target like the rest (they were not in the matrix before; `--set all` includes them).
* **Binaries somebody else built, and runs of an earlier matrix**: `--bin TARGET=FILE` (the commit) and `--control-bin TARGET=FILE` (the control; repeatable, `lx`, `w32`, `w64`, `l64`) use a binary as it is, nothing is built and nothing is cached (the run cache is keyed by the binary's sha256 all the same); `--reuse-new DIR` takes the commit's runs from an earlier evidence directory (a nightly's) when its binary has the same sha256 and runs only the control (a night against another control); `--run-env VAR=VAL` (repeatable) sets an environment variable for the COMMIT's game runs only (a dev switch of the binary under test, e.g. `P4PC_PORT_ARENA=6`; the control's cached runs do not get it); **`--mask-readouts`** drops the input script's battle-menu readout (`menu= wheel= skill= item= pers= turn= tgt= ready=`: the battle panel's work area, read whether or not it is initialised or still alive) from the state lines before they are compared, as `diffbuild/cmp.py` always has (default off; with the deterministic-memory defaults the raw lines are equal across the targets of one build, 64 of 64 Windows runs of the story set, but a control binary of another layout prints other `item menu pers skill wheel` words, so `nightly.sh` passes it; docs/p3/bug-classes.md class 26); `--reanalyze --out DIR` rewrites the reports of an evidence directory from its `runs/` after a change of the manifest or of the analysis (nothing is built or run). **`known`**: the last, optional column of the manifest, `TARGET=why ; TARGET=why`, names a failure of that target that is known: the report lists it under KNOWN, the verdict does not count it, and a known target that passes is listed as `FIXED?`.
* **The table** (`summary.txt`, `matrix.md`, `matrix.tsv`, `matrix.json` in `<evidence>/<stamp>-<commit>[-vs-<control>]/`): per route and target: **ends?** (`yes`, or what it did instead), the game's **exit code**, **steps** (the `ok` lines of `compare.py`), the **final flip**, **TRAP** lines, **audio sha256**; **vs Linux**: `tools/p3/routes/compare.py` of the two runs (`compare/<role>-<route>-<target>-vs-lx.txt`: the same steps in the same order, **largest flip difference 0**), the state-log lines (`[state flip=...]`, flips included) equal and the audio hash equal (all of it required: since class 21 the audio is the same file on all three targets); **vs control**: `identical` (steps, order, flips, end, TRAP lines, state lines, audio hash) or a per-route summary (`first differing step 41: ... vs ...; largest flip difference 47; final flip 53529 vs 53482 (+47); 12 state line(s) differ (first at flip N); audio A vs B`). `runs/<role>/<route>-<target>.out.gz` is the whole stdout of each run, `.log` the `rrun.sh` log (which host, how long), `.audio.sha256` the host's hash line.
* **The verdict**, first line of `summary.txt`: `MATRIX PASS` (every run ends as the manifest says, 0 `TRAP` lines, cross-target identical; vs control identical, or `CHANGED` with the list: a commit that changes the game moves its routes, `--strict` fails on that), `MATRIX FAIL` (a route that does not end, a TRAP, a cross-target difference; **`REGRESSION in <routes>`** when the control passes the route (it ends as the manifest says, 0 TRAP lines, **and its own targets agree with each other**: a Linux / Windows difference that the control has too, like `tga`'s before class 26, is no regression of the commit; before 2026-12-07 only the end was tested) and the commit does not), `MATRIX INCOMPLETE` (a build or a run did not happen: no host for the whole `--build-wait` / `--run-wait`, a build error). One more line per run is appended to `summary-line.txt`.
* **The control's runs are cached** (`cache/runs/<key>/`, the key = sha256 of the binary + the flattened route text + the fixture's hash + parameters + limit; 30 days): the game is deterministic, a control run of the same binary, route and fixture is the run that was made before (`identical (cached)` in the table says so). The commit's own runs are always made, and a control run that this very matrix run wrote (the control has the commit's tree) is made again: that is a determinism check, not a comparison of a run with itself.
* **Cleaning** ([Disk limits](#disk-limits-2026-12-06)): the files of each run are moved out of `<shots>` (`remote-<tag>*` deleted: no screenshots or WAVs are kept), its run directory, wine prefix and owner mark on the host are removed the moment they are copied (<picture-host> keeps 12 otherwise), the binaries stay in the cache, not in the evidence. The audio is hashed as a stream (`--no-wav`: no dump is ever written). At the end of every run the hosts are tidied (the matrix's build home is capped at 6 GB, never aged out, so the next night's builds stay incremental; every other build home that no build used for a day goes; killed runs' leftovers go), **`--clean-homes`** removes the matrix's home whole, `--no-clean-homes` tidies nothing; the local cache has a 3 GB cap.

### The pre-push guard (`tools/p3/prepush.sh`)

```sh
tools/p3/prepush.sh [--fast] [--force] [--strict] [--control REV] [REV]   # test REV (default HEAD) now
tools/p3/prepush.sh --install [--fast]     # opt-in: .git/hooks/pre-push (shared by the worktrees); --uninstall removes it; bypass one push: git push --no-verify | PREPUSH_SKIP=1
```

The smoke set on the commit to be pushed against `origin/main` (fetched first) as the control, built and run on Linux, win32, win64 and Linux x86-64; **`--fast`** (or `PREPUSH_FAST=1`, `git config orpheus.prepushFast true`) is **Linux only** (one build, 2 runs of 4 and 30 s of game time). The output **starts with the verdict**: `PREPUSH PASS: ...`, `PREPUSH FAIL: ...` (the push is refused: exit 1) or `PREPUSH INCOMPLETE: ...` (no host for `PREPUSH_WAIT` seconds, default 900, or a build error: refused, `PREPUSH_ALLOW_INCOMPLETE=1` lets it through); progress goes to the evidence directory's `matrix.log` (`PREPUSH_VERBOSE=1` shows it). The installed hook tests only a push to `refs/heads/main` (`PREPUSH_REFS=all`: every branch) and never a deletion. A push that changes nothing built or run (only `docs/`, `*.md`, licence files against the control) is a PASS without a run, `--force` runs it anyway. Evidence: `<evidence>/prepush-<stamp>-<commit>/`.

### The nightly (`tools/p3/nightly.sh`)

The story set on `origin/main` against the last night that passed (`last-pass`) as the control: `git fetch`, `matrix.py --set story`, evidence in `<evidence>/<date>/`, **one line per night in `nightly/nightly.log`** (`2026-12-07 04:10 PASS 1a2b3c4 control 9cb421b set=story 32 routes x lx+w32+w64 all end, cross-target 0, audio identical; vs control identical (...)`, or `FAIL`, `INCOMPLETE`, and **`REGRESSION: <routes>` as the headline** when a route that passed the night before fails), `nightly/latest.txt` (the newest `summary.txt`), `nightly/last-pass`. Because the control's runs come from the cache, a night costs the commit's own runs and builds (incremental on the matrix's homes).
**Where it runs: on the local machine, driven from Git Bash, not on the hosts.** A cron job or a systemd timer on <build-host> / <shared-host> would be a standing process on hosts that are shared with another project, a checkout of Orpheus there and an ssh path back to the repository; the PC version adds nothing to them but what every user's `rbuild.sh` / `rrun.sh` does (the same lock, slots and the other project's check gates, a build home `~/orpheus-matrix`, run directories that are deleted when the run ends). The price: the PC has to be on (the maintainer's PC; the work on it is one `python` and some `ssh` / `scp` processes, no build, no game). **Scheduling it is the maintainer's call and nothing in the repository does it**: a daily Windows Task Scheduler task whose action is the program `<git>/bin/bash.exe` with the arguments `-lc <nightly-tree>/tools/p3/nightly.sh`, in a dedicated checkout (`git worktree add --detach <nightly-tree> origin/main`, then `git submodule update --init decomp` once; `nightly.sh` moves a detached checkout to `origin/main` before it runs so that the tools are main's; `--no-update` leaves it). The ssh keys must work without a prompt in that session (`ssh -o BatchMode=yes <build-host> true`).

### Proof (2026-12-06)

Evidence: `<evidence>/` (`README.txt` lists the directories) and `<evidence>/2026-12-06/`; every number below is from a `summary.txt` / `summary-line.txt` there.

* **The story set on main `9cb421b`, by `nightly.sh`** (first night, no control; 15:35-16:27 EST, 3,096 s of which the builds were 173 s (Linux, incremental on <shared-host>), 439 s (win64) and **2,103 s (win32: 34 minutes of it waiting for a build host that the other users' builds and the other project's checks held)**; the runs, three at a time on <shared-host> / <build-host>, took 4.6 minutes for the 32 Linux routes, 10.7 for win64 and 16 for win32): **95 of the 96 runs end as the manifest says and 31 of the 32 routes are identical on Linux, win32 and win64**: the same steps in the same order, `compare.py` largest flip difference 0, every state line equal, **audio sha256 identical per route**, 0 `TRAP` lines (`ng` 74 steps, 53,529 flips, audio `890935c5492c`; `tga` 449 / 23,045 `8071bd387dc2`, the two hashes class 21 quotes; `bt` 713 / 76,012; `sl66` 569 / 71,109; `visit` 28 / 4,072 `0c59345f9832`; the numbers of the README's rows to the flip; the routes that end with `DONE` there read one flip more with the wrapper's `exit`: `hall` 37,732, `nl47` 21,430, `fnb` 31,349). **The one exception, found by this run: `gc` (`grind-6-6-chunk.route`, the levelling loop, README: "Linux only")**. Linux ends `exit 6` at 150,855 as documented; **win64 diverges in the first fight of the loop** (step 113: the next wheel is reached 155 flips earlier; the first state line whose content differs, lx flip 6,512, has the `e33` entry of the battle's unit list at `9/54/0` on Linux and `0/54/80000` on win64) and the route FAILs at step 198 (TIMEOUT) at flip 31,314; **win32 diverges later** (step 2188, first state line at lx flip 102,769), ends `exit 6` at 152,519 with another audio hash (`5d5c70a811e7` Linux, `9033b2544b8f` win32). Not examined; the candidate is class 22 (`docs/p3/bug-classes.md`: a fight that depends on state that the build's layout steers). The run's verdict was `FAIL: gc` (`nightly.log` line 1); the manifest has `known` entries for `gc` / win32 and win64 now, so a night reports them under KNOWN and the headline is for something new.
* **Another build of the same commit** (`test-story-vs-prebuilt`): the story set again, **the nightly's 96 runs against 96 runs of an earlier batch's own builds of `9cb421b`** (`--control-bin` with `<work>/batch-bins/ctl-lx`, `ctl-w32.exe`, `ctl-x64.exe`: sha256 `eeb77ed639be`, `01a7f4d595ea`, `1fc8dd4fe0aa` against this matrix's `af2037f7dfc5`, `a3e721c7c4e7`, `aee9d31521d5`; `--reuse-new`, 902 s): **all 96 identical to the control, `gc` included** (its win32 / win64 divergence is the same one in both builds: deterministic, not a flake), `MATRIX PASS ... vs control: identical; 3 KNOWN failure(s) of gc`. The smoke set the same way (`test-prebuilt1`): identical.
* **Smoke set with a real control** (`test-smoke1`): main `e2339b9` against `61d7f37` (before the decomp bump to gate 543): the Linux build of `e2339b9` (280 s on <shared-host>, a cold home) and five more (545-1,107 s each, <shared-host> and <build-host> in turn) and 12 runs: `MATRIX PASS`, identical to the control on all three targets, cross-target 0, audio `890935c5492c` (`ng`, 343,959,660 bytes of audio on every target and both commits) and `0c59345f9832` (`visit`).
* **Pictures** (`test-pic1`): `pictures-first-battle.route` on <picture-host>'s Radeon, the 7 shots (`hall-night-4-9`, `battle-wheel`, `battle-over`, `lounge-4-18` and the three of `newgame-to-hall-4-9`) of this matrix's Linux build against those of an earlier batch's: identical pixel for pixel, 159 s each (two at once on the two slots); the comparison finds a changed pixel (tested on a doctored copy: `2 pixels differ, largest channel difference 224`).
* **The pre-push guard on a no-op commit** (a commit object with the tree of `origin/main`, `git commit-tree`, `--force` because nothing changed): `prepush.sh --fast` **43 s**, `PREPUSH PASS: 2 route(s) x lx: every route ends as expected, 0 TRAP lines, ... vs control: identical (cached)`; the full guard (all three targets, six runs of the commit and six control runs because the control has the commit's tree) **128 s**, `PREPUSH PASS: 2 route(s) x lx,w32,w64 ... vs control: identical`. The hook install, a push of another ref, a deletion, `PREPUSH_SKIP=1`, a foreign `pre-push` (refused) and the docs-only shortcut were tried in a scratch repository / on `422d72d..e2339b9`.
* **Not proved on a real change**: every control above had the tree of the commit or was a neutral bump, so the per-route *diff summary* against a control and the `REGRESSION` verdict were exercised on a doctored copy of `test-smoke1` (a route cut at step 40 with a `TRAP` line, an audio hash changed: `MATRIX FAIL: REGRESSION in ng, visit`, `replay-regress/`) and, for real, by the `gc` comparisons between targets (`first differing step 130: 'press cross' vs 'done@9'; largest flip difference 452 (first at step 113); final flip 150855 vs 31314 (+119541); 3097 state line(s) differ (first at flip 102769); audio 5d5c70a811e7 vs 9033b2544b8f`).
* **Costs.** A cold build of one target is 5-18 minutes (the matrix's home `~/orpheus-matrix` is 0.9 GB on each host); an incremental one 3-7 minutes. **The build hosts are the bottleneck**: one build at a time per host, <shared-host> closed by the other project's checks for tens of minutes, <build-host> taken by other users' builds: the 2,103 s win32 build above waited for 34 minutes and `--build-wait` is why a prepush says INCOMPLETE after 15. Runs are cheap (the story set's 32 routes on Linux: 5 minutes at three at a time; a Wine target 15-20).

### Deterministic memory is the default (2026-12-07)

Since commits `dbef890` (`P4PC_HEAP_ZERO` on unless `=0`) and `08a4e6e` (`-DP3_AUTO_INIT=zero`: `-ftrivial-auto-var-init=zero` on the i386 mirror units, `--auto-init zero` for the x64 mirror and `p4rw` units) every build is history-independent (docs/p3/bug-classes.md class 26 "Status"). What that changes for the matrix: **cross-target identity is the rule for all 32 routes** (the story set of `08a4e6e`: 64 of 64 Windows runs equal to Linux, raw and masked, `gc` included, so its `known` rows are gone); the routes that move against a control of before the change are the 14 listed there; **five routes are `known` failures on every target** (`fnb sl51 l10 sl69 l10bt`: main already lost them, `known` column of `tools/p3/matrix-routes.tsv`); the smoke baselines are `ng` 74 steps, 53,529 flips, audio `e261520cc756` (unchanged) and **`visit` 28 steps, 5,410 flips, audio `e09594fbdab7`** (was 4,072 and `e54cd351ebb6`); `nightly.sh` runs with `--mask-readouts`. A prepush against a control that predates the change says `CHANGED` for `ng` (state lines inside the first battle: 423, from flip 46,045) and `visit`, which is the commit's doing, not a failure.
**Measuring the CPU cost of a default** (what was done; `<evidence>/cpu-ab.sh ROUTE FIXTURE REPS`): one host (`rrun.sh --host <shared-host>`, the matrix lands runs on whichever host is free and the hosts differ by a factor 1.5-2), `P4PC_TURBO=2`, the three binaries interleaved (control, the new binary with `-e P4PC_HEAP_ZERO=0`, the new binary as it is), three runs each, `rrun-remote: ran` seconds: `ng` 28.3 / 26.3 / 26.7 s (medians; control / fill off / default), `sl66` 37.9 / 37.9 / 36.8 s, `visit` (3-4 s runs, mostly start-up) 0.79 / 0.81 / 0.76 ms per flip: inside the spread of the runs. **Pictures** (`piccmp.py`, `heap-zero-shuffle.route`, `pictures-first-battle.route` = `pic1`, `ap_a1.txt` captures): the first battle is pixel-identical to the control's (7 of 7 and 81 of 81 captures, audio equal); the Shuffle Time ground differs in every capture (the ghost cards spawn together), class 26 "Status".

### Race fixed on the way

Two `rrun.sh` runs of one new binary that start together on one host (a matrix does it: three routes of a target at once) both uploaded `~/orpheus/bin/<name>.part`; the second one's `chmod` found the first one's file already renamed (`chmod: cannot access 'orpheus/bin/p3pc-6dd418beadb3.part'`, rc 1, no output). `rrun.sh` writes `<name>.part.<pid>` now, and it keeps the 14 newest binaries per host, not 5 (a matrix has six in play on a host, and a run that has found its binary there must not lose it to the trimming of another run's upload).

## Build queue (2026-12-14)

The host lock (`~/orpheus/.build.lock` on every build host; a host's own build scripts may use another lock file) used to go to **whoever tried first after a release** (`flock -n` in a retry loop): a lane with back-to-back builds starved
others for 45-75+ min even with a 5 s retry. `tools/p3/remote/rqueue.sh` (runs on the host; `rbuild.sh` ships it to `~/orpheus/bin/`, atomically, together with `rbuild-probe.sh`, at every build, so a new version is picked up at the
next build and a running build never has its script changed under it) puts a **FIFO ticket queue** in front of the same flock:

* **Tickets.** A waiter writes `<ns timestamp>-<pid>` under `<lock>.queue/` (`~/orpheus/.build.lock.queue/`): time, pid, the pid's start tick, the host's boot id, lane, host. The timestamp is taken under a mutex above every
  existing ticket's, so the order is the order of arrival even in the same millisecond or after a clock step. The waiter touches its ticket every second.
* **The turn.** Only the oldest live ticket may take the lock. It waits in a blocking `flock -w 1` (woken by the kernel the instant the holder lets go: an old script's `flock -n` loop practically never beats it; measured 8/8 in
  `rqueue_test.sh`), checks it is still first, removes its ticket and writes `.holder` (lane, pid, since) and `.last`. flock still guards the critical section; the holder's death frees it.
* **Stale tickets expire.** A ticket whose host rebooted (boot id), whose pid is gone or was reused (start tick), or that was not touched for `ORPHEUS_QUEUE_STALE_S` (300) seconds is removed by whoever scans next, logged
  (`queue.log`: `expired ticket ...: pid 123 is gone`). Nothing waits for a dead waiter. A crashed holder needs no cleanup (flock); its `.holder` note is ignored once its pid is dead.
* **A lane never takes two consecutive turns while others wait.** The lane that held the lock last (`.last`, for 10 min after it let go: `ORPHEUS_QUEUE_LAST_TTL_S`) goes behind every other lane's tickets: a lane with two targets queued
  at once, or a retry loop, lets the others in between. Nobody else waiting: no effect, a lone lane takes turns back to back. A lane is `ORPHEUS_LANE`, else the checkout's home (`orpheus-<key>`).
* **The wait is logged**: `rqueue: lane X waiting: position 2 of 3, waited 4m12s; lock held by lane Y (pid 123, 31m)` (on every position change and every minute; `someone outside the queue (a plain flock user)` when an old script
  holds it), `rqueue: lane X got the lock on <host> after 12m03s (it was position 2)`, and `rbuild.sh: <host>: waited 723.4s in the build queue`; the final line of a build has `queued Ns`. `bash ~/orpheus/bin/rqueue.sh status`
  (on the host) shows holder, queue and the last events; `rqueue.sh count` is what `rbuild-probe.sh` uses (a host with a queue is not "free" for `--any-host`).
* **A killed `rbuild.sh`** (its heartbeat stops, or ssh drops) removes its ticket at once (EOF) or within 60 s (silence): the place is lost, as with any aborted wait.
* **Lanes: set `ORPHEUS_LANE=<lane name>`** in your build scripts and shell (e.g. the branch's name): it names you in the queue and in the fairness rule; without it the lane is the checkout's home (`orpheus-<key>`), so two worktrees of one lane count as two lanes.
* **Env**: `ORPHEUS_QUEUE_WAIT_S` (4 h; `0` = never queue: rc 3 at once if the lock is held or anybody is queued), `ORPHEUS_LANE`, `ORPHEUS_QUEUE=off` (the old `flock -n`, no tickets; the emergency exit), `ORPHEUS_QUEUE_STALE_S`,
  `ORPHEUS_QUEUE_LAST_TTL_S`, `ORPHEUS_QUEUE_HB_S`.
* **The busy gate of a shared host.** The gate (`rbuild-probe.sh` `GATE_ONLY=1 GATE_RC=1`) is now asked by the queue head while it holds the turn: it keeps the lock and polls every 5 s instead of bouncing back to the end of the queue
  (`rqueue: lane X has the turn but waits: another project's job is running`).
* **Private scripts on the hosts** (a host's own build script with `flock -n -E 75 <lock> bash rbuild-remote.sh`) keep working and keep being served (they are "someone outside the queue"), but they stay grab-on-release among
  themselves. To join the queue replace the `flock` line by
  `exec bash <src>/tools/p3/remote/rqueue.sh run --lock <lock> --lane <name> --busy-rc 75 --gate 'bash <src>/tools/p3/remote/rgate-load.sh' -- bash <src>/tools/p3/remote/rbuild-remote.sh`
  (`rgate-load.sh`: a lent host's pause rule, load average over 12 or free disk under 12 GB: the turn is kept and polled instead of exiting 75). `rqueue.sh run` sets `ORPHEUS_LOCK_HELD=1` for the command. A script that sources
  `rqueue.sh` itself calls `rq_init LOCK LANE; rq_acquire WAIT_S` (fd 9 holds the lock afterwards).
* **Tests**: `bash tools/p3/tests/rqueue_test.sh` (any Linux box with flock, ~1.5 min): FIFO with 6 waiters and no overlap; SIGKILL of the holder; four kinds of stale ticket; fairness (older ticket of the lane that just held goes
  second; back-to-back loop; a lone lane); timeouts and try-once; hold mode with silent and vanished clients; a 0.2 s `flock -n` thief against the queue head.

* **Proof (2026-12-14; real builds with these scripts).** <build-host>: a build queued 715 s behind an old-style `flock` holder (`rqueue: lane A waiting: position 1 of 1 ... lock held by someone outside the
  queue`), took the turn the moment it let go, built and fetched (`queued 715.5s sync 17.7s build 487.1s`); a lane that had just held the lock was put behind another lane's ticket. <shared-host>: lane A in a loop of three back-to-back
  builds (a retry-loop lane) and lane B arriving 40 s after A's first build began: the turn order was **A1, B1, A2, A3** (B1 `waited 2m55s`, A2 `lock held by lane laneB`), every build rc 0. A third host: a build script of that shape with the
  `rqueue.sh run` line above built `lx` (387 s); a second lane with `--wait 8 --busy-rc 75` printed its position and the holder (`lock held by lane A (pid 217565, 50s)`) and exited 75. `ORPHEUS_QUEUE_WAIT_S=15` on `rbuild.sh` behind a
  holder printed the position and exited rc 3 with nothing synced. `rqueue_test.sh`: 31 checks pass on <build-host>.

## Disk limits (2026-12-06)

**The rule (Izanagi, 12/6): `~/orpheus` stays under 30 GB on every host.** The incident: at about 21:00 <shared-host>'s root filesystem filled (the other project's checks blocked) because three matrix runs of `monorail-5-9-bt` (76,012 flips) each
wrote about 45 GB of WAV audio dump under `~/orpheus/run/<tag>/` (a WAV is 192,000 bytes per second of game time: 343,959,660 bytes for the 53,529 flips of `ng`, 4,479,412,580 bytes in a `l10bt` run on win32 that did not end by itself
and went on to its time limit, found on <build-host> at 22:33). Four layers now stop it, each on its own.

**1. The audio hash is taken as a stream; no dump is written.** The port has `P4PC_AUDIO_HASH=file` (`src/platform/sound/p4snd_mixer.c`, `docs/audio.md`): the SHA-256 of the PCM it would write to `P4PC_AUDIO_DUMP`, taken as the audio is rendered, in one line
`sha256=<hex> bytes=<PCM bytes> samples=<16-bit values> frames=<stereo frames> final=<1|0>` (rewritten every 4 MiB and at `exit()`; `final=0` is the snapshot of a run that was killed). `P4PC_AUDIO_DUMP_MAX_MB=n` removes a WAV that grows past n MiB
(the hash goes on). `rrun-remote.sh` sets both from `rrun.sh`'s choice (`AUDIO=` on the host): **`--no-wav` = hash only, no WAV is written** (matrix, prepush and nightly use it), the **default keeps a WAV only up to 512 MB**
(`ORPHEUS_AUDIO_KEEP_MB`: a short route; `ng`'s 344 MB still comes back), **`--keep-wav` keeps the whole WAV** (`tools/p3/audio_cmp.py` needs it; it is still bounded by the cap below). `remote-<tag>.audio.sha256` is
`<sha256 of the PCM>  <name>  <PCM bytes> bytes  <samples> samples  pcm` (` partial` after it for a killed game). **The hash is of the PCM, the bytes after the 44-byte WAV header**, not of the file: a streamed hash cannot cover a header whose length field is only known at the end.
It is `tail -c +45 a.wav | sha256sum`, and `sha256sum a.wav` of the same file is another number: the old audio hashes quoted in this file and in `docs/p3/bug-classes.md` (`890935c5492c...` for `ng`) are of the file; the matrix's run cache key moved to `v2-pcm-hash` and `--reuse-new`
refuses an evidence directory of the old format, so a hash of one kind is never compared with the other. A binary without `P4PC_AUDIO_HASH` (anything built before this change: detected by the string in the exe) still works: it writes the WAV (bounded by the cap), `rrun-remote.sh` hashes the PCM of the file after the run and removes the file
unless it was asked for. Whenever the game's stream hash and a kept file both exist, `rrun-remote.sh` compares them (`audio a.wav: the game's stream hash equals the hash of the file's PCM`, or `AUDIO HASH MISMATCH`).

**2. The guard before a start.** `rrun-slot.sh` (`probe` and `run`), `rrun-remote.sh`, `rbuild-remote.sh` and `rbuild-probe.sh` run `du -sx ~/orpheus` (`-x`: one filesystem, so the container overlay mounts under `~/orpheus/podman` are not counted twice; 0.08-0.15 s on the hosts) **with `--exclude='*/overlay/*/merged'`** (buildq, 2026-12-14: the merged mount of a *running* podman container, `<graphroot>/overlay/<id>/merged`, is a second view of layers already counted in `diff/`; ~/orpheus on <shared-host> was reported as 39-45 GB (really 18 GB) while containers were up. On the <shared-host> checked on 12/14, with a build container up and 3.8 GB under its `merged`, plain `du -sx` already skipped the mount (18516 MB with and without the exclusion), so the exclusion makes the guard independent of how du treats that mount rather than changing today's number)
and **refuse to start above `ORPHEUS_DISK_LIMIT_GB` (25)**: exit **76**, `disk guard: ~/orpheus on <host> is 27.3 GB (du -sx), over the 25 GB limit (the rule is 30 GB in all)` and the largest directories (`du -x --max-depth=2`, top 12). The probes answer `NOSETUP disk guard: ...`, so
`rrun.sh` and `rbuild.sh --any-host` skip a host that is over and use the next one (all over: `rrun.sh` retries three times and exits 76; the matrix reports the run as an error with the reason, not as a failure of the game). `rrun.sh --host H` / `rbuild.sh --host H` exit 76.
`ORPHEUS_DISK_LIMIT_GB=N` in the caller's environment lowers the limit for that run (tests). `bash tools/p3/remote/rdisk.sh [HOST...]` (read-only) shows `~/orpheus` per host against the limit, the largest directories, the run directories and wine prefixes with age and owner, and
the sibling build homes `~/orpheus-*` that <build-host> keeps outside `~/orpheus` (not part of the rule).

**3. The caps while a run goes.** `rrun-remote.sh` samples the size of the run directory plus its wine prefix (`~/orpheus/wine/<tag>`, 1.4 GB) every second: over `RUN_CAP_MB` (`rrun.sh --cap-gb N` / `--cap-mb N`, `ORPHEUS_RUN_CAP_GB`; default **4 GB**: 4 slots of it, the container store and the disc image stay under the 30 GB) it kills the container
(`podman kill orpheus-run-<tag>`, a name of ours), removes the big files of the run directory (over 64 MB; `disk-cap.txt` lists them, so `rrun.sh` does not fetch them) and exits **77** (`rrun.sh: <host>: DISK CAP (exit 77): ...`). Every 30 s it also checks `~/orpheus` against 30 GB (`ORPHEUS_DISK_HARD_GB`)
and kills its own run the same way. The wine prefix is removed at the end of every run, also after a kill.

**4. Cleaning.** `rrun.sh` removes the run directory after the fetch on <shared-host> and <build-host> (as before; `--keep` keeps it); `matrix.py` removes each run's directory, wine prefix and owner mark the moment its files are copied (`sweep`, also for an error). At the end of a matrix run
(`prepush.sh` and `nightly.sh` run the same code) **`tidy_homes` is the default**, on every build host under the host's build lock (`~/orpheus/.build.lock`: never while a build is running): (a) the matrix's own build home (`~/orpheus-matrix`, <shared-host> `~/orpheus/orpheus-matrix`: the
incremental builds of the next night) is **never aged out but capped** at `MATRIX_HOME_MAX_GB` (6 GB; its oldest `mx-*` build directory, by `.ninja_log`, goes first); (b) **every other build home** (a directory with `bin/rbuild-remote.sh`, which each `rbuild.sh` rewrites, so its age is the last build) **that no build has used for
a day** (`MATRIX_HOME_DAYS`) is removed: a home is a cache, the next `rbuild.sh` makes it again (a cold build, 5-18 minutes); (c) the leftovers of killed runs, older than 3 hours with no container of that name: the matrix's own run directories (tags `mx*`), their owner marks and any wine prefix (a run removes its own at the end).
Run directories of other users are never touched. `--clean-homes` removes the matrix's whole home, `--no-clean-homes` does nothing, `MATRIX_TIDY_DRY=1` only lists what would go (no lock needed; on <build-host> at 23:07 it listed 16 build homes of 31-53 hours, 8.9 GB, and nothing on <shared-host>). The local cache of the matrix (`<evidence>/cache`: `bins/` and `runs/`)
has a size cap too (`MATRIX_CACHE_MAX_GB`, 3; the oldest runs go first, then the oldest binaries) besides its 10 binaries and 30 days. `matrix.log` and `disk.txt` of an evidence directory say `~/orpheus` of every host at the start and at the end of the run.

| exit code | where | meaning |
|---|---|---|
| 76 | `rrun.sh`, `rbuild.sh` (and `rrun-slot.sh run`, `rrun-remote.sh`, `rbuild-remote.sh`) | the disk guard: `~/orpheus` is over 25 GB, nothing was started |
| 77 | `rrun.sh` (`rrun-remote.sh`) | the run directory (with its wine prefix) passed its cap, or `~/orpheus` passed 30 GB, while the game ran: the game was killed |
| 3, 4, 75 | unchanged | busy / no host / still busy after the wait |

**Proof (2026-12-06 22:28-23:06 EST; evidence `<evidence>/`: `runs/`, `prepush-1.*`, `matrix-final*`; the prepush's own is `matrix/prepush-20261206-223704-a58c5ee/`).**
* *The stream hash is the hash of the PCM, on all three targets.* `title-idle.route` (6,361 flips) with `P4PC_AUDIO_DUMP=a.wav --keep-wav`: the WAV is 41,763,364 bytes, `tail -c +45 a.wav | sha256sum` = `c772874ddb0e...` (41,763,320 bytes, 20,881,660 samples) = the game's stream hash, on Linux (<shared-host>), win64 and win32 (both under Wine, <shared-host>);
  `sha256sum a.wav` is `85749da55251...` on all of them; `audio_cmp.py` reads the kept WAV (0 differing samples against itself). The same route with `--no-wav`: the same `c772874ddb0e...` on Linux, win64 and win32, and the run directory on the host is 68 KB (no WAV). `newgame-4-18-exit.route` (`ng`) on Linux with `--keep-wav`:
  343,959,660 bytes, the whole-file `890935c5492c...` this file quotes (so the game's audio is unchanged), PCM hash `e261520cc756...` (343,959,616 bytes) = the stream hash; in the prepush `ng` is `e261520cc756` on lx, w32 and w64 and `visit` `e54cd351ebb6`. A binary without the feature (the control of that prepush, `507cb33`)
  gives the same hashes by the fallback (WAV written, hashed, removed): `vs control: identical`.
* *The dump is dropped past a limit.* `ORPHEUS_AUDIO_KEEP_MB=20` on the 41.8 MB route: `p4snd: audio dump passed P4PC_AUDIO_DUMP_MAX_MB=20: removed, the P4PC_AUDIO_HASH goes on` on Linux and under Wine (win64), no WAV on the host, the same hash.
* *The run cap.* `rrun.sh --keep-wav --cap-mb 5` on that route: `DISK CAP (exit 77): the run directory (with its wine prefix) is ... MB, over the per-run cap of 5 MB`, the game killed after 2.1 s with 19.7 MB of the WAV written, `rrun.sh` exit 77, the WAV removed from the host before the fetch.
* *The guard.* `ORPHEUS_DISK_LIMIT_GB=1` against <shared-host> (10.0 GB): the probe says `NOSETUP disk guard: ~/orpheus on p4pc-<shared-host> is 10.0 GB (du -sx), over the 1 GB limit`, `rrun.sh --host <shared-host>` prints the message and the largest directories and exits 76 with nothing run; with every host over the limit `rrun.sh` skipped <shared-host> and <build-host>,
  went to <picture-host>, was refused there three times and exited 76 after 22 s (no endless loop).
* *The cleaning.* A scratch build home 3 days old (`bin/rbuild-remote.sh`) and a wine prefix 3 days old on <shared-host> were removed by `tidy_homes`, a fresh home, a home without `bin/rbuild-remote.sh` and a fresh prefix were kept; the matrix home's cap removed the oldest build directory (by `.ninja_log`, not by the directory's mtime) first.
  A matrix run's directories and wine prefixes were gone from the host the moment it ended (`ls ~/orpheus/run ~/orpheus/wine` on <build-host> after the w32 runs: none of its tags). The real tidy of the hosts did not run in the proof: both build locks were held by other users' builds (`tidy ...: busy ... not tidied`, as designed).
* *The full guard.* `prepush.sh` (three targets, smoke set, control `507cb33`) on `a58c5ee`: **`PREPUSH PASS: 2 route(s) x lx,w32,w64: ... vs control: identical`**, 6 of 6 runs, 1,534 s (the builds waited for the busy hosts: lx 748 s, w32 553 s, w64 900 s); `~/orpheus` at the start / end: <build-host> 14.0 / 11.1 GB, <shared-host> 10.1 / 10.1 GB (`disk.txt`).
  Then the final scripts (`11b6798`; only `tools/` and `docs/` differ from `a58c5ee`) on the same three binaries with `matrix.py --bin`: `MATRIX PASS`, 74 s.
* *Found on the way.* A matrix run of another user (tag `mx5d9e1`, owner mark `batch-1e391a`) left run directories on <build-host>: `mx5d9e1-n-l10bt-w32` 4.3 GB (a WAV of 4,479,412,580 bytes: that win32 run did not end by itself and ran to its time limit), `mx5d9e1-n-gc-lx` 958 MB; `~/orpheus` there was 16.3 GB at 22:33 with them and two wine prefixes. They are not touched here; the tidy removes a leftover like that after 3 hours.

## What the hosts need, and what was found

* **<picture-host>**: `p4pc-ci` was already there (same image id as <build-host>); podman's default network (pasta) fails to start a container there ("Failed to mount empty tmpfs"), hence `--network=none`;
  SELinux is enforcing, hence `--security-opt label=disable` on the bind mount; the render node is mode 666, so no group setup is needed. Nothing was installed on the host, no sudo.
* **<shared-host>** (root, Ubuntu 24.04, podman 4.9, no GPU; shared with another project: its repositories, work directories and jobs are not touched) and **<build-host>** as run hosts: see [Run hosts](#run-hosts-which-host-limits-and-why-it-is-the-same-game); `rsetup.sh` made them.
* **Where things are**: `~/orpheus/` on the hosts and nowhere else (<build-host>: `src build p4pin izroot bin`, about 0.5 GB; <picture-host>: `iso` 4.3 GB, `bin run home`). Containers are named `orpheus-*`.
  Nothing outside those directories is written, stopped or removed.
* **The disc image** was copied once: `scp` of `Shin Megami Tensei - Persona 3 FES (USA).iso` to `<picture-host>:~/orpheus/iso/p3fes-usa.iso` (4,594,302,976 bytes, SHA-1
  `0c596450c0fd021bde3120748ba448a25ffe5fa7` equal on both sides; 169 s). The game's loader needs `SLUS_216.21` in its root, as before.
* **Sizes and times** (cold, the shared hosts at load 5-8 and 10): first sync 15 s (7,198 files, 152 MB); later syncs 2-5 s; cold build 659 steps **510 s** (`-j2`, niced); rebuild with nothing
  changed 2.3 s; a working-tree build after 190 changed files (generated tables included) 158 s, and back to the commit 137 s, with the **same binary bit for bit** as the cold build
  (sha256 `a22882465a1a...`); binary fetch 4.5 s (10.7 MB); copy to the laptop 1-2 s; the title menu (flip ~1500-1700) comes after about a minute of real time at 30 flips/s.

## Proof (`--head`: commit `e634a89`, then main `43a475d`, which builds to the same title)

`rbuild.sh --head`, then `rrun.sh` with the script above: the game boots, plays the logos and the opening movie and reaches the title menu on the Radeon:
`p4gl: OpenGL ES 3.2 Mesa 25.0.7-2+deb13u1, AMD Radeon Graphics (radeonsi, renoir, ACO, DRM 3.64, 7.2.8-200.fc44.x86_64)`.
Screenshots: `<shots>/remote-title2_1250.png` ("PRESS ANY BUTTON") and `remote-title2_1700.png` (The Journey / The Answer).

Frame times (the `p4diag: perf` lines; same binary, scripted input; title menu steady state unless said otherwise):

| run | flips/s | avg flip | p99 | game-thread CPU per flip |
|---|---|---|---|---|
| radeonsi, real time (30 Hz pacing) | 30.0 | 33.3 ms | 34 ms | 1.6 ms |
| radeonsi, `P4PC_TURBO=1` (flat out) | 720 | 1.4 ms | 4 ms | 1.3 ms |
| llvmpipe on <picture-host>, `P4PC_TURBO=1` | 170 | 5.9 ms | 10 ms | 1.9 ms |
| llvmpipe in WSL (24 threads), `P4PC_TURBO=1` | 150-170 | 5.9-6.8 ms | 14-20 ms | 2.5-2.8 ms |
| llvmpipe in WSL, real time | 29.9 | 33.4 ms | 36 ms | 2.5 ms |
| radeonsi, `P4PC_TURBO=1`, dorm lobby scene (3D, Mitsuru; `f15:r6`) | 1,800-3,000 | 0.3-0.5 ms | 2-8 ms | 0.2-0.3 ms |
| llvmpipe on <picture-host>, `P4PC_TURBO=1`, same scene | 82-104 | 9.6-12.2 ms | 22-25 ms | 2.9-4.5 ms |

llvmpipe on <picture-host> in real time (7-8 flips/s) is not a measurement: its rasteriser threads run at nice 15 beside the other users' niced test runs. No older WSL log has `p4diag: perf` lines, so
the WSL rows were produced by running the <build-host>-built binary there (`<remote>/wsl_llvmpipe.sh`, a scratch directory in `/tmp`, nothing of `~/orp` touched).

## Open

* The New Game script to the dorm lobby (`ap_scene.txt` with `P4PC_MC_NO_CARD=1`, `P4PC_TURBO=1`) renders the Mitsuru scene (`remote-dorm-gpu_11500.png`) on the Radeon. At `e634a89` it then dies at flip 12120,
  area `f7:r2` (SIGSEGV, address 0x24, right after `TRAP func_004b45b0`): the same flip in two runs at different speeds, so it is the game's state, not the GPU or the host. At `4c38905`/`43a475d`
  the same script gets to the same place and the game stops flipping after `itfPnlRelease()` (no more `p4diag: perf` lines; `remote-main-dorm.out`): that script may no longer fit the dialogue-choice flow.
* The build is of the committed tree or of the working tree as it is at that moment; another user's half-edited files go into a working-tree build. Use `--head` for a result that must be reproducible.
