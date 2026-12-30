---@meta
-- What denut gives to scripts, for editors: with the "Lua" extension of VS Code they then complete names and show
-- these notes. The game itself never reads this file. README.md beside it says how to set that up.

---@alias denut.Event
---| "update"         # (seconds) every picture, while the world moves on
---| "draw"           # () every picture, also while the game is paused; for denut.draw
---| "world_enter"    # (name) the player is in a world
---| "world_leave"    # (name)
---| "spawn"          # (object) something new came into the world
---| "remove"         # (object) something is about to go
---| "damage"         # (object, amount) return another amount to change it, 0 for none
---| "wrecked"        # (vehicle)
---| "defeated"       # (actor)
---| "enter_vehicle"  # (vehicle) the player got in
---| "leave_vehicle"  # (vehicle) nil when it's gone altogether
---| "flag"           # (name, set) one of the save's flags changed
---| "counter"        # (name, value, before) one of the save's counters changed
---| "button"         # (name) pressed on the controller
---| "key"            # (name) pressed on the keyboard
---| "stop"           # () the mod is turned off or loaded again

---@alias denut.Button "a"|"b"|"x"|"y"|"left_bumper"|"right_bumper"|"left_trigger"|"right_trigger"|"left_stick"|"right_stick"|"up"|"down"|"left"|"right"|"back"|"start"

---"#rrggbb", "#rrggbbaa", {r, g, b, a} from 0 to 1, or white, black, red, green, blue, yellow, orange, purple, pink,
---cyan, grey or brown.
---@alias denut.Colour string|number[]

---A point or a direction. y is up, and 1 is about a metre.
---@class vec
---@field x number
---@field y number
---@field z number
---@operator add(vec): vec
---@operator sub(vec): vec
---@operator mul(number|vec): vec
---@operator div(number): vec
---@operator unm: vec
---@operator len: number
local vec_ = {}
---@return number
function vec_:length() end
---The same direction, 1 long.
---@return vec
function vec_:unit() end
---@param other vec
---@return number
function vec_:dot(other) end
---@param other vec
---@return vec
function vec_:cross(other) end
---@param other vec
---@return number
function vec_:distance(other) end
---The way from this one (t = 0) to the other (t = 1).
---@param other vec
---@param t number
---@return vec
function vec_:lerp(other, t) end

---@param x number?
---@param y number?
---@param z number?
---@return vec
function vec(x, y, z) end

---Anything that stands or moves in a world. Once it's gone, `alive` is false, its class, name, id and last position can
---still be read, everything else is nil, and changes do nothing.
---@class denut.Object
---@field alive boolean
---@field class string the game's class, such as "banjoactor", "vehicle" or "props"
---@field name string what it was made from, such as "props_nuttyacres_coconut"
---@field id integer its number in the world, 0 for what the world didn't come with
---@field position vec setting it moves it there, with the vehicle for someone who sits in one
---@field rotation vec in degrees
---@field yaw number which way it's turned, in degrees
---@field velocity vec in units a second
---@field speed number how fast that is
---@field spin vec in degrees a second
---@field on_ground boolean? whether someone on foot stands on something or holds on to it
---@field forward vec the way its front points, 1 long
---@field right vec 1 long
---@field up vec 1 long
---@field visible boolean
---@field scale number how large it's drawn; what it bumps into stays as it was
---@field mass number? nil for what has no physics of its own, as people don't
---@field time_scale number how fast time goes for it
---@field age number in seconds
---@field health number? for people and vehicles
---@field max_health number?
---@field vehicle denut.Object? what someone sits in
---@field driver denut.Object? who drives the vehicle
---@field mph number? a vehicle's speed as the game shows it
---@field fuel number?
---@field max_fuel number?
---@field endless_fuel boolean?
---@field ammo number?
---@field max_ammo number?
---@field endless_ammo boolean?
local object = {}
---Whether it's of the class, or of one that is a kind of it: a "vehicle" is also an "avatar".
---@param class string
---@return boolean
function object:is(class) end
---Takes it out of the world. The player and the vehicle they're in stay, and it returns false.
---@return boolean
function object:remove() end
---@param amount number
function object:damage(amount) end
---Gives back all its health, and mends a wrecked vehicle.
function object:repair() end
---Adds to its velocity. On foot only a push upwards has someone leave the ground; walking ignores the rest.
---@param velocity vec
function object:push(velocity) end
---@param to vec|denut.Object
---@return number
function object:distance(to) end
---Colours it; without a colour it looks as before.
---@param colour denut.Colour?
---@param strength number? from 0 to 1, which is usual
function object:tint(colour, strength) end

---What denut.on, denut.after and denut.every give.
---@class denut.Handle
local handle = {}
function handle:off() end
---@return boolean
function handle:active() end

---@class denut
---@field player denut.Object? nil in the menus
---@field vehicle denut.Object? the one the player is in
---@field time number seconds since the mod started, without the time the game was paused
---@field mod string the name of the mod's folder
---@field data table kept between runs, in user/mods/<mod>.json; put numbers, texts, booleans, vecs and tables in it
denut = {}

---Calls the function whenever that happens.
---@param event denut.Event
---@param run function
---@return denut.Handle
function denut.on(event, run) end
---Calls the function once, after that many seconds.
---@param seconds number
---@param run function
---@return denut.Handle
function denut.after(seconds, run) end
---Calls the function again and again.
---@param seconds number
---@param run function
---@return denut.Handle
function denut.every(seconds, run) end
---Goes on after that many seconds, or in the next update without any; the game runs meanwhile.
---@param seconds number?
function denut.wait(seconds) end
---Shows a line at the top left of the screen.
---@param text any
---@param seconds number? 4 is usual
function denut.notify(text, seconds) end
---The text of a file in the mod's scripts folder, or nil.
---@param file string
---@return string?
function denut.read(file) end

---@class denut.Hit
---@field position vec
---@field normal vec which way the surface faces
---@field distance number
---@field object denut.Object? nil when it's the level itself

---@class denut.world
---@field name string? such as "showdowntown_morning"
---@field number integer?
---@field time number seconds since it began
---@field paused boolean
---@field gravity number 1 is usual
---@field speed number how fast time goes, from 0.01 to 4; 1 is usual
denut.world = {}
---All that's in the world, or all of a class.
---@param class string?
---@return denut.Object[]
function denut.world.objects(class) end
---@param to vec
---@param class string?
---@param within number? no further away than this
---@param ignore denut.Object?
---@return denut.Object?
function denut.world.nearest(to, class, within, ignore) end
---Puts something into the world: an object or a vehicle, from any world of the game. denut.world.names lists them.
---@param name string
---@param position vec
---@param options {yaw: number?, scale: number?}?
---@return denut.Object?
function denut.world.spawn(name, position, options) end
---The first thing between two points, or nil.
---@param from vec
---@param to vec
---@param options {ignore: denut.Object?}?
---@return denut.Hit?
function denut.world.ray(from, to, options) end
---Goes to another world.
---@param name string
---@return boolean
function denut.world.load(name) end
---All names the game has for spawn or load; with a text, only those it's a part of.
---@param kind "objects"|"vehicles"|"worlds"
---@param part string?
---@return string[]
function denut.world.names(kind, part) end

---The save that's being played. The game keeps changes as its own.
---@class denut.save
---@field notes integer?
denut.save = {}
---@param name string
---@return boolean
function denut.save.flag(name) end
---@param name string
---@param set boolean? true is usual
function denut.save.set_flag(name, set) end
---@param name string
---@return integer
function denut.save.counter(name) end
---@param name string
---@param value integer
function denut.save.set_counter(name, value) end
---@param notes integer below 0 takes some away
---@param quiet boolean? doesn't show it on the screen
function denut.save.add_notes(notes, quiet) end
---@return string[]
function denut.save.flags() end
---@return string[]
function denut.save.counters() end

---@class denut.camera
---@field position vec?
---@field forward vec?
---@field yaw number? the yaw an object facing the same way has
---@field fov number? in degrees
denut.camera = {}
---Holds the camera there for this one picture, so call it in every update.
---@param position vec
---@param target vec what it looks at
---@param fov number? the game's own without it
function denut.camera.set(position, target, fov) end
---Where on the screen a point of the world is, for denut.draw; nil when it's behind the camera.
---@param point vec
---@return number? x
---@return number? y
function denut.camera.to_screen(point) end

---@class denut.Sound
local sound = {}
---@param at_once boolean? without the end it may have
function sound:stop(at_once) end
---@return boolean
function sound:playing() end

---@class denut.sound
denut.sound = {}
---One of the game's sounds. With a place, it comes from there.
---@param name string
---@param options {volume: number?, at: vec?}?
---@return denut.Sound?
function denut.sound.play(name, options) end
---The names of those that are loaded, which differ from world to world.
---@return string[]
function denut.sound.list() end

---The first player's controller.
---@class denut.pad
---@field connected boolean
denut.pad = {}
---@param button denut.Button
---@return boolean
function denut.pad.down(button) end
---Only in the update it goes down in.
---@param button denut.Button
---@return boolean
function denut.pad.pressed(button) end
---@param button denut.Button
---@return boolean
function denut.pad.released(button) end
---Both from -1 to 1.
---@param side "left"|"right"
---@return number x
---@return number y
function denut.pad.stick(side) end
---From 0 to 1.
---@param side "left"|"right"
---@return number
function denut.pad.trigger(side) end

---The keyboard: a to z, 0 to 9, f1 to f12, up, down, left, right, space, enter, escape, tab, shift, ctrl, alt, insert,
---delete, home, end, page_up, page_down, backspace, minus, plus, comma and period.
---@class denut.keys
denut.keys = {}
---@param key string
---@return boolean
function denut.keys.down(key) end
---@param key string
---@return boolean
function denut.keys.pressed(key) end
---@param key string
---@return boolean
function denut.keys.released(key) end

---Drawing over the picture, in the "draw" event. The screen is 720 high whatever its resolution, 0, 0 is the top left.
---@class denut.draw
---@field width number how wide it is then: 1280 on a 16:9 screen
---@field height number 720
denut.draw = {}
---@param text any
---@param x number
---@param y number the top of the first line
---@param options {size: number?, colour: denut.Colour?, align: ("left"|"centre"|"right")?}? the size is 24 without one
function denut.draw.text(text, x, y, options) end
---@param x number
---@param y number
---@param width number
---@param height number
---@param colour denut.Colour? white is usual
function denut.draw.rect(x, y, width, height, colour) end
---A PNG, JPEG or BMP file out of the mod's scripts folder.
---@param file string
---@param x number
---@param y number
---@param width number? the picture's own is usual
---@param height number? in proportion to the width
---@param colour denut.Colour? to tint it
function denut.draw.image(file, x, y, width, height, colour) end
---How wide a text will be.
---@param text string
---@param size number?
---@return number
function denut.draw.text_width(text, size) end
