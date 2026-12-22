return {
    component = {id = "project.Inventory", name = "Inventory", version = 1, fields = {{id = "keys", name = "Keys", type = "integer", default = 0, min = 0, max = 10}, {id = "pickupKeys", name = "Pickup Keys", type = "integer", default = 1, min = 0, max = 10}}, requires = {}},
    on_create = function(self)
        local health = Entity.get_component(Entity.id, 'project.Health')
        if not health then return end
        assert(health.hp == 75, 'Health must run before Inventory')
        self.keys = self.pickupKeys
    end
}
