local function set_xy(x, y)
    local p = Transform.get_local_position()
    p.x, p.y = x, y
    Transform.set_local_position(p)
end

local scenes = {'a790ce31-f36b-46af-90ab-25e81c6a0052', 'a790ce31-f36b-46af-90ab-25e81c6a0053'}
local prefix = '50000000-0000-0000-0000-00000000000'
local keys = {prefix .. '3', prefix .. '4', prefix .. '5'}
local enemy, gate = prefix .. '6', prefix .. '7'
local hit_sound = 'a790ce31-f36b-46af-90ab-25e81c6a0021'
local key_sound = 'a790ce31-f36b-46af-90ab-25e81c6a0022'

local function note(self, text) self.message = string.sub(text or '', 1, 78) end
local function count(self)
    local n = 0
    for i = 1, 3 do if self.keys[i] then n = n + 1 end end
    return n
end
local function paint(self)
    for i, id in ipairs(keys) do Scene.set_sprite_tint(id, 0.25, 0.95, 0.5, self.keys[i] and 0 or 1) end
    Scene.set_sprite_tint(gate, count(self) == 3 and 0.2 or 0.65, count(self) == 3 and 0.9 or 0.35, 1, 1)
end
local function fresh(level)
    return {schema = 1, level = level, hp = 3, elapsed = 0, x = -5.5, y = -2.2,
        k1 = false, k2 = false, k3 = false, won = false}
end
local function valid(d)
    local function number(v, low, high) return type(v) == 'number' and v == v and v >= low and v <= high end
    return type(d) == 'table' and d.schema == 1 and (d.level == 1 or d.level == 2)
        and number(d.hp, 0, 3) and d.hp % 1 == 0 and number(d.elapsed, 0, 86400)
        and number(d.x, -6.4, 6.4) and number(d.y, -3.1, 3.1)
        and type(d.k1) == 'boolean' and type(d.k2) == 'boolean' and type(d.k3) == 'boolean'
        and type(d.won) == 'boolean' and (not d.won or (d.level == 2 and d.hp > 0 and d.k1 and d.k2 and d.k3))
end
local function snapshot(self)
    local p = Transform.get_local_position()
    local x, y = p.x, p.y
    return {schema = 1, level = params.level, hp = self.hp, elapsed = self.elapsed,
        x = x, y = y, k1 = self.keys[1], k2 = self.keys[2], k3 = self.keys[3], won = self.won}
end
local function persist(self, data)
    local ok, err = Save.write('escape-progress', data or snapshot(self))
    self.has_save = self.has_save or ok
    note(self, ok and 'PROGRESS SAVED' or ('SAVE FAILED: ' .. err))
    return ok
end
local function apply(self, d)
    self.hp, self.elapsed, self.keys, self.won = d.hp, d.elapsed, {d.k1, d.k2, d.k3}, d.won
    self.enemy, self.exit, self.invulnerable = false, false, 1.2
    self.state = d.won and 'won' or (d.hp == 0 and 'dead' or 'playing')
    set_xy(d.x, d.y)
    Physics.set_velocity(0, 0)
    paint(self)
    Game.pause(self.state ~= 'playing')
end
local function change(self, d)
    if d.level == params.level then apply(self, d); return true end
    d.active = true
    local ok, err = Save.write('escape-transfer', d)
    if not ok then note(self, 'TRAVEL SAVE FAILED: ' .. err); return false end
    if not Scene.load(d.level == 1 and params.first_scene or params.second_scene) then
        Save.write('escape-transfer', {active = false})
        note(self, 'LEVEL COULD NOT BE LOADED'); return false
    end
    self.state = 'loading'
    Game.pause(true)
    return true
end
local function continue_game(self)
    local d, err = Save.load('escape-progress')
    if not d then note(self, 'LOAD FAILED: ' .. err); return end
    if not valid(d) then note(self, 'LOAD FAILED: INVALID ESCAPE SAVE'); return end
    if change(self, d) then note(self, 'PROGRESS LOADED') end
end
local function new_game(self)
    local d = fresh(1)
    if change(self, d) then persist(self, d) end
end
local function volume(self, delta)
    self.volume = math.max(0, math.min(1, self.volume + delta))
    local ok, err = Save.write('escape-settings', {schema = 1, volume = self.volume})
    note(self, ok and 'VOLUME SAVED' or ('SETTINGS FAILED: ' .. err))
end
local function damage(self)
    if self.state ~= 'playing' or self.invulnerable > 0 then return end
    self.hp, self.invulnerable = math.max(0, self.hp - 1), 1.2
    Audio.play(hit_sound, self.volume * 0.6)
    note(self, 'HIT! MOVE AWAY FROM THE RED PATROL')
    if self.hp == 0 then
        self.state = 'dead'; Physics.set_velocity(0, 0); Game.pause(true); persist(self)
    end
end

return {
    parameters = {
        {name = 'level', type = 'integer', default = 1, min = 1, max = 2},
        {name = 'speed', type = 'number', default = 4, min = 0.1, max = 12},
        {name = 'first_scene', type = 'asset', asset_type = 'Scene', default = scenes[1]},
        {name = 'second_scene', type = 'asset', asset_type = 'Scene', default = scenes[2]}
    },
    on_create = function(self)
        self.state, self.message, self.volume = 'menu', '', 0.5
        self.hp, self.keys, self.elapsed, self.won = 3, {false, false, false}, 0, false
        self.enemy, self.exit, self.invulnerable = false, false, 0
        self.has_save = Save.exists('escape-progress')
        if Save.exists('escape-settings') then
            local d = Save.load('escape-settings')
            if d and d.schema == 1 and type(d.volume) == 'number' and d.volume >= 0 and d.volume <= 1 then
                self.volume = d.volume
            else note(self, 'SETTINGS COULD NOT BE LOADED') end
        end
        Game.pause(true)
        if Save.exists('escape-transfer') then
            local d = Save.load('escape-transfer')
            if d and d.active == true then
                local ok, err = Save.write('escape-transfer', {active = false})
                if not ok then note(self, 'TRAVEL CONSUME FAILED: ' .. err)
                elseif valid(d) and d.level == params.level then apply(self, d)
                else note(self, 'INVALID LEVEL TRANSFER') end
            end
        end
        paint(self)
    end,
    fixed_update = function(self)
        local x, y = Input.get_axis('MoveX'), Input.get_axis('MoveY')
        local n = math.sqrt(x*x + y*y)
        if n > 0 then x, y = x / n, y / n end
        Physics.set_velocity(x * params.speed, y * params.speed)
    end,
    update = function(self, dt)
        self.elapsed = math.min(86400, self.elapsed + dt)
        self.invulnerable = math.max(0, self.invulnerable - dt)
        if self.enemy then damage(self) end
        if self.state == 'playing' and self.exit and count(self) == 3 then
            if params.level == 1 then
                local d = fresh(2); d.elapsed = self.elapsed
                if change(self, d) then persist(self, d) end
            else
                self.won, self.state = true, 'won'
                Physics.set_velocity(0, 0); Game.pause(true); persist(self)
            end
        end
    end,
    on_trigger_enter = function(self, other)
        if other == enemy then self.enemy = true end
        if other == gate then self.exit = true end
        if self.state ~= 'playing' then return end
        for i, id in ipairs(keys) do
            if other == id and not self.keys[i] then
                self.keys[i] = true; Audio.play(key_sound, self.volume * 0.6); paint(self)
                note(self, count(self) == 3 and 'EXIT UNLOCKED - REACH THE BLUE GATE' or 'KEY COLLECTED')
            end
        end
    end,
    on_trigger_exit = function(self, other)
        if other == enemy then self.enemy = false end
        if other == gate then self.exit = false end
    end,
    on_ui = function(self)
        -- Requests commit at the end of the same frame. Seeing the old VM
        -- again means preflight failed; retain an operable pause menu.
        if self.state == 'loading' then
            self.state = 'paused'
            Save.write('escape-transfer', {active = false})
            note(self, 'LEVEL LOAD FAILED - RESUME OR LOAD TO RETRY')
        end
        if Input.was_action_pressed('Pause') then
            if self.state == 'playing' then self.state = 'paused'; Game.pause(true)
            elseif self.state == 'paused' then self.state = 'playing'; Game.pause(false) end
        end
        if self.state == 'menu' then
            UI.panel(200, 95, 880, 550)
            UI.label('KEY ESCAPE', 360, 140, 5)
            UI.label('TWO LEVELS. THREE KEYS EACH. REACH THE BLUE EXIT.', 260, 210, 2)
            UI.label('AVOID RED PATROLS. MOVE: WASD / ARROWS', 280, 245, 2)
            if UI.button('start', 'NEW GAME', 430, 280, 420, 52) then new_game(self) end
            if UI.button('continue', 'CONTINUE', 430, 348, 420, 52, self.has_save) then continue_game(self) end
            UI.label('VOLUME: ' .. math.floor(self.volume*100+0.5), 430, 430, 3)
            if UI.button('quieter', 'VOL -', 430, 485, 190, 48) then volume(self, -0.1) end
            if UI.button('louder', 'VOL +', 660, 485, 190, 48) then volume(self, 0.1) end
            UI.label('MOUSE OR TAB / ARROWS + ENTER', 370, 575, 2)
        elseif self.state == 'playing' then
            UI.panel(20, 18, 1240, 70)
            UI.label('LEVEL ' .. params.level .. '/2', 40, 42, 3)
            UI.label('KEYS ' .. count(self) .. '/3', 300, 42, 3)
            UI.label('HP ' .. self.hp, 580, 42, 3)
            UI.label('TIME ' .. math.floor(self.elapsed), 760, 45, 2)
            if UI.button('pause', 'PAUSE', 1000, 30, 230, 46) then self.state = 'paused'; Game.pause(true) end
            UI.label(count(self) == 3 and 'EXIT OPEN! REACH THE BLUE GATE' or 'COLLECT GREEN KEYS. AVOID RED PATROL. ESC: PAUSE', 100, 675, 2)
        elseif self.state == 'paused' then
            UI.panel(390, 140, 500, 470)
            UI.label('PAUSED', 430, 185, 4)
            if UI.button('resume', 'RESUME', 430, 250, 420, 52) then self.state = 'playing'; Game.pause(false) end
            if UI.button('save', 'SAVE', 430, 316, 420, 52) then persist(self) end
            if UI.button('load', 'LOAD', 430, 382, 420, 52, self.has_save) then continue_game(self) end
            if UI.button('menu', 'MENU', 430, 448, 420, 52) then self.state = 'menu' end
            if UI.button('quieter', 'VOL -', 430, 514, 190, 48) then volume(self, -0.1) end
            if UI.button('louder', 'VOL +', 640, 514, 210, 48) then volume(self, 0.1) end
        elseif self.state == 'won' or self.state == 'dead' then
            UI.panel(270, 165, 740, 400)
            UI.label(self.won and 'YOU ESCAPED!' or 'CAUGHT!', 350, 215, 4)
            UI.label(self.won and 'BOTH LEVELS COMPLETE' or ('LEVEL ' .. params.level .. ' - TRY AGAIN'), 380, 285, 3)
            if self.won then
                if UI.button('new', 'NEW GAME', 430, 350, 420, 52) then new_game(self) end
            else
                if UI.button('retry', 'RETRY LEVEL', 430, 350, 420, 52) then
                    local d = fresh(params.level); apply(self, d); persist(self)
                end
            end
            if UI.button('menu', 'MENU', 430, 420, 420, 52) then self.state = 'menu' end
        else UI.label('LOADING LEVEL...', 400, 320, 3) end
        if self.message ~= '' then UI.label(self.message, 180, 630, 2) end
    end
}
