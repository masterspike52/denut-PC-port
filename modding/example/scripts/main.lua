-- An example of what scripts can do. Copy the folder "example" into "mods" next to the game, start it, and change
-- anything here while the game runs: it's loaded again as soon as you save the file.

-- A speedometer while driving, and what the best speed so far was. denut.data is kept when the game is closed.
denut.data.best = denut.data.best or 0

denut.on("draw", function()
    local car = denut.vehicle
    if not car then return end
    denut.data.best = math.max(denut.data.best, car.mph)
    denut.draw.rect(30, 640, 230, 50, "#00000090")
    denut.draw.text(("%.0f MPH"):format(car.mph), 45, 650, {size = 28, colour = "yellow"})
    denut.draw.text(("best %.0f"):format(denut.data.best), 250, 658, {size = 18, align = "right"})
end)

-- J, or a click of the left stick: a big jump, on foot or in a vehicle. The game pulls people down harder than things.
local function jump()
    if not denut.player then return end
    local up = denut.vehicle and 14 or 30
    denut.player:push(vec(0, up, 0))
end

-- K: a football lands in front of the camera and goes away after 20 seconds.
local function drop_ball()
    local me = denut.player
    if not me then return end
    local ball = denut.world.spawn("live_football", me.position + denut.camera.forward * 8 + vec(0, 4, 0), {scale = 2})
    ball:tint("red", 0.5)
    denut.wait(20)
    ball:remove()
end

denut.on("key", function(key)
    if key == "j" then jump() end
    if key == "k" then drop_ball() end
end)
denut.on("button", function(button)
    if button == "left_stick" then jump() end
end)

-- Banjo is only hurt half as much.
denut.on("damage", function(object, amount)
    if object == denut.player then return amount / 2 end
end)

denut.on("world_enter", function(name)
    denut.wait(1)
    denut.notify("Welcome to " .. name .. "! J jumps, K drops a ball.")
end)
