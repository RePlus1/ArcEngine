return {
 on_create=function(self) self.t=0 end,
 fixed_update=function(self,dt)
  self.t=self.t+dt
  Physics3D.set_velocity(Vec3(0,.22*math.cos(self.t*1.5),0))
 end
}
