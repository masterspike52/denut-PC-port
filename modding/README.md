# Scripting mods for denut

denut runs Lua 5.4 scripts. They can move and change what's in a world, add things to it, hear of what happens, draw over the picture, hold the camera, play the game's sounds, read the controller and the keyboard, and change the save.

## Start

1. Make a folder `mods` next to `content`. On Linux that's next to the AppImage.
2. Copy [example](example) into it, so that there is a `mods/example/scripts/main.lua`.
3. Start the game and enter a world. The example shows a speedometer in vehicles, J jumps and K drops a football.

Then change something in `main.lua` and save it. The game loads the mod's scripts again within about a second, without a restart. If there's a mistake in the file, the game shows it and goes on with the version it had.

A new mod is found when the game starts. After that, MODS in the main menu and the pause menu turns it on and off at once.

## A mod's folder

```
mods/
  my mod/
    scripts/
      main.lua      runs when the mod starts
      other.lua     require("other") runs it once and gives what it returns
      face.png      for denut.draw.image
    texture/ ...    files in the place of the game's, as in content
```

Scripts and changed game files can be in the same mod. Turning on or off a mod that changes files takes a restart.

## A first script

```lua
denut.on("world_enter", function(name)
    denut.notify("Hello from " .. name)
    denut.wait(3)
    local ball = denut.world.spawn("live_football", denut.player.position + vec(0, 5, 0))
    ball:tint("orange")
end)
```

`denut.on` calls a function whenever something happens. Any such function can `denut.wait(seconds)`: the game runs on meanwhile, and the function continues where it was. `denut.after` and `denut.every` start something later or again and again.

## Seeing what goes on

* `print(...)` writes to `user/scripts.log`. So do all errors, with the line they happened in.
* `denut.notify(text)` shows a line on the screen. Errors show there as well.
* MODS lists a mod with mistakes as HAS AN ERROR.

## Help while writing

[denut.lua](denut.lua) lists every function, field and event with a short note. Editors can use it to complete names and to point out mistakes:

1. Install the extension "Lua" by sumneko in VS Code.
2. Open your mod's folder in VS Code.
3. In the settings, add the full path of this `modding` folder to `Lua.workspace.library`.

The game doesn't need that file.

## Events

| Event | The function gets | When |
| --- | --- | --- |
| `update` | seconds since the last one | every picture, unless the game is paused |
| `draw` | | every picture, also while paused |
| `world_enter`, `world_leave` | the world's name | the player is in a world, or leaves it |
| `spawn`, `remove` | object | something came into the world, or is about to go |
| `damage` | object, amount | before it's hurt; return another amount to change it, 0 for none |
| `wrecked` | vehicle | |
| `defeated` | actor | |
| `enter_vehicle`, `leave_vehicle` | vehicle | the player got in or out |
| `flag` | name, set | one of the save's flags changed |
| `counter` | name, value, value before | one of the save's counters changed |
| `button`, `key` | name | pressed on the controller or the keyboard |
| `stop` | | the mod is turned off or loaded again |

What a world comes with doesn't cause `spawn`; `denut.world.objects()` has it. A mod that starts or is loaded again inside a world gets its `world_enter` too.

`denut.on` returns a handle, and `handle:off()` ends it. The same goes for `denut.after` and `denut.every`.

## Objects

`denut.player`, `denut.vehicle`, the events and `denut.world` give objects: people, vehicles and things. You read and set their fields directly:

```lua
local car = denut.vehicle
if car then
    car.fuel = car.max_fuel
    car:push(car.forward * 10)
end
```

Keep in mind:

* An object can go at any time. After a `denut.wait`, check `object.alive`. Of one that's gone, name, class, id and last position can still be read, everything else is nil, and changes do nothing.
* Changes per picture have to be scaled by time, as the game runs at any frame rate. `update` gives the seconds: `object.position = object.position + vec(0, 2, 0) * seconds` rises 2 metres a second on every computer.
* Someone who sits in a vehicle moves with it. Setting the player's position, yaw or velocity then moves the vehicle.
* On foot, a push sideways does nothing, as walking decides where someone goes. A push up does have them leave the ground, and then also carries them sideways. The game pulls people down harder than things: 14 lifts Banjo about one metre and 30 about six.
* `scale` changes how large something is drawn, but not what it bumps into.
* Vehicles in Showdown Town are protected from damage. `vehicle:damage(amount)` works there all the same.

## The world

`denut.world.spawn(name, position)` takes everything the game has, whichever world it's from. To find names:

```lua
for _, name in ipairs(denut.world.names("objects", "ball")) do print(name) end
```

`"vehicles"` and `"worlds"` work the same way, and `denut.world.load(name)` goes to a world. Something from another world can take a moment to read the first time it's spawned.

`denut.world.ray(from, to)` gives the first thing in between, `denut.world.nearest(position, class)` the closest object. `gravity` and `speed` are 1 as the game has them.

## Directions, colours, the screen

* `vec(x, y, z)` can be added, subtracted, multiplied and divided. y is up, 1 is about a metre.
* Angles are in degrees. `object.yaw = denut.camera.yaw` turns something the way the camera looks.
* Colours are `"#rrggbb"`, `"#rrggbbaa"`, `{r, g, b, a}` from 0 to 1, or a name such as `"red"`.
* For `denut.draw` the screen is always 720 high, and `denut.draw.width` wide: 1280 at 16:9, more on wider screens.
* `denut.draw` works in every event and lasts one picture, so do it in `draw`.
* `denut.camera.set` also lasts one picture, so do it in `update`. `denut.camera.position` stays the one the game itself would have.

## Keeping things

`denut.data` is a table that's kept when the game is closed, in `user/mods/<mod>.json`. It takes numbers, texts, booleans, vecs and tables of those.

`denut.save` is the player's own save: notes, flags and counters. The game keeps those changes, and turning the mod off doesn't undo them.

## Limits

Scripts run inside the game but can't reach the computer: there's no `io`, no `os` apart from `os.time` and `os.clock`, and no compiled Lua. `require`, `denut.read` and `denut.draw.image` only find files in the mod's `scripts` folder.

A script that runs for 3 seconds without coming to an end is stopped, and a mod can use up to 256 MB. An error ends only the function it happened in.

Scripts know the first player only, and haven't been tried in multiplayer.

Once a script has run, scores aren't sent to the online leaderboards until the game is started again without script mods.
