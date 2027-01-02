NOTICE
----------------------------------
* the code has heavy ai useage, your opinion on ai useage means very little to me, if you have a problem with it you're free to fork the repo and redo it your own way (this is the purpose of open source projects)

* this pc port is built on the <a href="https://github.com/masterspike52/denut/tree/main">denut decomp</a> also made by me

* there is nothing wrong with the RexGlue-SDK, i'm choosing to do the decomp out of choice and nothing more.
 
* this is fully buildable on windows and playable. however it is not fully tested. linux builds too, but is less tested than windows. the mac version has never been run on a real mac

How to get it without building
-----------------------------------------
github builds it for each change. on the repo's Actions page, pick Windows, Linux or Mac on the left, open the newest run with a green check mark and download the file from the bottom of its page (you have to be signed in to github):
* **windows:** `denut-windows`. the symbols next to it are only for reading crash dumps
* **linux:** `denut-x86_64.AppImage`, see "Linux" below for how to start it
* **mac:** `denut-mac.tar.gz`, for macs with apple's own processors

the windows and mac ones have a `READ ME.txt` with the steps. you still need your own copy of the game: its disc image, title update 3 and the dlc if you have it.

How to build
-----------------------------------------
the game's files are not in this repo, you need to bring them from your own copy of banjo-kazooie: nuts and bolts.

**What you need**
* 64-bit windows
* Visual Studio with the "Desktop development with C++" workload, including its CMake tools and a Windows 10 or 11 SDK. it's built with Visual Studio 2026, older versions haven't been tested
* the <a href="https://vulkan.lunarg.com/sdk/home#windows">Vulkan SDK</a> (the standard install is enough). the Vulkan shaders are compiled with it
* an image (`.iso`) of your copy of the game's disc
* the game's title update 3 as it comes off the xbox, a file whose name starts with `TU_`
* the game's dlc package as it comes off the xbox (optional)
* about 12 GB of free space for the game's files, half of it for the converted ones

**1. Get the code**

open the "x64 Native Tools Command Prompt" that comes with Visual Studio. use it for all the commands below.

```
git clone https://github.com/masterspike52/denut-PC-port.git
cd denut-PC-port
```

**2. Build and run the installer**

```
cmake -S . -B out/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build out/build --target denut_install
out\build\denut_install.exe
```

this opens the installer's window. choose the disc image, the title update and the dlc if you have it, then INSTALL. it extracts them into the `assets`, `update` and `dlc` folders and unpacks the game's assets into `content`, which is what the game loads. you can stop it at any time, and INSTALL carries on from where it was.

when that's done it asks whether to pack the assets again:
* **PACK THEM, LOAD WHEN NEEDED** puts what the game loads into `content\packs`, a pack for each world (about 1.1 GB in all, none over 500 MB). a pack is only loaded into memory once the game needs it. worlds load a lot faster than from the separate files, most of all if the game is on a hard drive
* **PACK THEM, KEEP ALL IN MEMORY** makes the same packs, but the game loads all of them into memory as it starts. worlds load the fastest that way, for pcs with 8 GB of memory or more
* **LEAVE THEM UNPACKED** makes the game load the separate files. it takes less room, but loading takes longer

to pack later, or to change your mind, run the installer and choose REPACK. it packs what's already installed, without installing again, and can also remove the packs. it only works once INSTALL has finished.

if you packed the assets and change a file in `content` yourself, the game only sees it after a REPACK. it's quicker to pack only the file's type again, which is the name of the folder it's in. for textures that's:

```
out\build\denut_install.exe --only-pack --redo texture
```

the installer can also do everything from the command prompt, without its window. `denut_install.exe --help` lists the options.

**3. Build the game**

```
cmake --build out/build --target denut
```

do this after step 2, not before. the build also compiles shaders for the game's models, and does it again once `content` is there. the first build takes a long time because of it (about 40 minutes on an i7-9700K), as they're compiled for both D3D12 and Vulkan. later builds only take that long again when the model shaders change.

**4. Play**

run `denut.exe`, which ends up in the `denut-PC-port` folder. it needs the `content` folder next to it. the first start can be slower than later ones while your graphics driver prepares the shaders.

it needs a graphics card that supports D3D12 or Vulkan 1.4. BACKEND at the end of the graphics options picks which one it uses, from the next start on. if the one you picked doesn't work on your pc, the game uses the other one.

RESOLUTION (720p, 1080p, 1440p or 4K) and WIDESCREEN (16:9, or 21:9 for ultrawide monitors) are in the graphics options (under display settings), and change right away. the game starts in full screen, where the picture takes the shape of your monitor. FULL SCREEN in the same options turns that off, and so do F11 and Alt+Enter. the game remembers what you picked.

the same page has these, and they change right away too:
* FIELD OF VIEW: up to 150% of the game's own
* DETAIL DISTANCE and GRASS DISTANCE: how far away models and grass keep their detail
* FUR: as the game has it, or HIGH for clearer fur on banjo and boggy that shows from further away
* DEPTH OF FIELD and BLOOM: off, half or as the game has them
* AMBIENT OCCLUSION: shade in corners and under things
* ANTI-ALIASING (FXAA or SMAA) and MSAA (up to 8X). SMOOTH CUT-OUTS uses MSAA for fences and leaves
* ANISOTROPIC FILTERING: sharper ground in the distance
* SUNLIGHT and SKY LIGHT: how strong the sun (or the moon) is, and the light that comes from everywhere, from OFF up to 400%. lamps, headlights and glowing things stay as they are
* SHADOW RESOLUTION and SHADOW SOFTNESS
* WATER REFLECTIONS: as the game has them, or 2X for sharper ones
* SCREEN-SPACE REFLECTIONS: shiny floors, cars and other solid things mirror what's on the screen

if the game gets slow, turn SCREEN-SPACE REFLECTIONS, AMBIENT OCCLUSION, SHADOW SOFTNESS and MSAA down first.

GAME SETTINGS, also under display settings, has:
* LARGE DIALOGUE TEXT
* FPS COUNTER: shows or hides the frame rate
* TIME OF DAY: which showdown town you get, the next time it loads

**Mods**

a mod is a folder inside `mods`, which goes next to `content`. its files have the same names and folders as the ones in `content`, and the game loads them instead of those, packed or not. for example, `mods\my mod\texture\<name>.json` and `.dds` replace that texture. if two mods change the same file, the first one in the alphabet wins.

a mod can also have lua scripts, in `mods\my mod\scripts\main.lua`. they can spawn things, change vehicles and the world, react to what happens, draw on the screen and more, and the game loads them again as soon as you save the file. <a href="modding/README.md">modding/README.md</a> explains how, and `modding\example` is one to start from.

MODS in the main menu and the pause menu lists them and turns them on and off. mods with only scripts change at once, the ones that change files from the next start on.

**Playing online**

the game's Xbox LIVE is <a href="https://rexliveless.xyz">RexLiveless</a> by SolarCookies here. it has nothing to do with microsoft, and your xbox account doesn't work on it, so make a new one. use a password you don't use anywhere else.

* the guide is where you sign in, add friends, read messages and see your achievements. the Guide button on your controller or F10 on the keyboard opens it. if windows opens its own Game Bar too, turn that off in the windows settings under Gaming > Game Bar
* to play together, one of you picks Xbox LIVE in MULTIPLAYER and invites the other from the friends list with X. the other one gets a message, and can also pick JOIN FRIEND from their own list
* you both need the same version of the game, and denut players only play with other denut players
* nobody has to open ports on their router. if two pcs can't reach each other directly, the game goes through the server
* leaderboards work, and you can send replays, photos and blueprints to your friends

you can also stay signed out. the game saves and counts achievements as always then.

**Recording or streaming with OBS**

use a Game Capture source. Window Capture only works with its method set to "Windows 10 (1903 and up)", as the older BitBlt method can't see the game's picture. if the recording stutters, run OBS as administrator, so that it still gets its turn when the game keeps the graphics card busy.

**Linux**

on linux the game and its installer are one file, `denut-x86_64.AppImage`. put it in a folder of its own that you can write to, make it executable (`chmod +x denut-x86_64.AppImage`) and start it. the first time it opens the installer, with the same choices as in step 2. start it again after that and the game runs. `content` and `user` (your saves and settings) end up next to the file.

to get back into the installer, for example to repack, start it with `--install` from a terminal. with more options behind that, it does everything without a window: `./denut-x86_64.AppImage --install --help` lists them.

it needs a 64-bit intel or amd processor, a graphics driver with Vulkan 1.4 (it always uses Vulkan there) and a system as new as ubuntu 24.04, fedora 39 or debian 13.

to build it yourself on ubuntu or debian:

```
sudo apt install build-essential clang cmake ninja-build make squashfs-tools libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libdbus-1-dev libibus-1.0-dev libudev-dev libdrm-dev libgbm-dev
```

* get the <a href="https://vulkan.lunarg.com/sdk/home#linux">Vulkan SDK</a> for linux, unpack it and load its `setup-env.sh` with `source` in the terminal you build in
* the first build also downloads SDL and FFmpeg

```
cmake -S . -B out/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build out/linux --target denut_install
out/linux/denut_install
cmake --build out/linux --target denut_appimage
```

as in step 3, install the game first, or the shaders for its models get built twice.

**Mac**

untested. there's a Metal backend for it, but nobody has built or run the game on a real mac yet, so expect problems and please report them.

the game needs macOS 13.3 or newer. the download is for macs with apple's own processors (M1 and later, or the MacBook Neo) and doesn't need Rosetta. a build of your own is for the kind of processor your mac has, so an intel mac has to build it itself.

to build it yourself you need:
* Xcode 16.3 or newer, the whole app and not only its command line tools. open it once so that it finishes installing
* `cmake` and `ninja`, for example from <a href="https://brew.sh">Homebrew</a>: `brew install cmake ninja`
* the <a href="https://vulkan.lunarg.com/sdk/home#mac">Vulkan SDK</a> for mac (the standard install is enough). the game doesn't use Vulkan there, but its shaders are translated with it
* the game's own files, as in "What you need" at the top

**1.** do these once, in the Terminal app. the first has macOS use the whole Xcode. the second is only for Xcode 26 and newer, where the Metal compiler is a separate download.

```
sudo xcode-select -s /Applications/Xcode.app
xcodebuild -downloadComponent MetalToolchain
```

**2.** get the code, and load the Vulkan SDK. put the version you installed in place of `<version>`, and load it again whenever you open a new terminal to build in.

```
git clone https://github.com/masterspike52/denut-PC-port.git
cd denut-PC-port
source ~/VulkanSDK/<version>/setup-env.sh
```

**3.** build the installer and run it. it's the same as in step 2 for windows. if you already installed the game on another pc, you can copy the `content` folder from there into `denut-PC-port` instead, and only run the first line.

```
cmake -S . -B out/mac -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/mac --target denut_install
out/mac/denut_install
```

**4.** build the game and start it. do this after step 3, or the shaders for its models get built twice. they take a long time the first time.

```
cmake --build out/mac --target denut
./denut
```

if the build stops, send the first error it shows and what's around it. if the game crashes, send the report that macOS shows, which is also in the Console app under Crash Reports. say which mac, macOS version and Xcode version you have too.

**If something goes wrong**
* *"The content folder next to denut is missing"*: run the installer from step 2
* *cmake can't find `DENUT_FXC`*: the Windows SDK is missing, or you're not in the "x64 Native Tools Command Prompt"
* *"The Vulkan SDK is missing"*: install it, then open a new prompt so that it's found
* *"denut builds for 64-bit processors only"*: you opened the x86 prompt, use the x64 one. delete `out\build` before trying again

Why did you do this?
-----------------------------------------
for the same reason i did the decomp, because as the creator of renut i wanted to move from a recomp to a decomp

Whats the difference between denut and renut?
-----------------------------------------------------
renut is a recompilation of banjo-kazooie: nuts and bolts created with rexglue in which most of the code is recompiled code which is unreadable by humans and heavy. its also limited to what recomps are limited to such as memory limits and such. 

denut pc port is a pc port built on the decompilation of the game, the code is fully readable and compiles into an exe that runs (not fully tested, and only for windows and linux at this time.)

Which one is better?
------------------------------------
currently, renut. the reason is because renut is more fleshed out (obviously i've spent more time on it for i only just decided to do a decomp). renut has things like moddability, runs at a high framerate and works on hardware as low as a 1050.
the decomp pc port will be better in the end because the code will be much faster and isnt relegated to the 360's horrid 512mb of ram. 

What's the plan?
-------------------------------------------
1. make sure denut works fully at high framerates using D3D12 and Vulkan
2. get the Metal backend tested on real macs, and maybe add more like OpenGL
3. catch it up with renut in which things like online, modding, graphical quality, and other things work.

What can the decomp do the recomp cant?
-----------------------------------------------
a ton more, recomps are good, but the limitations are what hold it back. as we can currently mod renut, if you hit the 512mb limit it'll just crash. 

Credits
-----------------------------------------------
* SolarCookies made <a href="https://github.com/SolarCookies/RexLiveless">RexLiveless</a>, which is the online service and the guide
* u/EKAJ13 made most of the guide's gamerpics
* the guide's font is Microsoft's Selawik (SIL Open Font License), its keyboard and mouse pictures are Kenney's (CC0)
* it's drawn with <a href="https://github.com/ocornut/imgui">Dear ImGui</a> and reads the service's answers with <a href="https://github.com/nlohmann/json">JSON for Modern C++</a> (both MIT)
