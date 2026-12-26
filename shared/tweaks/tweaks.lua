-- Gameplay options and original-game fixes, run inside Psychonauts.
-- Lua 4.0: no true/false, no '#', and locals of an outer function need '%'.
-- Loading a level clears every Lua global, so both apps load this again, and call it about
-- once a second. PsyLauncherTweaks is a list like ",one_hit_ko,gravity_50,".
-- Used by the launcher and by multiplayer. Read README.md in this folder before changing it.

function PsyLauncherOn(name)
  return strfind(PsyLauncherTweaks or "", "," .. name .. ",", 1, 1)
end

-- An option with a number is written "gravity_50". Returns the normal value when it's off.
function PsyLauncherNumber(name, normal)
  local first, last, value = strfind(PsyLauncherTweaks or "", "," .. name .. "_(%d+),")
  return (value and tonumber(value)) or normal
end

-- "fix_all" turns on every fix, so a new one doesn't need a new option in multiplayer.
function PsyLauncherFix(name)
  return PsyLauncherOn("fix_all") or PsyLauncherOn(name)
end

-- Changes one field of a game object, and remembers the original for PsyLauncherRestore.
function PsyLauncherSwap(e, key, value)
  if not e.PsyLauncherOld then
    e.PsyLauncherOld = {}
  end
  if not e.PsyLauncherOld[key] then
    e.PsyLauncherOld[key] = {value = e[key]}
  end
  e[key] = value
end

function PsyLauncherRestore(e)
  if e.PsyLauncherOld then
    for key, old in e.PsyLauncherOld do
      e[key] = old.value
    end
    e.PsyLauncherOld = nil
  end
end

-- Crows can only be scared off and salamanders can't be hit, so they need nothing.
-- ScavengerSquirrel is left out because Raz has to take its acorn.
PsyLauncherAnimals = {
  ["ca.characters.squirrel"] = 1,
  ["ca.characters.cutebird"] = 1,
  ["ca.characters.seagull"] = 1,
}

PsyLauncherPredators = {
  ["global.enemies.bear"] = 1,
  ["global.enemies.cougar"] = 1,
}

function PsyLauncherIgnore()
end

function PsyLauncherNo()
  return 0
end

function PsyLauncherProtect(animal)
  PsyLauncherSwap(animal, "ImmuneToMelee", kMELEEIMMUNE_STANDARD)
  PsyLauncherSwap(animal, "ImmuneToPsiBlast", kPSIBLASTIMMUNE_PASSTHROUGH)
  PsyLauncherSwap(animal, "Telekinesis", kTKBEHAVIOR_NONE)
  PsyLauncherSwap(animal, "firestartResistance", kFS_RESIST_NO_FX)
  -- The levitation ball's spikes don't check ImmuneToMelee.
  PsyLauncherSwap(animal, "onNewMoveMelee", PsyLauncherIgnore)
  PsyLauncherSwap(animal, "onPsiBlast", PsyLauncherIgnore)
end

-- Bears and cougars stay, but they don't notice Raz, so they wander around their home.
-- They keep Raz as their target, because their scripts measure the distance to it.
function PsyLauncherCalmPredator(e)
  PsyLauncherSwap(e, "isTargetVisible", PsyLauncherNo)
  PsyLauncherSwap(e, "shouldBeAwareOfTarget", PsyLauncherNo)
  PsyLauncherSwap(e, "checkMelee", PsyLauncherNo)
  PsyLauncherSwap(e, "checkRanged", PsyLauncherNo)
  PsyLauncherSwap(e, "checkChase", PsyLauncherNo)
  PsyLauncherSwap(e, "checkBeeLine", PsyLauncherNo)
  PsyLauncherSwap(e, "orientToTarget", PsyLauncherIgnore)
  if e.TKClaw then
    e.TKClaw:deactivate()
  end
end

function PsyLauncherProtectPredator(e)
  PsyLauncherProtect(e)
  PsyLauncherSwap(e, "bIsInvulnerable", 1)
  PsyLauncherSwap(e, "onConfusion", PsyLauncherIgnore)
  PsyLauncherSwap(e, "onCollideBallNMCollide", PsyLauncherIgnore)
end

-- Puts an animal in the state that the options ask for: "", "calm", "safe" or both. An option
-- can change during a level in multiplayer.
function PsyLauncherAnimalState(e, calm, safe)
  local state = (calm and "calm" or "") .. (safe and "safe" or "")
  if (e.PsyLauncherState or "") == state then
    return
  end
  if PsyLauncherBeforeChange then
    PsyLauncherBeforeChange(e)
  end
  PsyLauncherRestore(e)
  e.PsyLauncherState = state
  if calm then
    PsyLauncherCalmPredator(e)
  end
  if safe then
    if PsyLauncherPredators[strlower(e.Type)] then
      PsyLauncherProtectPredator(e)
    else
      PsyLauncherProtect(e)
    end
  end
end

function PsyLauncherIsBoss(e)
  if e.modes or e.orderedModes or e.setHealthBar or e.subtractHealthLevel or e.maxHP then
    return 1
  end
  if not (e.takeDamage or e.onDamage or e.onNewMoveMelee or e.onPsiBlast or e.rTarget) then
    return
  end
  local name = strlower(e.Name or "")
  for i, boss in {"boss", "lungfish", "denmother", "butcher", "kochamara", "phantom", "jasper",
                  "elodio", "oleander", "megacensor", "tank"} do
    if strfind(name, boss, 1, 1) then
      return 1
    end
  end
  return strfind(strlower(e.Type or ""), "boss", 1, 1)
end

-- Enemies and bosses, which are the only things that the enemy options change.
function PsyLauncherIsEnemy(e)
  if e == Global.player or type(e.Name) ~= "string" or (IsDead and IsDead(e) == 1) then
    return
  end
  local kind = strlower(e.Type)
  return PsyLauncherIsBoss(e) or strfind(kind, "enemies.", 1, 1) or strfind(kind, "enemy", 1, 1) or
         strfind(kind, "censor", 1, 1)
end

-- Without a target, an enemy has nobody to attack. They look for one again, so this repeats.
function PsyLauncherCalmEnemy(e)
  if e.rTarget ~= nil then e.rTarget = nil end
  if e.target ~= nil then e.target = nil end
  if type(e.currentMode) == "table" then
    e.currentMode.rTarget = nil
    if e.currentMode.target ~= nil then e.currentMode.target = nil end
  end
  if type(e.modes) == "table" then
    for key, mode in e.modes do
      if type(mode) == "table" then
        mode.rTarget = nil
        if mode.target ~= nil then mode.target = nil end
      end
    end
  end
  local state = type(e.stateName) == "string" and strlower(e.stateName) or ""
  for i, word in {"attack", "chase", "pursue", "combat", "alert", "charge", "shoot", "strike",
                  "lunge", "aggro", "fight", "battle"} do
    if strfind(state, word, 1, 1) then
      if e.setState then
        e:setState("Idle")
      elseif SetState then
        SetState(e, "Idle")
      end
      return
    end
  end
end

-- Health and speed are percentages of the original. Health that an enemy has lost stays lost.
function PsyLauncherScaleEnemy(e, health, speed)
  health = health / 100
  if type(e.maxHP) == "number" and e.maxHP > 0 then
    if not e.PsyLauncherMaxHP then
      e.PsyLauncherMaxHP = e.maxHP
      e.PsyLauncherLuaHealth = 1
    end
    local most = floor(e.PsyLauncherMaxHP * health + 0.5)
    if most < 1 then most = 1 end
    if most ~= e.maxHP then
      if type(e.HP) == "number" then
        local left = floor(most * PsyLauncherPart(e.HP / e.maxHP) + 0.5)
        if e.HP > 0 and left < 1 then left = 1 end
        e.HP = left
      end
      e.maxHP = most
      if e.setHealthBar and type(e.HP) == "number" then
        e:setHealthBar(e.HP, e.maxHP)
      end
    end
  elseif type(e.HP) == "number" and e.HP > 1 and not e.PsyLauncherMaxHP then
    if not e.PsyLauncherHP then
      e.PsyLauncherHP = e.HP
      e.PsyLauncherHealth = 1
      e.PsyLauncherLuaHealth = 1
    end
    if e.PsyLauncherHealth ~= health then
      local left = floor(e.PsyLauncherHP * health * PsyLauncherPart(e.HP / (e.PsyLauncherHP * e.PsyLauncherHealth)) + 0.5)
      if left < 1 then left = 1 end
      e.HP = left
      e.PsyLauncherHealth = health
    end
  end
  if (e.PsyLauncherSpeed or 100) == speed then
    return
  end
  e.PsyLauncherSpeed = speed
  speed = speed / 100
  if SetEntityAnimSpeedScale then
    SetEntityAnimSpeedScale(e, speed)
  end
  for i, key in {"speed", "maxSpeed"} do
    if type(e[key]) == "number" then
      e["PsyLauncherBase" .. key] = e["PsyLauncherBase" .. key] or e[key]
      e[key] = e["PsyLauncherBase" .. key] * speed
    end
  end
  if type(e.modes) == "table" then
    for key, mode in e.modes do
      if type(mode) == "table" and type(mode.iChaseSpeedScale) == "number" then
        mode.PsyLauncherBaseChase = mode.PsyLauncherBaseChase or mode.iChaseSpeedScale
        mode.iChaseSpeedScale = mode.PsyLauncherBaseChase * speed
      end
    end
  end
end

function PsyLauncherPart(ratio)
  if ratio < 0 then return 0 end
  if ratio > 1 then return 1 end
  return ratio
end

-- Some enemies count hits instead of health. Returns how many hits this one is worth.
function PsyLauncherEnemyHits(e, amount, health)
  if e.PsyLauncherLuaHealth == 1 or health == 100 then
    return amount
  end
  local owed = (e.PsyLauncherHits or 0) + amount * 100 / health
  local hits = floor(owed + 0.0001)
  if hits < 0 then hits = 0 end
  e.PsyLauncherHits = owed - hits
  if e.PsyLauncherHits < 0 then e.PsyLauncherHits = 0 end
  return hits
end

-- One hit can call more than one of these, so only the outermost is counted.
function PsyLauncherHitEnemy(e, name, amount, a, b, c)
  local original = e["PsyLauncherOld" .. name]
  if PsyLauncherInHit == 1 then
    return original(e, amount, a, b, c)
  end
  local counted = name == "takeDamage" or name == "subtractHealthLevel"
  local worth = 1
  if counted and type(amount) == "number" and amount > 0 then
    worth = amount
  end
  local hits = PsyLauncherEnemyHits(e, worth, PsyLauncherNumber("enemy_health", 100))
  if hits <= 0 then
    return
  end
  PsyLauncherInHit = 1
  local result
  if counted then
    result = original(e, hits, a, b, c)
  else
    result = original(e, amount, a, b, c)
    if hits >= 2 then
      original(e, amount, a, b, c)
    end
  end
  PsyLauncherInHit = 0
  return result
end

function PsyLauncherHookEnemy(e)
  if e.PsyLauncherHooked == 1 then
    return
  end
  e.PsyLauncherHooked = 1
  for i, name in {"takeDamage", "subtractHealthLevel", "onNewMoveMelee", "onPsiBlast"} do
    if type(e[name]) == "function" then
      e["PsyLauncherOld" .. name] = e[name]
      e[name] = function(self, amount, a, b, c)
        return PsyLauncherHitEnemy(self, %name, amount, a, b, c)
      end
    end
  end
end

function PsyLauncherEnemy(e)
  local health = PsyLauncherNumber("enemy_health", 100)
  if health ~= 100 then
    PsyLauncherHookEnemy(e)
  end
  PsyLauncherScaleEnemy(e, health, PsyLauncherNumber("enemy_speed", 100))
  if PsyLauncherOn("peaceful_enemies") and not PsyLauncherPredators[strlower(e.Type)] then
    PsyLauncherCalmEnemy(e)
  end
end

-- ActionActor expects a list of groups of lines. Boyd and Loboto have a plain list of
-- lines, so the game loses "ownerOverride" and they speak Raz's replies themselves.
function PsyLauncherGroupLines(actor)
  for item, response in actor.tDefaultResponse do
    local lines = type(response) == "table" and response.tQuickActivateLines
    if type(lines) == "table" then
      for i = 1, getn(lines) do
        if type(lines[i]) == "table" and lines[i].line then
          lines[i] = {lines[i]}
        end
      end
    end
  end
end

-- Fred looks up lines for his things under names that his dialogue doesn't use.
function PsyLauncherFredProp(self, name)
  local filters = {
    gnome = "ActivateGnomeInsane",
    gurneywheel = "ActivateGurneyWheelInsane",
    teddybear = "ActivateTeddybearInsane",
  }
  local filter = name and filters[strlower(name)]
  if filter and self:isInsane() == 1 then
    self.crh:chatterStart(1, 0, 0, filter)
  end
end

-- Boyd's reply to the hedge trimmers is stored under a name that no item has.
function PsyLauncherBoydTrimmers(boyd)
  local lines = boyd.tDefaultResponse
  if not lines.HedgeTrimmers then
    lines.HedgeTrimmers = lines.HedgeClippers
  end
end

-- At the asylum, Boyd starts his usual talk over his reply to Lili's bracelet.
function PsyLauncherBoydItem(self, item, from)
  if item ~= "LilisBracelet" or Global:loadGlobal("bMMCompleted") == 1 then
    return self.PsyLauncherOldOnItem(self, item, from)
  end
  self.rant:onShutUp()
  self:handleItemResponse(item)
end

function PsyLauncherBoydLineDone(self)
  self.rant:onRant()
end

function PsyLauncherBoydBracelet(boyd)
  local response = boyd.tDefaultResponse.LilisBracelet
  local lines = response and response.tQuickActivateLines and response.tQuickActivateLines[1]
  if type(lines) ~= "table" or type(lines[getn(lines)]) ~= "table" or not boyd.rant then
    return
  end
  lines[getn(lines)].callback = "LineDone"
  boyd.onLineDone = PsyLauncherBoydLineDone
  boyd.PsyLauncherOldOnItem = boyd.onItem
  boyd.onItem = PsyLauncherBoydItem
end

-- The original tests a variable that doesn't exist, so "off" lights the fire again.
function PsyLauncherCleaverFire(self, on)
  if on == 0 then
    self.rLeftCleaverFire:stop(1)
    self.rRtCleaverFire:stop(1)
  else
    self.rLeftCleaverFire:attach(self.rLeftCleaver, nil, 1)
    self.rRtCleaverFire:attach(self.rRtCleaver, nil, 1)
  end
end

function PsyLauncherEntity(a, b)
  local e = b or a
  if type(e) ~= "table" or type(e.Type) ~= "string" then
    return
  end
  local kind = strlower(e.Type)
  if PsyLauncherEnemies == 1 and PsyLauncherIsEnemy(e) then
    PsyLauncherEnemy(e)
  end
  if PsyLauncherPredators[kind] then
    -- rAlertTrigger is set at the end of their setup.
    if e.rAlertTrigger then
      local safe = PsyLauncherOn("peaceful_predators")
      -- Multiplayer sends "calm_predators" when enemies don't attack, and calms the others itself.
      PsyLauncherAnimalState(e, safe or PsyLauncherOn("peaceful_enemies") or PsyLauncherOn("calm_predators"), safe)
    end
    return
  end
  if PsyLauncherAnimals[kind] then
    PsyLauncherAnimalState(e, nil, PsyLauncherOn("protect_animals"))
    return
  end
  if e.PsyLauncherDone == 1 then
    return
  end
  if kind == "as.characters.as_fred" then
    if PsyLauncherFix("fix_fred_props") then
      e.PsyLauncherDone = 1
      e.onFredPropActivate = PsyLauncherFredProp
    end
  elseif kind == "mm.characters.boyd" or kind == "as.characters.as_boyd" then
    if PsyLauncherFix("fix_boyd_items") and type(e.tDefaultResponse) == "table" then
      e.PsyLauncherDone = 1
      if kind == "mm.characters.boyd" then
        PsyLauncherBoydTrimmers(e)
      else
        PsyLauncherBoydBracelet(e)
      end
    end
  elseif kind == "mc.characters.butcher" then
    if PsyLauncherFix("fix_cleaver_fire") then
      e.PsyLauncherDone = 1
      e.turnCleaverFireOn = PsyLauncherCleaverFire
    end
  elseif kind == "as.characters.milkman" or kind == "as.characters.lobato" then
    if PsyLauncherFix("fix_raz_lines") and type(e.tDefaultResponse) == "table" then
      e.PsyLauncherDone = 1
      PsyLauncherGroupLines(e)
    end
  end
end

-- Health is kept whole: at less than 1 the game counts Raz as dead.
function PsyLauncherAdjustHealth(self, amount, quiet)
  amount = tonumber(amount)
  if amount and amount < 0 then
    local percent = PsyLauncherNumber("damage", 100)
    if percent == 0 or PsyLauncherOn("peaceful_enemies") then
      amount = 0
    elseif PsyLauncherOn("one_hit_ko") then
      amount = -9999
    else
      local owed = (self.PsyLauncherOwed or 0) - amount * percent / 100
      amount = 0 - floor(owed)
      self.PsyLauncherOwed = owed + amount
    end
  end
  return self.PsyLauncherOldAdjustHealth(self, amount, quiet)
end

-- Reads each constant once a level, before changing it. GetPhysicsConstant gives the game's
-- own value, so a change here is never applied twice.
function PsyLauncherScaleConstants(raz, ids, scale, fallback)
  if not PsyLauncherConstants then
    PsyLauncherConstants = {}
  end
  for i = 1, getn(ids) do
    local id = ids[i]
    if PsyLauncherConstants[id] == nil then
      local value = GetPhysicsConstant and GetPhysicsConstant(id)
      if type(value) ~= "number" or value == 0 then
        value = fallback
      end
      PsyLauncherConstants[id] = value
    end
    if PsyLauncherConstants[id] then
      SetPhysicsConstant(raz, id, PsyLauncherConstants[id] * scale)
    end
  end
end

-- Leaves out any constant that this copy of the game doesn't have.
function PsyLauncherIds(names)
  local ids = {}
  for i = 1, getn(names) do
    local id = getglobal(names[i])
    if id ~= nil then
      tinsert(ids, id)
    end
  end
  return ids
end

-- Percentages of the original gravity and speed. Jumps change less than gravity does, so that
-- low gravity isn't too floaty and Raz can still reach ledges in high gravity.
function PsyLauncherPhysics(raz, gravity, speed, keepGravity)
  if not SetPhysicsConstant then
    return
  end
  gravity = gravity / 100
  speed = speed / 100
  if not keepGravity then
    PsyLauncherScaleConstants(raz, PsyLauncherIds({"PHYSICS_GRAVITY", "PHYSICS_BUBBLEGRAVITY",
      "PHYSICS_RailGravity", "PHYSICS_TRAPEZEGRAVITY"}), gravity, -1500)
    if SetPhysicsFlag and PHYSICS_ENHANCED_GRAVITY then
      if gravity ~= 1 then
        PsyLauncherGravityOff = 1
        SetPhysicsFlag(raz, PHYSICS_ENHANCED_GRAVITY, 0)
      elseif PsyLauncherGravityOff == 1 then
        PsyLauncherGravityOff = 0
        SetPhysicsFlag(raz, PHYSICS_ENHANCED_GRAVITY, 1)
      end
    end
  end
  local jump = 1
  if gravity < 1 then
    jump = 1 + (1 - gravity) * 0.55
  elseif gravity > 1 then
    jump = 1 / (1 + (gravity - 1) * 0.45)
  end
  PsyLauncherScaleConstants(raz, PsyLauncherIds({"PHYSICS_RUNJUMPUPVEL", "PHYSICS_BUBBLEJUMPVEL"}), jump, 500)
  PsyLauncherScaleConstants(raz, PsyLauncherIds({"PHYSICS_PC_RUN", "PHYSICS_PC_WALK", "PHYSICS_PC_CREEP",
    "PHYSICS_XBOX_RUN", "PHYSICS_XBOX_WALK", "PHYSICS_XBOX_CREEP", "PHYSICS_MAXENGLISHSPEED",
    "PHYSICS_MAXENGLISHSPEED2", "PHYSICS_GroundWalkAccel", "PHYSICS_RUNJUMPFWDVEL", "PHYSICS_BubbleMaxUserSpeed",
    "PHYSICS_BubbleTerminalSpeed", "PHYSICS_BubbleAccel", "PHYSICS_RAIL_MAXSPEED", "PHYSICS_WATERMAXSPEED"}), speed)
  if SetPlayerMovementScale then SetPlayerMovementScale(speed) end
  if SetEntityAnimationMovementScale then SetEntityAnimationMovementScale(raz, speed) end
  if SetEntityAnimSpeedScale then SetEntityAnimSpeedScale(raz, speed) end
end

-- Only one of these. SetScale sizes the object and SetSkeletonScale sizes the bones inside it,
-- so with both, half size is drawn as a quarter.
function PsyLauncherSize(e, scale)
  if SetSkeletonScale then
    SetSkeletonScale(e, scale, scale, scale)
  elseif SetScale then
    SetScale(e, scale, scale, scale)
  end
end

function PsyLauncherPlayer(raz)
  local stats = raz.stats
  if type(stats) ~= "table" then
    return
  end
  if (PsyLauncherNumber("damage", 100) ~= 100 or PsyLauncherOn("one_hit_ko") or
      PsyLauncherOn("peaceful_enemies")) and not raz.PsyLauncherOldAdjustHealth then
    raz.PsyLauncherOldAdjustHealth = raz.adjustHealth
    raz.adjustHealth = PsyLauncherAdjustHealth
  end
  if PsyLauncherOn("unlimited_lives") and stats.dartLives and stats.maxLives and stats.dartLives < stats.maxLives then
    stats.dartLives = stats.maxLives
  end
  -- A maximum of -1 is the game's own unlimited ammo at a high rank.
  if PsyLauncherOn("unlimited_ammo") then
    if (stats.psiBlastMaxAmmo or 0) > 0 and (stats.psiBlastAmmo or 0) < stats.psiBlastMaxAmmo then
      stats.psiBlastAmmo = stats.psiBlastMaxAmmo
      SetPsiBlastAmmo(stats.psiBlastAmmo)
    end
    if (stats.confusionMaxAmmo or 0) > 0 and (stats.confusionAmmo or 0) < stats.confusionMaxAmmo then
      stats.confusionAmmo = stats.confusionMaxAmmo
    end
  end
  -- This is the timer that the game starts itself at a high rank.
  if PsyLauncherOn("regenerate_health") and raz.TIMER_HEALTH_REGENERATION and
     not (raz.timersInUse and raz.timersInUse[raz.TIMER_HEALTH_REGENERATION] == 1) then
    raz:initializeHealthRegeneration()
  end
end

function PsyLauncherBody(raz, level)
  if level.getLevelName and level:getLevelName() == "STMU" then
    return
  end
  local gravity, speed = PsyLauncherNumber("gravity", 100), PsyLauncherNumber("player_speed", 100)
  if gravity ~= 100 or speed ~= 100 or PsyLauncherPhysicsOn == 1 then
    PsyLauncherPhysicsOn = (gravity ~= 100 or speed ~= 100) and 1 or 0
    PsyLauncherPhysics(raz, gravity, speed)
  end
  local size = PsyLauncherNumber("player_size", 100)
  if size ~= 100 or PsyLauncherSizeOn == 1 then
    PsyLauncherSizeOn = size ~= 100 and 1 or 0
    PsyLauncherSize(raz, size / 100)
  end
end

-- The same steps as the game's own cheat, but nothing is saved, so turning it off undoes it.
function PsyLauncherEnablePowers()
  EnablePower(kPOWER_ALL)
  Global.player:restorePowerMappings()
  if GetMappedPower(kQUICKPICK_TRIGR) == kPOWER_NONE then
    MapPowerToButton(kPOWER_PSIBLAST, kQUICKPICK_TRIGR)
  end
  if GetMappedPower(kQUICKPICK_WHITE) == kPOWER_NONE then
    MapPowerToButton(kPOWER_LEVITATION, kQUICKPICK_WHITE)
  end
  if GetMappedPower(kQUICKPICK_BLACK) == kPOWER_NONE then
    MapPowerToButton(kPOWER_SHIELD, kQUICKPICK_BLACK)
  end
end

function PsyLauncherUnlockPowers(level)
  -- The game takes his powers away while Raz is a giant.
  if level.PsyLauncherPowersDone == 1 or Global.player.bTKMonsterActive == 1 then
    return
  end
  level.PsyLauncherPowersDone = 1
  level.enableAppropriatePowers = PsyLauncherEnablePowers
  PsyLauncherEnablePowers()
end

function PsyLauncherGiveItem(name, script)
  -- An object with this name that Raz doesn't have is for sale in the shop, so it's left there.
  if Global.player:isInInventory(name) == 1 or FindScriptObject(name, 1) then
    return
  end
  local item = SpawnScript(script, name, "", 1)
  if item then
    Global.player:addToInventory(item, 0, 1)
  end
end

-- Leaves out story items, because the game expects Raz to find those himself.
function PsyLauncherUnlockItems(level)
  if level.PsyLauncherItemsDone == 1 or not level.levelType or level:getLevelName() == "STMU" then
    return
  end
  -- Wait until the level is running and nobody is talking.
  level.PsyLauncherTicks = (level.PsyLauncherTicks or 0) + 1
  if level.PsyLauncherTicks < 5 or (level.cutsceneScript and level.cutsceneScript.cutscenePlaying == 1) then
    return
  end
  level.PsyLauncherItemsDone = 1
  -- These also stop the explanation that each item opens the first time.
  for i, flag in {"SeenDusterTutorial", "SeenDowsingRodTutorial", "DreamFluffCollected",
                  "bHasMentalMagnet", "bCanChangePSIBallColor"} do
    Global:saveGlobal(flag, 1)
  end
  PsyLauncherGiveItem("CobwebDuster", "Global.Collectibles.CobwebDuster")
  PsyLauncherGiveItem("SmellingSalts", "Global.Collectibles.SmellingSalts")
  PsyLauncherGiveItem("Bacon", "Global.Props.InstaHintFordItem")
  for i = 1, 3 - (Global:loadGlobal("DreamFluffsInInv") or 0) do
    local n = 1
    while Global.player:isInInventory("LauncherDreamFluff" .. n) == 1 do
      n = n + 1
    end
    PsyLauncherGiveItem("LauncherDreamFluff" .. n, "Global.Collectibles.DreamFluff")
  end
  -- These two aren't loaded inside minds.
  if level.levelType == "real" then
    PsyLauncherGiveItem("DowsingRod", "Global.Collectibles.DowsingRod")
    PsyLauncherGiveItem("Brainer", "Global.Props.Brainer")
  end
end

-- Runs once for each new list of options, and again after a level loads.
function PsyLauncherReadOptions()
  if PsyLauncherRead == PsyLauncherTweaks then
    return
  end
  -- The last list may have changed something that has to be put back.
  PsyLauncherScan = PsyLauncherRead and 1 or 0
  PsyLauncherRead = PsyLauncherTweaks
  -- Stays 1 for the rest of the level, so that enemies are put back when it's turned off.
  PsyLauncherEnemies = PsyLauncherEnemies or 0
  if PsyLauncherOn("peaceful_enemies") or PsyLauncherNumber("enemy_health", 100) ~= 100 or
     PsyLauncherNumber("enemy_speed", 100) ~= 100 then
    PsyLauncherEnemies = 1
    PsyLauncherScan = 1
  end
  for i, name in {"peaceful_predators", "calm_predators", "protect_animals", "fix_all", "fix_raz_lines", "fix_boyd_items",
                  "fix_fred_props", "fix_cleaver_fire"} do
    if PsyLauncherOn(name) then
      PsyLauncherScan = 1
    end
  end
end

function PsyLauncherRun()
  if not Global or not Global.player or not Global.levelScript then
    return
  end
  PsyLauncherReadOptions()
  PsyLauncherPlayer(Global.player)
  PsyLauncherBody(Global.player, Global.levelScript)
  if PsyLauncherOn("unlock_powers") then
    PsyLauncherUnlockPowers(Global.levelScript)
  end
  if PsyLauncherOn("unlock_items") then
    PsyLauncherUnlockItems(Global.levelScript)
  end
  if PsyLauncherScan == 1 and foreach_entity then
    foreach_entity(PsyLauncherEntity, 1)
  end
end

-- "cut_level_actionland" keeps the game in one leftover level, which cut-levels made from the
-- player's own disc. It takes over from the start menu, and from a story save that's loaded later.
-- PsyLauncherSavesBlocked is set by the launcher's library once the game can't write saves.
function PsyLauncherCutLevel()
  local first, last, name = strfind(PsyLauncherTweaks or "", ",cut_level_([%w_]+),")
  if not name or not PsyLauncherSavesBlocked or not Global.levelScript then
    return
  end
  name = strupper(name)
  -- The game only gives the first four letters of a level's name.
  if strupper(GetCurrentLevelName() or "") == strsub(name, 1, 4) then
    PsyLauncherCutLoading = nil
    return
  end
  if PsyLauncherCutLoading then
    return
  end
  PsyLauncherCutLoading = 1
  Global:prepareNewGame()
  Global.saved.Global = Global.saved.Global or {}
  Global.saved.Global.bLoadedFromMainMenu = 1
  LoadNewLevel(name)
end

function PsyLauncherTick()
  -- Multiplayer runs its own copy in multiplayer, with the host's rules.
  if not __psycoop_helpers_loaded then
    PsyLauncherCutLevel()
    PsyLauncherRun()
  end
end
