return {
    component = {id = "project.Interaction", name = "Interaction", version = 1, fields = {{id = "doorOpen", name = "Door Open", type = "bool", default = false}}, requires = {"project.Health", "project.Inventory"}},
    on_create = function(self)
        local health = Entity.get_component(Entity.id, 'project.Health')
        local inventory = Entity.get_component(Entity.id, 'project.Inventory')
        if not health or not inventory then return end
        assert(health.hp == 75 and inventory.keys == 1, 'Component order changed')
        self.doorOpen = true
        Entity.set_sprite_tint(Entity.id, 0.2, 0.9, 0.4, 1)
        local ok, message = Save.write('component-sample', {
            hp = health.hp, keys = inventory.keys, doorOpen = self.doorOpen })
        assert(ok, message)
        local saved, error = Save.load('component-sample')
        assert(saved and saved.hp == 75 and saved.keys == 1 and saved.doorOpen, error)
        print('Component composition passed: hp=75 keys=1 doorOpen=true')
    end
}
