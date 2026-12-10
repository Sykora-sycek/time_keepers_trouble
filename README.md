# TimeKeeper's Trouble

A 2D platformer written in C with [raylib](https://www.raylib.com/), in which you swap between the present and the past. It runs on desktop Linux and on a custom handheld (DRM/KMS, no window system).

The game was made as part of the bachelor thesis "Development of Embedded Linux Game Console" at the Prague University of Economics and Business, Faculty of Informatics and Statistics. The design files for the console (KiCad and 3D models) are in a separate repository: [CM5_Handheld](https://github.com/Sykora-sycek/CM5_Handheld).

## Controls

| Action            | Keyboard   | Gamepad          |
|-------------------|------------|------------------|
| Move              | ← / →      | D-pad left/right |
| Jump              | X          | A (south)        |
| Swap time         | Z          | X (west)         |
| Reset             | C          | Y (north)        |
| Pause menu        | Esc        | Start            |
| Menu navigate     | ↑ / ↓      | D-pad up/down    |
| Menu confirm      | Enter      | A / Select       |
| Volume up / down  | K / L      | L1 / R1          |

## Building

### Desktop (Linux)

The desktop build uses [premake](https://premake.github.io/). On the first run it downloads the raylib sources into `build/external/`.

```sh
cd build
./premake5 gmake
cd ..
make                 # debug build -> bin/Debug/
make config=release_x64   # release build -> bin/Release/
```

Run it from the repository root so that the `assets/` paths resolve:

```sh
./bin/Debug/time_keepers_trouble
```

### Handheld (DRM)

`Makefile.drm` builds against a system-installed raylib compiled for `PLATFORM_DRM` and enables the hardware-specific code (`HANDHELD_BUILD=1`): reading the battery from a MAX17260 fuel gauge over I2C and a GPIO fault line via libgpiod. The hardware itself is documented in [CM5_Handheld](https://github.com/Sykora-sycek/CM5_Handheld).

Dependencies: raylib (DRM build), `libgbm`, `libdrm`, `libEGL`, `libGLESv2`, `libgpiod`.

```sh
make -f Makefile.drm
./TimeKeeper
```

## Project layout

```
src/            game source
assets/own/     original assets
assets/third_party/  third-party assets (see credits)
build/          premake config and binary
Makefile.drm    handheld build
```

## Credits

- Hero sprites, tiles and backgrounds: ["Platformer/Metroidvania Asset Pack"](https://o-lobster.itch.io/platformmetroidvania-pixel-art-asset-pack) by [o_lobster](https://o-lobster.itch.io/), licensed [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), in `assets/third_party/`
- Background music: Piano loops 006 efect octave long loop 120 bpm by josefpres -- https://freesound.org/s/882749/ -- License: Creative Commons 0
- Project scaffolding based on [raylib-quickstart](https://github.com/raylib-extras/raylib-quickstart) by Jeffery Myers (CC0)

## License

The source code and everything in `assets/own/` are released under the MIT license (see [LICENSE](LICENSE)).

`assets/third_party/` is not covered by the MIT license. Its files keep their own licenses:

- o_lobster's "Platformer/Metroidvania Asset Pack" (`hero_sprites/`, `tiles_bgs/`): [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)
- Background music by josefpres (`sound/`): [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/)
