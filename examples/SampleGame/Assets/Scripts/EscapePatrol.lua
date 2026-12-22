return {
    parameters = {
        {name = 'speed', type = 'number', default = 1.8, min = 0.1, max = 8},
        {name = 'left', type = 'number', default = -3, min = -6, max = 0},
        {name = 'right', type = 'number', default = 3, min = 0.1, max = 6}
    },
    on_create = function(self) self.direction = 1 end,
    fixed_update = function(self)
        local x = Transform.get_local_position().x
        if x >= params.right then self.direction = -1 end
        if x <= params.left then self.direction = 1 end
        Physics.set_velocity(self.direction * params.speed, 0)
    end
}
