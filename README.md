NOTICE
----------------------------------
* the code has heavy ai useage, your opinion on ai useage means very little to me, if you have a problem with it you're free to fork the repo and redo it your own way (this is the purpose of open source projects)

* this pc port is built on the <a href="https://github.com/masterspike52/denut/tree/main">denut decomp</a> also made by me

* there is nothing wrong with the RexGlue-SDK, i'm choosing to do the decomp out of choice and nothing more.
 
* this is fully buildable on windows and playable. however it is not fully tested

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
* **PACK THEM** puts what the game loads into one file, `content\assets.pack` (about 1.1 GB), which the game reads into memory in the background while it runs. worlds load a lot faster that way, so it's recommended if the game is on a hard drive
* **LEAVE THEM UNPACKED** makes the game load the separate files. it takes less room, but loading takes longer

to change your mind later, run the installer and INSTALL again. it only checks what's already there, then asks again.

if you packed the assets and change a file in `content` yourself, the game only sees it after you pack its type again. the type is the name of the folder the file is in. for textures that's:

```
out\build\denut_install.exe --only-pack --redo texture
```

the installer can also do everything from the command prompt, without its window. `denut_install.exe --help` lists the options.

**3. Build the game**

```
cmake --build out/build --target denut
```

do this after step 2, not before. the build also compiles shaders for the models in `content`, and without them the game runs a lot slower. the first build takes a long time because of it (about 40 minutes on an i7-9700K), as they're compiled for both D3D12 and Vulkan. later builds only take that long again when the model shaders change.

**4. Play**

run `denut.exe`, which ends up in the `denut-PC-port` folder. it needs the `content` folder next to it. the first start can be slower than later ones while your graphics driver prepares the shaders.

it needs a graphics card that supports D3D12 or Vulkan 1.4. BACKEND at the end of the graphics options picks which one it uses, from the next start on. if the one you picked doesn't work on your pc, the game uses the other one.

RESOLUTION (720p, 1080p, 1440p or 4K) and WIDESCREEN (16:9, or 21:9 for ultrawide monitors) are in the graphics options (under display settings), and change right away. F11 makes the game full screen, where the picture takes the shape of your monitor.

the same page has these, and they change right away too:
* FIELD OF VIEW: up to 150% of the game's own
* TIME OF DAY: which showdown town you get, the next time it loads
* DETAIL DISTANCE and GRASS DISTANCE: how far away models and grass keep their detail
* FUR: as the game has it, or HIGH for clearer fur on banjo and boggy that shows from further away
* DEPTH OF FIELD and BLOOM: off, half or as the game has them
* AMBIENT OCCLUSION: shade in corners and under things
* ANTI-ALIASING (FXAA or SMAA) and MSAA (up to 8X). SMOOTH CUT-OUTS uses MSAA for fences and leaves
* ANISOTROPIC FILTERING: sharper ground in the distance
* SHADOW RESOLUTION and SHADOW SOFTNESS
* WATER REFLECTIONS: as the game has them, or 2X for sharper ones
* SCREEN-SPACE REFLECTIONS: shiny floors, cars and other solid things mirror what's on the screen

if the game gets slow, turn SCREEN-SPACE REFLECTIONS, AMBIENT OCCLUSION, SHADOW SOFTNESS and MSAA down first.

**If something goes wrong**
* *"The content folder next to denut.exe is missing"*: run `denut_install.exe` from step 2
* *cmake can't find `DENUT_FXC`*: the Windows SDK is missing, or you're not in the "x64 Native Tools Command Prompt"
* *"The Vulkan SDK is missing"*: install it, then open a new prompt so that it's found
* *"denut builds as x64 only"*: you opened the x86 prompt, use the x64 one. delete `out\build` before trying again

Why did you do this?
-----------------------------------------
for the same reason i did the decomp, because as the creator of renut i wanted to move from a recomp to a decomp

Whats the difference between denut and renut?
-----------------------------------------------------
renut is a recompilation of banjo-kazooie: nuts and bolts created with rexglue in which most of the code is recompiled code which is unreadable by humans and heavy. its also limited to what recomps are limited to such as memory limits and such. 

denut pc port is a pc port built on the decompilation of the game, the code is fully readable and compiles into an exe that runs (not fully tested and only works on windows at this time.)

Which one is better?
------------------------------------
currently, renut. the reason is because renut is more fleshed out (obviously i've spent more time on it for i only just decided to do a decomp). renut has things like moddability, runs at a high framerate and works on hardware as low as a 1050.
the decomp pc port will be better in the end because the code will be much faster and isnt relegated to the 360's horrid 512mb of ram. 

What's the plan?
-------------------------------------------
1. make sure denut works fully at high framerates using D3D12 and Vulkan
2. add more backends like Metal and OpenGL
3. catch it up with renut in which things like online, modding, graphical quality, and other things work.

What can the decomp do the recomp cant?
-----------------------------------------------
a ton more, recomps are good, but the limitations are what hold it back. as we can currently mod renut, if you hit the 512mb limit it'll just crash. 
