local function set_xy(x, y)
    local p = Transform.get_local_position()
    p.x, p.y = x, y
    Transform.set_local_position(p)
end

local Motion = require('Motion')

return {
    parameters = {
        { name = 'speed', type = 'number', default = 3.0, min = 0.1, max = 20.0 },
        { name = 'turn_speed', type = 'number', default = 2.0, min = 0.0, max = 10.0 }
    },
    on_create = function(self)
        local p = Transform.get_local_position()
        self.start_x, self.start_y = p.x, p.y
        self.start_rotation = Transform.get_local_rotation()
        print('SampleGame controller ready; WASD/arrows move, left mouse turns, Space resets, E tests diagnostics')
        Task.spawn(function()
            Task.wait_frames(1)
            print('SampleGame scheduled task ready')
        end)
    end,
    update = function(self, dt)
        if Input.was_action_pressed('Diagnostic') then error('SampleGame diagnostic probe; save script to recover') end
        if Input.was_action_pressed('Reset') then
            set_xy(self.start_x, self.start_y)
            Transform.set_local_rotation(self.start_rotation)
            return
        end
        local x, y = Motion.direction()
        local p = Transform.get_local_position()
        p.x, p.y = p.x + x * params.speed * dt, p.y + y * params.speed * dt
        Transform.set_local_position(p)
        if Input.is_action_down('Turn') then
            local a = Transform.get_local_euler()
            a.z = a.z + params.turn_speed * dt
            Transform.set_local_euler(a)
        end
    end
}
