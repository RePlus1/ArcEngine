-- Original ArcEngine sample. World-space Y-up walking; no animation/root motion.
return {
 on_create=function(self)
  self.t=0;self.head=false;self.gap=false;self.checkpoint=false;self.platform=false;self.won=false
  self.spawn=Transform.get_world_position();self.jumps=0;self.lands=0
 end,
 fixed_update=function(self,dt)
  self.t=self.t+dt
  local p=Transform.get_world_position();local state=Character.state()
  if params.autoplay and math.floor(p.x/3)~=self.zone then
   self.zone=math.floor(p.x/3);print("Character5 zone",self.zone,p.x,p.y,state.grounded)
  end
  if p.y < -5 or Input.was_key_pressed("R") then
   Character.teleport(self.spawn);Character.move(Vec3(0,0,0));self.head=false;self.gap=false
   if params.autoplay then error("Autoplay fell off the course at x="..p.x) end
   self.checkpoint=false;self.platform=false;self.won=false;self.transition=false;self.jumps=0;self.lands=0;self.t=0
   return
  end
  if params.spatial then
   local x=(Input.is_key_down("D") and 1 or 0)-(Input.is_key_down("A") and 1 or 0)
   local z=(Input.is_key_down("S") and 1 or 0)-(Input.is_key_down("W") and 1 or 0)
   if params.autoplay then x=self.t<1.5 and .6 or 0;z=self.t<1.5 and .6 or 0 end
   Character.move(Vec3(x,0,z))
   if params.autoplay and self.t>.25 and not self.head and state.grounded then Character.jump();self.head=true end
   if params.autoplay and self.t>2.3 and not self.won then
    assert(p.x>self.spawn.x+2 and p.z>self.spawn.z+2 and state.grounded)
    assert(self.jumps>0 and self.lands>0);self.won=true;print("Character5 free passed")
   end
  else
   assert(math.abs(p.z)<.0001,"Planar character depth drift")
   local x=(Input.is_key_down("D") and 1 or 0)-(Input.is_key_down("A") and 1 or 0)
   if params.autoplay then x=self.won and 0 or 1 end
   Character.move_planar(x,0)
   if params.autoplay and state.grounded then
    if p.x>9.05 and not self.head then Character.jump();self.head=true
    elseif p.x>11.05 and not self.gap then Character.jump();self.gap=true end
   end
   if state.ground_entity==params.platform then self.platform=true end
   if self.won and (params.autoplay or Input.was_key_pressed("N")) then
    assert(not params.autoplay or (self.checkpoint and self.platform and self.gap and self.jumps>=2))
    if not self.transition then
     self.transition=true;print("Character5 course passed");assert(Scene.load(params.nextScene))
    end
   end
   if params.autoplay then assert(self.t<18,"Course autoplay timed out") end
  end
  if Input.was_key_pressed("Space") then Character.jump() end
 end,
 on_character_jump=function(self,s) self.jumps=self.jumps+1;assert(s.jumped) end,
 on_character_land=function(self,s) self.lands=self.lands+1;assert(s.grounded) end,
 on_trigger_enter=function(self,other,source)
  assert(source.backend=="Jolt")
  if other==params.checkpoint then self.checkpoint=true end
  if other==params.goal then self.won=true end
 end,
 on_ui=function(self)
  UI.panel(12,12,720,105)
  UI.label(params.spatial and "3D WALKING: WASD / SPACE / R" or "CHARACTER COURSE: A D / SPACE JUMP / R RESET",24,23,2)
  local status=params.spatial and "EXPLORE XZ GROUND - SPACE JUMP - R RESET"
    or (self.won and "COURSE CLEAR! N: FREE 3D ROOM" or "RAMP - STAIRS - ROOF - GAP - LIFT - GOAL")
  UI.label(status,24,50,2)
  UI.label(params.spatial and "EXPLORE THE ROOM AND RESET WITH R" or "REACH THE GOLD MARKER THEN N TO ENTER THE 3D ROOM",24,77,1.5)
 end
}
