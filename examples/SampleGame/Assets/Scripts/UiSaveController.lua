local function set_xy(x, y)
    local p = Transform.get_local_position()
    p.x, p.y = x, y
    Transform.set_local_position(p)
end

local key_ids = {
    '40000000-0000-0000-0000-000000000003',
    '40000000-0000-0000-0000-000000000004',
    '40000000-0000-0000-0000-000000000005'
}

local function key_count(self)
    local count = 0
    for i = 1, 3 do if self.keys[i] then count = count + 1 end end
    return count
end

local function message(self, text)
    self.message = string.sub(text or '', 1, 68)
end

local function save_progress(self)
    local p = Transform.get_local_position()
    local x, y = p.x, p.y
    local ok, err = Save.write('progress', {
        schema = 1, hp = self.hp, elapsed = self.elapsed, x = x, y = y,
        k1 = self.keys[1], k2 = self.keys[2], k3 = self.keys[3],
        mode = self.state == 'result' and 'result' or 'playing',
        won = self.won, unlocked = self.unlocked
    })
    if ok then self.has_save = true; message(self, 'PROGRESS SAVED')
    else message(self, 'SAVE FAILED: ' .. err) end
    return ok
end

local function load_progress(self)
    local data, err = Save.load('progress')
    if not data then message(self, 'LOAD FAILED: ' .. err); return false end
    local function finite(value, low, high)
        return type(value) == 'number' and value == value and value >= low and value <= high
    end
    if data.schema ~= 1 or not finite(data.hp, 0, 3) or data.hp % 1 ~= 0
        or not finite(data.elapsed, 0, 86400) or not finite(data.x, -10, 10)
        or not finite(data.y, -10, 10) or type(data.k1) ~= 'boolean'
        or type(data.k2) ~= 'boolean' or type(data.k3) ~= 'boolean'
        or type(data.won) ~= 'boolean' or not finite(data.unlocked, 1, 2)
        or data.unlocked % 1 ~= 0 or (data.mode ~= 'playing' and data.mode ~= 'result')
        or (data.hp == 0 and data.mode ~= 'result') then
        message(self, 'LOAD FAILED: INVALID GAME SAVE'); return false
    end
    self.hp, self.elapsed = data.hp, data.elapsed
    self.keys, self.won, self.unlocked = {data.k1, data.k2, data.k3}, data.won, data.unlocked
    self.state = data.mode
    set_xy(data.x, data.y)
    Physics.set_velocity(0, 0)
    Game.pause(self.state ~= 'playing')
    message(self, 'PROGRESS LOADED')
    return true
end

local function new_game(self)
    Audio.stop('a790ce31-f36b-46af-90ab-25e81c6a0021')
    Audio.stop('a790ce31-f36b-46af-90ab-25e81c6a0022')
    self.hp, self.elapsed, self.keys, self.won = 3, 0, {false, false, false}, false
    self.state = 'playing'
    set_xy(-2.6, 0)
    Physics.set_velocity(0, 0)
    message(self, '')
    Game.pause(false)
end

local function volume(self, delta)
    self.volume = math.max(0, math.min(1, self.volume + delta))
    local ok, err = Save.write('settings', {schema = 1, volume = self.volume})
    message(self, ok and 'VOLUME SAVED' or ('SETTINGS SAVE FAILED: ' .. err))
end

return {
    parameters = {
        {name = 'speed', type = 'number', default = 3, min = 0.1, max = 20}
    },
    on_create = function(self)
        self.state, self.message, self.volume = 'menu', '', 0.5
        self.keys, self.hp, self.elapsed, self.won, self.unlocked = {false, false, false}, 3, 0, false, 1
        self.has_save = Save.exists('progress')
        if Save.exists('settings') then
            local settings = Save.load('settings')
            if settings and settings.schema == 1 and type(settings.volume) == 'number'
                and settings.volume >= 0 and settings.volume <= 1 then self.volume = settings.volume
            else message(self, 'SETTINGS COULD NOT BE LOADED') end
        end
        Game.pause(true)
    end,
    fixed_update = function(self, dt)
        local x, y = Input.get_axis('MoveX'), Input.get_axis('MoveY')
        local length = math.sqrt(x*x + y*y)
        if length > 0 then x, y = x / length, y / length end
        Physics.set_velocity(x * params.speed, y * params.speed)
    end,
    update = function(self, dt)
        self.elapsed = math.min(86400, self.elapsed + dt)
    end,
    on_trigger_enter = function(self, other)
        if self.state ~= 'playing' then return end
        for i, id in ipairs(key_ids) do
            if other == id and not self.keys[i] then
                self.keys[i] = true
                Audio.play('a790ce31-f36b-46af-90ab-25e81c6a0022', self.volume * 0.6)
            end
        end
        if key_count(self) == 3 then
            self.state, self.won, self.unlocked = 'result', true, 2
            Game.pause(true)
            save_progress(self)
        end
    end,
    on_collision_enter = function(self, other)
        if self.state ~= 'playing' or other ~= '40000000-0000-0000-0000-000000000006' then return end
        self.hp = math.max(0, self.hp - 1)
        Audio.play('a790ce31-f36b-46af-90ab-25e81c6a0021', self.volume * 0.6)
        if self.hp == 0 then
            self.state, self.won = 'result', false
            Game.pause(true)
            save_progress(self)
        end
    end,
    on_ui = function(self)
        if Input.was_action_pressed('Pause') then
            if self.state == 'playing' then self.state = 'paused'; Game.pause(true)
            elseif self.state == 'paused' then self.state = 'playing'; Game.pause(false) end
        end
        if self.state == 'menu' then
            UI.panel(200, 100, 880, 540)
            UI.label('COLLECT AND CONTINUE', 270, 155, 4)
            UI.label('COLLECT 3 KEYS. AVOID THE RED WALL.', 270, 220, 2)
            if UI.button('start', 'NEW GAME', 430, 280, 420, 52) then new_game(self) end
            if UI.button('continue', 'CONTINUE', 430, 348, 420, 52, self.has_save) then load_progress(self) end
            UI.label('VOLUME: ' .. math.floor(self.volume * 100 + 0.5), 430, 440, 3)
            if UI.button('quieter', 'VOL -', 430, 492, 190, 48) then volume(self, -0.1) end
            if UI.button('louder', 'VOL +', 660, 492, 190, 48) then volume(self, 0.1) end
            UI.label('MOUSE OR TAB/ARROWS + ENTER', 430, 580, 2)
        elseif self.state == 'playing' then
            UI.panel(20, 18, 1240, 70)
            UI.label('KEYS: ' .. key_count(self) .. '/3', 40, 42, 3)
            UI.label('HP: ' .. self.hp, 310, 42, 3)
            UI.label('TIME: ' .. math.floor(self.elapsed), 500, 42, 3)
            if UI.button('pause', 'PAUSE', 1000, 30, 230, 46) then self.state = 'paused'; Game.pause(true) end
            UI.label('MOVE: WASD/ARROWS   PAUSE: ESC', 20, 680, 2)
        elseif self.state == 'paused' then
            UI.panel(390, 145, 500, 465)
            UI.label('PAUSED', 430, 190, 4)
            if UI.button('resume', 'RESUME', 430, 250, 420, 52) then self.state = 'playing'; Game.pause(false) end
            if UI.button('save', 'SAVE', 430, 316, 420, 52) then save_progress(self) end
            if UI.button('load', 'LOAD', 430, 382, 420, 52, self.has_save) then load_progress(self) end
            if UI.button('menu', 'MENU', 430, 448, 420, 52) then self.state = 'menu'; message(self, '') end
            if UI.button('quieter', 'VOL -', 430, 514, 190, 48) then volume(self, -0.1) end
            if UI.button('louder', 'VOL +', 640, 514, 210, 48) then volume(self, 0.1) end
        else
            UI.panel(300, 180, 680, 360)
            UI.label(self.won and 'YOU WIN!' or 'GAME OVER', 400, 230, 5)
            UI.label('KEYS: ' .. key_count(self) .. '/3  TIME: ' .. math.floor(self.elapsed), 400, 292, 3)
            if UI.button('restart', 'NEW GAME', 430, 350, 420, 52) then new_game(self) end
            if UI.button('menu', 'MENU', 430, 420, 420, 52) then self.state = 'menu'; message(self, '') end
        end
        if self.message ~= '' then UI.label(self.message, 240, 650, 2) end
    end
}
