# In Libertas - exsurge, two can play fake latin.

A GUI editor for .spc charts and a hook for the game In Falsus by lowiro. This repository does not supply any game assets nor extracted .spc charts from the game itself. In order to play the charts you need to own a copy of the game. For fast and direct communication use [discord server](https://discord.gg/MrtxtVvYuZ), I read the issues here as well. Read the [User Manual](docs/MANUAL.md) for GUI interaction guide.

## Usage

### Playing charts
Download the latest [release](https://github.com/Arstz/In-Libertas/releases/latest). Install a modloader for Unity (either Bepinex or MelonLoader). Create a `CustomCharts` folder in your game install path. Run the game once with no mods so the loader can generate the assemblies. Place the hook you have donwloaded from release into either `Mods` for Melonloader or `BepInEx\plugins` for Bepinex in your game install path. Charts are distributed in .10no files - put those into `CustomCharts` and they will be unpacked and playable ingame in `Dive Record` arcade gamemode.

### Editing charts
Launch `In Libertas.exe` you have donwloaded, open .10no; .spc or create new. Editor also supports converts from .ksh. Save and export your charts into .10no files, which you can then play ingame. For more info refer to the [Manual](docs/MANUAL.md).

## Building

### Windows

Install Git, CMake 3.24+, the .NET 6 SDK, and Visual Studio 2022 with the
Desktop development with C++ workload. Launch In Falsus with each loader
(MelonLoader and BepInEx) in turn to generate its IL2CPP interop.

From the repository root in PowerShell:

```powershell
$env:VCPKG_ROOT = Join-Path $HOME 'vcpkg'
$env:GameDir = Read-Host 'Full path to your In Falsus installation'
$buildDir = Join-Path $PWD 'build'

git clone https://github.com/microsoft/vcpkg.git "$env:VCPKG_ROOT"
& (Join-Path $env:VCPKG_ROOT 'bootstrap-vcpkg.bat')
& (Join-Path $env:VCPKG_ROOT 'vcpkg.exe') install `
    'qtbase[opengl]:x64-windows' 'qtmultimedia[ffmpeg]:x64-windows' `
    'qtimageformats[core,webp]:x64-windows' 'ffmpeg[vorbis]:x64-windows' `
    'libwebp:x64-windows' 'signalsmith-stretch:x64-windows' --recurse

.\tools\build.ps1
& (Join-Path $buildDir 'In Libertas\In Libertas.exe')
```

Hook packages are in `$buildDir\Hook`.

### Linux

The native editor requires CMake 3.24+, Qt 6.10+, and FFmpeg with `libvorbis`.

On SteamOS, run the Arch steps below inside this Distrobox in Desktop Mode:

```bash
distrobox create --name inlibertas --image docker.io/library/archlinux:latest
distrobox enter inlibertas
```

```bash
# Arch
sudo pacman -Syu --needed cmake gcc git ninja pkgconf qt6-base qt6-wayland \
    qt6-multimedia qt6-multimedia-ffmpeg qt6-imageformats ffmpeg libwebp

# Ubuntu 26.04+ / Debian Forky+
sudo apt update
sudo apt install cmake g++ git ninja-build pkg-config qt6-base-dev \
    libqt6opengl6-dev qt6-multimedia-dev qt6-image-formats-plugins qt6-wayland \
    libavcodec-dev libavformat-dev libavutil-dev libwebp-dev

# Fedora
sudo dnf install "https://mirrors.rpmfusion.org/free/fedora/rpmfusion-free-release-$(rpm -E %fedora).noarch.rpm"
sudo dnf install --allowerasing cmake gcc-c++ git ninja-build pkgconf-pkg-config \
    qt6-qtbase-devel qt6-qtmultimedia-devel qt6-qtimageformats qt6-qtwayland \
    ffmpeg-devel libwebp-devel
```

From the repository root, install Signalsmith Stretch, build, and run:

```bash
build_dir="$PWD/build/linux"
deps_dir="$PWD/build/deps"

mkdir -p "$deps_dir"
git clone --depth 1 --branch 1.1.0 \
    https://github.com/Signalsmith-Audio/signalsmith-stretch.git \
    "$deps_dir/signalsmith-stretch"
cmake -S . -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    -DSIGNALSMITH_STRETCH_INCLUDE_DIR="$deps_dir"
cmake --build "$build_dir" --target InLibertas --parallel
"$build_dir/In Libertas"
```