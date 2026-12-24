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
* the files from your copy of the game, extracted from the disc
* the files from the game's title update 3
* about 5 GB of free space for the converted files, on top of the game's own files

**1. Get the code**

open the "x64 Native Tools Command Prompt" that comes with Visual Studio. use it for all the commands below.

```
git clone https://github.com/masterspike52/denut-PC-port.git
cd denut-PC-port
```

**2. Add the game's files**

make these folders inside `denut-PC-port`:

| Folder | What goes in it |
| --- | --- |
| `assets` | everything from the game disc, so that you have `assets\Bundle`, `assets\loctext` and so on |
| `update` | the files from the title update |
| `dlc` | the game's dlc packages as they come off the xbox, not extracted (optional) |

**3. Build the installer and convert the files**

```
cmake -S . -B out/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build out/build --target denut_install
out\build\denut_install.exe
```

this makes the `content` folder, which is what the game loads. if it gets interrupted, run it again and it only converts what's missing.

**4. Build the game**

```
cmake --build out/build --target denut
```

do this after step 3, not before. the build also compiles shaders for the models in `content`, and without them the game runs a lot slower. the first build takes some minutes because of it.

**5. Play**

run `denut.exe`, which ends up in the `denut-PC-port` folder. it needs the `content` folder next to it. the first start can be slower than later ones while your graphics driver prepares the shaders.

it uses D3D12. to use D3D11 instead, start it with `denut.exe -d3d11`.

**If something goes wrong**
* *"The content folder next to denut.exe is missing"*: run `denut_install.exe` from step 3
* *cmake can't find `DENUT_FXC`*: the Windows SDK is missing, or you're not in the "x64 Native Tools Command Prompt"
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
1. make sure denut works fully at high framerates using D3D12 and D3D11
2. add more backends like Vulkan, Metal, and OpenGL
3. catch it up with renut in which things like online, modding, graphical quality, and other things work.

What can the decomp do the recomp cant?
-----------------------------------------------
a ton more, recomps are good, but the limitations are what hold it back. as we can currently mod renut, if you hit the 512mb limit it'll just crash. 
