local states={'Idle','Run','Jump','Hurt'}
return {
 on_create=function(self) self.clock=0;self.state=1;assert(Animation.play('Idle',true)) end,
 fixed_update=function(self,dt)
   self.clock=self.clock+dt
   if self.clock>=0.75 then self.clock=self.clock-0.75;self.state=self.state%4+1;assert(Animation.play(states[self.state],true)) end
   if Input.was_key_pressed('Space') then assert(Animation.play('Jump',true)) end
   if Input.was_key_pressed('H') then assert(Animation.play('Hurt',true)) end
 end,
 on_animation_event=function(self,event)
   -- Audio/VFX consumers may react here; gameplay hit checks remain explicit.
   if event.name=='entered' then print('animation:'..event.payload) end
 end
}