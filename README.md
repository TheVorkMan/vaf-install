# vaf-install

One payload for the three things Vue needs before it boots its own menu instead
of the error screen:

| What | File in the archive | Where it lands |
| --- | --- | --- |
| the image Vue mounts | `download0.dat.zip` (a zip of `download0.dat`) | `/user/download/CUSA00960/download0.dat` |
| the fake-auth localStorage | `localstorage.aes` (208 bytes) | inside the console's own save |
| the tile the console shows | `icon0.png` | `/user/appmeta/CUSA00960/icon0.png` |

The payload is a freestanding ELF for elfldr and GoldHEN's payload launcher.
It is not part of an app: it runs in the loader's process, writes the files the
console is supposed to have, and reports every step in one log file.

## Where the files come from

Two sources, in this order:

1. **A folder on `/data`**, put there by hand:

   ```
   /data/payloads/vaf-install/download0.dat.zip
   /data/payloads/vaf-install/localstorage.aes
   /data/payloads/vaf-install/icon0.png
   ```

   `/data/vaf-install/` is accepted as well. The folder is a local install: the
   payload downloads nothing, installs what is there, and skips the files that
   are not. That is the way to install when the console has no internet, or when
   the release has to be taken from a USB stick first.

2. **The release archive over HTTPS**, when no local folder exists. The archive
   is laid out flat and holds the same three files:

   ```
   download0.dat.zip
   localstorage.aes
   icon0.png
   ```

   It is downloaded into memory and read there -- the archive itself is never
   written to disk, only the files inside it are. The URL is baked in at build
   time:

   ```sh
   ./build.sh https://files.catbox.moe/<file>.zip
   ```

   The default in `src/main.c` is a catbox placeholder; build with your own URL
   (or edit `VAF_ARCHIVE_URL`) before shipping the payload.

A file that is in neither place is skipped, not an error: an archive may carry
only the image, and a console may already have the save.

## What it does

1. **The image.** Streams `download0.dat` out of `download0.dat.zip` into
   `/user/download/CUSA00960/download0.dat.part`, renames it over the old image
   only when every byte was written, checks the size and four bytes of the image
   itself, deletes `download0_info.dat`, and stops if the file did not land where
   Vue reads it. It refuses to run while the app has the image mounted, so it
   must run with Vue closed.
2. **The save**, only if the image step did not fail. Finds the save folder of
   the user Vue runs under, unseals that save's key through `/dev/sbl_srv`, copies
   the image to `/data/payloads/vaf-install-work/`, mounts the copy through
   `libSceFsInternalForVsh.sprx` (`sceFsMountSaveData`, the call Apollo makes),
   writes `localstorage.aes` inside the mounted filesystem, reads it back,
   unmounts, and only then puts the image back. The key, `param.sfo` and the
   keystone are not touched: the save stays the one the console made.
3. **The icon.** Writes `icon0.png` beside the old one, reads it back, and
   renames it over `/user/appmeta/CUSA00960/icon0.png`. A console without the
   appmeta folder skips the icon.

A failing step stops the run before the next one, so a console never ends up
with a save pointing at an image that is not there. Every replaced file is
written as `.part`, read back, and renamed: a run that dies half way leaves the
old file in place.

## The report

One file, `/data/payloads/vaf-install.log`, rewritten on every run. Every line is
prefixed with the step that printed it (`[main]`, `[image]`, `[save]`, `[icon]`,
`[http]`), and the same lines go to the console klog. The last line of a good
run is `done: reboot the console, then open Vue`.

A good run with a local folder looks like this:

```
[main] vaf-install: the image, the save and the icon
[main] local folder: /data/payloads/vaf-install (nothing is downloaded)
[main] /data/payloads/vaf-install/download0.dat.zip: 2846712 bytes
[main] /data/payloads/vaf-install/localstorage.aes: 208 bytes
[main] /data/payloads/vaf-install/icon0.png: 41209 bytes
[image] /user/download/CUSA00960 holds download0.dat (268435456 bytes)
[image] image: /user/download/CUSA00960/download0.dat
[image] installed /user/download/CUSA00960/download0.dat (268435456 bytes)
[save] save folder: /user/home/<uid>/savedata/CUSA00960
[save] installed /user/home/<uid>/savedata/CUSA00960/sdimg_localstorage.aes (3145728 bytes)
[icon] installed /user/appmeta/CUSA00960/icon0.png (41209 bytes)
[main] done: reboot the console, then open Vue
```

The save step needs a save that exists and belongs to this console. A console
where Vue never ran has none: run the payload (the image goes in), open Vue once
so it creates the save, close it, and run the payload again -- the save and the
icon then go in.

## Build

The ELF is freestanding: no SDK, no libc, only the host gcc, plus python3 for
the ELF check.

```sh
./build.sh                                     # default URL
./build.sh https://files.catbox.moe/xxxxx.zip  # another archive baked in
make                                           # build only
make check                                     # verify the ELF shape
make test                                      # archive reader on the PC
```

`make check` runs `tools/check_elf.py`, which verifies what elfldr requires:
ET_DYN, no interpreter, only `R_X86_64_RELATIVE` relocations, no undefined
symbols. `make test` builds the zip reader for the host and checks that the
three entries come out of a deflated and a stored archive byte for byte, and
that a truncated one is refused.

## How the download works

The payload carries no TLS. The download goes through the console's own network
stack -- `libSceNet`, `libSceSsl`, `libSceHttp` -- resolved at run time: the
symbols are looked up in every module the process already has, and the libraries
are loaded from `/system/common/lib` (and the other firmware library folders) if
they are not. The call order is the one the remote package installer uses;
certificate checks are switched off for this one request, because a console
whose clock is wrong fails the not-before check on a good certificate and the
archive carries no credentials.

If the network stack cannot be reached at all, the report names the missing
call and `main` prints where to put the files instead. That fallback is the
supported path; the download is a convenience.

## Files

| File | What it is |
| --- | --- |
| `src/main.c` | chooses the local folder or the download, runs the three steps |
| `src/image.c` | the image step, from the zipped image into `/user/download` |
| `src/save.c` | the save step: mount the copy, write inside, put it back |
| `src/icon.c` | the icon step, `/user/appmeta/CUSA00960/icon0.png` |
| `src/http.c` | HTTPS GET through the console libraries |
| `src/archive.c` | picks the three entries out of the release archive |
| `src/unzip.c`, `src/inflate.c` | the zip reader and DEFLATE decoder |
| `src/log.c` | the report file and the klog |
| `src/ps4/` | the freestanding runtime: syscalls, string, malloc, entry point |
| `tools/check_elf.py` | checks the ELF is what elfldr loads |
| `build.sh` | build and check in one step |

## Not covered

Everything that needs the console: writing under `/user`, loading the private
save library, mounting the image copy, writing inside a mounted PFS, the
download through the console's HTTP stack, and whether Vue picks up the new
files on the next start. On a PC only the build and the ELF shape are checked.

## License

GPL-3.0, see `LICENSE`.
