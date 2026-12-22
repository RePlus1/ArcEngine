return {
    on_create = function(self)
        self.closed = Transform.get_local_position()
        self.open = false
        Events.subscribe("reset")
    end,
    on_message = function(self, name, data, sender)
        if name == "open" and not self.open then
            self.open = true
            local sprite = Entity.get_component(Entity.id, "Sprite")
            if sprite then sprite.set_tint(1, 0.8, 0.2, 1) end
            Events.publish("door_opened", { door = Entity.id })
        end
    end,
    on_event = function(self, name)
        if name == "reset" then
            self.open = false
            Entity.set_sprite_tint(Entity.id, 0.6, 0.3, 0.1, 1)
        end
    end,
    update = function(self, dt)
        local p = Transform.get_local_position()
        local goal = self.closed.y + (self.open and 3 or 0)
        p.y = p.y + (goal - p.y) * (1 - math.exp(-6 * dt))
        Transform.set_local_position(p)
    end
}
