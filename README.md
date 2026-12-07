# vaf-install

Payload that installs everything needed for Vue-After-Free exploit implementations - including download0.dat image and other additional files. Can also block Vue update installation.

Install package consists of:

| File in package | What it is | Copied to |
| --- | --- | --- |
| `download0.dat.zip` | Zipped 256MB download0 image | `/user/download/CUSA00960/download0.dat` |
| `localstorage.aes` | Save patch which is only 208 bytes (only in a `--with-save` build) | inside the Vue's own save |
| `icon0.png` | Tile icon | `/user/appmeta/CUSA00960/icon0.png` |
| `pic1.png` | Splash picture | `/user/appmeta/CUSA00960/pic1.png` |
| `pic1.dds` | Pre-rendered splash | `/user/appmeta/CUSA00960/pic1.dds` |
| `localstorage.aes` | Save patch which is only 208 bytes (only in a `--with-save` build) | inside the Vue's own save |

Update block is off by default - without `--with-guard` build option the payload won't change title's patch folder.

To unblock it - see [user-update-blocker](https://github.com/TheVorkMan/user-update-blocker)

## Where does it gets files

1. **Online**

    Archive is downloaded into memory and read there. The archive or it's contents itself is never
    written to disk, only the files inside it are to corresponding locations. URLs are baked in at build
    time and tried in order. If none are baked at build - falls back to local directories.

    HTTPS module in this payload was tuned specifically for GitHub releases page, and will work with it unless they add more checks.
    Main difficulty was getting through redirect codes (3xx) and cerificates. Doesn't really support catbox, x0.at and similiar file-sharings due to payload being unable to access websites with ECDSA-only certificates.
      

2. **Locally** (USB, /data)

    Two ways to do that -- `vaf-install.zip` or standalone files in directory.

    If local files EXIST somewhere, the Online part will be skipped entirely and local files will be used instead.

    Zip archive: if placed in `/data/vaf-install` or on root of USB storage in `vaf-install` folder, zip archive will be used as how Online way does it. Standalone files will be ignored.

    Standalone files: `download0.dat.zip`, `localstorage.aes` (only for a `--with-save` build), `icon0.png`, `pic1.png`, `pic1.dds` can be also placed in `/data/vaf-install` or `vaf-install` in the root of USB storage. If there no .zip archive - they'll be used instead.

    If some files are not present - they'll be just skipped entirely and will be not installed nor removed.

## Build

The payload doesn't require SDK to build. Script produces `.bin` version as default, but `.elf` build for elfldr can be enabled.

```sh
./build.sh                                     # local files only, binary then gets written in build/
./build.sh http://192.168.x.xxx:8000/vaf.zip   # Address 
./build.sh http://192.168.1.10:8000/vaf.zip https://example.com/vaf.zip  # You can add a fallback ip
./build.sh https://github.com/TheVorkMan/vue-after-slop/releases/latest/download/vaf-install.zip
./build.sh --with-save                         # also enables save patch functionality
./build.sh --with-guard                        # locks the patch folder against updates
./build.sh --with-elf                          # build elf alongside bin
```

## Log

Payload also log writes into `/data/vaf-install/vaf-install.log`, and logs errors. Check it if something fails.

# Credits

Utilises parts of these projects:

- [garlic-worker](https://github.com/earthonion/garlic-worker) by [earthonion](https://github.com/earthonion)
- [ps4_remote_pkg_installer](https://github.com/flatz/ps4_remote_pkg_installer) by [flatz](https://github.com/flatz)
- "Update Guard" by [XxXJoker13XxX](https://github.com/Salru13)
- And many others that contributed and LLM was basing it's code on.
