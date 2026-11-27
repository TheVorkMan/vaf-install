# vaf-install

One payload for the three things Vue needs before it boots its own menu instead
of the error screen, plus the fake-signin payload it can start afterwards:

| What | File in the archive | Where it lands |
| --- | --- | --- |
| the image Vue mounts | `download0.dat.zip` (a zip of `download0.dat`) | `/user/download/CUSA00960/download0.dat` |
| the fake-auth localStorage | `localstorage.aes` (208 bytes) | inside the console's own save |
| the tile the console shows | `icon0.png` | `/user/appmeta/CUSA00960/icon0.png` |
| the picture behind that tile | `pic1.png` | `/user/appmeta/CUSA00960/pic1.png` |
| the fake-signin payload | `fake-signin.bin` | `/data/payloads/fake-signin.bin` |

The payload is a freestanding ELF for elfldr and GoldHEN's payload launcher.
It is not part of an app: it runs in the loader's process, writes the files the
console is supposed to have, and reports every step in one log file.

## Where the files come from

Three sources, in this order:

1. **The release archive, already on the console**, when it is put in one of the
   local folders:

   ```
   /data/vaf-install/vaf-install.zip
   /mnt/usb0/vaf-install/vaf-install.zip
   ```

   It wins over everything else: the files come out of the archive and the single
   files next to it are not read at all. The archive is read whole into memory
   (up to 192 MB) and is never written to disk. This is the source that matches
   the release asset byte for byte, so a run from a USB stick installs exactly
   what the download would.

2. **A folder with the files in it**, put there by hand:

   ```
   /data/payloads/vaf-install/download0.dat.zip
   /data/payloads/vaf-install/localstorage.aes
   /data/payloads/vaf-install/icon0.png
   /data/payloads/vaf-install/pic1.png
   /data/payloads/vaf-install/fake-signin.bin
   ```

   `/mnt/usb0/vaf-install/` and `/data/vaf-install/` are accepted as well, and
   the first folder that holds at least one of these files is the one used. A
   folder that is there but empty is not a source: the primary folder always
   exists, because the report and the save's work folder live in it. A local
   folder means the payload downloads nothing, installs what is there, and skips
   the files that are not. That is the way to install when the console has no
   internet, or when the release has to be taken from a USB stick first.

3. **The release archive over HTTPS**, when there is no local folder and no
   local archive. The archive is laid out flat and holds the same four files:

   ```
   download0.dat.zip
   localstorage.aes
   icon0.png
   pic1.png
   fake-signin.bin
   ```

   `fake-signin.bin` is earthonion's fake sign-in payload, the one that stops the
   PSN prompt, and it is the only file in the archive that is not about
   installing Vue itself.

   It is downloaded into memory and read there -- the archive itself is never
   written to disk, only the files inside it are. Two URLs are baked in at build
   time and tried in order; the shipped ELF carries:

   ```
   https://github.com/TheVorkMan/vue-after-slop/releases/latest/download/vaf-install.zip
   http://192.168.0.67:8000/vaf-install.zip
   ```

   The first is the GitHub release asset. The second is this machine serving its
   build folder -- `python3 -m http.server 8000` in the folder that holds the
   release -- plain HTTP on the local network: no TLS, no DNS, nothing between
   the console and the PC, so it installs even when the console cannot reach
   GitHub at all. Built with no arguments, the ELF carries no URL at all and the
   build says so; the release build passes both.

   GitHub answers that URL with a `302` to
   `release-assets.githubusercontent.com`, so the payload follows redirects
   itself: `301`, `302`, `303`, `307` and `308`, absolute or relative `Location`,
   at most five hops, a fresh connection and request for each one. Both hosts
   serve RSA certificates, which is what the console's TLS stack can negotiate.

   A host whose certificate is ECDSA-only -- x0.at, catbox and most of the free
   upload services today -- does not work on the console: its TLS stack has the
   RSA ciphers only, the handshake dies, and `sceHttpSendRequest` reports
   `0x8041013D` (`SCE_NET_ERROR_ECONNREFUSED`). The same code comes back when the
   request never reached the host at all -- a DNS answer nothing listens on, or a
   network that drops the host -- which is what a console without a working route
   to GitHub reports. Find a host the console can actually reach before blaming
   the certificate.

A file that is in neither place is skipped, not an error: an archive may carry
only the image, and a console may already have the save.

## What it does

1. **The image.** Streams `download0.dat` out of `download0.dat.zip` into
   `/user/download/CUSA00960/download0.dat.part`, renames it over the old image
   only when every byte was written, checks the size and four bytes of the image
   itself, deletes `download0_info.dat`, and stops if the file did not land where
   Vue reads it. The folder is made when it is missing, and nothing checks
   whether the app has the image mounted, so it must run with Vue closed.
2. **The save**, only if the image step did not fail. Finds the save folder of
   the user Vue runs under, unseals that save's key through `/dev/sbl_srv`, copies
   the image to `/data/payloads/vaf-install-work/`, mounts the copy through
   `libSceFsInternalForVsh.sprx` (`sceFsMountSaveData`, the call Apollo makes),
   writes `localstorage.aes` inside the mounted filesystem, reads it back,
   unmounts, and only then puts the image back. The key, `param.sfo` and the
   keystone are not touched: the save stays the one the console made.
3. **The tile art and the payload.** Three rows of one table (`FILES` in
   `src/main.c`): `icon0.png` and `pic1.png` into `/user/appmeta/CUSA00960`, the
   folder the console reads the tile from, and `fake-signin.bin` into
   `/data/payloads`, the folder Vue's Payloads screen lists. Each is written as
   `.part` and renamed, and every folder is made when it is missing. The console
   draws a pre-rendered `icon0.dds` / `pic1.dds` in preference to the `.png`, so a
   stale pair is deleted once the pictures are in place. No read-back and no check
   of the contents: the bytes are what the archive had.
   This step runs last, so a file that cannot be written is a line in the report
   rather than a failed install; the payload itself is started from the Payloads
   screen (or with elfldr on 9021), not by this payload.

A failed image or save stops the run before the next step, so a console never
ends up with a save pointing at an image that is not there; a failed icon or
payload only marks the run failed. Every file is written as `.part` and renamed
over the old one: a run that dies half way leaves what was already there.

## The report

One file, `/data/vaf-install/vaf-install.log`, rewritten on every run. The folder
is made when it is missing, because the save step keeps its work copy there too. Every line is
prefixed with the step that printed it (`[main]`, `[image]`, `[save]`, `[files]`,
`[http]`), and the same lines go to the console klog. The last line of a good
run is `done: reboot the console, then open Vue`.

Every step also shows a notification -- the console's own toast, which a
full-screen app may hide -- in the same order as the run: that it started and
where the log is, the source it picked and the files it found there, the step that
failed, and `VAF installed, happy jelbreking!` at the end. The
toast is a short summary; the report file has the detail.

A good run with a local folder looks like this:

```
[main] vaf-install: the image, the save, the icon and the payload
[main] archive URL: none built in
[main] local folder: /data/payloads/vaf-install (nothing is downloaded)
[main] local files: download0.dat.zip, localstorage.aes, icon0.png, pic1.png, fake-signin.bin
[main] /data/payloads/vaf-install/download0.dat.zip: 2846712 bytes
[main] /data/payloads/vaf-install/localstorage.aes: 208 bytes
[main] /data/payloads/vaf-install/icon0.png: 41209 bytes
[main] /data/payloads/vaf-install/pic1.png: 451298 bytes
[main] /data/payloads/vaf-install/fake-signin.bin: 107876 bytes
[image] image: /user/download/CUSA00960/download0.dat
[image] installed /user/download/CUSA00960/download0.dat (268435456 bytes)
[save] save folder: /user/home/<uid>/savedata/CUSA00960
[save] installed /user/home/<uid>/savedata/CUSA00960/sdimg_localstorage.aes (3145728 bytes)
[files] installed /user/appmeta/CUSA00960/icon0.png (41209 bytes)
[files] removed /user/appmeta/CUSA00960/icon0.dds
[files] installed /user/appmeta/CUSA00960/pic1.png (451298 bytes)
[files] removed /user/appmeta/CUSA00960/pic1.dds
[files] installed /data/payloads/fake-signin.bin (107876 bytes)
[main] done: reboot the console, then open Vue
```

The save step needs a save that exists and belongs to this console. A console
where Vue never ran has none: run the payload (the image goes in), open Vue once
so it creates the save, close it, and run the payload again -- the save and the
icon then go in.

## Build

The ELF is freestanding: no SDK, no libc, only the host gcc. It is written to
`build/vaf-install.elf`.

```sh
./build.sh                                     # no URL: local files only, and it warns
./build.sh http://192.168.1.10:8000/vaf.zip    # another archive baked in
./build.sh http://192.168.1.10:8000/vaf.zip https://example.com/vaf.zip  # plus a fallback
./build.sh https://github.com/TheVorkMan/vue-after-slop/releases/latest/download/vaf-install.zip \
           http://192.168.2.135:8000/vaf-install.zip
                                               # the release build: both URLs baked in
make                                           # build only
make clean                                     # remove build/
```

Without a URL the build prints `warning: no archive URL given -- the ELF installs
from the local files only`. Such an ELF still installs from `vaf-install.zip` or
from the single files in a local folder; it just cannot download anything. The
ELF that ships is built with both URLs.

## How the download works

The payload carries no TLS. The download goes through the console's own network
stack -- `libSceNet`, `libSceSsl`, `libSceHttp` -- resolved at run time: the
symbols are looked up in every module the process already has, and the libraries
are loaded from `/system/common/lib` (and the other firmware library folders) if
they are not. The call order is the one the remote package installer uses;
certificate checks are switched off for this one request, because a console
whose clock is wrong fails the not-before check on a good certificate and the
archive carries no credentials.

The certificate checks are switched off twice: `sceHttpsDisableOption(tmpl,
0x3F)` on the template, and `sceHttpsSetSslCallback` with a callback that returns
1 whatever the system decided. The callback is the one that matters on a console
running the payload inside GoldHEN: it refuses `sceHttpsDisableOption` outright
with `0x8043506B` ("not allowed under this policy"), and without the callback the
handshake ends with `0x8095F00C` (`SCE_SSL_ERROR_*`, certificate rejected).
When a request still fails, the report carries the SSL layer's own code:

```
[http] the system rejected the certificate (0x00000020), accepting it
[http] ssl error 1, detail 0x00000000
```

A `3xx` answer is followed by hand: the `Location` header is read through
`sceHttpGetAllResponseHeaders`, resolved against the URL that was asked for
(absolute, `//host/path`, `/path`, `?query` or a sibling path), and fetched with
a new connection and request. The response header buffer is raised to 8 KB
first -- the library's default is 5000 bytes, GitHub's `302` is 5726 of them (a
4 KB `content-security-policy` line among them), and without the raise the
request dies with `0x80431073` (`SCE_HTTP_ERROR_TOO_LARGE_RESPONSE_HEADER`). Every
hop is a line in the report:

```
[http] 302: https://release-assets.githubusercontent.com/github-production-release-asset/...
```

If the network stack cannot be reached at all, the report names the missing
call and `main` prints where to put the files instead. That fallback is the
supported path; the download is a convenience.

## Files

| File | What it is |
| --- | --- |
| `src/main.c` | chooses the local folder or the download, runs the five steps |
| `src/image.c` | the image step, from the zipped image into `/user/download` |
| `src/save.c` | the save step: mount the copy, write inside, put it back |
| `src/files.c` | putting a file in place: `.part`, rename, folder created |
| `src/defaults.h` | the folders, names, limits and URLs that are shared |
| `src/http.c` | HTTPS GET through the console libraries |
| `src/archive_entries.c` | picks the named entries out of the release archive |
| `src/unzip.c`, `src/inflate.c` | the zip reader and DEFLATE decoder |
| `src/log.c` | the report file and the klog |
| `src/notify.c` | the on-screen notification |
| `src/ps4/` | the freestanding runtime: syscalls, string, malloc, entry point |
| `build.sh` | builds `build/vaf-install.elf` in one step |

## Not covered

Everything that needs the console: writing under `/user`, loading the private
save library, mounting the image copy, writing inside a mounted PFS, the
download through the console's HTTP stack, and whether Vue picks up the new
files on the next start. On a PC only the build is checked.

## Credits

The payload is written for [Vue-After-Slop](https://github.com/TheVorkMan/vue-after-slop),
a fork of [Vue-After-Free](https://github.com/Vuemony/vue-after-free), and carries
no third-party code: the freestanding runtime in `src/ps4/`, the zip reader with
its DEFLATE decoder, the HTTP step, the save step and this README are all in this
repository.

What it installs is made by that fork's build:

| Piece | Where it comes from |
| --- | --- |
| `download0.dat` | Vue-After-Slop: the jailbreak image, built from its `src/` by its `tools/build.sh` |
| `localstorage.aes` | Vue-After-Slop: its `src/savedata/localstorage`, encrypted by its `src/tools/encrypt_aes_files.py` |
| `icon0.png`, `pic1.png` | Vue-After-Slop: its `src/icon/` |
| `fake-signin.bin` | [np-fake-signin](https://github.com/Vuemony/vue-after-free/blob/main/README.md#np-fake-signin), by Vuemony |
| the tile steps -- `icon0.png` in `/user/appmeta`, then a reboot | the install guide in the Vue-After-Free README |

The exploit chain those files feed -- the CVE-2017-7117 userland with Afterglow
and Lapse -- is the work of the Vue-After-Free and Vue-After-Slop contributors;
that project's README lists them, along with `well0nez/afterglow-web` for the
13.02/13.04 offsets.

## License

GPL-3.0, see `LICENSE`.
