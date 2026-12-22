return {
    parameters = {
        { name = "target", type = "entity" },
        { name = "deadZoneX", type = "number", default = 2, min = 0, max = 20 },
        { name = "deadZoneY", type = "number", default = 1.5, min = 0, max = 20 },
        { name = "smooth", type = "number", default = 8, min = 0, max = 50 },
        { name = "minX", type = "number", default = -20 },
        { name = "maxX", type = "number", default = 20 },
        { name = "minY", type = "number", default = -10 },
        { name = "maxY", type = "number", default = 10 }
    },
    on_create = function(self)
        assert(params.minX <= params.maxX and params.minY <= params.maxY, "Invalid camera bounds")
        self.target = Entity.get_component(params.target, "Transform")
    end,
    update = function(self, dt)
        if not self.target then return end
        local player = self.target.get_world_position()
        if not player then return end
        local camera = Transform.get_world_position()
        local function goal(p, c, deadZone)
            if p > c + deadZone then return p - deadZone end
            if p < c - deadZone then return p + deadZone end
            return c
        end
        local x = math.max(params.minX, math.min(params.maxX, goal(player.x, camera.x, params.deadZoneX)))
        local y = math.max(params.minY, math.min(params.maxY, goal(player.y, camera.y, params.deadZoneY)))
        local alpha = params.smooth == 0 and 1 or 1 - math.exp(-params.smooth * dt)
        camera.x = math.max(params.minX, math.min(params.maxX, camera.x + (x - camera.x) * alpha))
        camera.y = math.max(params.minY, math.min(params.maxY, camera.y + (y - camera.y) * alpha))
        Transform.set_world_position(camera)
    end
}
