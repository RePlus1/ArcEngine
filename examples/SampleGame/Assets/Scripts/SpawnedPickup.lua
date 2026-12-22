return {
    on_create=function(self)
        print('Prefab sample instance ready: ' .. Entity.id)
        Audio.play('a790ce31-f36b-46af-90ab-25e81c6a0022', 0.25)
    end,
    update=function(self, dt)
        local a = Transform.get_local_euler()
        a.z = a.z + dt
        Transform.set_local_euler(a)
    end
}
