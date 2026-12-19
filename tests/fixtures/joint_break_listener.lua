-- An entity script for tests/lua/joint_break.lua: counts its onJointBroken calls and remembers what the joint held
function onStart(self)
  self.breaks = 0
end

function onJointBroken(self, force, torque)
  self.breaks = self.breaks + 1
  self.lastForce = force
  self.lastTorque = torque
end
