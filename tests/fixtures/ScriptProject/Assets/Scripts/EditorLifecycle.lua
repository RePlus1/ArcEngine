return {
    parameters = {
        { name = "speed", label = "Speed", type = "number",
          default = 60.0, min = 0.0, max = 120.0 }
    },

    on_create = function(self)
        Transform.set_local_position(Vec3(10, 20, Transform.get_local_position().z))
    end,

    fixed_update = function(self, dt)
        local position = Transform.get_local_position()
        position.x = position.x + dt * params.speed
        Transform.set_local_position(position)
    end,

    update = function(self, dt)
        local position = Transform.get_local_position()
        position.y = position.y + dt * params.speed
        Transform.set_local_position(position)
    end
}
