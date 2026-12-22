return {
    parameters = {
        {name='next_scene', type='asset', asset_type='Scene', default='a790ce31-f36b-46af-90ab-25e81c6a0034'},
        {name='pickup_prefab', type='asset', asset_type='Prefab', default='a790ce31-f36b-46af-90ab-25e81c6a0032'},
        {name='spawn_on_create', type='boolean', default=false}
    },
    on_create=function(self)
        print('Scene flow ready: N switches scene, P spawns a pickup')
        if params.spawn_on_create then
            assert(Prefab.spawn(params.pickup_prefab, 0, 0) ~= '')
        else
            Audio.play('a790ce31-f36b-46af-90ab-25e81c6a0021', 0.1, true)
        end
    end,
    update=function(self, dt)
        if Input.was_action_pressed('NextScene') then assert(Scene.load(params.next_scene)) end
        if Input.was_action_pressed('SpawnPrefab') then
            assert(Prefab.spawn(params.pickup_prefab, -1, 1) ~= '')
        end
    end
}
