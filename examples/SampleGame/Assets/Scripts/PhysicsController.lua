local function set_xy(x, y)
    local p = Transform.get_local_position()
    p.x, p.y = x, y
    Transform.set_local_position(p)
end

local Motion = require('Motion')
return {
    parameters = {
        { name = 'speed', type = 'number', default = 3.0, min = 0.1, max = 20.0 },
        { name = 'collision_sound', type = 'asset', asset_type = 'Audio', default = 'a790ce31-f36b-46af-90ab-25e81c6a0021' },
        { name = 'pickup_sound', type = 'asset', asset_type = 'Audio', default = 'a790ce31-f36b-46af-90ab-25e81c6a0022' }
    },
    on_create = function(self)
        local p = Transform.get_local_position()
        self.start_x, self.start_y = p.x, p.y
        self.collisions, self.triggers = 0, 0
        print('Physics/audio sample ready: WASD/arrows move; Space resets; L toggles a looping cue')
    end,
    fixed_update = function(self, dt)
        local x, y = Motion.direction()
        assert(Physics.set_velocity(x * params.speed, y * params.speed))
    end,
    update = function(self, dt)
        if Input.was_action_pressed('Reset') then
            set_xy(self.start_x, self.start_y)
            Physics.set_velocity(0, 0)
        end
        if Input.was_key_pressed('L') then
            self.looping = not self.looping
            if self.looping then Audio.play(params.pickup_sound, 0.2, true)
            else Audio.stop(params.pickup_sound) end
        end
    end,
    on_collision_enter = function(self, other)
        self.collisions = self.collisions + 1
        Audio.play(params.collision_sound, 0.35)
        print('Physics sample collision enter: ' .. other)
    end,
    on_collision_exit = function(self, other)
        print('Physics sample collision exit: ' .. other)
    end,
    on_trigger_enter = function(self, other)
        self.triggers = self.triggers + 1
        Audio.play(params.pickup_sound, 0.35)
        print('Physics sample trigger enter: ' .. other)
    end,
    on_trigger_exit = function(self, other)
        print('Physics sample trigger exit: ' .. other)
    end
}
