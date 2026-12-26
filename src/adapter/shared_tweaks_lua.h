// Generated from shared/tweaks/tweaks.lua by scripts/sync_tweaks.py. Do not edit.
#pragma once

namespace psycoop {

constexpr const char* kSharedTweaksLua =
R"lua(function PsyCoopTweakOn(name)
return strfind(PsyCoopTweakTweaks or "", "," .. name .. ",", 1, 1)
end
function PsyCoopTweakNumber(name, normal)
local first, last, value = strfind(PsyCoopTweakTweaks or "", "," .. name .. "_(%d+),")
return (value and tonumber(value)) or normal
end
function PsyCoopTweakFix(name)
return PsyCoopTweakOn("fix_all") or PsyCoopTweakOn(name)
end
function PsyCoopTweakSwap(e, key, value)
if not e.PsyCoopTweakOld then
e.PsyCoopTweakOld = {}
end
if not e.PsyCoopTweakOld[key] then
e.PsyCoopTweakOld[key] = {value = e[key]}
end
e[key] = value
end
function PsyCoopTweakRestore(e)
if e.PsyCoopTweakOld then
for key, old in e.PsyCoopTweakOld do
e[key] = old.value
end
e.PsyCoopTweakOld = nil
end
end
PsyCoopTweakAnimals = {
["ca.characters.squirrel"] = 1,
["ca.characters.cutebird"] = 1,
["ca.characters.seagull"] = 1,
}
PsyCoopTweakPredators = {
["global.enemies.bear"] = 1,
["global.enemies.cougar"] = 1,
}
function PsyCoopTweakIgnore()
end
function PsyCoopTweakNo()
return 0
end
function PsyCoopTweakProtect(animal)
PsyCoopTweakSwap(animal, "ImmuneToMelee", kMELEEIMMUNE_STANDARD)
PsyCoopTweakSwap(animal, "ImmuneToPsiBlast", kPSIBLASTIMMUNE_PASSTHROUGH)
PsyCoopTweakSwap(animal, "Telekinesis", kTKBEHAVIOR_NONE)
PsyCoopTweakSwap(animal, "firestartResistance", kFS_RESIST_NO_FX)
PsyCoopTweakSwap(animal, "onNewMoveMelee", PsyCoopTweakIgnore)
PsyCoopTweakSwap(animal, "onPsiBlast", PsyCoopTweakIgnore)
end
function PsyCoopTweakCalmPredator(e)
PsyCoopTweakSwap(e, "isTargetVisible", PsyCoopTweakNo)
PsyCoopTweakSwap(e, "shouldBeAwareOfTarget", PsyCoopTweakNo)
PsyCoopTweakSwap(e, "checkMelee", PsyCoopTweakNo)
PsyCoopTweakSwap(e, "checkRanged", PsyCoopTweakNo)
PsyCoopTweakSwap(e, "checkChase", PsyCoopTweakNo)
PsyCoopTweakSwap(e, "checkBeeLine", PsyCoopTweakNo)
PsyCoopTweakSwap(e, "orientToTarget", PsyCoopTweakIgnore)
if e.TKClaw then
e.TKClaw:deactivate()
end
end
function PsyCoopTweakProtectPredator(e)
PsyCoopTweakProtect(e)
PsyCoopTweakSwap(e, "bIsInvulnerable", 1)
PsyCoopTweakSwap(e, "onConfusion", PsyCoopTweakIgnore)
PsyCoopTweakSwap(e, "onCollideBallNMCollide", PsyCoopTweakIgnore)
end
function PsyCoopTweakAnimalState(e, calm, safe)
local state = (calm and "calm" or "") .. (safe and "safe" or "")
if (e.PsyCoopTweakState or "") == state then
return
end
if PsyCoopTweakBeforeChange then
PsyCoopTweakBeforeChange(e)
end
PsyCoopTweakRestore(e)
e.PsyCoopTweakState = state
if calm then
PsyCoopTweakCalmPredator(e)
end
if safe then
if PsyCoopTweakPredators[strlower(e.Type)] then
PsyCoopTweakProtectPredator(e)
else
PsyCoopTweakProtect(e)
end
end
end
function PsyCoopTweakIsBoss(e)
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
function PsyCoopTweakIsEnemy(e)
if e == Global.player or type(e.Name) ~= "string" or (IsDead and IsDead(e) == 1) then
return
end
local kind = strlower(e.Type)
return PsyCoopTweakIsBoss(e) or strfind(kind, "enemies.", 1, 1) or strfind(kind, "enemy", 1, 1) or
strfind(kind, "censor", 1, 1)
end
function PsyCoopTweakCalmEnemy(e)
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
function PsyCoopTweakScaleEnemy(e, health, speed)
health = health / 100
if type(e.maxHP) == "number" and e.maxHP > 0 then
if not e.PsyCoopTweakMaxHP then
e.PsyCoopTweakMaxHP = e.maxHP
e.PsyCoopTweakLuaHealth = 1
end
local most = floor(e.PsyCoopTweakMaxHP * health + 0.5)
if most < 1 then most = 1 end
if most ~= e.maxHP then
if type(e.HP) == "number" then
local left = floor(most * PsyCoopTweakPart(e.HP / e.maxHP) + 0.5)
if e.HP > 0 and left < 1 then left = 1 end
e.HP = left
end
e.maxHP = most
if e.setHealthBar and type(e.HP) == "number" then
e:setHealthBar(e.HP, e.maxHP)
end
end
elseif type(e.HP) == "number" and e.HP > 1 and not e.PsyCoopTweakMaxHP then
if not e.PsyCoopTweakHP then
e.PsyCoopTweakHP = e.HP
e.PsyCoopTweakHealth = 1
e.PsyCoopTweakLuaHealth = 1
end
if e.PsyCoopTweakHealth ~= health then
local left = floor(e.PsyCoopTweakHP * health * PsyCoopTweakPart(e.HP / (e.PsyCoopTweakHP * e.PsyCoopTweakHealth)) + 0.5)
if left < 1 then left = 1 end
e.HP = left
e.PsyCoopTweakHealth = health
end
end
if (e.PsyCoopTweakSpeed or 100) == speed then
return
end
e.PsyCoopTweakSpeed = speed
speed = speed / 100
if SetEntityAnimSpeedScale then
SetEntityAnimSpeedScale(e, speed)
end
for i, key in {"speed", "maxSpeed"} do
if type(e[key]) == "number" then
e["PsyCoopTweakBase" .. key] = e["PsyCoopTweakBase" .. key] or e[key]
e[key] = e["PsyCoopTweakBase" .. key] * speed
end
end
if type(e.modes) == "table" then
for key, mode in e.modes do
if type(mode) == "table" and type(mode.iChaseSpeedScale) == "number" then
mode.PsyCoopTweakBaseChase = mode.PsyCoopTweakBaseChase or mode.iChaseSpeedScale
mode.iChaseSpeedScale = mode.PsyCoopTweakBaseChase * speed
end
end
end
end
function PsyCoopTweakPart(ratio)
if ratio < 0 then return 0 end
if ratio > 1 then return 1 end
return ratio
end
function PsyCoopTweakEnemyHits(e, amount, health)
if e.PsyCoopTweakLuaHealth == 1 or health == 100 then
return amount
end
local owed = (e.PsyCoopTweakHits or 0) + amount * 100 / health
local hits = floor(owed + 0.0001)
if hits < 0 then hits = 0 end
e.PsyCoopTweakHits = owed - hits
if e.PsyCoopTweakHits < 0 then e.PsyCoopTweakHits = 0 end
return hits
end
function PsyCoopTweakHitEnemy(e, name, amount, a, b, c)
local original = e["PsyCoopTweakOld" .. name]
if PsyCoopTweakInHit == 1 then
return original(e, amount, a, b, c)
end
local counted = name == "takeDamage" or name == "subtractHealthLevel"
local worth = 1
if counted and type(amount) == "number" and amount > 0 then
worth = amount
end
local hits = PsyCoopTweakEnemyHits(e, worth, PsyCoopTweakNumber("enemy_health", 100))
if hits <= 0 then
return
end
PsyCoopTweakInHit = 1
local result
if counted then
result = original(e, hits, a, b, c)
else
result = original(e, amount, a, b, c)
if hits >= 2 then
original(e, amount, a, b, c)
end
end
PsyCoopTweakInHit = 0
return result
end
function PsyCoopTweakHookEnemy(e)
if e.PsyCoopTweakHooked == 1 then
return
end
e.PsyCoopTweakHooked = 1
for i, name in {"takeDamage", "subtractHealthLevel", "onNewMoveMelee", "onPsiBlast"} do
if type(e[name]) == "function" then
e["PsyCoopTweakOld" .. name] = e[name]
e[name] = function(self, amount, a, b, c)
return PsyCoopTweakHitEnemy(self, %name, amount, a, b, c)
end
end
end
end
function PsyCoopTweakEnemy(e)
local health = PsyCoopTweakNumber("enemy_health", 100)
if health ~= 100 then
PsyCoopTweakHookEnemy(e)
end
PsyCoopTweakScaleEnemy(e, health, PsyCoopTweakNumber("enemy_speed", 100))
if PsyCoopTweakOn("peaceful_enemies") and not PsyCoopTweakPredators[strlower(e.Type)] then
PsyCoopTweakCalmEnemy(e)
end
end
function PsyCoopTweakGroupLines(actor)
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
function PsyCoopTweakFredProp(self, name)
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
function PsyCoopTweakBoydTrimmers(boyd)
local lines = boyd.tDefaultResponse
if not lines.HedgeTrimmers then
lines.HedgeTrimmers = lines.HedgeClippers
end
end
function PsyCoopTweakBoydItem(self, item, from)
if item ~= "LilisBracelet" or Global:loadGlobal("bMMCompleted") == 1 then
return self.PsyCoopTweakOldOnItem(self, item, from)
end
self.rant:onShutUp()
self:handleItemResponse(item)
end
function PsyCoopTweakBoydLineDone(self)
self.rant:onRant()
end
function PsyCoopTweakBoydBracelet(boyd)
local response = boyd.tDefaultResponse.LilisBracelet
local lines = response and response.tQuickActivateLines and response.tQuickActivateLines[1]
if type(lines) ~= "table" or type(lines[getn(lines)]) ~= "table" or not boyd.rant then
return
end
lines[getn(lines)].callback = "LineDone"
boyd.onLineDone = PsyCoopTweakBoydLineDone
boyd.PsyCoopTweakOldOnItem = boyd.onItem
boyd.onItem = PsyCoopTweakBoydItem
end
function PsyCoopTweakCleaverFire(self, on)
if on == 0 then
self.rLeftCleaverFire:stop(1)
self.rRtCleaverFire:stop(1)
else
self.rLeftCleaverFire:attach(self.rLeftCleaver, nil, 1)
self.rRtCleaverFire:attach(self.rRtCleaver, nil, 1)
end
end
function PsyCoopTweakEntity(a, b)
local e = b or a
if type(e) ~= "table" or type(e.Type) ~= "string" then
return
end
local kind = strlower(e.Type)
if PsyCoopTweakEnemies == 1 and PsyCoopTweakIsEnemy(e) then
PsyCoopTweakEnemy(e)
end
if PsyCoopTweakPredators[kind] then
if e.rAlertTrigger then
local safe = PsyCoopTweakOn("peaceful_predators")
PsyCoopTweakAnimalState(e, safe or PsyCoopTweakOn("peaceful_enemies") or PsyCoopTweakOn("calm_predators"), safe)
end
return
end
if PsyCoopTweakAnimals[kind] then
PsyCoopTweakAnimalState(e, nil, PsyCoopTweakOn("protect_animals"))
return
end
if e.PsyCoopTweakDone == 1 then
return
end
if kind == "as.characters.as_fred" then
if PsyCoopTweakFix("fix_fred_props") then
e.PsyCoopTweakDone = 1
e.onFredPropActivate = PsyCoopTweakFredProp
end
elseif kind == "mm.characters.boyd" or kind == "as.characters.as_boyd" then
if PsyCoopTweakFix("fix_boyd_items") and type(e.tDefaultResponse) == "table" then
e.PsyCoopTweakDone = 1
if kind == "mm.characters.boyd" then
PsyCoopTweakBoydTrimmers(e)
else
PsyCoopTweakBoydBracelet(e)
end
end
elseif kind == "mc.characters.butcher" then
if PsyCoopTweakFix("fix_cleaver_fire") then
e.PsyCoopTweakDone = 1
e.turnCleaverFireOn = PsyCoopTweakCleaverFire
end
elseif kind == "as.characters.milkman" or kind == "as.characters.lobato" then
if PsyCoopTweakFix("fix_raz_lines") and type(e.tDefaultResponse) == "table" then
e.PsyCoopTweakDone = 1
PsyCoopTweakGroupLines(e)
end
end
end
function PsyCoopTweakAdjustHealth(self, amount, quiet)
amount = tonumber(amount)
if amount and amount < 0 then
local percent = PsyCoopTweakNumber("damage", 100)
if percent == 0 or PsyCoopTweakOn("peaceful_enemies") then
amount = 0
elseif PsyCoopTweakOn("one_hit_ko") then
amount = -9999
else
local owed = (self.PsyCoopTweakOwed or 0) - amount * percent / 100
amount = 0 - floor(owed)
self.PsyCoopTweakOwed = owed + amount
end
end
return self.PsyCoopTweakOldAdjustHealth(self, amount, quiet)
end
function PsyCoopTweakScaleConstants(raz, ids, scale, fallback)
if not PsyCoopTweakConstants then
PsyCoopTweakConstants = {}
end
for i = 1, getn(ids) do
local id = ids[i]
if PsyCoopTweakConstants[id] == nil then
local value = GetPhysicsConstant and GetPhysicsConstant(id)
if type(value) ~= "number" or value == 0 then
value = fallback
end
PsyCoopTweakConstants[id] = value
end
if PsyCoopTweakConstants[id] then
SetPhysicsConstant(raz, id, PsyCoopTweakConstants[id] * scale)
end
end
end
function PsyCoopTweakIds(names)
local ids = {}
for i = 1, getn(names) do
local id = getglobal(names[i])
if id ~= nil then
tinsert(ids, id)
end
end
return ids
end
function PsyCoopTweakPhysics(raz, gravity, speed, keepGravity)
if not SetPhysicsConstant then
return
end
gravity = gravity / 100
speed = speed / 100
if not keepGravity then
PsyCoopTweakScaleConstants(raz, PsyCoopTweakIds({"PHYSICS_GRAVITY", "PHYSICS_BUBBLEGRAVITY",
"PHYSICS_RailGravity", "PHYSICS_TRAPEZEGRAVITY"}), gravity, -1500)
if SetPhysicsFlag and PHYSICS_ENHANCED_GRAVITY then
if gravity ~= 1 then
PsyCoopTweakGravityOff = 1
SetPhysicsFlag(raz, PHYSICS_ENHANCED_GRAVITY, 0)
elseif PsyCoopTweakGravityOff == 1 then
PsyCoopTweakGravityOff = 0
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
PsyCoopTweakScaleConstants(raz, PsyCoopTweakIds({"PHYSICS_RUNJUMPUPVEL", "PHYSICS_BUBBLEJUMPVEL"}), jump, 500)
PsyCoopTweakScaleConstants(raz, PsyCoopTweakIds({"PHYSICS_PC_RUN", "PHYSICS_PC_WALK", "PHYSICS_PC_CREEP",
"PHYSICS_XBOX_RUN", "PHYSICS_XBOX_WALK", "PHYSICS_XBOX_CREEP", "PHYSICS_MAXENGLISHSPEED",
"PHYSICS_MAXENGLISHSPEED2", "PHYSICS_GroundWalkAccel", "PHYSICS_RUNJUMPFWDVEL", "PHYSICS_BubbleMaxUserSpeed",
"PHYSICS_BubbleTerminalSpeed", "PHYSICS_BubbleAccel", "PHYSICS_RAIL_MAXSPEED", "PHYSICS_WATERMAXSPEED"}), speed)
if SetPlayerMovementScale then SetPlayerMovementScale(speed) end
if SetEntityAnimationMovementScale then SetEntityAnimationMovementScale(raz, speed) end
if SetEntityAnimSpeedScale then SetEntityAnimSpeedScale(raz, speed) end
end
function PsyCoopTweakSize(e, scale)
if SetSkeletonScale then
SetSkeletonScale(e, scale, scale, scale)
elseif SetScale then
SetScale(e, scale, scale, scale)
end
end
function PsyCoopTweakPlayer(raz)
local stats = raz.stats
if type(stats) ~= "table" then
return
end
if (PsyCoopTweakNumber("damage", 100) ~= 100 or PsyCoopTweakOn("one_hit_ko") or
PsyCoopTweakOn("peaceful_enemies")) and not raz.PsyCoopTweakOldAdjustHealth then
)lua"
R"lua(raz.PsyCoopTweakOldAdjustHealth = raz.adjustHealth
raz.adjustHealth = PsyCoopTweakAdjustHealth
end
if PsyCoopTweakOn("unlimited_lives") and stats.dartLives and stats.maxLives and stats.dartLives < stats.maxLives then
stats.dartLives = stats.maxLives
end
if PsyCoopTweakOn("unlimited_ammo") then
if (stats.psiBlastMaxAmmo or 0) > 0 and (stats.psiBlastAmmo or 0) < stats.psiBlastMaxAmmo then
stats.psiBlastAmmo = stats.psiBlastMaxAmmo
SetPsiBlastAmmo(stats.psiBlastAmmo)
end
if (stats.confusionMaxAmmo or 0) > 0 and (stats.confusionAmmo or 0) < stats.confusionMaxAmmo then
stats.confusionAmmo = stats.confusionMaxAmmo
end
end
if PsyCoopTweakOn("regenerate_health") and raz.TIMER_HEALTH_REGENERATION and
not (raz.timersInUse and raz.timersInUse[raz.TIMER_HEALTH_REGENERATION] == 1) then
raz:initializeHealthRegeneration()
end
end
function PsyCoopTweakBody(raz, level)
if level.getLevelName and level:getLevelName() == "STMU" then
return
end
local gravity, speed = PsyCoopTweakNumber("gravity", 100), PsyCoopTweakNumber("player_speed", 100)
if gravity ~= 100 or speed ~= 100 or PsyCoopTweakPhysicsOn == 1 then
PsyCoopTweakPhysicsOn = (gravity ~= 100 or speed ~= 100) and 1 or 0
PsyCoopTweakPhysics(raz, gravity, speed)
end
local size = PsyCoopTweakNumber("player_size", 100)
if size ~= 100 or PsyCoopTweakSizeOn == 1 then
PsyCoopTweakSizeOn = size ~= 100 and 1 or 0
PsyCoopTweakSize(raz, size / 100)
end
end
function PsyCoopTweakEnablePowers()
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
function PsyCoopTweakUnlockPowers(level)
if level.PsyCoopTweakPowersDone == 1 or Global.player.bTKMonsterActive == 1 then
return
end
level.PsyCoopTweakPowersDone = 1
level.enableAppropriatePowers = PsyCoopTweakEnablePowers
PsyCoopTweakEnablePowers()
end
function PsyCoopTweakGiveItem(name, script)
if Global.player:isInInventory(name) == 1 or FindScriptObject(name, 1) then
return
end
local item = SpawnScript(script, name, "", 1)
if item then
Global.player:addToInventory(item, 0, 1)
end
end
function PsyCoopTweakUnlockItems(level)
if level.PsyCoopTweakItemsDone == 1 or not level.levelType or level:getLevelName() == "STMU" then
return
end
level.PsyCoopTweakTicks = (level.PsyCoopTweakTicks or 0) + 1
if level.PsyCoopTweakTicks < 5 or (level.cutsceneScript and level.cutsceneScript.cutscenePlaying == 1) then
return
end
level.PsyCoopTweakItemsDone = 1
for i, flag in {"SeenDusterTutorial", "SeenDowsingRodTutorial", "DreamFluffCollected",
"bHasMentalMagnet", "bCanChangePSIBallColor"} do
Global:saveGlobal(flag, 1)
end
PsyCoopTweakGiveItem("CobwebDuster", "Global.Collectibles.CobwebDuster")
PsyCoopTweakGiveItem("SmellingSalts", "Global.Collectibles.SmellingSalts")
PsyCoopTweakGiveItem("Bacon", "Global.Props.InstaHintFordItem")
for i = 1, 3 - (Global:loadGlobal("DreamFluffsInInv") or 0) do
local n = 1
while Global.player:isInInventory("LauncherDreamFluff" .. n) == 1 do
n = n + 1
end
PsyCoopTweakGiveItem("LauncherDreamFluff" .. n, "Global.Collectibles.DreamFluff")
end
if level.levelType == "real" then
PsyCoopTweakGiveItem("DowsingRod", "Global.Collectibles.DowsingRod")
PsyCoopTweakGiveItem("Brainer", "Global.Props.Brainer")
end
end
function PsyCoopTweakReadOptions()
if PsyCoopTweakRead == PsyCoopTweakTweaks then
return
end
PsyCoopTweakScan = PsyCoopTweakRead and 1 or 0
PsyCoopTweakRead = PsyCoopTweakTweaks
PsyCoopTweakEnemies = PsyCoopTweakEnemies or 0
if PsyCoopTweakOn("peaceful_enemies") or PsyCoopTweakNumber("enemy_health", 100) ~= 100 or
PsyCoopTweakNumber("enemy_speed", 100) ~= 100 then
PsyCoopTweakEnemies = 1
PsyCoopTweakScan = 1
end
for i, name in {"peaceful_predators", "calm_predators", "protect_animals", "fix_all", "fix_raz_lines", "fix_boyd_items",
"fix_fred_props", "fix_cleaver_fire"} do
if PsyCoopTweakOn(name) then
PsyCoopTweakScan = 1
end
end
end
function PsyCoopTweakRun()
if not Global or not Global.player or not Global.levelScript then
return
end
PsyCoopTweakReadOptions()
PsyCoopTweakPlayer(Global.player)
PsyCoopTweakBody(Global.player, Global.levelScript)
if PsyCoopTweakOn("unlock_powers") then
PsyCoopTweakUnlockPowers(Global.levelScript)
end
if PsyCoopTweakOn("unlock_items") then
PsyCoopTweakUnlockItems(Global.levelScript)
end
if PsyCoopTweakScan == 1 and foreach_entity then
foreach_entity(PsyCoopTweakEntity, 1)
end
end
function PsyCoopTweakCutLevel()
local first, last, name = strfind(PsyCoopTweakTweaks or "", ",cut_level_([%w_]+),")
if not name or not PsyCoopTweakSavesBlocked or not Global.levelScript then
return
end
name = strupper(name)
if strupper(GetCurrentLevelName() or "") == strsub(name, 1, 4) then
PsyCoopTweakCutLoading = nil
return
end
if PsyCoopTweakCutLoading then
return
end
PsyCoopTweakCutLoading = 1
Global:prepareNewGame()
Global.saved.Global = Global.saved.Global or {}
Global.saved.Global.bLoadedFromMainMenu = 1
LoadNewLevel(name)
end
)lua";

} // namespace psycoop
