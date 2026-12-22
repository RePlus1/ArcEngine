return {
    parameters = {
        { name = "door", type = "entity" },
        { name = "speed", type = "number", default = 4, min = 0, max = 20 }
    },
    on_create = function(self)
        Events.subscribe("door_opened")
    end,
    update = function(self, dt)
        local p = Transform.get_local_position()
        local x, y = 0, 0
        if Input.is_key_down("A") then x = x - 1 end
        if Input.is_key_down("D") then x = x + 1 end
        if Input.is_key_down("S") then y = y - 1 end
        if Input.is_key_down("W") then y = y + 1 end
        p.x, p.y = p.x + x * params.speed * dt, p.y + y * params.speed * dt
        Transform.set_local_position(p)
        if Input.was_key_pressed("E") and Entity.alive(params.door) then Entity.send(params.door, "open", {}) end
        if Input.was_key_pressed("X") and Entity.alive(params.door) then Entity.destroy(params.door) end
        if Input.was_key_pressed("R") then
            Events.publish("reset", {})
            Entity.set_sprite_tint(Entity.id, 0.2, 0.5, 1, 1)
        end
    end,
    on_event = function(self, name, data, sender)
        if name == "door_opened" then Entity.set_sprite_tint(Entity.id, 0.2, 1, 0.4, 1) end
    end
}
