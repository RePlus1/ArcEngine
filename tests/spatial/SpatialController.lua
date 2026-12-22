local camera = '60000000-0000-0000-0000-000000000001'
return {
    parameters = { {name='speed', type='number', default=0.5, min=0.1, max=2} },
    on_create = function(self)
        self.time = 0
        self.origin = Transform.get_local_position()
        assert(not Scene.set_camera_projection(camera, 99))
    end,
    update = function(self, dt)
        self.time = self.time + dt
        local p = Vec3(self.origin.x, self.origin.y, self.origin.z)
        p.x = p.x + math.sin(self.time) * 0.6
        Transform.set_local_position(p)
        Transform.set_local_euler(Vec3(0.3, self.time * params.speed, 0.15))
        if Entity.id == '60000000-0000-0000-0000-000000000002' and Input.was_key_pressed('P') then
            assert(Scene.set_camera_projection(camera, 1 - Scene.get_camera_projection(camera)))
        end
        if Entity.id == '60000000-0000-0000-0000-000000000002' and Input.was_key_pressed('R') then
            Scene.load('a790ce31-f36b-46af-90ab-25e81c6a0063')
        end
    end
}
