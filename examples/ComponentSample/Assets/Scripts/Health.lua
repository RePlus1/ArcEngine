return {
    component = {id = "project.Health", name = "Health", version = 1, fields = {{id = "hp", name = "Hit Points", type = "number", default = 100, min = 0, max = 100}, {id = "amount", name = "Damage", type = "number", default = 25, min = 0, max = 100}}, requires = {}},
    on_create = function(self) self:take_damage(self.amount) end,
    take_damage = function(self, amount)
        self.hp = math.max(0, self.hp - amount)
    end
}
