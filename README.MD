# SpaceChase

![SpaceChase cover artwork](spacechase-cover.png)

[Play SpaceChase in your browser or download the disc image on itch.io](https://jankfactor.itch.io/spacechase)

SpaceChase is a 3D game for the Acorn Archimedes, written in C and ARM assembly. Pursue a suspect across several star systems, fend off their backup, and bring them back to base. The art, music, 3D models, and sound effects were made by hand. The code uses custom 3D routines that I've been working on for several years, but now LLMs are at a level where they've helped get this to the finish line. 

If the browser version has audio or performance issues, try the downloadable disc image on original hardware or in a dedicated emulator such as Arculator or RPCEmu.

⚠️ I won't be monitoring issues or reviewing pull requests, but you're welcome to use, modify, and share the code under the terms of the [MIT license](LICENSE). ⚠️

## Build the game

Use a POSIX shell with Node.js, GNU Make, and a RISC OS cross-toolchain. ArchieSDK is the default. Set `ARCHIESDK` to your SDK directory and `TARGETCOPY` to your emulator's hostfs directory.

```sh
export ARCHIESDK=/path/to/archiesdk
export TARGETCOPY=/path/to/emulator/hostfs
./build.sh
```

Open `!SpaceChase` in the emulator's hostfs directory. The build regenerates the fixed-point mesh data and splash bitmap before compiling. You can also put the exports in a local `.env.local` file. For GCCSDK, set `TOOLCHAIN=GCCSDK` and export `GCCSDK_INSTALL_CROSSBIN` and `GCCSDK_INSTALL_ENV`.

### Build an ADFS disc image

With Python 3.11 or newer, install the disc packaging tool and build the image.

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r Scripts/requirements-build.txt
./build.sh --adfs
```

Mount `Images/SpaceChase.adf` and open `!SpcChase`. `TARGETCOPY` is optional for disc builds. With ArchieSDK, add `--a5000` to build the A5000 variant.

## Import and export meshes in Blender

Install and enable [SpaceChase Mesh Tools](Scripts/blender_spacechase.py) in Blender 4.2 or later. Select **File → Import → SpaceChase Mesh (.scmesh.json)** to open an existing model from `Scripts/prototypes`. Select your mesh objects and use **File → Export → SpaceChase Mesh (.scmesh.json)** to export them.

To use a custom model in the game, replace the corresponding mesh input or point its entry in [the mesh converter](Scripts/convert-to-fixed-point.js) to the new file, then run `./build.sh`.

## Thanks

- Tara Collin for ArchieSDK.
- Steve Harrison for QTM Player.
- Robert Smallshire for the Oak Tools.
- Paolo Baerlocher for sharing their Aldebaran routines, an understanding of which which helped speed up special cases in the render pipeline.
