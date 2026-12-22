return {
 update=function(self)
  local p=Entity.get_world_position(params.runner)
  if p then Transform.set_world_position(Vec3(p.x+2,3.3,params.spatial and 16 or 14)) end
 end
}
