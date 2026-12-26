/*
 * Runs shared/tweaks/tweaks.lua in Lua 4.0 against stand-ins for the game's objects.
 * Started by scripts/test_tweaks.sh. No game files are needed.
 */
#include <stdio.h>
#include <stdlib.h>

#include "lua.h"
#include "lualib.h"

#include "../../native/shared/psytweaks.h"

static const char WORLD[] =
    "kMELEEIMMUNE_STANDARD = 1 kPSIBLASTIMMUNE_PASSTHROUGH = 2 kTKBEHAVIOR_NONE = 0 kFS_RESIST_NO_FX = 0\n"
    "log = {}\n"
    "function note(what) tinsert(log, what) end\n"
    "function SetPsiBlastAmmo(n) nativeAmmo = n end\n"
    "function expect(ok, what) if not ok then failures = (failures or 0) + 1 print('FAILED: ' .. what) end end\n"
    "function count(what) local n = 0 for i = 1, getn(log) do if log[i] == what then n = n + 1 end end return n end\n"
    "ents = {}\n"
    "function add(kind, e) e = e or {} e.Type = kind tinsert(ents, e) return e end\n"
    "function foreach_entity(fn, all) scans = (scans or 0) + 1 for i = 1, getn(ents) do fn(ents[i]) end end\n"
    "function die(self) note(self.Type .. ' died') end\n"
    "raz = {health = 12, TIMER_HEALTH_REGENERATION = '1012', stats = {dartLives = 2, maxLives = 5,\n"
    "  psiBlastAmmo = 3, psiBlastMaxAmmo = 30, confusionAmmo = 1, confusionMaxAmmo = 5}}\n"
    "function raz.adjustHealth(self, amount, quiet) self.health = self.health + amount return 1 end\n"
    "function raz.initializeHealthRegeneration(self) note('regen')\n"
    "  self.timersInUse = {} self.timersInUse[self.TIMER_HEALTH_REGENERATION] = 1 end\n"
    "Global = {player = raz, saved = {}, levelScript = {levelType = 'real', getLevelName = function() return 'CAMA' end,\n"
    "  enableAppropriatePowers = die}}\n"
    "function Global.loadGlobal(self, name) return self.saved[name] end\n"
    "function Global.saveGlobal(self, name, value) self.saved[name] = value end\n"
    "kPOWER_ALL = -1 kPOWER_NONE = -2 kPOWER_PSIBLAST = 0 kPOWER_LEVITATION = 1 kPOWER_SHIELD = 2\n"
    "kQUICKPICK_TRIGR = 1 kQUICKPICK_WHITE = 2 kQUICKPICK_BLACK = 3 buttons = {kPOWER_NONE, 6, kPOWER_NONE}\n"
    "function EnablePower(p) if p == kPOWER_ALL then note('powers') end end\n"
    "function GetMappedPower(b) return buttons[b] end\n"
    "function MapPowerToButton(p, b) buttons[b] = p end\n"
    "function raz.restorePowerMappings(self) end\n"
    "inventory = {} inShop = {}\n"
    "function FindScriptObject(name) return inShop[name] end\n"
    "function SpawnScript(script, name) return {Name = name, Type = script} end\n"
    "function raz.isInInventory(self, name) if inventory[name] then return 1 end return 0 end\n"
    "function raz.addToInventory(self, item, select, quiet) expect(select == 0 and quiet == 1, 'items are added quietly')\n"
    "  inventory[item.Name] = item.Type note('got ' .. item.Name) end\n"
    "hunter = {rAlertTrigger = 1, killSelf = die, onNewMoveMelee = die, onPsiBlast = die, onConfusion = die, onCollideBallNMCollide = die}\n"
    "for i, name in {'isTargetVisible', 'shouldBeAwareOfTarget', 'checkMelee', 'checkRanged', 'checkChase', 'checkBeeLine'} do\n"
    "  hunter[name] = function() return 1 end end\n"
    "function hunt(kind) local e = {} for k, v in hunter do e[k] = v end return add(kind, e) end\n"
    "bear = hunt('global.enemies.Bear') bear.TKClaw = {deactivate = function() note('claw off') end}\n"
    "newBear = add('global.enemies.Bear', {killSelf = die})\n"
    "cougar = hunt('Global.Enemies.Cougar')\n"
    "squirrel = add('ca.characters.Squirrel', {onNewMoveMelee = die, onPsiBlast = die, Telekinesis = 9, firestartResistance = 2})\n"
    "bird = add('ca.characters.CuteBird', {onNewMoveMelee = die, onPsiBlast = die})\n"
    "gull = add('ca.characters.Seagull', {onNewMoveMelee = die, onPsiBlast = die})\n"
    "thief = add('ca.characters.ScavengerSquirrel', {onNewMoveMelee = die, onPsiBlast = die})\n"
    "censor = add('global.enemies.Censor', {onNewMoveMelee = die, killSelf = die, rAlertTrigger = 1})\n"
    "add('odd') ents[getn(ents)].Type = nil\n"
    "milkman = add('as.characters.Milkman', {tDefaultResponse = {\n"
    "  Activate = {tQuickActivateLines = {{line = 'a', ownerOverride = raz}, {line = 'b'}}},\n"
    "  Grouped = {tQuickActivateLines = {{{line = 'c'}, {line = 'd'}}, {'e'}}},\n"
    "  Scene = {tSequentialCutscenes = {}}}})\n"
    "fred = add('as.characters.AS_Fred', {insane = 1, isInsane = function(self) return self.insane end,\n"
    "  onFredPropActivate = die, crh = {chatterStart = function(self, a, b, c, filter) note(filter) end}})\n"
    "function rant(name) return {onShutUp = function() note(%name .. ' quiet') end, onRant = function() note(%name .. ' rants') end} end\n"
    "mindBoyd = add('mm.characters.Boyd', {tDefaultResponse = {HedgeClippers = {'reply'}}})\n"
    "boyd = add('as.characters.AS_Boyd', {rant = rant('boyd'), onItem = function(self, item) note('talk ' .. item) end,\n"
    "  handleItemResponse = function(self, item) note('reply ' .. item) end,\n"
    "  tDefaultResponse = {LilisBracelet = {tQuickActivateLines = {{{line = 'a'}, {line = 'b'}}}}}})\n"
    "function fire(name) return {stop = function(self) note(%name .. ' stop') end,\n"
    "  attach = function(self, to, bone, run) note(%name .. ' start') end} end\n"
    "butcher = add('mc.characters.Butcher', {turnCleaverFireOn = die, rLeftCleaverFire = fire('left'), rRtCleaverFire = fire('right')})\n";

static const char ALL_ON[] =
    "expect(raz.stats.dartLives == 5, 'lives are refilled')\n"
    "expect(raz.stats.psiBlastAmmo == 30 and nativeAmmo == 30, 'PSI Blast ammo is refilled')\n"
    "expect(raz.stats.confusionAmmo == 5, 'Confusion ammo is refilled')\n"
    "expect(count('regen') == 1, 'the health timer starts once')\n"
    "for i, e in {bear, cougar} do e:onNewMoveMelee() e:onPsiBlast() e:onConfusion() e:onCollideBallNMCollide()\n"
    "  for name, f in hunter do if strfind(name, '^check') or strfind(name, 'Target') then expect(e[name](e) == 0, name) end end\n"
    "  expect(e.bIsInvulnerable == 1 and e.Telekinesis == 0 and e:orientToTarget() == nil, e.Type) end\n"
    "expect(count('global.enemies.Bear died') == 0 and count('Global.Enemies.Cougar died') == 0, 'bears and cougars stay')\n"
    "expect(count('claw off') == 1 and not newBear.bIsInvulnerable, 'a bear is calmed once, after its setup')\n"
    "expect(not censor.bIsInvulnerable, 'other enemies are unchanged')\n"
    "for i, a in {squirrel, bird, gull} do a:onNewMoveMelee() a:onPsiBlast()\n"
    "  expect(a.ImmuneToMelee == 1 and a.ImmuneToPsiBlast == 2 and a.Telekinesis == 0 and a.firestartResistance == 0, a.Type) end\n"
    "expect(count('ca.characters.Squirrel died') == 0, 'squirrels are safe')\n"
    "thief:onNewMoveMelee() expect(count('ca.characters.ScavengerSquirrel died') == 1, 'the acorn squirrel is unchanged')\n"
    "local lines = milkman.tDefaultResponse.Activate.tQuickActivateLines\n"
    "expect(getn(lines) == 2 and lines[1][1].line == 'a' and lines[1][1].ownerOverride == raz and lines[2][1].line == 'b', 'lines are grouped once')\n"
    "lines = milkman.tDefaultResponse.Grouped.tQuickActivateLines\n"
    "expect(lines[1][2].line == 'd' and lines[2][1] == 'e', 'grouped lines are unchanged')\n"
    "expect(mindBoyd.tDefaultResponse.HedgeTrimmers[1] == 'reply', 'Boyd answers the hedge trimmers')\n"
    "boyd:onItem('Flowers') expect(count('talk Flowers') == 1 and count('boyd quiet') == 0, 'Boyd is unchanged for other items')\n"
    "boyd:onItem('LilisBracelet') expect(count('reply LilisBracelet') == 1 and count('talk LilisBracelet') == 0, 'Boyd answers the bracelet')\n"
    "expect(count('boyd quiet') == 1 and boyd.tDefaultResponse.LilisBracelet.tQuickActivateLines[1][2].callback == 'LineDone', 'Boyd stops ranting')\n"
    "boyd:onLineDone() expect(count('boyd rants') == 1, 'Boyd starts ranting again')\n"
    "expect(count('powers') == 0 and count('got Bacon') == 0, 'cheats stay off')\n"
    "fred:onFredPropActivate('gurneywheel') expect(count('ActivateGurneyWheelInsane') == 1, 'Fred answers')\n"
    "fred:onFredPropActivate('chair') fred.insane = 0 fred:onFredPropActivate('gnome')\n"
    "expect(count('ActivateGnomeInsane') == 0, 'cured Fred is quiet')\n"
    "butcher:turnCleaverFireOn(1) expect(count('left start') == 1 and count('right start') == 1, 'fire starts')\n"
    "butcher:turnCleaverFireOn(0) expect(count('left stop') == 1 and count('right stop') == 1 and count('left start') == 1, 'fire stops')\n";

static const char HALF[] =
    "raz:adjustHealth(-1) expect(raz.health == 12, 'first half point waits')\n"
    "raz:adjustHealth(-1) expect(raz.health == 11, 'second half point counts')\n"
    "raz:adjustHealth(-3) expect(raz.health == 10, 'half of three, rounded down')\n"
    "raz:adjustHealth(2) expect(raz.health == 12, 'healing is unchanged')\n"
    "expect(raz.stats.dartLives == 2 and count('regen') == 0 and not scans, 'other options stay off')\n";

static const char NONE[] =
    "raz:adjustHealth(-4) expect(raz.health == 12, 'no damage')\n"
    "raz:adjustHealth(-1) raz:adjustHealth(1) expect(raz.health == 13, 'healing still works')\n";

static const char HIGH_RANK[] =
    "raz.stats.psiBlastMaxAmmo = -1 raz.stats.psiBlastAmmo = -1 raz.stats.confusionMaxAmmo = -1 raz.stats.confusionAmmo = -1\n"
    "raz.timersInUse = {} raz.timersInUse['1012'] = 1\n";

static const char HIGH_RANK_CHECK[] =
    "expect(raz.stats.psiBlastAmmo == -1 and raz.stats.confusionAmmo == -1 and not nativeAmmo, 'native unlimited ammo is kept')\n"
    "expect(count('regen') == 0, 'the native health timer is kept')\n";

/* Every test runs three ticks first. Items wait for the fifth. */
static const char UNLOCK_BEFORE[] =
    "inShop.CobwebDuster = {} inventory.Bacon = 'mine' Global.saved.DreamFluffsInInv = 1\n";

static const char UNLOCK[] =
    "expect(count('powers') == 1, 'powers are unlocked once')\n"
    "expect(buttons[1] == kPOWER_PSIBLAST and buttons[2] == 6 and buttons[3] == kPOWER_SHIELD, 'only empty buttons are filled')\n"
    "Global.levelScript:enableAppropriatePowers() expect(count('powers') == 2, 'powers stay unlocked')\n"
    "expect(count('got SmellingSalts') == 0, 'items wait for the level')\n"
    "PsyLauncherTick() Global.levelScript.cutsceneScript = {cutscenePlaying = 1} PsyLauncherTick()\n"
    "expect(count('got SmellingSalts') == 0, 'items wait for a cutscene')\n"
    "Global.levelScript.cutsceneScript.cutscenePlaying = 0 PsyLauncherTick() PsyLauncherTick()\n"
    "expect(count('got SmellingSalts') == 1 and count('got DowsingRod') == 1 and count('got Brainer') == 1, 'items are given once')\n"
    "expect(count('got CobwebDuster') == 0, 'the shop keeps its duster')\n"
    "expect(count('got Bacon') == 0, 'items Raz has are kept')\n"
    "expect(inventory.LauncherDreamFluff2 and not inventory.LauncherDreamFluff3, 'dream fluffs are topped up to three')\n"
    "expect(Global.saved.bHasMentalMagnet == 1 and Global.saved.SeenDusterTutorial == 1, 'the magnet is given')\n"
    "expect(not Global.saved.bUsedAllPowersCheat, 'the powers are not saved')\n";

static const char MIND_BEFORE[] = "Global.levelScript.levelType = 'mental' raz.bTKMonsterActive = 1\n";

static const char MIND[] =
    "expect(count('powers') == 0, 'a giant Raz has no powers') PsyLauncherTick() PsyLauncherTick()\n"
    "expect(count('got Bacon') == 1 and count('got DowsingRod') == 0 and count('got Brainer') == 0, 'items for the real world wait')\n";

static const char ENEMIES_BEFORE[] =
    "GetPhysicsConstant = nil PHYSICS_GRAVITY = 1 PHYSICS_RUNJUMPUPVEL = 2 PHYSICS_PC_RUN = 3 PHYSICS_ENHANCED_GRAVITY = 4\n"
    "function GetPhysicsConstant(id) if id == 3 then return 600 end return 0 end\n"
    "physics = {} function SetPhysicsConstant(e, id, value) physics[id] = value end\n"
    "function SetPhysicsFlag(e, id, value) enhanced = value end\n"
    "function SetPlayerMovementScale(value) moves = value end\n"
    "function SetSkeletonScale(e, x, y, z) e.size = x end function SetScale() note('both sizes') end\n"
    "function SetEntityAnimSpeedScale(e, value) e.anim = value end\n"
    "boss = add('global.enemies.Tank', {Name = 'tank', HP = 5, maxHP = 10, speed = 4, modes = {a = {rTarget = 1, iChaseSpeedScale = 2}},\n"
    "  setHealthBar = function(self, hp, most) self.bar = hp .. '/' .. most end, takeDamage = function(self, n) self.HP = self.HP - n end})\n"
    "function hit(self) self.hits = (self.hits or 0) + 1 end\n"
    "censor.Name = 'censor' censor.rTarget = raz censor.stateName = 'AttackRaz' censor.setState = function(self, s) self.stateName = s end\n"
    "censor.onNewMoveMelee = hit bear.Name = 'bear' bear.rTarget = raz npc = add('ca.characters.Lili', {Name = 'Lili', rTarget = raz})\n";

static const char ENEMIES_CHECK[] =
    "expect(boss.maxHP == 20 and boss.HP == 10 and boss.bar == '10/20', 'boss health is doubled once')\n"
    "expect(boss.speed == 6 and boss.modes.a.iChaseSpeedScale == 3 and boss.anim == 1.5, 'boss speed is changed once')\n"
    "boss:takeDamage(3) expect(boss.HP == 7, 'damage to scaled health is unchanged')\n"
    "for i = 1, 4 do censor:onNewMoveMelee() end expect(censor.hits == 2, 'enemies without health take twice the hits')\n"
    "expect(not censor.rTarget and censor.stateName == 'Idle' and not boss.modes.a.rTarget, 'enemies leave Raz alone')\n"
    "expect(bear:checkMelee() == 0 and bear.rTarget == raz and not bear.bIsInvulnerable, 'a calm bear can be hurt')\n"
    "expect(npc.rTarget == raz and not npc.anim, 'friends are unchanged')\n"
    "raz:adjustHealth(-4) expect(raz.health == 12, 'nothing hurts Raz')\n"
    "expect(physics[1] == -750 and physics[2] == 637.5 and physics[3] == 1200 and enhanced == 0, 'gravity and speed')\n"
    "expect(moves == 2 and raz.anim == 2 and raz.size == 0.55 and count('both sizes') == 0, 'speed and size')\n";

static const char PUT_BACK[] =
    "expect(physics[1] == -750 and raz.size == 0.55 and boss.speed == 6, 'changed')\n"
    "PsyLauncherTweaks = '' PsyLauncherRun()\n"
    "expect(physics[1] == -1500 and physics[2] == 500 and physics[3] == 600 and enhanced == 1 and moves == 1, 'gravity and speed are put back')\n"
    "expect(raz.size == 1 and raz.anim == 1, 'size is put back')\n"
    "expect(boss.speed == 4 and boss.anim == 1 and boss.modes.a.iChaseSpeedScale == 2, 'enemy speed is put back')\n"
    "physics = {} raz.size = 9 PsyLauncherRun() expect(not physics[1] and raz.size == 9, 'and then left alone')\n";

static const char ONE_HIT[] =
    "raz:adjustHealth(-1) expect(raz.health < 0, 'one hit') raz.health = 1 raz:adjustHealth(1) expect(raz.health == 2, 'healing works')\n"
    "expect(not scans, 'enemies are not looked at')\n";

/* Multiplayer changes the list while a level runs. */
static const char CHANGE[] =
    "expect(squirrel.onPsiBlast == PsyLauncherIgnore and bear.bIsInvulnerable == 1, 'protected')\n"
    "function PsyLauncherBeforeChange(e) note('changing ' .. e.Type) end\n"
    "PsyLauncherTweaks = ',calm_predators,' PsyLauncherRun()\n"
    "expect(squirrel.onPsiBlast == die and squirrel.Telekinesis == 9 and not squirrel.ImmuneToMelee, 'a squirrel is put back')\n"
    "expect(not bear.bIsInvulnerable and bear.onPsiBlast == die and bear:checkMelee() == 0, 'a bear is calm but not safe')\n"
    "PsyLauncherTweaks = '' PsyLauncherRun() expect(bear:checkMelee() == 1, 'a bear is put back')\n"
    "expect(count('changing global.enemies.Bear') == 2, 'the other app hears about changes')\n"
    "PsyLauncherTweaks = ',fix_all,' PsyLauncherRun() expect(mindBoyd.tDefaultResponse.HedgeTrimmers, 'every fix')\n";

static const char MULTIPLAYER_CHECK[] =
    "expect(raz.stats.dartLives == 2 and getn(log) == 0 and not scans, 'multiplayer is left alone')\n";

static int g_failures = 0;

static void must(lua_State *L, const char *code) {
    if (lua_dostring(L, code) != 0) {
        g_failures++;
        printf("FAILED: script error\n");
    }
}

static void scenario(const char *name, const char *tweaks, const char *before, const char *check) {
    static const PsyLua api = {
        (int (*)(void *))lua_gettop, (void (*)(void *, int))lua_settop,
        (void (*)(void *, const char *))lua_getglobal, (int (*)(void *, int))lua_type,
        (int (*)(void *, const char *))lua_dostring,
    };
    lua_State *L = lua_open(0);
    int i, top;
    printf("%s\n", name);
    lua_baselibopen(L);
    lua_strlibopen(L);
    lua_mathlibopen(L);
    psytweaks_configure(tweaks);
    top = lua_gettop(L);
    if (psytweaks_run(&api, L) != 0) {
        g_failures++;
        printf("FAILED: ran before the game was ready\n");
    }
    must(L, WORLD);
    if (before) must(L, before);
    for (i = 0; i < 3; i++) {
        if (psytweaks_run(&api, L) != 1) {
            g_failures++;
            printf("FAILED: tick\n");
        }
    }
    must(L, check);
    if (lua_gettop(L) != top) {
        g_failures++;
        printf("FAILED: Lua stack changed\n");
    }
    lua_getglobal(L, "failures");
    if (lua_type(L, -1) != LUA_TNIL) g_failures += (int)lua_tonumber(L, -1);
    lua_close(L);
}

static const char CUT_BEFORE[] =
    "level = 'STMU' function GetCurrentLevelName() return level end\n"
    "function LoadNewLevel(name) note('load ' .. name) end\n"
    "function Global.prepareNewGame(self) self.saved = {} note('new game') end\n";

int main(void) {
    static const char all[] =
        "peaceful_predators,protect_animals,unlimited_lives,unlimited_ammo,regenerate_health,"
        "fix_raz_lines,fix_boyd_items,fix_fred_props,fix_cleaver_fire";

    psytweaks_configure("");
    if (psytweaks_enabled()) g_failures++;
    psytweaks_configure("a\"b;\n");
    if (strcmp(g_psy_tweaks, ",ab,") != 0) g_failures++;

    scenario("all options", all, NULL, ALL_ON);
    scenario("half damage", "damage_50", NULL, HALF);
    scenario("no damage", "damage_0", NULL, NONE);
    scenario("high rank", all, HIGH_RANK, HIGH_RANK_CHECK);
    scenario("enemies and body", "peaceful_enemies,enemy_health_200,enemy_speed_150,gravity_50,player_speed_200,player_size_55",
             ENEMIES_BEFORE, ENEMIES_CHECK);
    scenario("one hit", "one_hit_ko", NULL, ONE_HIT);
    scenario("harder hits", "damage_150", NULL,
             "raz:adjustHealth(-1) raz:adjustHealth(-1) expect(raz.health == 9, 'one and a half each')\n");
    scenario("changes during a level", "peaceful_predators,protect_animals", NULL, CHANGE);
    scenario("body and enemies put back", "enemy_speed_150,gravity_50,player_speed_200,player_size_55", ENEMIES_BEFORE, PUT_BACK);
    scenario("unlocks", "unlock_powers,unlock_items", UNLOCK_BEFORE, UNLOCK);
    scenario("unlocks in a mind", "unlock_powers,unlock_items", MIND_BEFORE, MIND);
    scenario("multiplayer", "unlock_powers,unlock_items,unlimited_lives,protect_animals", "__psycoop_helpers_loaded = 1", MULTIPLAYER_CHECK);

    /* A leftover level starts once, only with saving off, and stays */
    scenario("leftover level with saving on", "cut_level_test_cubegravity", CUT_BEFORE, "expect(count('new game') == 0, 'stays out')\n");
    g_psy_saves_blocked = 1;
    scenario("leftover level", "cut_level_test_cubegravity", CUT_BEFORE,
             "expect(count('load TEST_CUBEGRAVITY') == 1 and count('new game') == 1, 'loads once')\n"
             "expect(Global.saved.Global.bLoadedFromMainMenu == 1, 'loads like a new game')\n"
             "level = 'TEST' PsyLauncherCutLevel()\n"
             "expect(count('load TEST_CUBEGRAVITY') == 1, 'stays in target level')\n"
             "level = 'CABU' PsyLauncherCutLevel() PsyLauncherCutLevel()\n"
             "expect(count('load TEST_CUBEGRAVITY') == 2, 'redirects a later story load once')\n");
    scenario("leftover level is there", "cut_level_test_cubegravity,unlimited_lives", "function GetCurrentLevelName() return 'TEST' end",
             "expect(raz.stats.dartLives == 5, 'the options still work')\n");
    g_psy_saves_blocked = 0;

    if (g_failures) {
        printf("%d failed\n", g_failures);
        return EXIT_FAILURE;
    }
    printf("All tweak checks passed\n");
    return EXIT_SUCCESS;
}
