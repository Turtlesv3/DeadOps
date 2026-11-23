// ============================================================================
// DeadOps MAG Menu - IW7 Zombies
// ============================================================================
// Injected via the DB_FindXAssetHeader detour. This script builds the in-game
// mod menu and exposes all its features.
//
// LAYOUT:
//   init / mm_init_map_tps   - startup, map detection, teleport tables
//   mm_connections           - per-player setup (access, HUD, controls)
//   mm_buildmenus            - menu tree definition (all options live here)
//   mm_select                - action dispatcher (what each option does)
//   mm_draw / mm_layout      - HUD rendering and positioning
//   mm_* helpers             - feature implementations (perks, weapons, etc.)
//   mm_*loop / mm_*cmd       - background threads for toggles and input
//
// NAMING: `var_N` are decompiler locals (scoped to one function).
//         `level.mag_*` = shared state, `self.mag_*` = per-player state.
// ============================================================================

main()
{
    init();
}

init()
{
    level.mag_damage_ready = 0;
    level.mag_seen = [];
    level.mag_lobby = [];

    // Detect the current Zombies map from the engine's mapname dvar.
    level.mag_map = "cp_zmb";
    mapName = getdvar( "mapname" );
    if ( isdefined( mapName ) )
    {
        if ( mapName == "cp_rave" )
            level.mag_map = "cp_rave";
        else if ( mapName == "cp_disco" )
            level.mag_map = "cp_disco";
        else if ( mapName == "cp_town" )
            level.mag_map = "cp_town";
        else if ( mapName == "cp_final" )
            level.mag_map = "cp_final";
    }
    mm_init_map_tps();

    if ( getdvarint( "mag_ranked" ) == 1 )
        mm_ranked_apply( 1 );

    level thread mm_damage_setup();
    level thread mm_connections();
}

// Human-readable name for a map's internal ID.
mm_mapname( mapId )
{
    if ( mapId == "cp_zmb" )
        return "Spaceland";
    if ( mapId == "cp_rave" )
        return "Redwoods";
    if ( mapId == "cp_disco" )
        return "Shaolin";
    if ( mapId == "cp_town" )
        return "Radioactive Thing";
    if ( mapId == "cp_final" )
        return "Beast from Beyond";
    return "Unknown";
}

mm_init_map_tps()
{
    level.mag_tp_names = [];
    level.mag_tp_points = [];
    level.mag_tp_angles = [];

    level.mag_tp_names["cp_zmb"] = ["PaP Room", "Spawn", "Main Portal", "Afterlife Arcade", "Spawn Power", "Journey Power", "Kepler Power", "Polar Peak Power", "Arcade Power", "Journey Teleporter", "Kepler Teleporter", "Polar Peak Teleporter", "Arcade Teleporter", "Journey 1", "Journey 2", "Journey 3", "Astrocade", "Polar Peak", "Kepler 1", "Kepler 2", "Kepler 3", "Calculator 1", "Calculator 2", "Calculator 3", "Boom Box 1", "Boom Box 2", "Boom Box 3", "Umbrella 1", "Umbrella 2", "Umbrella 3", "DJ Booth 1", "DJ Booth 2", "DJ Booth 3", "N31L's Head", "N31L Battery 1", "N31L Battery 2", "N31L Battery 3", "N31L Battery 4", "N31L Battery 5", "N31L Battery 6", "N31L Floppy 1", "N31L Floppy 2", "N31L Floppy 3", "N31L Floppy 4"];
    level.mag_tp_points["cp_zmb"] = [(-10245, 740, -1630), (465, 3680, 0), (650, 970, 0), (-9885, -70, -1795), (1075, 3720, 0), (4695, 1250, 115), (-1365, -65, 380), (-695, -2795, 560), (2390, -1825, 115), (3640, 1165, 55), (-2150, -35, 225), (-1490, -2650, 360), (2285, -1615, 115), (1470, 1045, 0), (4065, 2135, 55), (3690, 420, 55), (2575, -865, 240), (955, -2260, 440), (-1950, 1830, 365), (-1900, -530, 380), (-845, -1492, 360), (540, 1060, 0), (-2520, 805, 365), (2960, -850, 240), (595, 2125, -65), (-1415, -175, 380), (1375, -590, -195), (155, -505, 0), (-1890, -3040, 360), (3640, 2335, 115), (-1000, 1495, 225), (-2710, -2480, 360), (2926, 1305, 0), (475, -265, 0), (-1800, -2825, 360), (-535, -3265, 390), (-757, -2415, 560), (-2775, 1565, 365), (-3045, 730, 365), (-1230, 1625, 225), (2425, -106, -196), (2495, -295, -196), (1920, -635, -196), (100, -1115, -252)];
    level.mag_tp_angles["cp_zmb"] = [90, -90, -90, 90, -90, 0, -90, 90, 180, 0, -45, 20, -90, 180, 90, 0, -90, 0, -45, -90, 0, 0, 0, 90, 45, 0, 90, 160, 90, -90, 0, -90, 0, -90, 180, -90, 0, 0, 0, 90, 50, 60, -100, 135];

    level.mag_tp_names["cp_rave"] = ["PaP Room", "Spawn", "Cellar", "Kevin's Cabin", "Afterlife Arcade", "Rave Stage", "Dock", "Main Fire", "Mess Hall", "Bear Lodge", "Camp Wolf", "Cellar 2"];
    level.mag_tp_points["cp_rave"] = [(-10245, 750, -1630), (-940, -1620, 225), (-395, -1815, 55), (-6035, 4890, 120), (-9885, -70, -1795), (2205, -1390, -15), (-2900, 2275, -150), (145, 1125, 50), (-3355, -3365, 150), (-950, -1150, 390), (-2585, -4575, 255), (-560, -1895, 55)];
    level.mag_tp_angles["cp_rave"] = [90, 165, 130, 100, 0, 100, 140, 90, -50, -90, -75, -180];

    level.mag_tp_names["cp_disco"] = ["PaP Room", "Spawn", "Sewer", "Afterlife Arcade", "Alleyway", "Rooftop", "Garden", "Disco Roof", "Subway Station 1", "Subway Station 2", "Disco"];
    level.mag_tp_points["cp_disco"] = [(-10245, 750, -1630), (580, 3025, 285), (-875, 1820, 180), (-9885, -35, -1795), (105, 1300, 750), (15, 665, 935), (-3515, 1165, 975), (-2100, 2795, 1175), (375, 2065, 525), (-2450, 3610, 500), (-1185, 3735, 750)];
    level.mag_tp_angles["cp_disco"] = [90, -145, 90, 0, -90, 90, -180, 180, -180, 90, -20];

    level.mag_tp_names["cp_town"] = ["PaP Room", "Spawn", "Studio", "Afterlife Arcade", "Power Handle", "Power Station", "Telepad 1", "Telepad 2", "Telepad 3", "Telepad 4", "Power Station 2", "Beach Mart", "RV Park", "Pool", "Studio 2", "Trail", "Elvira's Book", "Zombie Head", "Zombie Torso", "Zombie Arm 1", "Zombie Arm 2", "Zombie Leg", "Cleaver", "Crowbar", "M.A.D. Attachment 1", "M.A.D. Attachment 2", "M.A.D. Attachment 3"];
    level.mag_tp_points["cp_town"] = [(-10245, 750, -1630), (3939, -4515, 15), (235, -2555, 520), (-9885, -70, -1795), (3205, 1815, -105), (6440, -2770, 105), (5375, -2800, 195), (4795, -180, 330), (490, 4115, 395), (-937, -2695, 520), (6440, -1955, 105), (6210, 1075, 330), (-790, 3840, 400), (-255, -590, 410), (-480, -3410, 515), (340, -4710, 255), (5405, -4720, -15), (-295, 3665, 425), (6245, -550, 335), (3205, 1815, -105), (470, 2200, 395), (-1175, -4219, 335), (6015, -820, 335), (1270, -130, 475), (-1055, 3505, 400), (4260, 1620, 335), (-130, -3045, 520)];
    level.mag_tp_angles["cp_town"] = [90, 60, 0, 0, 65, 20, -160, -90, 100, -180, -65, 0, 150, 180, -90, -80, 45, -170, 75, 65, 30, 80, -85, -30, 100, -180, 90];

    level.mag_tp_names["cp_final"] = ["PaP Room", "Spawn", "Control Room", "Theatre", "Afterlife Arcade", "N31L's Head", "N31L", "Open Theatre Portal", "Spawn 2", "Water Room", "Main Room", "Hallway", "Storage Room", "Theatre 2", "Outside", "PaP Bridge Part 1", "PaP Bridge Part 2", "PaP Bridge Part 3", "PaP Bridge", "Mephistopheles Arena"];
    level.mag_tp_points["cp_final"] = [(5135, -5180, 285), (-760, 2920, 90), (730, 5065, 90), (5515, -4515, -20), (2080, -4520, 330), (-1210, 5040, -70), (45, 3840, 25), (1920, 3470, 15), (-90, 2880, 25), (-1215, 4755, -205), (645, 5710, 60), (1510, 4010, 15), (1470, 3565, -175), (5700, -4050, -70), (2185, 6275, 95), (-855, 5435, -70), (1755, 3110, -290), (4990, -6835, 50), (3465, 6640, 165), (-13300, -325, -105)];
    level.mag_tp_angles["cp_final"] = [90, 20, -45, 90, 0, -155, 90, 90, -90, -130, 180, 90, 60, 0, -50, -55, 60, -100, 45, 0];
}

// Fired once per connecting player. Sets up their access level, menu state and
// visual preferences (theme, position, binds), then starts their input threads.
mm_connections()
{
    for (;;)
    {
        level waittill( "connected", player );

        // First player to connect becomes the host (full access).
        if ( !isdefined( level.mag_host ) )
            level.mag_host = player;

        player.mag_access = 0;

        if ( mm_fakeranked() )
            player.usingonlinedataoffline = 0;

        if ( player == level.mag_host )
            player.mag_access = 4;

        player.mag_hud = [];
        player.mag_cards = [];
        player.mag_open = 0;
        player.mag_built = 0;
        player.mag_theme = 4;
        player.mag_position = 2;
        player.mag_offx = 105;
        player.mag_offy = -100;
        player.mag_bindmode = 0;
        player.mag_keys = [];
        player.mag_bind = [];
        player.mag_bind["up"] = 0;
        player.mag_bind["down"] = 1;
        player.mag_bind["left"] = 2;
        player.mag_bind["right"] = 3;
        player.mag_bind["select"] = 10;
        player.mag_bind["back"] = 15;
        player.mag_custombinds = 1;
        player.mag_openat = 0;
        player.mag_welcomed = 0;
        player.mag_crouched = 0;
        player thread mm_backcmd();
        player thread mm_spawns();
        player thread mm_bindhooks();
    }
}

mm_accessname( var_0 )
{
    if ( var_0 == 4 )
        return "Host";

    if ( var_0 == 3 )
        return "Admin";

    if ( var_0 == 2 )
        return "VIP";

    if ( var_0 == 1 )
        return "Verified";

    return "No Access";
}

mm_backcmd()
{
    self endon( "disconnect" );
    self notifyonplayercommand( "mag_back", "+stance" );
    self notifyonplayercommand( "mag_back", "+togglecrouch" );
    self notifyonplayercommand( "mag_back", "togglecrouch" );
    self thread mm_stancetrack();
    self thread mm_meleecmd();
    self thread mm_jumpcmd();

    for (;;)
    {
        self waittill( "mag_back" );
        self.mag_backcmd = 1;
    }
}

mm_stancetrack()
{
    self endon( "disconnect" );
    self notifyonplayercommand( "mag_stance", "+stance" );
    self notifyonplayercommand( "mag_stance", "+togglecrouch" );
    self notifyonplayercommand( "mag_stance", "togglecrouch" );

    for (;;)
    {
        self waittill( "mag_stance" );
        self.mag_crouched = !self.mag_crouched;
    }
}

mm_spawns()
{
    self endon( "disconnect" );

    for (;;)
    {
        self waittill( "spawned_player" );
        self notify( "mag_reset" );
        self mm_cards_kill();
        self mm_hud_destroy();
        self.mag_flags = [];
        self.mag_flags["god"] = 0;
        self.mag_flags["inv"] = 0;
        self.mag_flags["ammo"] = 0;
        self.mag_flags["speed"] = 0;
        self.mag_flags["mj"] = 0;
        self.mag_flags["sjump"] = 0;
        self.mag_flags["tp"] = 0;
        self.mag_flags["fov"] = 0;
        self.mag_flags["ufo"] = 0;
        self.mag_flags["ufobind"] = 0;
        self.mag_flags["norc"] = 0;
        self.mag_flags["freeze"] = 0;
        self mm_newflags();
        self.mag_nofall = 0;
        self.mag_spawnorigin = self.origin;
        self.mag_lastvz = 0;
        self.mag_saved = 0;
        self.mag_open = 0;
        self.mag_page = "master";
        self.mag_cursor = 0;
        self.mag_originalhealth = self.maxhealth;
        self.mag_gold = mm_themecolor( self.mag_theme );
        self.mag_tick = 0;
        self.mag_rainbow = 0;
        self.mag_jump_ready = 1;
        self.mag_jump_held = 0;
        self.mag_multijump_held = 0;
        self.mag_ufobind_held = 0;
        self.mag_ufobind_active = 0;
        self.mag_flight_active = 0;
        self.mag_perkbusy = 0;
        self.mag_weaponbusy = 0;
        self.mag_crouched = 0;
        self.mag_no_recoil_angles = self getplayerangles();
        self.mag_norc_dp = 0;
        self.mag_backcmd = 0;
        self.mag_meleecmd = 0;
        self setclientdvar( "camera_thirdPerson", 0 );
        self.mag_built = 0;

        if ( isdefined( self.mag_rank ) )
            self setrank( self.mag_rank, self.mag_prestige );

        self thread mm_effects();
        self thread mm_aimloop();
        self thread mm_controls();
        self thread mm_scan();
        self thread mm_death();

        if ( self.mag_access > 0 )
            self thread mm_spawnmessages();
    }
}

mm_spawnmessages()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );
    wait 1;

    while ( !self.mag_welcomed )
    {
        while ( self.mag_open || self.mag_cards.size > 0 )
            wait 0.1;

        self.mag_card_busy = 1;
        self thread mm_welcome_card();

        while ( self.mag_card_busy )
            wait 0.1;
    }

    while ( self.mag_open || self.mag_cards.size > 0 )
        wait 0.1;

    self thread mm_discord_card();
}

mm_welcome_card()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );
    self endon( "mag_cards" );
    self mm_welcome();
    self.mag_welcomed = 1;
    self.mag_card_busy = 0;
}

mm_discord_card()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );
    self endon( "mag_cards" );
    self mm_discord();
}

mm_cards_kill()
{
    self notify( "mag_cards" );
    self.mag_card_busy = 0;
    self mm_cards_clear();
}

mm_cards_clear()
{
    for ( var_0 = 0; var_0 < self.mag_cards.size; var_0++ )
        self.mag_cards[var_0] destroy();

    self.mag_cards = [];
}

mm_open()
{
    if ( self.mag_access <= 0 || self.health <= 0 )
        return;

    self notify( "mag_hud_free" );
    self mm_cards_kill();

    if ( !self.mag_built )
    {
        self mm_buildmenus();
        self.mag_built = 1;
    }

    if ( self.mag_hud.size == 0 )
        self mm_buildhud();

    self mm_visibility( 1 );
}

mm_hud_destroy()
{
    for ( var_0 = 0; var_0 < self.mag_hud.size; var_0++ )
        self.mag_hud[var_0] destroy();

    self.mag_hud = [];
}

mm_hud_free()
{
    self endon( "disconnect" );
    self notify( "mag_hud_free" );
    self endon( "mag_hud_free" );
    wait 0.2;

    if ( !self.mag_open )
        self mm_hud_destroy();
}

mm_flag( var_0, var_1 )
{
    if ( isdefined( level.mag_lobby[var_1] ) && level.mag_lobby[var_1] )
        return 1;

    return isdefined( var_0 ) && isdefined( var_0.mag_flags ) && isdefined( var_0.mag_flags[var_1] ) && var_0.mag_flags[var_1];
}

mm_damage_setup()
{
    wait 1;

    for ( var_0 = 0; var_0 < 100; var_0++ )
    {
        if ( isdefined( level.callbackplayerdamage ) )
        {
            level.mag_original_damage = level.callbackplayerdamage;
            level.callbackplayerdamage = ::mm_damage;
            level.mag_damage_ready = 1;
            return;
        }

        wait 0.1;
    }
}

mm_damage( var_0, var_1, var_2, var_3, var_4, var_5, var_6, var_7, var_8, var_9, var_10, var_11 )
{
    if ( isdefined( self.mag_access ) && self.mag_access > 0 && isdefined( var_0 ) )
    {
        if ( isdefined( var_0.classname ) && var_0.classname == "trigger_hurt" )
            return;
    }

    if ( mm_flag( self, "god" ) )
        return;

    if ( mm_flag( self, "sjump" ) && var_4 == "MOD_FALLING" )
        return;

    if ( isdefined( self.mag_nofall ) && self.mag_nofall && var_4 == "MOD_FALLING" )
        return;

    self [[ level.mag_original_damage ]]( var_0, var_1, var_2, var_3, var_4, var_5, var_6, var_7, var_8, var_9, var_10, var_11 );
}

mm_addmenu( var_0, var_1, var_2 )
{
    self.mag_titles[var_0] = var_1;
    self.mag_parents[var_0] = var_2;
    self.mag_labels[var_0] = [];
    self.mag_actions[var_0] = [];
    self.mag_args[var_0] = [];
    self.mag_states[var_0] = [];
}

mm_addoption( var_0, var_1, var_2, var_3, var_4 )
{
    if ( var_2 == "give" )
    {
        var_5 = strtok( var_3, "_" );

        if ( var_5.size >= 2 )
            var_1 = self mm_weaponlabel( var_5[0] + "_" + var_5[1], var_1 );
    }

    var_6 = self.mag_labels[var_0].size;
    self.mag_labels[var_0][var_6] = var_1;
    self.mag_actions[var_0][var_6] = var_2;
    self.mag_args[var_0][var_6] = var_3;
    self.mag_states[var_0][var_6] = var_4;
}

mm_sub( var_0, var_1, var_2 )
{
    self mm_addoption( var_0, var_1, "sub", var_2, "" );
}

mm_buildmenus()
{
    self.mag_titles = [];
    self.mag_parents = [];
    self.mag_labels = [];
    self.mag_localized = [];
    self.mag_actions = [];
    self.mag_args = [];
    self.mag_states = [];
    access = self.mag_access;

    // ---- Main menu: flat structure, every category one level from the root --
    self mm_addmenu( "master", "MAIN MENU", "" );
    self mm_sub( "master", "Player Options", "player_options" );
    self mm_sub( "master", "Weapons", "weapons" );
    self mm_sub( "master", "Aimbot", "aimbot" );
    self mm_sub( "master", "Fun Options", "fun" );
    self mm_sub( "master", "Teleport", "teleport" );
    self mm_sub( "master", "Zombie Control", "zombies" );
    self mm_sub( "master", "Power-Ups", "powerups" );
    self mm_sub( "master", "Zombie Perks", "zm_perks" );
    self mm_sub( "master", "Modify Round", "zm_round" );
    self mm_sub( "master", "Map Mods", "map_mods" );
    self mm_sub( "master", "Advanced Zombies", "zm_advanced" );
    self mm_sub( "master", "Points", "points" );
    self mm_sub( "master", "Account & Unlocks", "account" );
    self mm_sub( "master", "Messages", "messages" );

    if ( access >= 2 )
        self mm_sub( "master", "VIP Options", "vip" );

    if ( access >= 3 )
        self mm_sub( "master", "Admin Options", "admin" );

    if ( access >= 3 )
        self mm_sub( "master", "All Players", "all" );

    if ( access >= 3 )
        self mm_sub( "master", "PSN Trophies", "psn_trophies" );

    if ( access >= 4 )
        self mm_sub( "master", "Host Options", "host" );

    if ( access >= 4 )
        self mm_sub( "master", "Players List", "players" );

    self mm_sub( "master", "Menu Settings", "menu_settings" );

    // One-shot advanced features built from the game's own fields/natives.
    // Boss/event calls are merged in here (no nested submenu).
    self mm_addmenu( "zm_advanced", "ADVANCED ZOMBIES", "master" );
    self mm_addoption( "zm_advanced", "Permanent Double Points", "adv", "doublepoints", "" );
    self mm_addoption( "zm_advanced", "Instakill Hits Bosses & Specials", "adv", "bossinstakill", "" );
    self mm_addoption( "zm_advanced", "Unlimited Gobblegums", "adv", "unlimitedgums", "" );
    self mm_addoption( "zm_advanced", "PaP2 From Start", "adv", "pap2start", "" );
    self mm_addoption( "zm_advanced", "No Loot Drops", "adv", "nolotdrops", "" );
    self mm_addoption( "zm_advanced", "Eternal Drops (never despawn)", "adv", "eternaldrops", "" );
    self mm_addoption( "zm_advanced", "Give Self-Revive", "adv", "selfrevive", "" );
    self mm_addoption( "zm_advanced", "Slow Motion (Bullet Time)", "adv", "slowmo", "" );
    self mm_addoption( "zm_advanced", "Fast Motion", "adv", "fastmo", "" );
    self mm_addoption( "zm_advanced", "Normal Speed", "adv", "normalspeed", "" );
    self mm_addoption( "zm_advanced", "Earthquake", "adv", "quake", "" );
    self mm_addoption( "zm_advanced", "Fake Nuke FX", "adv", "nukefx", "" );
    self mm_addoption( "zm_advanced", "Fast Zombies", "toggle", "fastz", "fastz" );
    self mm_addoption( "zm_advanced", "Slow Zombies", "toggle", "slowz", "slowz" );
    self mm_addoption( "zm_advanced", "Cleanup All Zombies", "adv", "aicleanup", "" );
    self mm_addoption( "zm_advanced", "Spawn Special Zombies (5)", "adv", "spawnspecial", "" );
    self mm_addoption( "zm_advanced", "Spawn Boss", "adv", "boss", "" );
    self mm_addoption( "zm_advanced", "Trigger Random Event", "adv", "event", "" );
    self mm_addoption( "zm_advanced", "Restart Ghosts 'n Skulls", "adv", "gns", "" );
    self mm_addoption( "zm_advanced", "Start Mephistopheles Fight", "adv", "mephisto", "" );


    self mm_addmenu( "psn_trophies", "PSN TROPHIES", "master" );
    self mm_addoption( "psn_trophies", "Unlock All Trophies", "trophies", "all", "" );
    self mm_addmenu( "map_mods", "MAP MODS - " + mm_mapname( level.mag_map ), "master" );
    self mm_sub( "map_mods", "Map Locations", "map_tps" );
    self mm_sub( "map_mods", "Wonder Weapons", "weap_cat_8" );
    self mm_sub( "map_mods", "Quest Items", "quest_items" );
    // Shaolin-only abilities (Kung Fu / Chi, Katana, Rat King, Disco Fever).
    if ( level.mag_map == "cp_disco" )
        self mm_sub( "map_mods", "Shaolin Powers", "shaolin" );
    self mm_addoption( "map_mods", "Show Map Info", "mapinfo", "", "" );

    // Shaolin (cp_disco) unique mechanics, recovered from the game scripts.
    self mm_addmenu( "shaolin", "SHAOLIN POWERS", "map_mods" );
    self mm_addoption( "shaolin", "Give Katana (PaP2 Windforce)", "shaolin", "katana", "" );
    self mm_addoption( "shaolin", "Earth Shatter (AoE Blast)", "shaolin", "earth", "" );
    self mm_addoption( "shaolin", "Enter Kung Fu (Dragon, MAX)", "shaolin", "enterkf", "" );
    self mm_addoption( "shaolin", "Dragon Super (flying dragon)", "shaolin", "dsuper", "" );
    self mm_addoption( "shaolin", "Crane Super (air dash)", "shaolin", "csuper", "" );
    self mm_addoption( "shaolin", "Snake Super (AoE burst)", "shaolin", "ssuper", "" );
    self mm_addoption( "shaolin", "Tiger Ground Pound", "shaolin", "tsuper", "" );
    self mm_addoption( "shaolin", "Freeze (Hold Here)", "shaolin", "hold", "" );
    self mm_addoption( "shaolin", "Push (Wipe Away)", "shaolin", "wipe", "" );
    self mm_addoption( "shaolin", "Give Gourd (Chi meter)", "shaolin", "gourd", "" );
    self mm_addoption( "shaolin", "Throw Shuriken (3 stars)", "shaolin", "shuriken", "" );
    self mm_addoption( "shaolin", "Spawn Rat King (Boss)", "shaolin", "ratking", "" );
    self mm_addoption( "shaolin", "Give Rat King Eye", "shaolin", "eye", "" );
    self mm_addoption( "shaolin", "Give Rat Heart", "shaolin", "heart", "" );
    self mm_addoption( "shaolin", "Start Disco Fever", "shaolin", "fever", "" );
    self mm_addoption( "shaolin", "Skip DJ Song", "shaolin", "skip", "" );
    self mm_addoption( "shaolin", "Zap Self (Ghost Skulls)", "shaolin", "zap", "" );

    // Quest items are per-map (talisman, soul key, DCQ flag, song, merits).
    self mm_addmenu( "quest_items", "QUEST ITEMS", "map_mods" );
    self mm_addoption( "quest_items", "UNLOCK ALL (all 5 maps)", "mapquest", "", "" );
    self mm_addoption( "quest_items", "Collect ALL Quest Pieces", "questpieces", "", "" );
    self mm_addoption( "quest_items", "Spaceland", "questmap", "cp_zmb", "" );
    self mm_addoption( "quest_items", "Redwoods", "questmap", "cp_rave", "" );
    self mm_addoption( "quest_items", "Shaolin", "questmap", "cp_disco", "" );
    self mm_addoption( "quest_items", "Radioactive Thing", "questmap", "cp_town", "" );
    self mm_addoption( "quest_items", "Beast from Beyond", "questmap", "cp_final", "" );
    self mm_addmenu( "player_options", "PLAYER OPTIONS", "master" );
    self mm_addoption( "player_options", "God Mod", "toggle", "god", "god" );
    self mm_addoption( "player_options", "Invisible", "toggle", "inv", "inv" );
    self mm_addoption( "player_options", "Speed x2", "toggle", "speed", "speed" );
    self mm_addoption( "player_options", "Multi Jumps", "toggle", "mj", "mj" );
    self mm_addoption( "player_options", "Super Jump", "toggle", "sjump", "sjump" );
    self mm_addoption( "player_options", "Toggle FOV", "toggle", "fov", "fov" );
    self mm_addoption( "player_options", "UFO Mode", "toggle", "ufo", "ufo" );
    self mm_addoption( "player_options", "No Recoil", "toggle", "norc", "norc" );
    self mm_addoption( "player_options", "Auto Max Health", "toggle", "regen", "regen" );
    self mm_sub( "player_options", "Movement Speed", "speed_menu" );
    self mm_sub( "player_options", "Field Of View", "fov_menu" );
    self mm_addoption( "player_options", "Suicide", "suicide", "", "" );
    self mm_addmenu( "speed_menu", "MOVEMENT SPEED", "player_options" );
    self mm_addoption( "speed_menu", "Slow Motion (x0.4)", "speedset", 0.4, "" );
    self mm_addoption( "speed_menu", "Normal (x1)", "speedset", 1, "" );
    self mm_addoption( "speed_menu", "Fast (x1.5)", "speedset", 1.5, "" );
    self mm_addoption( "speed_menu", "Speed x2", "speedset", 2, "" );
    self mm_addoption( "speed_menu", "Speed x3", "speedset", 3, "" );
    self mm_addmenu( "fov_menu", "FIELD OF VIEW", "player_options" );
    self mm_addoption( "fov_menu", "FOV 65 (Normal)", "fovset", 65, "" );
    self mm_addoption( "fov_menu", "FOV 80", "fovset", 80, "" );
    self mm_addoption( "fov_menu", "FOV 90", "fovset", 90, "" );
    self mm_addoption( "fov_menu", "FOV 100", "fovset", 100, "" );
    self mm_addoption( "fov_menu", "FOV 110", "fovset", 110, "" );
    self mm_addoption( "fov_menu", "FOV 120", "fovset", 120, "" );
    self mm_addmenu( "zm_perks", "ZOMBIE PERKS", "master" );
    self mm_addoption( "zm_perks", "Give All Perks", "zm_allperks", "", "" );

    if ( isdefined( level.coop_perk_callbacks ) )
    {
        var_1 = getarraykeys( level.coop_perk_callbacks );

        for ( var_2 = 0; var_2 < var_1.size; var_2++ )
            self mm_addoption( "zm_perks", mm_perklabel( var_1[var_2] ), "zm_perk", var_1[var_2], "" );
    }

    self mm_addmenu( "points", "POINTS MENU", "master" );
    self mm_addoption( "points", "Infinite Points", "toggle", "money", "money" );
    self mm_addoption( "points", "+ 1,000 Points", "money_add", 1000, "" );
    self mm_addoption( "points", "+ 10,000 Points", "money_add", 10000, "" );
    self mm_addoption( "points", "+ 100,000 Points", "money_add", 100000, "" );
    self mm_addoption( "points", "Set 1,000,000 Points", "money_set", 1000000, "" );
    self mm_addoption( "points", "Reset Points (0)", "money_set", 0, "" );
    self mm_addoption( "points", "Show My Points", "money_show", "", "" );
    self mm_addmenu( "zombies", "ZOMBIE CONTROL", "master" );
    self mm_addoption( "zombies", "Kill All Zombies", "z_kill", "", "" );
    self mm_addoption( "zombies", "Freeze All Zombies", "z_freeze", "", "lobby_zfreeze" );
    self mm_addoption( "zombies", "Pause Zombie Spawns", "z_spawns", "", "lobby_zspawnoff" );
    self mm_addoption( "zombies", "Teleport All Zombies To Me", "z_tome", "", "" );
    self mm_addoption( "zombies", "Teleport Zombies In Front Of Me", "z_front", "", "" );
    self mm_addoption( "zombies", "Count Zombies", "z_count", "", "" );
    self mm_addoption( "zombies", "Permanent Insta-Kill", "toggle", "instakill", "instakill" );
    self mm_addoption( "zombies", "One Hit Zombies", "z_weak", "", "" );
    self mm_addoption( "zombies", "Nuke Power-Up", "bonus", "nuke", "" );
    self mm_addoption( "zombies", "Remove All Perks", "takeallperks", "", "" );
    self mm_addmenu( "powerups", "POWER-UPS", "master" );
    self mm_addoption( "powerups", "Max Ammo", "bonus", "ammo", "" );
    self mm_addoption( "powerups", "Insta-Kill", "bonus", "insta_kill", "" );
    self mm_addoption( "powerups", "Double Points", "bonus", "double_points", "" );
    self mm_addoption( "powerups", "Nuke", "bonus", "nuke", "" );
    self mm_addoption( "powerups", "Fire Sale", "bonus", "fire_sale", "" );
    self mm_addoption( "powerups", "Infinite Ammo (30s)", "bonus", "infinite_ammo", "" );
    self mm_addoption( "powerups", "Infinite Grenades (30s)", "bonus", "infinite_grenades", "" );
    self mm_addoption( "powerups", "Carpenter (Board Windows)", "carpenter", "", "" );
    self mm_sub( "powerups", "Drop Power-Ups", "drops" );
    self mm_addmenu( "drops", "DROP POWER-UPS", "powerups" );
    self mm_addoption( "drops", "Max Ammo", "drop", "ammo_max", "" );
    self mm_addoption( "drops", "Insta-Kill", "drop", "instakill_30", "" );
    self mm_addoption( "drops", "Double Points", "drop", "cash_2", "" );
    self mm_addoption( "drops", "Fire Sale", "drop", "fire_30", "" );
    self mm_addoption( "drops", "Nuke", "drop", "kill_50", "" );
    self mm_addoption( "drops", "Infinite Ammo", "drop", "infinite_20", "" );
    self mm_addoption( "drops", "Infinite Grenades", "drop", "grenade_30", "" );
    self mm_addoption( "drops", "Free Pack-a-Punch", "drop", "upgrade_weapons", "" );
    self mm_addoption( "drops", "Carpenter", "drop", "board_windows", "" );
    self mm_addmenu( "zm_round", "MODIFY ROUND", "master" );
    self mm_addoption( "zm_round", "Round + 1", "round_add", 1, "" );
    self mm_addoption( "zm_round", "Round + 5", "round_add", 5, "" );
    self mm_addoption( "zm_round", "Round + 10", "round_add", 10, "" );
    self mm_addoption( "zm_round", "Round + 100", "round_add", 100, "" );
    self mm_addoption( "zm_round", "Round - 1", "round_add", -1, "" );
    self mm_addoption( "zm_round", "Round 10", "round_set", 10, "" );
    self mm_addoption( "zm_round", "Round 25", "round_set", 25, "" );
    self mm_addoption( "zm_round", "Round 50", "round_set", 50, "" );
    self mm_addoption( "zm_round", "Round 100", "round_set", 100, "" );
    self mm_addmenu( "fun", "FUN MENU", "master" );
    self mm_addoption( "fun", "Juggernaut", "toggle", "jugg", "jugg" );
    self mm_addoption( "fun", "JetPack (Hold [{+gostand}])", "toggle", "jetpack", "jetpack" );
    self mm_addoption( "fun", "Spin Bot", "toggle", "spinbot", "spinbot" );
    self mm_addoption( "fun", "Drunk Mode", "toggle", "drunk", "drunk" );
    self mm_addoption( "fun", "Rotate Screen", "toggle", "rotate", "rotate" );
    self mm_addoption( "fun", "Bounce Mode", "toggle", "bounce", "bounce" );
    self mm_addoption( "fun", "Moon Gravity", "toggle", "moon", "moon" );
    self mm_addoption( "fun", "Launch Me Up", "launch", 1200, "" );
    self mm_addoption( "fun", "Mega Launch", "launch", 2600, "" );
    self mm_addoption( "fun", "Dash Forward", "dash", 900, "" );
    self mm_addoption( "fun", "Spin 180", "spin", 180, "" );
    self mm_addoption( "fun", "Send Me To Space", "space", "", "" );
    self mm_addmenu( "weapons", "WEAPONS", "master" );
    self mm_sub( "weapons", "Assault Rifles", "weap_cat_0" );
    self mm_sub( "weapons", "Submachine Guns", "weap_cat_1" );
    self mm_sub( "weapons", "Light Machine Guns", "weap_cat_2" );
    self mm_sub( "weapons", "Sniper Rifles", "weap_cat_3" );
    self mm_sub( "weapons", "Shotguns", "weap_cat_4" );
    self mm_sub( "weapons", "Handguns", "weap_cat_5" );
    self mm_sub( "weapons", "Launchers", "weap_cat_6" );
    self mm_sub( "weapons", "Wonder Weapons", "weap_cat_8" );
    self mm_addoption( "weapons", "Free Pack-a-Punch (All)", "freepap", "", "" );
    self mm_addoption( "weapons", "Open Pack-a-Punch Room", "openpap", "", "" );
    self mm_addoption( "weapons", "Infinite Ammo", "toggle", "ammo", "ammo" );
    self mm_addoption( "weapons", "Refill Current Weapon", "refill", "", "" );
    self mm_addoption( "weapons", "Max Ammo Stock", "maxstock", "", "" );
    self mm_addoption( "weapons", "Charge Wonder Weapon (full)", "chargeww", "", "" );
    self mm_addoption( "weapons", "Remove Current Weapon", "takeweapon", "", "" );
    self mm_addoption( "weapons", "Take All Weapons", "takeall", "", "" );
    self mm_addoption( "weapons", "Print Weapon Name", "weapname", "", "" );
    self mm_weaponmenus();
    self mm_variantmenus();
    self mm_addmenu( "aimbot", "AIMBOT", "master" );
    self mm_addoption( "aimbot", "Aimbot", "toggle", "aim", "aim" );
    self mm_addoption( "aimbot", "Auto Aim (No [{+speed_throw}])", "toggle", "aimauto", "aimauto" );
    self mm_addoption( "aimbot", "Silent Aim (Magic Bullet)", "toggle", "aimsilent", "aimsilent" );
    self mm_addoption( "aimbot", "Unfair Aimbot (One Shot)", "toggle", "aimunfair", "aimunfair" );
    self mm_addoption( "aimbot", "Visible Targets Only", "toggle", "aimvis", "aimvis" );
    self mm_addoption( "aimbot", "Unlimited Range", "toggle", "aimfar", "aimfar" );
    self mm_addoption( "aimbot", "Aim At : Head", "aimtag", "head", "aimhead" );
    self mm_addoption( "aimbot", "Aim At : Body", "aimtag", "body", "aimbody" );
    self mm_addoption( "aimbot", "Aim At : Feet", "aimtag", "feet", "aimfeet" );
    self mm_addmenu( "vip", "VIP OPTIONS", "master" );
    self mm_addoption( "vip", "UFO Bind ([{+smoke}] + [{+usereload}])", "toggle", "ufobind", "ufobind" );
    self mm_addoption( "vip", "Save & Load Bind", "toggle", "slbind", "slbind" );
    self mm_addoption( "vip", "Restore Health", "heal", "", "" );
    self mm_addoption( "vip", "Max Health 250", "health", 250, "" );
    self mm_addoption( "vip", "Max Health 500", "health", 500, "" );
    self mm_addoption( "vip", "Max Health 1000", "health", 1000, "" );
    self mm_addoption( "vip", "Max Health Normal", "health", self.mag_originalhealth, "" );
    self mm_addoption( "vip", "Disable Weapons", "toggle", "noweap", "noweap" );
    self mm_addoption( "vip", "Reset Player Options", "reset", "", "" );
    self mm_addmenu( "teleport", "TELEPORT OPTIONS", "master" );
    self mm_addoption( "teleport", "Save Location", "save", "", "" );
    self mm_addoption( "teleport", "Load Location", "load", "", "" );
    self mm_addoption( "teleport", "Teleport To Spawn", "tospawn", "", "" );
    self mm_addoption( "teleport", "Forward 400", "forward", 400, "" );
    self mm_addoption( "teleport", "Forward 1500", "forward", 1500, "" );
    self mm_addoption( "teleport", "Up 300", "up", 300, "" );
    self mm_addoption( "teleport", "Up 1000", "up", 1000, "" );
    self mm_addoption( "teleport", "Sky (Up 3000)", "up", 3000, "" );
    self mm_addoption( "teleport", "Down 200", "up", -200, "" );
    self mm_sub( "teleport", "Map Locations", "map_tps" );
    self mm_addmenu( "map_tps", "MAP LOCATIONS", "teleport" );
    if ( isdefined( level.mag_tp_names[level.mag_map] ) )
    {
        var_tp = 0;
        while ( var_tp < level.mag_tp_names[level.mag_map].size )
        {
            self mm_addoption( "map_tps", level.mag_tp_names[level.mag_map][var_tp], "maptp", var_tp, "" );
            var_tp++;
        }
    }
    self mm_addmenu( "messages", "MESSAGE OPTIONS", "master" );
    self mm_addoption( "messages", "MAG Menu", "message", "This Is ^1MAG Menu IW Zombies <3", "" );
    self mm_addoption( "messages", "Yes", "message", "^2Yes", "" );
    self mm_addoption( "messages", "No", "message", "^1No", "" );
    self mm_addoption( "messages", "Maybe", "message", "^3Maybe...", "" );
    self mm_addoption( "messages", "Okay", "message", "^7Okay", "" );
    self mm_addoption( "messages", "Who's Hacking?", "message", "^1Who's Hacking?", "" );
    self mm_addoption( "messages", "No Problem", "message", "^7No Problem", "" );
    self mm_addoption( "messages", "Wanna Get Deranked?", "message", "^1Wanna Get Deranked?", "" );
    self mm_addoption( "messages", "Stop Asking For Admin!", "message", "^1Stop Asking For Admin!", "" );
    self mm_addoption( "messages", "Host Is God", "message", "^3Host Is God", "" );
    self mm_addoption( "messages", "Back Out!", "message", "^1Back Out!", "" );
    self mm_addoption( "messages", "Stop Killing", "message", "^1Stop Killing", "" );
    self mm_addoption( "messages", "PlayStation", "message", "PlayStation ^1FTW", "" );
    self mm_addoption( "messages", "Good Game", "message", "^3GG ^7Well Played", "" );
    self mm_addoption( "messages", "Discord", "message", "^5discord.gg/FYHewFgZkb", "" );
    self mm_addoption( "messages", "Revive Me!", "message", "^1Revive Me!", "" );
    self mm_addoption( "messages", "Train Them!", "message", "^3Train Them!", "" );
    self mm_addoption( "messages", "Weapon Upgrade Time", "message", "^5Weapon Upgrade Time", "" );
    self mm_addmenu( "players", "PLAYERS LIST", "master" );
    self mm_addmenu( "player_opts", "SELECTED PLAYER", "players" );
    self mm_sub( "player_opts", "Access Level", "player_access" );
    self mm_addoption( "player_opts", "Teleport Player To Me", "p_tome", "", "" );
    self mm_addoption( "player_opts", "Teleport To Player", "p_goto", "", "" );
    self mm_addoption( "player_opts", "Send To Space", "p_space", "", "" );
    self mm_addoption( "player_opts", "Give God Mode", "p_flag", "god", "" );
    self mm_addoption( "player_opts", "Give Infinite Ammo", "p_flag", "ammo", "" );
    self mm_addoption( "player_opts", "Make Invisible", "p_flag", "inv", "" );
    self mm_addoption( "player_opts", "Twist Player", "p_flag", "spinbot", "" );
    self mm_addoption( "player_opts", "Rotate Screen", "p_flag", "rotate", "" );
    self mm_addoption( "player_opts", "Drunk Mode", "p_flag", "drunk", "" );
    self mm_addoption( "player_opts", "Freeze / Unfreeze", "p_freeze", "", "" );
    self mm_addoption( "player_opts", "Launch Up", "p_launch", "", "" );
    self mm_addoption( "player_opts", "Restore Health", "p_heal", "", "" );
    self mm_addoption( "player_opts", "Take All Weapons", "p_takeweap", "", "" );
    self mm_addoption( "player_opts", "Make Suicide", "p_kill", "", "" );
    self mm_addoption( "player_opts", "Kick Player", "p_kick", "", "" );
    self mm_addmenu( "player_access", "ACCESS LEVEL", "player_opts" );
    self mm_addoption( "player_access", "Unverified (No Menu)", "p_access", 0, "" );
    self mm_addoption( "player_access", "Verified", "p_access", 1, "" );
    self mm_addoption( "player_access", "VIP", "p_access", 2, "" );
    self mm_addoption( "player_access", "Admin", "p_access", 3, "" );
    self mm_addmenu( "admin", "ADMIN OPTIONS", "master" );
    self mm_addoption( "admin", "Teleport Everyone To Me", "all", "tome", "" );
    self mm_addoption( "admin", "Freeze Everyone", "all", "freeze", "" );
    self mm_addoption( "admin", "Unfreeze Everyone", "all", "unfreeze", "" );
    self mm_addoption( "admin", "Send Everyone To Space", "all", "space", "" );
    self mm_addoption( "admin", "Launch Everyone", "all", "launch", "" );
    self mm_addoption( "admin", "Rotate Everyone's Screen", "all", "rotate", "" );
    self mm_addoption( "admin", "Make Everyone Drunk", "all", "drunk", "" );
    self mm_addoption( "admin", "Twist Everyone", "all", "twist", "" );
    self mm_addoption( "admin", "Take Everyone's Weapons", "all", "takeweap", "" );
    self mm_addoption( "admin", "Kill Everyone", "all", "kill", "" );
    self mm_addmenu( "all", "ALL PLAYERS", "master" );
    self mm_addoption( "all", "God Mode ON", "all", "god", "" );
    self mm_addoption( "all", "God Mode OFF", "all", "ungod", "" );
    self mm_addoption( "all", "Infinite Ammo ON", "all", "ammo", "" );
    self mm_addoption( "all", "Infinite Ammo OFF", "all", "unammo", "" );
    self mm_addoption( "all", "Super Jump ON", "all", "sjump", "" );
    self mm_addoption( "all", "Speed x2 ON", "all", "speed", "" );
    self mm_addoption( "all", "Restore Health", "all", "heal", "" );
    self mm_addoption( "all", "Reset Their Options", "all", "reset", "" );
    self mm_addoption( "all", "Send MAG Message", "all", "msg", "" );
    self mm_addoption( "all", "Send Discord", "all", "discord", "" );
    self mm_addoption( "all", "+ 50,000 Points To All", "money_all", 50000, "" );
    self mm_addmenu( "host", "HOST OPTIONS", "master" );
    self mm_addoption( "host", "Lobby God Mode", "lobby", "god", "lobby_god" );
    self mm_addoption( "host", "Lobby Infinite Ammo", "lobby", "ammo", "lobby_ammo" );
    self mm_addoption( "host", "Lobby Super Jump", "lobby", "sjump", "lobby_sjump" );
    self mm_addoption( "host", "Lobby Multi Jumps", "lobby", "mj", "lobby_mj" );
    self mm_addoption( "host", "Lobby Super Speed", "lobby", "speed", "lobby_speed" );
    self mm_addoption( "host", "Lobby Moon Gravity", "lobby", "moon", "lobby_moon" );
    self mm_addoption( "host", "Lobby Infinite Points", "lobby", "money", "lobby_money" );
    self mm_sub( "host", "Modify Round", "zm_round" );
    self mm_addoption( "host", "Open All Doors", "z_doors", "", "" );
    self mm_addoption( "host", "Turn On Power", "z_power", "", "" );
    self mm_addoption( "host", "Give Menu To Everyone", "allaccess", 1, "" );
    self mm_addoption( "host", "Remove Menu From Everyone", "allaccess", 0, "" );
    self mm_addoption( "host", "Kick Everyone", "kickall", "", "" );
    self mm_addoption( "host", "Ranked Match (XP / Stats)", "ranked", "", "lobby_ranked" );
    self mm_addoption( "host", "Force Host", "forcehost", "", "lobby_forcehost" );
    self mm_addoption( "host", "Make Unlimited", "unlimited", "", "" );
    self mm_addoption( "host", "End Game", "endgame", "", "" );
    self mm_addoption( "host", "Fast Restart", "restart", "", "" );
    self mm_addmenu( "account", "ACCOUNT & UNLOCKS", "master" );
    self mm_addoption( "account", "Max Level + Max Prestige", "rankset", "max", "" );
    self mm_sub( "account", "Select Prestige", "acc_prestige" );
    self mm_sub( "account", "Select Level", "acc_level" );
    self mm_addoption( "account", "Unlock All (Challenges / Cards)", "unlockall", "", "" );
    self mm_addoption( "account", "Unlock All Weapons / XP / Salvage", "unlockallweapons", "", "" );
    self mm_addoption( "account", "Max Weapon Levels (all)", "maxweapons", "", "" );
    self mm_addoption( "account", "Give Soul Keys", "soulkeys", "", "" );
    self mm_addmenu( "acc_prestige", "SELECT PRESTIGE", "account" );
    self mm_addoption( "acc_prestige", "No Prestige", "prestigeset", 0, "" );

    for ( var_2 = 1; var_2 <= mm_maxprestige(); var_2++ )
        self mm_addoption( "acc_prestige", "Prestige " + var_2, "prestigeset", var_2, "" );

    self mm_addoption( "acc_prestige", "Max Prestige", "prestigeset", -1, "" );
    self mm_addmenu( "acc_level", "SELECT LEVEL", "account" );
    self mm_addoption( "acc_level", "Level 1", "levelset", 0, "" );

    for ( var_2 = 10; var_2 <= mm_maxrank(); var_2 += 10 )
        self mm_addoption( "acc_level", "Level " + var_2, "levelset", var_2 - 1, "" );

    self mm_addoption( "acc_level", "Max Level (" + ( mm_maxrank() + 1 ) + ")", "levelset", -1, "" );
    self mm_addmenu( "menu_settings", "MENU SETTINGS", "master" );
    self mm_sub( "menu_settings", "Menu Theme", "menu_theme" );
    self mm_sub( "menu_settings", "Menu Position", "menu_pos" );
    self mm_sub( "menu_settings", "Menu Binds", "menu_binds" );
    self mm_addmenu( "menu_binds", "MENU BINDS", "menu_settings" );
    self mm_addoption( "menu_binds", "Default (ADS up / Fire down)", "bindset", 0, "" );
    self mm_addoption( "menu_binds", "Swapped (Fire up / ADS down)", "bindset", 1, "" );
    self mm_addoption( "menu_binds", "Melee Select", "bindset", 2, "" );
    self mm_addoption( "menu_binds", "USE CUSTOM BINDS", "custombinds", 1, "" );
    self mm_addoption( "menu_binds", "Nav Up: cycle", "bindcycle", "up", "" );
    self mm_addoption( "menu_binds", "Nav Down: cycle", "bindcycle", "down", "" );
    self mm_addoption( "menu_binds", "Nav Left: cycle", "bindcycle", "left", "" );
    self mm_addoption( "menu_binds", "Nav Right: cycle", "bindcycle", "right", "" );
    self mm_addoption( "menu_binds", "Select: cycle", "bindcycle", "select", "" );
    self mm_addoption( "menu_binds", "Back: cycle", "bindcycle", "back", "" );
    self mm_addmenu( "menu_theme", "MENU THEME", "menu_settings" );
    self mm_addoption( "menu_theme", "Blood Red", "theme", 0, "" );
    self mm_addoption( "menu_theme", "Tactical Green", "theme", 1, "" );
    self mm_addoption( "menu_theme", "Arctic Blue", "theme", 2, "" );
    self mm_addoption( "menu_theme", "Gold", "theme", 3, "" );
    self mm_addoption( "menu_theme", "Toxic Purple", "theme", 4, "" );
    self mm_addoption( "menu_theme", "Rainbow (animated)", "theme", 5, "" );
    self mm_addmenu( "menu_pos", "MENU POSITION", "menu_settings" );
    self mm_addoption( "menu_pos", "Left", "position", 0, "" );
    self mm_addoption( "menu_pos", "Center", "position", 1, "" );
    self mm_addoption( "menu_pos", "Right", "position", 2, "" );
    self mm_addoption( "menu_pos", "X - 20", "posx", -20, "" );
    self mm_addoption( "menu_pos", "X + 20", "posx", 20, "" );
    self mm_addoption( "menu_pos", "Y - 20", "posy", -20, "" );
    self mm_addoption( "menu_pos", "Y + 20", "posy", 20, "" );
    self mm_addoption( "menu_pos", "X - 5 (fine)", "posx", -5, "" );
    self mm_addoption( "menu_pos", "X + 5 (fine)", "posx", 5, "" );
    self mm_addoption( "menu_pos", "Y - 5 (fine)", "posy", -5, "" );
    self mm_addoption( "menu_pos", "Y + 5 (fine)", "posy", 5, "" );
    self mm_addoption( "menu_pos", "Show Position", "posshow", "", "" );
    self mm_addoption( "menu_pos", "Reset Offset", "posreset", "", "" );
}

mm_themecolor( var_0 )
{
    if ( var_0 == 1 )
        return ( 0.55, 0.95, 0.3 );

    if ( var_0 == 2 )
        return ( 0.25, 0.75, 1 );

    if ( var_0 == 3 )
        return ( 1, 0.78, 0.25 );

    if ( var_0 == 4 )
        return ( 0.72, 0.4, 1 );

    return ( 1, 0.22, 0.22 );
}

mm_basehud( var_0, var_1, var_2, var_3, var_4 )
{
    var_5 = newclienthudelem( self );
    var_5.vertalign = "top";
    var_5.alignx = "left";
    var_5.aligny = "top";
    var_5.mmx = var_0;
    var_5.mmy = var_1;
    var_5.mmalpha = var_3;
    var_5.color = var_2;
    var_5.alpha = 0;
    var_5.sort = var_4;
    var_5.foreground = 1;
    var_5.archived = 0;
    var_5.hidewheninmenu = 1;
    self.mag_hud[self.mag_hud.size] = var_5;
    return var_5;
}

mm_hud( var_0, var_1, var_2, var_3, var_4, var_5, var_6 )
{
    var_7 = self mm_basehud( var_0, var_1, var_4, var_5, var_6 );
    var_7 setshader( "white", var_2, var_3 );
    return var_7;
}

mm_text( var_0, var_1, var_2, var_3, var_4, var_5, var_6 )
{
    var_7 = self mm_basehud( var_0, var_1, var_4, var_5, 7 );
    var_7.aligny = "middle";
    var_7.font = var_3;
    var_7.fontscale = var_2;
    self mm_set( var_7, var_6 );
    var_7.glowcolor = self.mag_gold;
    var_7.glowalpha = 0;
    return var_7;
}

mm_maxrows()
{
    return 7;
}

mm_buildhud()
{
    var_0 = 300;
    self.mag_w = var_0;
    self.mag_bg = self mm_hud( 0, 0, var_0, 196, ( 0.035, 0.02, 0.02 ), 0.9, 1 );
    self.mag_head = self mm_hud( 0, 0, var_0, 42, ( 0.07, 0.08, 0.09 ), 0.96, 2 );
    self.mag_edge = self mm_hud( -3, 0, 3, 196, self.mag_gold, 1, 3 );
    self.mag_top = self mm_hud( 0, 42, var_0, 2, self.mag_gold, 1, 4 );
    self.mag_logo = self mm_text( 12, 15, 1.42, "objective", ( 1, 1, 1 ), 1, "MAG Menu IW Zombies" );
    self.mag_logo.glowalpha = 0.55;
    self.mag_title = self mm_text( 12, 32, 0.92, "default", self.mag_gold, 1, "// MAIN OPTIONS" );
    self.mag_cursor_hud = self mm_hud( 0, 48, var_0 - 8, 18, self.mag_gold, 0.2, 4 );
    self.mag_notch = self mm_hud( 0, 48, 3, 18, self.mag_gold, 1, 5 );
    self.mag_indicator = self mm_hud( var_0 - 36, 53, 18, 8, ( 0.62, 0.66, 0.64 ), 0, 6 );
    self.mag_track = self mm_hud( var_0 - 5, 48, 2, 126, ( 1, 1, 1 ), 0.08, 4 );
    self.mag_thumb = self mm_hud( var_0 - 5, 48, 2, 40, self.mag_gold, 0.95, 5 );
    self.mag_rows = [];
    self.mag_shown = [];

    for ( var_1 = 0; var_1 < mm_maxrows(); var_1++ )
    {
        self.mag_rows[var_1] = self mm_text( 14, 57 + var_1 * 18, 1, "default", ( 0.78, 0.8, 0.79 ), 0.7, "" );
        self.mag_shown[var_1] = "";
    }

    self.mag_fline = self mm_hud( 0, 178, var_0, 1, self.mag_gold, 0.5, 4 );
    self.mag_num = self mm_number( var_0 - 31, 188, "right" );
    self.mag_div = self mm_hud( var_0 - 26, 184, 1, 9, self.mag_gold, 0.9, 6 );
    self.mag_tot = self mm_number( var_0 - 21, 188, "left" );
    self.mag_help_nav = self mm_text( 12, 188, 0.72, "default", ( 0.86, 0.88, 0.87 ), 1, "[{+speed_throw}] / [{+attack}] Navigate" );
    self.mag_help_action = self mm_text( 12, 201, 0.72, "default", ( 0.86, 0.88, 0.87 ), 1, "[{+usereload}] Select   [{+stance}] / [{+melee}] Back" );
    self.mag_rowsshown = mm_maxrows();
    self mm_layout( 0 );
}

mm_number( var_0, var_1, var_2 )
{
    var_3 = self mm_basehud( var_0, var_1, ( 0.86, 0.88, 0.87 ), 1, 7 );
    var_3.alignx = var_2;
    var_3.aligny = "middle";
    var_3.font = "default";
    var_3.fontscale = 0.9;
    var_3 setvalue( 0 );
    return var_3;
}

mm_resize( var_0, var_1 )
{
    self.mag_rowsshown = var_0;
    var_2 = self.mag_w;
    var_3 = 48 + var_0 * 18 + 42;
    var_4 = 48 + var_0 * 18 + 4;
    var_5 = 0.14;

    if ( var_1 )
    {
        self.mag_bg scaleovertime( var_5, var_2, var_3 );
        self.mag_edge scaleovertime( var_5, 3, var_3 );
        self.mag_track scaleovertime( var_5, 2, var_0 * 18 );
    }
    else
    {
        self.mag_bg setshader( "white", var_2, var_3 );
        self.mag_edge setshader( "white", 3, var_3 );
        self.mag_track setshader( "white", 2, var_0 * 18 );
    }

    self.mag_fline.mmy = var_4;
    self.mag_num.mmy = var_4 + 10;
    self.mag_div.mmy = var_4 + 6;
    self.mag_tot.mmy = var_4 + 10;
    self.mag_help_nav.mmy = var_4 + 10;
    self.mag_help_action.mmy = var_4 + 23;
    var_6 = [];
    var_6[0] = self.mag_fline;
    var_6[1] = self.mag_num;
    var_6[2] = self.mag_div;
    var_6[3] = self.mag_tot;
    var_6[4] = self.mag_help_nav;
    var_6[5] = self.mag_help_action;

    for ( var_7 = 0; var_7 < var_6.size; var_7++ )
    {
        if ( var_1 )
            var_6[var_7] moveovertime( var_5 );

        var_6[var_7].y = 70 + var_6[var_7].mmy + self.mag_offy;
    }
}

mm_layout( var_0 )
{
    var_1 = 12;
    var_2 = "left";
    var_3 = -40;

    if ( self.mag_position == 1 )
    {
        var_1 = 195;
        var_3 = 0;
    }

    if ( self.mag_position == 2 )
    {
        var_1 = 378;
        var_3 = 40;
    }

    self.mag_base = var_1;
    self.mag_slide = var_3;

    for ( var_4 = 0; var_4 < self.mag_hud.size; var_4++ )
    {
        var_5 = self.mag_hud[var_4];
        var_5.horzalign = var_2;
        var_5.x = var_1 + var_5.mmx + self.mag_offx;
        var_5.y = 70 + var_5.mmy + self.mag_offy;

        if ( var_0 )
        {
            var_5.x += var_3;

            if ( var_3 == 0 )
                var_5.y -= 20;

            var_5 moveovertime( 0.25 );
            var_5.x = var_1 + var_5.mmx + self.mag_offx;
            var_5.y = 70 + var_5.mmy + self.mag_offy;
        }
    }
}

mm_visibility( var_0 )
{
    self.mag_open = var_0;
    self _meth_80F9( mm_flag( self, "freeze" ) );

    if ( var_0 )
    {
        self mm_layout( 1 );
        self.mag_bg setshader( "white", self.mag_w, 42 );
        self.mag_edge setshader( "white", 3, 42 );
    }
    else
        self thread mm_hud_free();

    for ( var_1 = 0; var_1 < self.mag_hud.size; var_1++ )
    {
        var_2 = self.mag_hud[var_1];
        var_2 fadeovertime( 0.15 );
        var_2.alpha = 0;

        if ( var_0 )
        {
            var_2.alpha = var_2.mmalpha;
            continue;
        }

        var_2 moveovertime( 0.15 );
        var_2.x += self.mag_slide;
    }

    if ( var_0 )
    {
        self.mag_rowsshown = 0;
        self mm_draw();
    }
}

mm_draw()
{
    var_0 = self.mag_page;

    if ( var_0 == "players" )
        self mm_players_list();

    var_1 = self.mag_labels[var_0];
    var_2 = var_1.size;
    self.mag_count = var_2;

    if ( self.mag_cursor >= var_2 )
        self.mag_cursor = 0;

    var_3 = 0;

    if ( var_2 > mm_maxrows() )
    {
        var_3 = self.mag_cursor - int( ( mm_maxrows() - 1 ) / 2 );

        if ( var_3 < 0 )
            var_3 = 0;

        if ( var_3 > var_2 - mm_maxrows() )
            var_3 = var_2 - mm_maxrows();
    }

    self.mag_scroll = var_3;
    var_4 = var_2;

    if ( var_4 > mm_maxrows() )
        var_4 = mm_maxrows();

    if ( var_4 < 1 )
        var_4 = 1;

    if ( var_4 != self.mag_rowsshown )
        self mm_resize( var_4, 1 );

    self mm_page_texts();

    for ( var_5 = 0; var_5 < mm_maxrows(); var_5++ )
    {
        var_6 = var_3 + var_5;
        var_7 = self.mag_rows[var_5];
        var_7 moveovertime( 0.1 );
        var_7 fadeovertime( 0.1 );
        var_7.x = self.mag_base + 14 + self.mag_offx;
        var_7.color = ( 0.74, 0.77, 0.76 );
        var_7.alpha = 0.7;
        var_7.glowalpha = 0;

        if ( var_6 == self.mag_cursor )
        {
            var_7.x = self.mag_base + 20 + self.mag_offx;
            var_7.color = ( 1, 1, 1 );
            var_7.alpha = 1;
            var_7.glowalpha = 0.45;
        }
    }

    var_8 = 48 + ( self.mag_cursor - var_3 ) * 18;
    self.mag_cursor_hud moveovertime( 0.08 );
    self.mag_cursor_hud.y = 70 + var_8 + self.mag_offy;
    self.mag_cursor_hud.alpha = 0.2;
    self.mag_notch moveovertime( 0.08 );
    self.mag_notch.y = 70 + var_8 + self.mag_offy;
    var_9 = "";

    if ( self.mag_cursor < var_1.size )
        var_9 = self.mag_states[var_0][self.mag_cursor];

    self.mag_indicator.alpha = 0;

    if ( var_9 != "" )
    {
        self.mag_indicator.y = 70 + var_8 + 5 + self.mag_offy;
        self.mag_indicator.color = ( 0.62, 0.66, 0.64 );
        self.mag_indicator.alpha = 0.35;

        if ( mm_flag( self, var_9 ) )
        {
            self.mag_indicator.color = self.mag_gold;
            self.mag_indicator.alpha = 1;
        }
    }

    var_10 = var_4 * 18;
    var_11 = var_10;
    var_12 = 48;

    if ( var_2 > mm_maxrows() )
    {
        var_11 = int( var_10 * mm_maxrows() / var_2 );

        if ( var_11 < 10 )
            var_11 = 10;

        var_12 += int( ( var_10 - var_11 ) * var_3 / ( var_2 - mm_maxrows() ) );
    }

    self.mag_thumb scaleovertime( 0.08, 2, var_11 );
    self.mag_thumb moveovertime( 0.08 );
    self.mag_thumb.y = 70 + var_12 + self.mag_offy;
    self.mag_num setvalue( self.mag_cursor + 1 );
    self.mag_tot setvalue( var_2 );
}

mm_accent()
{
    self.mag_edge.color = self.mag_gold;
    self.mag_top.color = self.mag_gold;
    self.mag_cursor_hud.color = self.mag_gold;
    self.mag_notch.color = self.mag_gold;
    self.mag_thumb.color = self.mag_gold;
    self.mag_fline.color = self.mag_gold;
    self.mag_div.color = self.mag_gold;
    self.mag_title.color = self.mag_gold;
    self.mag_logo.glowcolor = self.mag_gold;

    for ( var_0 = 0; var_0 < mm_maxrows(); var_0++ )
        self.mag_rows[var_0].glowcolor = self.mag_gold;

    if ( self.mag_indicator.alpha > 0.5 )
        self.mag_indicator.color = self.mag_gold;
}

mm_bindlabel( var_0 )
{
    if ( var_0 == 0 ) return "D-Pad Up";
    if ( var_0 == 1 ) return "D-Pad Down";
    if ( var_0 == 2 ) return "D-Pad Left";
    if ( var_0 == 3 ) return "D-Pad Right";
    if ( var_0 == 4 ) return "ActionSlot 1";
    if ( var_0 == 5 ) return "ActionSlot 2";
    if ( var_0 == 6 ) return "ActionSlot 3";
    if ( var_0 == 7 ) return "ActionSlot 4";
    if ( var_0 == 8 ) return "Melee";
    if ( var_0 == 9 ) return "LB / Frag";
    if ( var_0 == 10 ) return "Use";
    if ( var_0 == 11 ) return "Fire";
    if ( var_0 == 12 ) return "ADS";
    if ( var_0 == 13 ) return "Jump";
    if ( var_0 == 14 ) return "Crouch";
    if ( var_0 == 15 ) return "LB (smoke)";
    return "?";
}

mm_bindkey( var_0 )
{
    self endon( "disconnect" );
    var_1 = "mag_k" + var_0;

    for (;;)
    {
        self waittill( var_1 );
        self.mag_keys[var_1] = 1;
    }
}

mm_bindhooks()
{
    self endon( "disconnect" );
    self notifyonplayercommand( "mag_k0", "+dpad_up" );
    self notifyonplayercommand( "mag_k0", "+actionslot1" );
    self notifyonplayercommand( "mag_k0", "+actionslot 1" );
    self notifyonplayercommand( "mag_k1", "+dpad_down" );
    self notifyonplayercommand( "mag_k1", "+actionslot2" );
    self notifyonplayercommand( "mag_k1", "+actionslot 2" );
    self notifyonplayercommand( "mag_k2", "+dpad_left" );
    self notifyonplayercommand( "mag_k2", "+actionslot3" );
    self notifyonplayercommand( "mag_k2", "+actionslot 3" );
    self notifyonplayercommand( "mag_k3", "+dpad_right" );
    self notifyonplayercommand( "mag_k3", "+actionslot4" );
    self notifyonplayercommand( "mag_k3", "+actionslot 4" );
    self notifyonplayercommand( "mag_k8", "+melee" );
    self notifyonplayercommand( "mag_k9", "+frag" );
    self notifyonplayercommand( "mag_k10", "+usereload" );
    self notifyonplayercommand( "mag_k11", "+attack" );
    self notifyonplayercommand( "mag_k12", "+speed_throw" );
    self notifyonplayercommand( "mag_k13", "+jump" );
    self notifyonplayercommand( "mag_k14", "+crouch" );
    self notifyonplayercommand( "mag_k15", "+smoke" );

    for ( var_0 = 0; var_0 < 16; var_0++ )
        self thread mm_bindkey( var_0 );
}

mm_key( var_0 )
{
    if ( !isdefined( self.mag_bind[var_0] ) )
        return 0;

    var_1 = "mag_k" + self.mag_bind[var_0];

    if ( isdefined( self.mag_keys[var_1] ) && self.mag_keys[var_1] )
    {
        self.mag_keys[var_1] = 0;

        if ( var_0 == "up" && !isdefined( self.mag_dpadseen ) )
        {
            self.mag_dpadseen = 1;
            self iprintlnbold( "^2D-Pad navigation active" );
        }

        return 1;
    }

    return 0;
}

mm_btn_up()
{
    if ( self.mag_custombinds && self mm_key( "up" ) )
        return 1;

    if ( self.mag_bindmode == 1 )
        return self attackbuttonpressed();

    return self adsbuttonpressed();
}

mm_btn_down()
{
    if ( self.mag_custombinds && self mm_key( "down" ) )
        return 1;

    if ( self.mag_bindmode == 1 )
        return self adsbuttonpressed();

    return self attackbuttonpressed();
}

mm_btn_left()
{
    return self mm_key( "left" );
}

mm_btn_right()
{
    return self mm_key( "right" );
}

mm_btn_select()
{
    if ( self.mag_custombinds && self mm_key( "select" ) )
        return 1;

    if ( self.mag_bindmode == 2 )
        return self meleebuttonpressed();

    return self usebuttonpressed();
}

mm_btn_back()
{
    return self mm_key( "back" );
}

mm_adjust( var_0 )
{
    if ( !isdefined( self.mag_page ) || !isdefined( self.mag_cursor ) )
        return;

    var_1 = self.mag_page;
    var_2 = self.mag_cursor;

    if ( !isdefined( self.mag_actions[var_1] ) || !isdefined( self.mag_actions[var_1][var_2] ) )
        return;

    var_3 = self.mag_actions[var_1][var_2];
    var_4 = self.mag_args[var_1][var_2];

    if ( var_3 == "toggle" )
    {
        self mm_toggle( var_4 );
        return;
    }

    if ( var_3 == "position" || var_3 == "theme" || var_3 == "bindset" )
    {
        var_5 = var_4 + var_0;

        if ( var_3 == "position" )
        {
            if ( var_5 < 0 ) var_5 = 2;
            if ( var_5 > 2 ) var_5 = 0;
            self.mag_position = var_5;
            self mm_layout( 1 );
        }
        else if ( var_3 == "theme" )
        {
            if ( var_5 < 0 ) var_5 = 5;
            if ( var_5 > 5 ) var_5 = 0;
            self.mag_theme = var_5;
            self.mag_gold = mm_themecolor( var_5 );
            self mm_accent();
        }
        else
        {
            if ( var_5 < 0 ) var_5 = 2;
            if ( var_5 > 2 ) var_5 = 0;
            self.mag_bindmode = var_5;
        }

        return;
    }

    if ( var_3 == "posx" || var_3 == "posy" || var_3 == "bindcycle" )
    {
        var_5 = int( var_4 ) + var_0;

        if ( var_3 == "posx" ) self.mag_offx += var_0;
        if ( var_3 == "posy" ) self.mag_offy += var_0;

        self mm_layout( 0 );
        return;
    }

}

// Unlock ALL Director's Cut quest items across all five maps.
//
// The old version only set dcq <current map>, dc_available and item_1..4. It
// missed the master gate ("cp","dc") that EVERY talisman/EE interaction reads,
// stopped at item_4 (there are five talismans), and never granted soul keys,
// songs or quest merits. All keys/values below were recovered from
// directors_cut.gsc and the coop stat defaults. ranked data persists at
// match end â€” finish the game to save.
mm_mapquest()
{
    // 1) MASTER GATE. Without this no quest item can be collected/interacted.
    self setrankedplayerdata( "cp", "dc", 1 );
    // 2) "soul jar already opened" flag (1 = DC started, correct for unlocked).
    self setrankedplayerdata( "cp", "dc_available", 1 );

    // 3) DCQ completion flag for every map (exact map-name sub-keys).
    self setrankedplayerdata( "cp", "dcq", "cp_zmb", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_rave", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_disco", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_town", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_final", 1 );

    // 4) Five DC talismans (one per map). item_1..4 also gate the final boss.
    for ( var_0 = 1; var_0 <= 5; var_0++ )
        self setrankedplayerdata( "cp", "haveItems", "item_" + var_0, 1 );

    // 5) Soul keys (five + aggregate).
    self mm_givesoulkeys();

    // 6) Hidden songs (eleven + aggregate).
    for ( var_1 = 1; var_1 <= 11; var_1++ )
        self setrankedplayerdata( "cp", "hasSongsUnlocked", "song_" + var_1, 1 );

    self setrankedplayerdata( "cp", "hasSongsUnlocked", "any_song", 1 );

    // 7) Shaolin (dlc2) song quest -> complete.
    self setrankedplayerdata( "cp", "coopCareerStats", "dlc2_quest", 7 );

    // 8) Quest merits (talisman possession, DCQ completion, DC camo).
    self mm_mapquestmerits();

    self iprintlnbold( "^2Quest items ^7: ALL maps unlocked" );
    self iprintln( "^3Finish the match ^7to save quest stats" );
}

// Quest merits shared by the all-maps and per-map options.
mm_mapquestmerits()
{
    self setrankedplayerdata( "cp", "meritState", "mt_tali_1", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_tali_2", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_tali_3", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_tali_4", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_tali_5", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_dc_1", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_dc_2", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_dc_3", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_dc_4", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_dc_5", 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_dc_camo", 1 );
}

// Unlock the quest items for ONE map. `arg` is the map id (cp_zmb, ...).
// Each map has its own talisman, soul key, DCQ flag, DCQ song and merits.
mm_mapquestmap( mapId )
{
    var_item = 1;   // item_N / soul_key_N / mt_tali_N / mt_dc_N
    var_song = 7;   // DCQ reward song (song_7..song_11)
    var_main = 1;   // main-quest song for the map

    if ( mapId == "cp_rave" )
    {
        var_item = 2; var_song = 8; var_main = 3;
    }
    else if ( mapId == "cp_disco" )
    {
        var_item = 3; var_song = 9; var_main = 4;
    }
    else if ( mapId == "cp_town" )
    {
        var_item = 4; var_song = 10; var_main = 5;
    }
    else if ( mapId == "cp_final" )
    {
        var_item = 5; var_song = 11; var_main = 6;
    }

    // Master gate + soul-jar flag are required before any item interacts.
    self setrankedplayerdata( "cp", "dc", 1 );
    self setrankedplayerdata( "cp", "dc_available", 1 );

    self setrankedplayerdata( "cp", "dcq", mapId, 1 );
    self setrankedplayerdata( "cp", "haveItems", "item_" + var_item, 1 );
    self setrankedplayerdata( "cp", "haveSoulKeys", "soul_key_" + var_item, 1 );
    self setrankedplayerdata( "cp", "haveSoulKeys", "any_soul_key", 1 );
    self setrankedplayerdata( "cp", "hasSongsUnlocked", "song_" + var_main, 1 );
    self setrankedplayerdata( "cp", "hasSongsUnlocked", "song_" + var_song, 1 );
    self setrankedplayerdata( "cp", "hasSongsUnlocked", "any_song", 1 );

    self setrankedplayerdata( "cp", "meritState", "mt_tali_" + var_item, 1 );
    self setrankedplayerdata( "cp", "meritState", "mt_dc_" + var_item, 1 );

    if ( mapId == "cp_disco" )
        self setrankedplayerdata( "cp", "coopCareerStats", "dlc2_quest", 7 );

    if ( mapId == "cp_final" )
        self setrankedplayerdata( "cp", "meritState", "mt_dc_camo", 1 );

    self iprintlnbold( "^2Quest items ^7: " + mm_mapname( mapId ) );
    self iprintln( "^3Finish the match ^7to save quest stats" );
}

// Mark every pickup-able Easter Egg piece as collected. The game tracks these
// as bits in the "zombie_quest_piece" omnvar plus "quest_piece_N" client match
// data (2679.gsc:_id_F560). Each map uses a subset of IDs 1..20 â€” setting all
// of them works on every map. These are per-match, not persisted like talismans.
mm_questpieces()
{
    for ( var_i = 1; var_i <= 24; var_i++ )
    {
        _func_01C1( "zombie_quest_piece", var_i, 1 );
        setclientmatchdata( "questPieces", "quest_piece_" + var_i, 1 );
    }

    // Completed-quest marks used by the map quest UIs.
    for ( var_i = 1; var_i <= 8; var_i++ )
        _func_01C1( "zm_completed_quest_marks", var_i, 1 );

    self iprintlnbold( "^2Quest pieces ^7: all collected" );
}

// Grant a real player power the safe way. The game stores each power's set
// handler in level._id_D786[power] as a function pointer and its weapon in
// level.powers[power]._id_13CE0. Calling through the function pointer is safe
// (no cross-script reference) and mirrors the game's own givepower.
mm_givepower( powerName )
{
    if ( !isdefined( level._id_D786 ) || !isdefined( level._id_D786[powerName] ) )
        return;

    // Only call the game's set handler. Do NOT give the power's raw weapon
    // (level.powers[power]._id_13CE0): for shuriken/relic powers that's a
    // projectile or special item with no idle animation, and giveweapon()
    // crashes the game with "no idle animation". The set handler grants the
    // usable power + HUD on its own.
    self [[ level._id_D786[powerName] ]]( powerName );
}

// Shaolin (cp_disco) abilities. ONLY safe operations are used here: natives,
// field writes and level function pointers. Cross-script calls
// (scripts\...::func) were removed — they create script references that the
// VM cannot resolve when this same gscbin is injected on other maps, which
// black-screens the game. Each ability is guarded so it's a no-op off Shaolin.
mm_shaolin( mode )
{
    self endon( "disconnect" );
    self endon( "death" );
    level endon( "game_ended" );

    if ( level.mag_map != "cp_disco" )
        return;

    if ( mode == "katana" )
    {
        self mm_giveweapon( "iw7_katana_zm_pap2" );
        self iprintlnbold( "^2Katana ^7: Windforce (PaP2)" );
        return;
    }

    if ( mode == "earth" )
    {
        // Earth Shatter equivalent: AoE damage + FX around the player,
        // using natives only (no cross-script call).
        self radiusdamage( self.origin, 300, 500, 400, self, "MOD_UNKNOWN", "iw7_katana_zm_pap1" );
        earthquake( 0.4, 1, self.origin, 400 );
        self iprintlnbold( "^2Katana ^7: Earth Shatter" );
        return;
    }

    if ( mode == "enterkf" || mode == "dsuper" || mode == "csuper" || mode == "ssuper" || mode == "tsuper" )
    {
        // Grant the Kung Fu fists + gourd + all four styles' shuriken/chi
        // powers via the safe set-function table. No cross-script calls.
        self mm_giveweapon( "iw7_fists_zm_dragon" );
        self.has_gourd = 1;
        self setclientomnvar( "zm_hud_inventory_1", 4 );
        self mm_givepower( "power_shuriken_dragon" );
        self mm_givepower( "power_shuriken_tiger" );
        self mm_givepower( "power_shuriken_snake" );
        self mm_givepower( "power_shuriken_crane" );
        self mm_givepower( "power_holdHere" );
        self mm_givepower( "power_wipeAway" );
        self iprintlnbold( "^2Kung Fu ^7: all Chi powers granted" );
        return;
    }

    if ( mode == "hold" || mode == "wipe" )
    {
        // Chi push alternative: launch nearby zombies away with velocity.
        var_zs = self mm_zombies();

        for ( var_i = 0; var_i < var_zs.size; var_i++ )
        {
            if ( isdefined( var_zs[var_i] ) && distance( var_zs[var_i].origin, self.origin ) < 400 )
                var_zs[var_i] _meth_8366( ( var_zs[var_i].origin - self.origin ) * 6 + ( 0, 0, 200 ) );
        }

        return;
    }

    if ( mode == "gourd" )
    {
        self.has_gourd = 1;
        self iprintlnbold( "^2Chi gourd ^7: given" );
        return;
    }

    // Throw three homing shuriken at zombies in view (magicbullet native,
    // 0x133 — no cross-script call). Falls back to a spread if none in view.
    if ( mode == "shuriken" )
    {
        var_origin = self.origin;
        var_angles = self getplayerangles();
        var_targets = [];

        var_zs = self mm_zombies();

        for ( var_i = 0; var_i < var_zs.size; var_i++ )
        {
            if ( isdefined( var_zs[var_i] ) && distance( var_zs[var_i].origin, var_origin ) < 1200 )
                var_targets[var_targets.size] = var_zs[var_i];
        }

        if ( var_targets.size == 0 )
        {
            var_fwd = anglestoforward( var_angles );

            for ( var_i = -1; var_i <= 1; var_i++ )
            {
                var_end = var_origin + anglestoforward( var_angles + ( var_i * 4, 0, 0 ) ) * 600;
                magicbullet( "iw7_shuriken_dragon_proj", var_origin, var_end, self );
            }
        }
        else
        {
            var_thrown = 0;

            for ( var_i = 0; var_i < var_targets.size && var_thrown < 3; var_i++ )
            {
                magicbullet( "iw7_shuriken_dragon_proj", var_origin, var_targets[var_i] gettagorigin( "j_mainroot" ), self );
                var_thrown++;
            }
        }

        self iprintlnbold( "^2Shuriken ^7: thrown" );
        return;
    }

    if ( mode == "ratking" )
    {
        // Use the shared boss-spawn function pointer if available (safe).
        if ( isdefined( level.boss_spawn_func ) )
        {
            level thread [[ level.boss_spawn_func ]]();
            self iprintlnbold( "^1Boss ^7: spawned" );
        }
        else
            self iprintlnbold( "^1Boss ^7: not available" );
        return;
    }

    // Grant a real power via the game's set-function table. The handlers live
    // in level._id_D786[power_name] (a function pointer) — calling through it
    // is safe (no cross-script reference) and is exactly what the game's own
    // givepower does. This actually grants the ability to the player.
    if ( mode == "eye" )
    {
        self mm_givepower( "power_rat_king_eye" );
        self setclientomnvar( "zm_special_item", 5 );
        self iprintlnbold( "^2Rat King Eye ^7: granted" );
        return;
    }

    if ( mode == "heart" )
    {
        self mm_givepower( "power_heart" );
        self setclientomnvar( "zm_special_item", 1 );
        self iprintlnbold( "^2Rat Heart ^7: granted" );
        return;
    }

    if ( mode == "fever" )
    {
        // Disco Fever via level notify (safe, no cross-script flag_set).
        level notify( "fever_started" );
        self iprintlnbold( "^2Disco Fever ^7: triggered" );
        return;
    }

    if ( mode == "skip" )
    {
        level notify( "skip_song" );
        self iprintlnbold( "^2DJ ^7: song skipped" );
        return;
    }

    if ( mode == "zap" )
    {
        if ( isdefined( level.special_zap_start_func ) )
            self [[ level.special_zap_start_func ]]();
        return;
    }
}

mm_controls()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );

    for (;;)
    {
        if ( self fragbuttonpressed() && self usebuttonpressed() )
        {
            if ( self.mag_open )
            {
                self mm_visibility( 0 );
            }
            else
            {
                self mm_open();
                self.mag_openat = gettime();
            }

            wait 0.25;

            while ( self fragbuttonpressed() || self usebuttonpressed() )
                wait 0.05;

            self.mag_backcmd = 0;
            self.mag_meleecmd = 0;
            self.mag_keys["mag_k8"] = 0;
            self.mag_keys["mag_k9"] = 0;
            self.mag_keys["mag_k10"] = 0;
        }

        if ( !self.mag_open )
        {
            self.mag_backcmd = 0;
            self.mag_meleecmd = 0;
        }

        if ( self.mag_open )
        {
            var_back = self.mag_backcmd || self.mag_meleecmd || self mm_btn_back();

            if ( var_back && gettime() - self.mag_openat > 400 )
            {
                self.mag_backcmd = 0;
                self mm_back();
                wait 0.2;
                self.mag_meleecmd = 0;
                self.mag_backcmd = 0;
            }
            else if ( self mm_btn_up() )
            {
                self.mag_cursor--;

                if ( self.mag_cursor < 0 )
                    self.mag_cursor = self.mag_count - 1;

                self mm_draw();
                wait 0.16;
            }
            else if ( self mm_btn_down() )
            {
                self.mag_cursor++;

                if ( self.mag_cursor >= self.mag_count )
                    self.mag_cursor = 0;

                self mm_draw();
                wait 0.16;
            }
            else if ( self mm_btn_left() )
            {
                self mm_adjust( -1 );
                self mm_draw();
                wait 0.16;
            }
            else if ( self mm_btn_right() )
            {
                self mm_adjust( 1 );
                self mm_draw();
                wait 0.16;
            }
            else if ( self mm_btn_select() )
            {
                self mm_select();

                if ( self.mag_open )
                    self mm_draw();

                wait 0.2;

                while ( self mm_btn_select() )
                    wait 0.05;
            }
        }

        wait 0.05;
    }
}

mm_back()
{
    var_0 = self.mag_page;

    if ( var_0 == "master" )
    {
        self mm_visibility( 0 );
        return;
    }

    var_1 = self.mag_parents[var_0];
    var_2 = self.mag_labels[var_1];
    self.mag_cursor = 0;

    for ( var_3 = 0; var_3 < var_2.size; var_3++ )
    {
        if ( self.mag_actions[var_1][var_3] == "sub" && self.mag_args[var_1][var_3] == var_0 || var_0 == "variant_bases" && self.mag_actions[var_1][var_3] == "variant_cat" && self.mag_args[var_1][var_3] == self.mag_variantcat || var_0 == "variant_list" && self.mag_actions[var_1][var_3] == "variant_family" && self.mag_args[var_1][var_3] == self.mag_variantfamily )
            self.mag_cursor = var_3;
    }

    if ( var_0 == "player_opts" && isdefined( self.mag_target ) )
        self.mag_cursor = self.mag_target;

    self.mag_page = var_1;
    self mm_draw();
}

// Action dispatcher. Every menu option has an `action` string + an `arg` set
// in mm_buildmenus(); this function maps that pair to the actual behaviour.
// Navigation actions (sub/close/toggle) are handled first, then each feature.
mm_select()
{
    page = self.mag_page;
    cursor = self.mag_cursor;

    if ( cursor >= self.mag_labels[page].size )
        return;

    action = self.mag_actions[page][cursor];
    arg = self.mag_args[page][cursor];
    self.mag_cursor_hud.alpha = 0.7;
    self.mag_cursor_hud fadeovertime( 0.35 );
    self.mag_cursor_hud.alpha = 0.25;

    // -- Navigation & weapon variants --------------------------------------
    if ( action == "variant_cat" )
    {
        self mm_variantcategory( arg );
        return;
    }

    if ( action == "variant_family" )
    {
        self mm_variantfamily( arg );
        return;
    }

    if ( action == "sub" )
    {
        self.mag_page = arg;
        self.mag_cursor = 0;
        return;
    }

    if ( action == "close" )
    {
        self mm_visibility( 0 );
        return;
    }

    // -- Toggles ------------------------------------------------------------
    if ( action == "toggle" )
    {
        self mm_toggle( arg );
        return;
    }

    // -- Menu appearance (theme, position, binds) ---------------------------
    if ( action == "theme" )
    {
        self.mag_theme = arg;
        self.mag_gold = mm_themecolor( arg );
        self mm_accent();
        return;
    }

    if ( action == "position" )
    {
        self.mag_position = arg;
        self mm_layout( 1 );
        return;
    }

    if ( action == "posx" )
    {
        self.mag_offx += arg;
        self mm_layout( 0 );
        self iprintln( "^2Menu X ^7: " + self.mag_offx + "  offset  Y: " + self.mag_offy );
        return;
    }

    if ( action == "posy" )
    {
        self.mag_offy += arg;
        self mm_layout( 0 );
        self iprintln( "^2Menu Y ^7: " + self.mag_offy + "  offset  X: " + self.mag_offx );
        return;
    }

    if ( action == "posshow" )
    {
        self iprintlnbold( "^2Menu offset ^7: X " + self.mag_offx + "   Y " + self.mag_offy );
        return;
    }

    if ( action == "posreset" )
    {
        self.mag_offx = 0;
        self.mag_offy = 0;
        self mm_layout( 0 );
        self iprintlnbold( "^2Menu position ^7: offset reset" );
        return;
    }

    if ( action == "bindset" )
    {
        self.mag_bindmode = arg;
        self.mag_custombinds = 0;
        self iprintlnbold( "^2Menu binds ^7: preset " + arg );
        return;
    }

    if ( action == "custombinds" )
    {
        self.mag_custombinds = !self.mag_custombinds;
        var_5 = "OFF";
        if ( self.mag_custombinds )
            var_5 = "ON";
        self iprintlnbold( "^2Custom binds ^7: " + var_5 );
        return;
    }

    if ( action == "bindcycle" )
    {
        if ( !isdefined( self.mag_bind[arg] ) )
            return;

        var_6 = self.mag_bind[arg] + 1;

        if ( var_6 > 15 )
            var_6 = 0;

        self.mag_bind[arg] = var_6;
        self.mag_custombinds = 1;
        self iprintlnbold( "^2" + arg + " ^7: " + mm_bindlabel( var_6 ) );
        return;
    }

    // -- Map mods & chat messages -------------------------------------------
    if ( action == "adv" )
    {
        self mm_advanced( arg );
        return;
    }

    if ( action == "mapquest" )
    {
        self mm_mapquest();
        return;
    }

    if ( action == "questmap" )
    {
        self mm_mapquestmap( arg );
        return;
    }

    if ( action == "questpieces" )
    {
        self mm_questpieces();
        return;
    }

    if ( action == "shaolin" )
    {
        self mm_shaolin( arg );
        return;
    }

    if ( action == "mapinfo" )
    {
        self iprintlnbold( "^2Map ^7: " + mm_mapname( level.mag_map ) + " ^7(" + level.mag_map + ")" );
        return;
    }

    if ( action == "message" )
    {
        self thread mm_message( arg );
        return;
    }

    // -- Single-player targets & all-player commands ------------------------
    if ( action == "target" )
    {
        self.mag_target = arg;
        self.mag_page = "player_opts";
        self.mag_cursor = 0;
        return;
    }

    if ( isdefined( self.mag_target ) && action == "p_flag" )
    {
        self mm_player_action( action, arg );
        return;
    }

    if ( action == "p_tome" || action == "p_goto" || action == "p_space" || action == "p_freeze" || action == "p_launch" || action == "p_heal" || action == "p_takeweap" || action == "p_kill" || action == "p_kick" || action == "p_access" )
    {
        self mm_player_action( action, arg );
        return;
    }

    // -- Lobby / host control -----------------------------------------------
    if ( action == "all" )
    {
        self mm_all( arg );
        return;
    }

    if ( action == "ranked" )
    {
        self mm_ranked();
        return;
    }

    if ( action == "lobby" )
    {
        self mm_lobby( arg );
        return;
    }

    if ( action == "allaccess" )
    {
        self mm_allaccess( arg );
        return;
    }

    if ( action == "kickall" )
    {
        self mm_kickall();
        return;
    }

    // -- Zombie perks -------------------------------------------------------
    if ( action == "zm_allperks" )
    {
        self thread mm_allperks();
        return;
    }

    if ( action == "zm_perk" )
    {
        self thread mm_terminalperk( arg );
        return;
    }

    // -- Points -------------------------------------------------------------
    if ( action == "money_add" )
    {
        self mm_money_set( self mm_money() + arg );
        return;
    }

    if ( action == "money_set" )
    {
        self mm_money_set( arg );
        return;
    }

    if ( action == "money_show" )
    {
        self iprintlnbold( "Points : ^3" + self mm_money() );
        return;
    }

    if ( action == "money_all" )
    {
        for ( var_4 = 0; var_4 < level.players.size; var_4++ )
            level.players[var_4] mm_money_set( level.players[var_4] mm_money() + arg );

        self iprintlnbold( "^3+" + arg + " ^7points for everyone" );
        return;
    }

    // -- Zombie control & power-ups -----------------------------------------
    if ( action == "bonus" )
    {
        self thread mm_bonus( arg );
        return;
    }

    if ( action == "z_kill" )
    {
        self mm_zkill();
        return;
    }

    if ( action == "z_freeze" )
    {
        self mm_zfreeze();
        return;
    }

    if ( action == "z_spawns" )
    {
        self mm_zspawns();
        return;
    }

    if ( action == "z_tome" )
    {
        self mm_zteleport( 0 );
        return;
    }

    if ( action == "z_front" )
    {
        self mm_zteleport( 1 );
        return;
    }

    if ( action == "round_add" )
    {
        if ( isdefined( level.wave_num ) )
            self mm_setround( level.wave_num + arg );

        return;
    }

    if ( action == "round_set" )
    {
        self mm_setround( arg );
        return;
    }

    if ( action == "z_doors" )
    {
        self thread mm_opendoors();
        return;
    }

    if ( action == "z_power" )
    {
        self thread mm_power();
        return;
    }

    if ( action == "z_count" )
    {
        self iprintlnbold( "Zombies alive : ^1" + mm_zombies().size );
        return;
    }

    if ( action == "z_weak" )
    {
        var_5 = mm_zombies();

        for ( var_4 = 0; var_4 < var_5.size; var_4++ )
            var_5[var_4].health = 1;

        self iprintlnbold( "^1" + var_5.size + " ^7zombies at 1 HP" );
        return;
    }

    // -- Account progression & unlocks --------------------------------------
    if ( action == "rankset" || action == "prestigeset" || action == "levelset" )
    {
        self mm_account( action, arg );
        return;
    }

    if ( action == "unlockall" )
    {
        self thread mm_unlockall();
        return;
    }

    if ( action == "unlockallweapons" )
    {
        self thread mm_unlockallweapons();
        return;
    }

    if ( action == "maxweapons" )
    {
        self thread mm_maxweapons();
        return;
    }

    if ( action == "soulkeys" )
    {
        self mm_givesoulkeys();
        return;
    }

    if ( action == "takeallperks" )
    {
        self mm_takeallperks();
        return;
    }

    if ( action == "carpenter" )
    {
        if ( isdefined( level.rebuild_all_windows_func ) )
            level thread [[ level.rebuild_all_windows_func ]]( self );
        else
            self iprintlnbold( "^1Carpenter not available on this map" );
        return;
    }

    // -- Weapons (PaP, give/take, drops) ------------------------------------
    if ( action == "freepap" )
    {
        if ( isdefined( level.upgrade_weapons_func ) )
            level thread [[ level.upgrade_weapons_func ]]();
        else
            self iprintlnbold( "^1Pack-a-Punch not available on this map" );
        return;
    }

    if ( action == "openpap" )
    {
        if ( isdefined( level.interactions ) && isdefined( level.interactions["weapon_upgrade"] ) && isdefined( level.interactions["weapon_upgrade"].init_func ) )
            level thread [[ level.interactions["weapon_upgrade"].init_func ]]();
        else
            self iprintlnbold( "^1Pack-a-Punch room not available on this map" );
        return;
    }

    if ( action == "drop" )
    {
        if ( isdefined( level.drop_max_ammo_func ) )
            level thread [[ level.drop_max_ammo_func ]]( self.origin, self, arg );
        else
            self iprintlnbold( "^1Power-up drops not available on this map" );
        return;
    }

    // -- Teleports ----------------------------------------------------------
    if ( action == "maptp" )
    {
        var_idx = int( arg );
        if ( isdefined( level.mag_tp_points[level.mag_map][var_idx] ) )
        {
            self setorigin( level.mag_tp_points[level.mag_map][var_idx] );
            self setplayerangles( ( 0, level.mag_tp_angles[level.mag_map][var_idx], 0 ) );
            self iprintln( "^2Teleported: ^7" + level.mag_tp_names[level.mag_map][var_idx] );
        }
        return;
    }

    // -- Aimbot & trophies --------------------------------------------------
    if ( action == "aimtag" )
    {
        self mm_aimtag_set( arg );
        return;
    }

    if ( action == "trophies" )
    {
        self thread mm_trophies( arg );
        return;
    }

    // -- Host / match control -----------------------------------------------
    if ( action == "forcehost" )
    {
        self mm_forcehost();
        return;
    }

    if ( action == "unlimited" )
    {
        self mm_unlimited();
        return;
    }

    if ( action == "endgame" )
    {
        self mm_endgame();
        return;
    }

    if ( action == "restart" )
    {
        self iprintlnbold( "^3Fast Restart..." );
        map_restart( 0 );
        return;
    }

    // -- Bots ---------------------------------------------------------------
    if ( action == "bots_add" )
    {
        self mm_bots_add( arg );
        return;
    }

    if ( action == "bots_kick" )
    {
        self mm_bots_kick();
        return;
    }

    if ( action == "bots_do" )
    {
        self mm_bots_do( arg );
        return;
    }

    // -- Vitals, position & reset -------------------------------------------
    if ( action == "heal" )
        self.health = self.maxhealth;

    if ( action == "health" )
    {
        self.maxhealth = arg;
        self.health = arg;
    }

    if ( action == "save" )
        self mm_savepos();

    if ( action == "load" )
        self mm_loadpos();

    if ( action == "tospawn" )
        self setorigin( self.mag_spawnorigin );

    if ( action == "forward" )
        self setorigin( self.origin + anglestoforward( self getplayerangles() ) * arg );

    if ( action == "up" )
        self setorigin( self.origin + ( 0, 0, arg ) );

    if ( action == "reset" )
        self mm_reset();

    if ( action == "suicide" )
    {
        self mm_visibility( 0 );
        self.mag_flags["god"] = 0;
        self suicide();
    }

    // -- Weapon management --------------------------------------------------
    if ( action == "give" )
        self mm_giveweapon( arg );

    if ( action == "takeweapon" )
    {
        var_6 = self getcurrentweapon();

        if ( var_6 != "none" && var_6 != "" )
            self _meth_83B8( var_6 );
    }

    if ( action == "takeall" )
        self takeallweapons();

    if ( action == "refill" )
        self mm_refill();

    if ( action == "maxstock" )
    {
        var_6 = self getcurrentweapon();

        if ( var_6 != "none" && var_6 != "" )
        {
            self setweaponammostock( var_6, 999 );
            self givemaxammo( var_6 );
        }
    }

    // Fill the current wonder weapon to full charge (clip + stock). Engine
    // natives verified: weaponclipsize(0x23D), weaponmaxammo(0x248).
    if ( action == "chargeww" )
    {
        var_6 = self getcurrentweapon();

        if ( var_6 != "none" && var_6 != "" )
        {
            self setweaponammoclip( var_6, weaponclipsize( var_6 ) );
            self setweaponammostock( var_6, weaponmaxammo( var_6 ) );
            self givemaxammo( var_6 );
            self iprintlnbold( "^2Wonder Weapon ^7: fully charged" );
        }
    }

    if ( action == "weapname" )
        self iprintlnbold( "^3" + self getcurrentweapon() );

    // FOV via GSC dvar. The SPRX lock will re-apply the configured FOV, but
    // the option is kept because the user wants it in the menu (harmless).
    if ( action == "fovset" )
    {
        self.mag_flags["fov"] = arg != 65;
        self setclientdvar( "cg_fov", arg );
    }

    // -- Movement speed, FOV & fun ------------------------------------------
    if ( action == "speedset" )
    {
        self.mag_speedscale = arg;
        self.mag_flags["speed"] = 0;
        self setmovespeedscale( self mm_speed() );
    }

    if ( action == "launch" )
    {
        self thread mm_push( 0, 0, arg, 1 );
        return;
    }

    if ( action == "dash" )
    {
        var_7 = anglestoforward( self getplayerangles() );
        self thread mm_push( var_7[0] * arg, var_7[1] * arg, 250, 0 );
        return;
    }

    if ( action == "spin" )
    {
        var_8 = self getplayerangles();
        self setplayerangles( ( var_8[0], var_8[1] + arg, var_8[2] ) );
    }

    if ( action == "space" )
        self mm_space();
}

mm_savepos()
{
    self.mag_savedorigin = self.origin;
    self.mag_savedangles = self getplayerangles();
    self.mag_saved = 1;
    self iprintlnbold( "^2Location Saved" );
}

mm_loadpos()
{
    if ( !self.mag_saved )
    {
        self iprintlnbold( "^1Save a location first" );
        return;
    }

    self setorigin( self.mag_savedorigin );
    self setplayerangles( self.mag_savedangles );
}

mm_space()
{
    self setorigin( self.origin + ( 0, 0, 9000 ) );
    self _meth_8366( ( 0, 0, 2500 ) );
}

mm_name( var_0 )
{
    if ( isdefined( var_0.name ) )
        return var_0.name;

    return "Player " + var_0 getentitynumber();
}

mm_players_list()
{
    self.mag_labels["players"] = [];
    self.mag_actions["players"] = [];
    self.mag_args["players"] = [];
    self.mag_states["players"] = [];

    for ( var_0 = 0; var_0 < level.players.size; var_0++ )
    {
        var_1 = level.players[var_0];
        var_2 = mm_name( var_1 );

        if ( isdefined( var_1.mag_access ) && var_1.mag_access > 0 )
            var_2 = var_2 + "  [" + mm_accessname( var_1.mag_access ) + "]";

        self mm_addoption( "players", var_2, "target", var_0, "" );
    }
}

mm_player_action( target, action )
{
    if ( !isdefined( self.mag_target ) || self.mag_target >= level.players.size )
    {
        self iprintlnbold( "^1Player left" );
        return;
    }

    var_2 = level.players[self.mag_target];

    if ( !isdefined( var_2.mag_flags ) )
        var_2.mag_flags = [];

    var_3 = mm_name( var_2 );
    var_4 = isalive( var_2 );

    if ( target == "p_access" )
    {
        if ( var_2 == level.mag_host )
        {
            self iprintlnbold( "^1The host keeps the menu" );
            return;
        }

        var_2 mm_setaccess( action );
        self iprintlnbold( var_3 + " ^7: ^2" + mm_accessname( action ) );
        return;
    }

    if ( target == "p_kick" )
    {
        if ( var_2 == self || var_2 == level.mag_host )
        {
            self iprintlnbold( "^1You can't kick yourself / the host" );
            return;
        }

        self iprintlnbold( "^1Kicked ^7" + var_3 );
        kick( var_2 getentitynumber() );
        self.mag_target = undefined;
        self.mag_page = "players";
        self.mag_cursor = 0;
        return;
    }

    if ( !var_4 )
    {
        self iprintlnbold( "^1" + var_3 + " is dead" );
        return;
    }

    if ( target == "p_tome" )
        var_2 setorigin( self.origin + anglestoforward( self getplayerangles() ) * 80 );

    if ( target == "p_goto" )
        self setorigin( var_2.origin );

    if ( target == "p_space" )
        var_2 mm_space();

    if ( target == "p_launch" )
    {
        var_5 = var_2 getvelocity();
        var_2 _meth_8366( ( var_5[0], var_5[1], 1500 ) );
    }

    if ( target == "p_heal" )
        var_2.health = var_2.maxhealth;

    if ( target == "p_takeweap" )
        var_2 takeallweapons();

    if ( target == "p_kill" && var_2 != self )
    {
        var_2.mag_flags["god"] = 0;
        var_2 suicide();
    }

    if ( target == "p_freeze" )
    {
        var_2.mag_flags["freeze"] = !mm_flag( var_2, "freeze" );
        var_2 _meth_80F9( var_2.mag_flags["freeze"] );

        if ( var_2.mag_flags["freeze"] )
            self iprintlnbold( "^2Frozen : ^7" + var_3 );
        else
            self iprintlnbold( "^1Unfrozen : ^7" + var_3 );
    }

    if ( target == "p_flag" )
    {
        var_6 = !mm_flag( var_2, action );
        var_2.mag_flags[action] = var_6;

        if ( action == "inv" )
        {
            if ( var_6 )
                var_2 hide();
            else
                var_2 show();
        }

        if ( var_6 )
            self iprintlnbold( "^2ON ^7: " + var_3 );
        else
            self iprintlnbold( "^1OFF ^7: " + var_3 );
    }
}

mm_setaccess( var_0 )
{
    self.mag_access = var_0;
    self.mag_built = 0;

    if ( var_0 <= 0 )
    {
        if ( self.mag_open )
            self mm_visibility( 0 );

        self mm_cards_kill();
        self iprintlnbold( "^1MAG Menu IW Zombies removed" );
        return;
    }

    if ( self.mag_open )
    {
        self.mag_page = "master";
        self.mag_cursor = 0;
        self mm_buildmenus();
        self.mag_built = 1;
        self mm_draw();
    }

    self iprintlnbold( "^1MAG Menu IW Zombies ^7: ^2" + mm_accessname( var_0 ) + " ^7| [{+frag}] + [{+usereload}]" );
}

mm_allaccess( var_0 )
{
    var_1 = 0;

    for ( var_2 = 0; var_2 < level.players.size; var_2++ )
    {
        var_3 = level.players[var_2];

        if ( var_3 == level.mag_host || var_3 == self )
            continue;

        if ( var_0 > 0 && var_3.mag_access >= var_0 )
            continue;

        var_3 mm_setaccess( var_0 );
        var_1++;
    }

    self iprintlnbold( "^2Done ^7(" + var_1 + " players)" );
}

mm_isbot( var_0 )
{
    return isdefined( var_0 ) && isplayer( var_0 ) && isbot( var_0 );
}

mm_bots_add( var_0 )
{
    if ( self != level.mag_host )
        return;

    if ( !isdefined( level.bot_funcs ) || !isdefined( level.bot_funcs["bots_spawn"] ) )
    {
        self iprintlnbold( "^1Bots not available in this mode" );
        return;
    }

    if ( isdefined( level.mag_botbusy ) && level.mag_botbusy )
    {
        self iprintlnbold( "^3Bots are already being added" );
        return;
    }

    var_1 = getmaxclients() - level.players.size;

    if ( var_1 <= 0 )
    {
        self iprintlnbold( "^3Lobby is full" );
        return;
    }

    if ( var_0 > var_1 )
        var_0 = var_1;

    level.mag_botbusy = 1;
    level notify( "bot_connect_monitor" );
    self iprintlnbold( "^2Adding ^7" + var_0 + " ^2bot(s)..." );
    level thread mm_bots_spawn( var_0, self );
}

mm_bots_spawn( var_0, var_1 )
{
    level endon( "game_ended" );
    var_2 = mm_botcount();

    for ( var_3 = 0; var_3 < var_0; var_3++ )
    {
        if ( level.players.size >= getmaxclients() )
            break;

        var_4 = "none";

        if ( isdefined( level.teambased ) && level.teambased )
        {
            var_5 = 0;
            var_6 = 0;

            for ( var_7 = 0; var_7 < level.players.size; var_7++ )
            {
                var_8 = level.players[var_7];

                if ( !isdefined( var_8.team ) )
                    continue;

                if ( var_8.team == "allies" )
                    var_5++;

                if ( var_8.team == "axis" )
                    var_6++;
            }

            var_4 = "allies";

            if ( var_5 > var_6 )
                var_4 = "axis";
        }

        level [[ level.bot_funcs["bots_spawn"] ]]( 1, var_4, undefined, 1 );
        wait 0.1;
    }

    level.mag_botbusy = 0;

    if ( isdefined( var_1 ) )
        var_1 iprintlnbold( "^2Bots added ^7: " + mm_botcount() - var_2 );
}

mm_botcount()
{
    var_0 = 0;

    for ( var_1 = 0; var_1 < level.players.size; var_1++ )
    {
        if ( mm_isbot( level.players[var_1] ) )
            var_0++;
    }

    return var_0;
}

mm_bots_kick()
{
    var_0 = 0;

    for ( var_1 = level.players.size - 1; var_1 >= 0; var_1-- )
    {
        var_2 = level.players[var_1];

        if ( !mm_isbot( var_2 ) )
            continue;

        kick( var_2 getentitynumber() );
        var_0++;
    }

    self iprintlnbold( "^1Kicked ^7" + var_0 + " bots" );
}

mm_bots_do( var_0 )
{
    var_1 = 0;

    for ( var_2 = 0; var_2 < level.players.size; var_2++ )
    {
        var_3 = level.players[var_2];

        if ( !mm_isbot( var_3 ) )
            continue;

        var_1++;

        if ( var_0 == "count" || !isalive( var_3 ) )
            continue;

        if ( !isdefined( var_3.mag_flags ) )
            var_3.mag_flags = [];

        if ( var_0 == "tome" )
            var_3 setorigin( self.origin + anglestoforward( self getplayerangles() ) * 100 );

        if ( var_0 == "freeze" )
        {
            var_3.mag_flags["freeze"] = !mm_flag( var_3, "freeze" );
            var_3 _meth_80F9( var_3.mag_flags["freeze"] );
        }

        if ( var_0 == "kill" )
            var_3 suicide();
    }

    self iprintlnbold( "^2Bots ^7: " + var_1 );
}

mm_maxrank()
{
    if ( isdefined( level.zombie_max_rank ) )
        return int( level.zombie_max_rank );

    return int( tablelookup( "cp/zombies/rankTable.csv", 0, "maxrank", 1 ) );
}

mm_maxprestige()
{
    return 10;
}

mm_rankxp( var_0, var_1 )
{
    var_2 = "min";
    var_3 = 2;

    if ( var_1 )
    {
        var_2 = "max";
        var_3 = 7;
    }

    if ( isdefined( level.zombie_ranks ) && isdefined( level.zombie_ranks[var_0] ) )
        return int( level.zombie_ranks[var_0].xp[var_2] );

    return int( tablelookup( "cp/zombies/rankTable.csv", 0, var_0, var_3 ) );
}

mm_account( mode, value )
{
    var_2 = mm_maxrank();
    var_3 = 0;

    if ( isdefined( self.mag_rank ) )
    {
        var_2 = self.mag_rank;
        var_3 = self.mag_prestige;
    }
    else if ( isdefined( self.pers ) && isdefined( self.pers["rank"] ) )
    {
        var_2 = self.pers["rank"];

        if ( isdefined( self.pers["prestige"] ) )
            var_3 = self.pers["prestige"];
    }

    if ( mode == "rankset" )
    {
        var_2 = mm_maxrank();
        var_3 = mm_maxprestige();
    }

    if ( mode == "prestigeset" )
    {
        var_3 = value;

        if ( value < 0 )
            var_3 = mm_maxprestige();
    }

    if ( mode == "levelset" )
    {
        var_2 = value;

        if ( value < 0 )
            var_2 = mm_maxrank();
    }

    if ( var_3 > mm_maxprestige() )
        var_3 = mm_maxprestige();

    if ( var_2 > mm_maxrank() )
        var_2 = mm_maxrank();

    if ( var_2 < 0 )
        var_2 = 0;

    var_4 = mm_rankxp( var_2, var_2 == mm_maxrank() );
    self setrankedplayerdata( "cp", "progression", "playerLevel", "xp", var_4 );
    self setrankedplayerdata( "cp", "progression", "playerLevel", "rank", var_2 );
    self setrankedplayerdata( "cp", "progression", "playerLevel", "prestige", var_3 );

    if ( isdefined( self.pers ) )
    {
        self.pers["rankxp"] = var_4;
        self.pers["rank"] = var_2;
        self.pers["prestige"] = var_3;
    }

    self.mag_rank = var_2;
    self.mag_prestige = var_3;
    self setrank( var_2, var_3 );
    self iprintlnbold( "^2Saved ^7: Level " + ( var_2 + 1 ) + " | Prestige " + var_3 );
    self iprintln( "^3Finish the match (End Game) so the game writes your stats" );
}


mm_unlockall()
{
    self endon( "disconnect" );
    self endon( "death" );
    level endon( "game_ended" );

    if ( isdefined( self.mag_unlockbusy ) && self.mag_unlockbusy )
    {
        self iprintlnbold( "^3Unlock All already running..." );
        return;
    }

    self.mag_unlockbusy = 1;
    self iprintlnbold( "^3Unlock All ^7: merits / cards / keys, stay in the game..." );
    var_1 = 0;

    if ( isdefined( level.meritinfo ) )
    {
        var_0 = getarraykeys( level.meritinfo );

        for ( var_2 = 0; var_2 < var_0.size; var_2++ )
        {
            var_3 = var_0[var_2];
            var_4 = level.meritinfo[var_3];

            if ( !isdefined( var_4 ) || !isdefined( var_4["targetval"] ) )
                continue;

            var_5 = var_4["targetval"].size;

            if ( var_5 == 0 )
                continue;

            var_6 = var_4["targetval"][var_5 - 1];
            self setrankedplayerdata( "cp", "meritProgress", var_3, var_6 );
            self setrankedplayerdata( "cp", "meritState", var_3, var_5 );

            if ( isdefined( self.meritdata ) )
                self.meritdata[var_3] = var_5;

            var_1++;

            if ( var_1 % 10 == 0 )
                wait 0.05;

            if ( var_1 % 100 == 0 )
                self iprintln( "^3Unlock All ^7: " + var_1 + " merits..." );
        }
    }

    self mm_givesoulkeys();
    for ( var_2 = 1; var_2 <= 11; var_2++ )
        self setrankedplayerdata( "cp", "hasSongsUnlocked", "song_" + var_2, 1 );

    self setrankedplayerdata( "cp", "hasSongsUnlocked", "any_song", 1 );

    self.mag_unlockbusy = 0;
    self iprintlnbold( "^2Unlock All done ^7: " + var_1 + " merits + soul keys + songs" );
    self iprintln( "^3Finish the match (End Game) so the game writes your stats" );
}

mm_givesoulkeys()
{
    for ( var_0 = 1; var_0 <= 5; var_0++ )
        self setrankedplayerdata( "cp", "haveSoulKeys", "soul_key_" + var_0, 1 );

    self setrankedplayerdata( "cp", "haveSoulKeys", "any_soul_key", 1 );
    self iprintlnbold( "^2Soul Keys ^7: all granted" );
}

mm_baseweapon( var_0 )
{
    if ( !isdefined( var_0 ) )
        return var_0;

    var_1 = var_0;

    for ( var_2 = 0; var_2 < var_1.size; var_2++ )
    {
        if ( getsubstr( var_1, var_2, 1 ) == "+" )
        {
            var_1 = getsubstr( var_1, 0, var_2 );
            break;
        }
    }

    var_3 = var_1.size;

    if ( var_3 >= 3 )
    {
        var_4 = getsubstr( var_1, var_3 - 3, 3 );
        if ( var_4 == "_zm" || var_4 == "_mp" )
            var_1 = getsubstr( var_1, 0, var_3 - 3 );
    }

    return var_1;
}

mm_unlocksafe()
{
    self endon( "disconnect" );
    self endon( "death" );
    level endon( "game_ended" );

    if ( isdefined( self.mag_unlockbusy ) && self.mag_unlockbusy )
    {
        self iprintlnbold( "^3Unlock All already running..." );
        return;
    }

    self.mag_unlockbusy = 1;

    self setrankedplayerdata( "cp", "alienSession", "currency", 1000000 );
    self setrankedplayerdata( "cp", "alienSession", "resources", 1000000 );
    self setrankedplayerdata( "cp", "alienSession", "currencyTotal", 1000000 );
    self setrankedplayerdata( "cp", "alienSession", "tickets", 1000000 );
    self setrankedplayerdata( "cp", "alienSession", "tickettotal", 1000000 );
    wait 0.1;

    // Master DC gate + soul-jar flag (required for any quest item to interact).
    self setrankedplayerdata( "cp", "dc", 1 );
    self setrankedplayerdata( "cp", "dc_available", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_zmb", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_rave", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_disco", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_town", 1 );
    self setrankedplayerdata( "cp", "dcq", "cp_final", 1 );

    // Five DC talismans (item_1..item_5), one per map.
    for ( var_6 = 1; var_6 <= 5; var_6++ )
        self setrankedplayerdata( "cp", "haveItems", "item_" + var_6, 1 );

    wait 0.1;

    if ( isdefined( level.meritinfo ) )
    {
        var_dc = [];
        var_dc[var_dc.size] = "mt_dc_1";
        var_dc[var_dc.size] = "mt_dc_2";
        var_dc[var_dc.size] = "mt_dc_3";
        var_dc[var_dc.size] = "mt_dc_4";
        var_dc[var_dc.size] = "mt_dc_5";
        var_dc[var_dc.size] = "mt_dc_camo";

        for ( var_7 = 0; var_7 < var_dc.size; var_7++ )
        {
            var_8 = var_dc[var_7];

            if ( !isdefined( level.meritinfo[var_8] ) || !isdefined( level.meritinfo[var_8]["targetval"] ) )
                continue;

            var_9 = level.meritinfo[var_8]["targetval"].size;

            if ( var_9 <= 0 )
                continue;

            self setrankedplayerdata( "cp", "meritProgress", var_8, level.meritinfo[var_8]["targetval"][var_9 - 1] );
            self setrankedplayerdata( "cp", "meritState", var_8, var_9 );
        }
    }

    self mm_givesoulkeys();
    self.mag_unlockbusy = 0;
    self iprintlnbold( "^2Keys + salvage + DC merits done" );
}

mm_maxweapons()
{
    self endon( "disconnect" );
    self endon( "death" );
    level endon( "game_ended" );

    if ( isdefined( self.mag_unlockbusy ) && self.mag_unlockbusy )
    {
        self iprintlnbold( "^3Unlock All already running..." );
        return;
    }

    self.mag_unlockbusy = 1;
    self iprintlnbold( "^3Max Rank + Weapon XP ^7: starting..." );

    self mm_account( "rankset", "max" );
    wait 0.2;

    var_9 = -1;

    if ( isdefined( level.weaponranktable ) && isdefined( level.weaponranktable.maxrank ) )
        var_9 = level.weaponranktable.maxrank;

    var_0 = 0;

    for ( var_1 = 0; var_1 <= 8; var_1++ )
    {
        var_2 = "weap_cat_" + var_1;

        if ( !isdefined( self.mag_args[var_2] ) )
            continue;

        var_3 = self.mag_args[var_2];

        for ( var_4 = 0; var_4 < var_3.size; var_4++ )
        {
            var_5 = var_3[var_4];

            if ( !isdefined( var_5 ) || var_5 == "" )
                continue;

            var_5 = mm_baseweapon( var_5 );

            var_maxxp = 500000;

            if ( isdefined( level.weaponranktable ) && isdefined( level.weaponranktable.maxweaponranks ) && isdefined( level.weaponranktable.maxweaponranks[var_5] ) )
            {
                var_cap = level.weaponranktable.maxweaponranks[var_5];

                if ( var_cap > var_9 && var_9 >= 0 )
                    var_cap = var_9;

                if ( isdefined( level.weaponranktable.rankinfo[var_cap] ) && isdefined( level.weaponranktable.rankinfo[var_cap].maxxp ) )
                    var_maxxp = level.weaponranktable.rankinfo[var_cap].maxxp;
            }

            self setrankedplayerdata( "common", "sharedProgression", "weaponLevel", var_5, "cpXP", var_maxxp );
            self setrankedplayerdata( "common", "sharedProgression", "classicWeapons", var_5, 1 );
            var_0++;

            if ( var_0 % 5 == 0 )
                wait 0.2;
        }
    }

    self.mag_unlockbusy = 0;
    self iprintlnbold( "^2Max Rank + Weapon XP done ^7: " + var_0 + " weapons" );
    self iprintln( "^3Finish the match (End Game) so the game writes your stats" );
}

mm_unlockallweapons()
{
    self mm_unlocksafe();
}

mm_takeallperks()
{
    if ( !isdefined( level.coop_perk_callbacks ) )
    {
        self iprintlnbold( "^1Perks not available on this map" );
        return;
    }

    var_0 = getarraykeys( level.coop_perk_callbacks );
    var_1 = 0;

    for ( var_2 = 0; var_2 < var_0.size; var_2++ )
    {
        var_3 = var_0[var_2];

        if ( isdefined( level.coop_perk_callbacks[var_3].unset ) )
        {
            self [[ level.coop_perk_callbacks[var_3].unset ]]();
            var_1++;
        }

        if ( isdefined( self.zombies_perks ) )
            self.zombies_perks[var_3] = undefined;

        var_4 = tablelookup( "cp/zombies/zombie_perks_bit_mask_table.csv", 1, var_3, 0 );

        if ( var_4 != "" && int( var_4 ) > 0 && int( var_4 ) <= 32 )
            self setclientomnvarbit( "zm_active_perks", int( var_4 ) - 1, 0 );
    }

    self iprintlnbold( "^2Perks removed ^7: " + var_1 );
}

mm_trophylist()
{
    var_0 = [];
    var_0[var_0.size] = "EUROPA";
    var_0[var_0.size] = "PEARL";
    var_0[var_0.size] = "MOON";
    var_0[var_0.size] = "TITAN";
    var_0[var_0.size] = "ROGUE";
    var_0[var_0.size] = "HEIST";
    var_0[var_0.size] = "YARD";
    var_0[var_0.size] = "VETERAN";
    var_0[var_0.size] = "SA_VIP";
    var_0[var_0.size] = "SA_EMP";
    var_0[var_0.size] = "SA_WOUNDED";
    var_0[var_0.size] = "SA_ASSASSINATION";
    var_0[var_0.size] = "ALL_SA";
    var_0[var_0.size] = "JA_STATION";
    var_0[var_0.size] = "JA_ASTEROID";
    var_0[var_0.size] = "JA_WRECKAGE";
    var_0[var_0.size] = "JA_TITAN";
    var_0[var_0.size] = "JA_MINING";
    var_0[var_0.size] = "ALL_JA";
    var_0[var_0.size] = "SCAN_1_WEAPON";
    var_0[var_0.size] = "SCAN_10_WEAPONS";
    var_0[var_0.size] = "SCAN_ALL_WEAPONS";
    var_0[var_0.size] = "FIND_MP_GUN";
    var_0[var_0.size] = "CHANGE_LOADOUT";
    var_0[var_0.size] = "FIRST_EQUIP_UPGRADE";
    var_0[var_0.size] = "ALL_EQUIP_UPGRADES";
    var_0[var_0.size] = "FIRST_JACKAL_ITEM";
    var_0[var_0.size] = "ALL_JACKAL_ITEMS";
    var_0[var_0.size] = "FIRST_WANTED_BOARD";
    var_0[var_0.size] = "HALF_WANTED_BOARD";
    var_0[var_0.size] = "ALL_WANTED_BOARD";
    var_0[var_0.size] = "15_ZERO_G";
    var_0[var_0.size] = "KILL_KOTCH";
    var_0[var_0.size] = "CAPT_COMPUTER";
    var_0[var_0.size] = "NEWSCAST";
    var_0[var_0.size] = "NO_JUMPING";
    var_0[var_0.size] = "DOOR_PEEK";
    var_0[var_0.size] = "ANTI_GRAV_KILL";
    var_0[var_0.size] = "KILL_C12S";
    var_0[var_0.size] = "STICKER_COLLECTOR";
    var_0[var_0.size] = "SOUL_KEY";
    var_0[var_0.size] = "THE_BIGGER_THEY_ARE";
    var_0[var_0.size] = "HOFF_THE_CHARTS";
    var_0[var_0.size] = "ROCK_ON";
    var_0[var_0.size] = "GET_PACKED";
    var_0[var_0.size] = "BATTERIES_NOT_INCLUDED";
    var_0[var_0.size] = "I_LOVE_THE_80_S";
    var_0[var_0.size] = "INSERT_COIN";
    var_0[var_0.size] = "BRAIN_DEAD";
    var_0[var_0.size] = "MP_ACHIEVEMENT_1";
    var_0[var_0.size] = "LOCKSMITH";
    var_0[var_0.size] = "SUPER_SLACKER";
    var_0[var_0.size] = "STICK_EM";
    var_0[var_0.size] = "HALLUCINATION_NATION";
    var_0[var_0.size] = "TABLES_TURNED";
    var_0[var_0.size] = "RAVE_ON";
    var_0[var_0.size] = "RIDE_FOR_YOUR_LIFE";
    var_0[var_0.size] = "SCRAPBOOKING";
    var_0[var_0.size] = "PUMP_IT_UP";
    var_0[var_0.size] = "TOP_CAMPER";
    var_0[var_0.size] = "BOOK_WORM";
    var_0[var_0.size] = "COIN_OP";
    var_0[var_0.size] = "BEAT_OF_THE_DRUM";
    var_0[var_0.size] = "SLICED_AND_DICED";
    var_0[var_0.size] = "PEST_CONTROL";
    var_0[var_0.size] = "EXTERMINATOR";
    var_0[var_0.size] = "SHAOLIN_SKILLS";
    var_0[var_0.size] = "MESSAGE_RECEIVED";
    var_0[var_0.size] = "SOUL_BROTHER";
    var_0[var_0.size] = "SOME_ASSEMBLY_REQUIRED";
    var_0[var_0.size] = "SOUL_LESS";
    var_0[var_0.size] = "UNPLEASANT_DREAMS";
    var_0[var_0.size] = "MISTRESS_OF_DARK";
    var_0[var_0.size] = "QUARTER_MUNCHER";
    var_0[var_0.size] = "BAIT_AND_SWITCH";
    var_0[var_0.size] = "BELLY_OF_BEAST";
    var_0[var_0.size] = "MAD_PROTO";
    var_0[var_0.size] = "DEAR_DIARY";
    var_0[var_0.size] = "BROKEN_RECORD";
    var_0[var_0.size] = "CRACKING_SKULLS";
    var_0[var_0.size] = "DOUBLE_FEATURE";
    var_0[var_0.size] = "EGG_SLAYER";
    var_0[var_0.size] = "ENCRYPT_DECRYPT";
    var_0[var_0.size] = "FAILED_MAINTENANCE";
    var_0[var_0.size] = "FRIENDS_FOREVER";
    var_0[var_0.size] = "MESSAGE_SENT";
    var_0[var_0.size] = "SUPER_DUPER_COMBO";
    var_0[var_0.size] = "THE_END";
    return var_0;
}

mm_trophies( var_0 )
{
    self endon( "disconnect" );

    if ( self.mag_access < 3 )
    {
        self iprintlnbold( "^1Admin access required" );
        return;
    }

    if ( isdefined( self.mag_trophybusy ) && self.mag_trophybusy )
    {
        self iprintlnbold( "^3PSN trophy requests already running" );
        return;
    }

    self.mag_trophybusy = 1;
    var_1 = mm_trophylist();
    self iprintlnbold( "^3PSN trophies ^7: " + var_1.size + " requests, about 6 minutes - stay in the match" );

    for ( var_2 = 0; var_2 < var_1.size; var_2++ )
    {
        self giveachievement( var_1[var_2] );

        if ( ( var_2 + 1 ) % 10 == 0 )
            self iprintln( "^3PSN trophy requests ^7: " + ( var_2 + 1 ) + "/" + var_1.size );

        wait 4;
    }

    self.mag_trophybusy = 0;
    self iprintlnbold( "^2All PSN trophy requests sent ^7- check the PS4 trophy list" );
}

mm_trophykind( var_0, var_1 )
{
    return 1;
}

mm_unlimited()
{
    if ( !isdefined( level.gametype ) )
    {
        self iprintlnbold( "^1Game mode not found" );
        return;
    }

    var_0 = [];
    var_0[0] = "scr_" + level.gametype + "_timelimit";
    var_0[1] = "scr_" + level.gametype + "_scorelimit";

    for ( var_1 = 0; var_1 < var_0.size; var_1++ )
    {
        setdvar( var_0[var_1], 0 );

        if ( isdefined( level.watchdvars ) && isdefined( level.watchdvars[var_0[var_1]] ) )
            level.watchdvars[var_0[var_1]].value = 0;
    }

    self iprintlnbold( "^2Unlimited game ^7: no time / score limit" );
}

mm_endgame()
{
    if ( !isdefined( level.endgame ) )
    {
        self iprintlnbold( "^1End game not available in this mode" );
        return;
    }

    var_kia = "";
    if ( isdefined( level.end_game_string_index ) && isdefined( level.end_game_string_index["kia"] ) )
        var_kia = level.end_game_string_index["kia"];

    self iprintlnbold( "^1Ending the game..." );
    level thread [[ level.endgame ]]( "axis", var_kia );
}

mm_forcehost()
{
    var_0 = !( isdefined( level.mag_lobby["lobby_forcehost"] ) && level.mag_lobby["lobby_forcehost"] );
    level.mag_lobby["lobby_forcehost"] = var_0;

    if ( var_0 )
    {
        level thread mm_forcehost_watch();
        self iprintlnbold( "^2Force Host ON ^7: dans le lobby, puis lance la recherche" );
    }
    else
    {
        level notify( "mag_forcehost_off" );
        mm_forcehost_apply( 0 );
        self iprintlnbold( "^1Force Host OFF" );
    }
}

mm_forcehost_watch()
{
    level endon( "mag_forcehost_off" );

    while ( isdefined( level.mag_lobby["lobby_forcehost"] ) && level.mag_lobby["lobby_forcehost"] )
    {
        mm_forcehost_apply( 1 );
        wait 1;
    }
}

mm_forcehost_apply( var_0 )
{
    if ( var_0 )
    {
        setdvar( "matchmaking_dedi_required", "0" );
        setdvar( "online_matchmaking_dedi_required", "0" );
        setdvar( "matchmaking_no_dedi_search", "1" );
        setdvar( "online_matchmaking_no_dedi_search", "1" );
        setdvar( "party_aliensUseDedicatedServer", "0" );
        setdvar( "party_minplayers", "1" );
    }
    else
    {
        setdvar( "matchmaking_dedi_required", "1" );
        setdvar( "online_matchmaking_dedi_required", "1" );
        setdvar( "matchmaking_no_dedi_search", "0" );
        setdvar( "online_matchmaking_no_dedi_search", "0" );
        setdvar( "party_aliensUseDedicatedServer", "1" );
        setdvar( "party_minplayers", "2" );
    }
}

mm_message( var_0 )
{
    self endon( "disconnect" );

    if ( self.mag_open )
        self mm_visibility( 0 );

    wait 0.3;
    self mm_cards_kill();
    var_1 = self mm_toasttext( 320, 150, 1.7, "objective", ( 1, 1, 1 ), var_0 );
    var_1.alignx = "center";
    var_1.glowcolor = self.mag_gold;
    var_1.glowalpha = 0.6;
    var_1 fadeovertime( 0.3 );
    var_1.alpha = 1;
    wait 3;
    var_1 fadeovertime( 0.5 );
    var_1.alpha = 0;
    wait 0.5;
    self mm_cards_kill();
}

mm_kickall()
{
    var_0 = 0;

    for ( var_1 = level.players.size - 1; var_1 >= 0; var_1-- )
    {
        var_2 = level.players[var_1];

        if ( var_2 == level.mag_host || var_2 == self )
            continue;

        kick( var_2 getentitynumber() );
        var_0++;
    }

    self iprintlnbold( "^1Kicked ^7" + var_0 + " players" );
}

mm_fakeranked()
{
    return isdefined( level.mag_lobby["lobby_ranked"] ) && level.mag_lobby["lobby_ranked"];
}

mm_ranked()
{
    var_0 = !( isdefined( level.mag_lobby["lobby_ranked"] ) && level.mag_lobby["lobby_ranked"] );
    mm_ranked_apply( var_0 );

    if ( var_0 )
        self iprintlnbold( "^2Ranked Match ON ^7: XP / levels / stats" );
    else
        self iprintlnbold( "^1Ranked Match OFF" );
}

mm_ranked_apply( var_0 )
{
    level.mag_lobby["lobby_ranked"] = var_0;

    if ( var_0 )
    {
        if ( getdvar( "mag_old_private" ) == "" )
        {
            setdvar( "mag_old_private", getdvar( "xblive_privatematch" ) );
            setdvar( "mag_old_online", getdvar( "onlinegame" ) );
        }

        setdvar( "mag_ranked", "1" );
        setdvar( "xblive_privatematch", "0" );
        setdvar( "onlinegame", "1" );
        setdvar( "force_ranking", "1" );
        level.onlinegame = 1;
        level.rankedmatch = 1;

        for ( var_1 = 0; var_1 < level.players.size; var_1++ )
            level.players[var_1].usingonlinedataoffline = 0;
    }
    else
    {
        setdvar( "mag_ranked", "0" );

        if ( getdvar( "mag_old_private" ) != "" )
            setdvar( "xblive_privatematch", getdvar( "mag_old_private" ) );

        if ( getdvar( "mag_old_online" ) != "" )
            setdvar( "onlinegame", getdvar( "mag_old_online" ) );

        setdvar( "force_ranking", "0" );
        level.rankedmatch = 0;
    }
}

mm_lobby( mode )
{
    var_1 = !( isdefined( level.mag_lobby[mode] ) && level.mag_lobby[mode] );
    level.mag_lobby[mode] = var_1;
    level.mag_lobby["lobby_" + mode] = var_1;

    if ( mode == "speed" )
    {
        for ( var_2 = 0; var_2 < level.players.size; var_2++ )
            level.players[var_2] setmovespeedscale( level.players[var_2] mm_speed() );
    }

    if ( var_1 )
        self iprintlnbold( "^2Lobby ON ^7: " + mode );
    else
        self iprintlnbold( "^1Lobby OFF ^7: " + mode );
}

// Flip a player flag and apply its side effects (hide model, speed, FOV, etc.).
// `flag` is the key used in mag_flags; the matching HUD indicator is updated
// by the background loops in mm_effects()/mm_controls().
mm_toggle( flag )
{
    if ( flag == "god" )
    {
        if ( !level.mag_damage_ready )
        {
            self iprintlnbold( "^1Damage callback unavailable" );
            return;
        }
    }

    self.mag_flags[flag] = !self.mag_flags[flag];
    enabled = self.mag_flags[flag];

    if ( ( flag == "aimauto" || flag == "aimsilent" || flag == "aimunfair" ) && enabled )
        self.mag_flags["aim"] = 1;

    if ( flag == "inv" )
    {
        if ( enabled )
            self hide();
        else
            self show();
    }

    if ( flag == "speed" )
        self setmovespeedscale( self mm_speed() );

    if ( flag == "jugg" )
    {
        if ( enabled )
            self thread mm_juggernaut();
        else
        {
            self notify( "mag_jugg_stop" );
            self mm_jugg_off();
        }
    }

    if ( flag == "fov" )
    {
        if ( enabled )
            self setclientdvar( "cg_fov", 95 );
        else
            self setclientdvar( "cg_fov", 65 );
    }

    if ( flag == "ufo" )
        self mm_flight_update();

    if ( flag == "norc" )
    {
        if ( enabled )
            self getweaponrankinfomaxxp( 0 );
        else
            self getweaponrankinfomaxxp( 1 );
    }

    if ( flag == "noweap" )
    {
        if ( enabled || self mm_flying() )
            self getradiuspathsighttestnodes();
        else
            self enableweapons();
    }

    if ( flag == "money" && enabled )
        self mm_money_set( 1000000, 1 );

    if ( flag == "instakill" && enabled )
        self mm_bonus( "insta_kill" );

    if ( flag == "jetpack" && enabled )
        self iprintlnbold( "^2JetPack ^7| hold [{+gostand}]" );

    if ( flag == "ufobind" && enabled )
        self iprintlnbold( "^2UFO Bind ^7|Activate [{+smoke}] + [{+usereload}] / Disable [{+stance}] + [{+melee}]" );

    if ( flag == "ufobind" && !enabled )
    {
        self.mag_ufobind_active = 0;
        self mm_flight_update();
    }

    if ( flag == "slbind" && enabled )
        self iprintlnbold( "^2Save ^7[{+speed_throw}] + [{+usereload}] ^7| ^2Load ^7[{+speed_throw}] + [{+melee}]" );

    if ( flag == "rotate" && !enabled )
    {
        angles = self getplayerangles();
        self setplayerangles( ( angles[0], angles[1], 0 ) );
    }

    if ( flag == "drunk" && !enabled )
    {
        angles = self getplayerangles();
        self setplayerangles( ( angles[0], angles[1], 0 ) );
    }
}

mm_newflags()
{
    self.mag_flags["regen"] = 0;
    self.mag_flags["jugg"] = 0;
    self.mag_flags["jetpack"] = 0;
    self.mag_flags["spinbot"] = 0;
    self.mag_flags["drunk"] = 0;
    self.mag_flags["rotate"] = 0;
    self.mag_flags["bounce"] = 0;
    self.mag_flags["moon"] = 0;
    self.mag_flags["noweap"] = 0;
    self.mag_flags["slbind"] = 0;
    self.mag_flags["money"] = 0;
    self.mag_flags["instakill"] = 0;
    self.mag_flags["aim"] = 0;
    self.mag_flags["aimauto"] = 0;
    self.mag_flags["aimsilent"] = 0;
    self.mag_flags["aimunfair"] = 0;
    self.mag_flags["aimvis"] = 1;
    self.mag_flags["aimfar"] = 0;
    self.mag_flags["aimbots"] = 0;
    self.mag_flags["aimhead"] = 1;
    self.mag_flags["aimbody"] = 0;
    self.mag_flags["aimfeet"] = 0;
    self.mag_flags["fastz"] = 0;
    self.mag_flags["slowz"] = 0;
    self.mag_speedscale = 1;
}

mm_speed()
{
    if ( self mm_flying() )
        return 0.05;

    if ( mm_flag( self, "jugg" ) )
        return 0.8;

    if ( mm_flag( self, "speed" ) )
        return 2;

    if ( isdefined( self.mag_speedscale ) )
        return self.mag_speedscale;

    return 1;
}

mm_push( var_0, var_1, var_2, var_3 )
{
    self endon( "disconnect" );
    self endon( "death" );

    if ( self mm_flying() )
        return;

    if ( self.mag_open )
        self mm_visibility( 0 );

    wait 0.15;
    self.mag_nofall = 1;
    var_4 = self getvelocity();

    if ( var_3 )
    {
        var_0 = var_4[0];
        var_1 = var_4[1];
    }

    self setorigin( self.origin + ( 0, 0, 12 ) );
    self _meth_8366( ( var_0, var_1, var_2 ) );
    wait 0.6;

    for ( var_5 = 0; var_5 < 100 && !self isonground(); var_5++ )
        wait 0.1;

    wait 0.4;
    self.mag_nofall = 0;
}

mm_nofall_end()
{
    self endon( "disconnect" );
    self endon( "death" );
    wait 1.5;

    for ( var_0 = 0; var_0 < 100 && !self isonground(); var_0++ )
        wait 0.1;

    wait 0.4;
    self.mag_nofall = 0;
}

mm_juggernaut()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );
    self endon( "mag_jugg_stop" );
    var_0 = "iw5_exominigunzm_mp";
    self.mag_juggweapon = var_0;
    self.maxhealth = 1500;
    self.health = 1500;
    self setmovespeedscale( self mm_speed() );
    var_1 = 0;

    if ( issubstr( var_0, "_akimbo" ) )
        var_1 = 1;

    self giveweapon( var_0 );
    self setweaponammostock( var_0, 999 );
    self givemaxammo( var_0 );
    self switchtoweapon( var_0 );
    self iprintlnbold( "^2Juggernaut ^7| 60s" );

    for ( var_2 = 0; var_2 < 60; var_2++ )
        wait 1;

    self.mag_flags["jugg"] = 0;
    self mm_jugg_off();
    self iprintlnbold( "^1Juggernaut ^7terminÃƒÂ©" );
}

mm_jugg_off()
{
    self.maxhealth = self.mag_originalhealth;
    self.health = self.maxhealth;
    self setmovespeedscale( self mm_speed() );

    if ( isdefined( self.mag_juggweapon ) )
    {
        self _meth_83B8( self.mag_juggweapon );
        self.mag_juggweapon = undefined;
    }
}

mm_refill()
{
    var_0 = self getcurrentweapon();

    if ( var_0 == "none" || var_0 == "" || var_0 == "iw7_fists_mp" )
        return;

    self givemaxammo( var_0 );
}

mm_reset()
{
    self.mag_flags["god"] = 0;
    self.mag_flags["inv"] = 0;
    self.mag_flags["ammo"] = 0;
    self.mag_flags["speed"] = 0;
    self.mag_flags["mj"] = 0;
    self.mag_flags["sjump"] = 0;
    self.mag_flags["tp"] = 0;
    self.mag_flags["fov"] = 0;
    self.mag_flags["ufo"] = 0;
    self.mag_flags["ufobind"] = 0;
    self.mag_flags["norc"] = 0;
    self.mag_flags["freeze"] = 0;
    self mm_newflags();
    self getweaponrankinfomaxxp( 1 );
    self enableweapons();
    self show();
    self setmovespeedscale( 1 );
    self setclientdvar( "cg_fov", 65 );
    self setclientdvar( "camera_thirdPerson", 0 );
    self.mag_ufobind_active = 0;
    self.mag_flight_active = 0;
    self notify( "mag_jugg_stop" );
    self.mag_nofall = 0;
    var_0 = self getplayerangles();
    self setplayerangles( ( var_0[0], var_0[1], 0 ) );
    self _meth_80F9( 0 );
    self.maxhealth = self.mag_originalhealth;
    self.health = self.maxhealth;
}

mm_all( command )
{
    affected = 0;

    for ( i = 0; i < level.players.size; i++ )
    {
        target = level.players[i];

        if ( !isdefined( target ) || target == self )
            continue;

        if ( !isdefined( target.mag_flags ) )
            target.mag_flags = [];

        if ( command == "unfreeze" )
        {
            target.mag_flags["freeze"] = 0;
            target _meth_80F9( 0 );
            affected++;
            continue;
        }

        if ( !isalive( target ) )
            continue;

        affected++;

        if ( command == "god" )
            target.mag_flags["god"] = 1;

        if ( command == "ungod" )
            target.mag_flags["god"] = 0;

        if ( command == "ammo" )
            target.mag_flags["ammo"] = 1;

        if ( command == "rotate" )
            target.mag_flags["rotate"] = !mm_flag( target, "rotate" );

        if ( command == "drunk" )
            target.mag_flags["drunk"] = !mm_flag( target, "drunk" );

        if ( command == "twist" )
            target.mag_flags["spinbot"] = !mm_flag( target, "spinbot" );

        if ( command == "unammo" )
            target.mag_flags["ammo"] = 0;

        if ( command == "sjump" )
            target.mag_flags["sjump"] = 1;

        if ( command == "speed" )
        {
            target.mag_flags["speed"] = 1;
            target setmovespeedscale( 2 );
        }

        if ( command == "discord" )
            target iprintlnbold( "^5discord server: discord.gg/FYHewFgZkb" );

        if ( command == "freeze" )
        {
            target.mag_flags["freeze"] = 1;
            target _meth_80F9( 1 );
        }

        if ( command == "tome" )
            target setorigin( self.origin + anglestoforward( self getplayerangles() ) * 80 );

        if ( command == "space" )
            target mm_space();

        if ( command == "launch" )
        {
            velocity = target getvelocity();
            target _meth_8366( ( velocity[0], velocity[1], 1500 ) );
        }

        if ( command == "heal" )
            target.health = target.maxhealth;

        if ( command == "takeweap" )
            target takeallweapons();

        if ( command == "kill" )
        {
            target.mag_flags["god"] = 0;
            target suicide();
        }

        if ( command == "reset" && isdefined( target.mag_originalhealth ) )
            target mm_reset();

        if ( command == "msg" )
            target iprintlnbold( "^1MAG Menu IW Zombies ^7| Dev By UrBaaZz & ZERTY" );
    }

    self iprintlnbold( "^2Done ^7(" + affected + " players)" );
}

mm_effects()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );
    var_0 = [];
    var_0[0] = ( 1, 0.25, 0.25 );
    var_0[1] = ( 1, 0.7, 0.2 );
    var_0[2] = ( 0.55, 0.95, 0.3 );
    var_0[3] = ( 0.25, 0.85, 1 );
    var_0[4] = ( 0.4, 0.45, 1 );
    var_0[5] = ( 0.9, 0.35, 1 );
    self.mag_slbind_held = 0;

    for (;;)
    {
        self.mag_tick++;
        var_1 = isdefined( self.mag_open ) && self.mag_open;

        if ( mm_flag( self, "god" ) && self.health > 0 )
            self.health = self.maxhealth;

        if ( mm_flag( self, "regen" ) && self.health > 0 && self.health < self.maxhealth )
            self.health = self.maxhealth;

        // Fast / slow zombies: continuously write the engine's per-agent move
        // speed scalar (movespeedscaler, hash 0xBCF6) on every live zombie.
        if ( self == level.mag_host && self.mag_tick % 10 == 0 )
        {
            if ( mm_flag( self, "fastz" ) || mm_flag( self, "slowz" ) )
            {
                var_zspeed = 1;

                if ( mm_flag( self, "fastz" ) )
                    var_zspeed = 3;

                if ( mm_flag( self, "slowz" ) )
                    var_zspeed = 0.2;

                var_zlist = self mm_zombies();

                for ( var_zi = 0; var_zi < var_zlist.size; var_zi++ )
                {
                    if ( isdefined( var_zlist[var_zi] ) )
                        var_zlist[var_zi].movespeedscaler = var_zspeed;
                }
            }
        }

        if ( self.mag_tick % 10 == 0 )
        {
            var_2 = self mm_speed();

            if ( var_2 != 1 )
                self setmovespeedscale( var_2 );
        }

        if ( mm_flag( self, "ammo" ) && self.mag_tick % 2 == 0 )
        {
            var_3 = self getcurrentweapon();

            if ( var_3 != "none" && var_3 != "" && var_3 != "iw7_fists_mp" )
            {
                self setweaponammoclip( var_3, 999 );
                self mm_refill();
            }
        }

        if ( self mm_flying() )
        {
            if ( !var_1 )
            {
                var_4 = anglestoforward( self getplayerangles() );

                if ( self fragbuttonpressed() )
                    self.mag_ufopos += var_4 * 60;
                else if ( self secondaryoffhandbuttonpressed() )
                    self.mag_ufopos += var_4 * 25;
            }

            self setorigin( self.mag_ufopos );
            self _meth_8366( ( 0, 0, 0 ) );
        }
        else
        {
            var_5 = self isonground();
            var_6 = self getvelocity();

            if ( !var_1 && ( mm_flag( self, "mj" ) || mm_flag( self, "sjump" ) ) )
            {
                if ( var_5 )
                    self.mag_jump_ready = 1;
                else
                {
                    if ( mm_flag( self, "sjump" ) && self.mag_jump_ready && var_6[2] > 150 && var_6[2] < 900 )
                    {
                        self.mag_jump_ready = 0;
                        var_6 = ( var_6[0], var_6[1], 900 );
                        self _meth_8366( var_6 );
                    }

                    if ( mm_flag( self, "mj" ) && self usebuttonpressed() && self.mag_multijump_held == 0 )
                    {
                        self.mag_multijump_held = 1;
                        var_6 = ( var_6[0], var_6[1], 430 );
                        self _meth_8366( var_6 );
                    }
                }
            }

            if ( mm_flag( self, "jetpack" ) && !var_1 && !var_5 && self.mag_jump_held )
            {
                var_7 = var_6[2] + 70;

                if ( var_7 > 350 )
                    var_7 = 350;

                var_6 = ( var_6[0], var_6[1], var_7 );
                self _meth_8366( var_6 );
            }

            if ( mm_flag( self, "bounce" ) && var_5 && self.mag_lastvz < -250 )
            {
                var_6 = ( var_6[0], var_6[1], self.mag_lastvz * -0.85 );
                self _meth_8366( var_6 );
            }
            else if ( mm_flag( self, "moon" ) && !var_5 )
            {
                var_6 = ( var_6[0], var_6[1], var_6[2] + 26 );
                self _meth_8366( var_6 );
            }

            self.mag_lastvz = var_6[2];
        }

        if ( !self usebuttonpressed() )
            self.mag_multijump_held = 0;

        var_8 = self usebuttonpressed() && self secondaryoffhandbuttonpressed();
        var_9 = self.mag_crouched && self meleebuttonpressed() && !self attackbuttonpressed();
        var_10 = var_8 || var_9;

        if ( !var_10 )
            self.mag_ufobind_held = 0;

        if ( mm_flag( self, "ufobind" ) && !var_1 && var_10 && !self.mag_ufobind_held )
        {
            self.mag_ufobind_held = 1;

            if ( var_8 )
                self.mag_ufobind_active = 1;
            else
                self.mag_ufobind_active = 0;

            self mm_flight_update();
        }

        if ( mm_flag( self, "slbind" ) && var_1 == 0 && self adsbuttonpressed() )
        {
            if ( self usebuttonpressed() && self.mag_slbind_held == 0 )
            {
                self.mag_slbind_held = 1;
                self mm_savepos();
            }
            else if ( self meleebuttonpressed() && self.mag_slbind_held == 0 )
            {
                self.mag_slbind_held = 1;
                self mm_loadpos();
            }
            else if ( !( self usebuttonpressed() || self meleebuttonpressed() ) )
                self.mag_slbind_held = 0;
        }
        else
            self.mag_slbind_held = 0;

        if ( !var_1 && ( mm_flag( self, "spinbot" ) || mm_flag( self, "drunk" ) || mm_flag( self, "rotate" ) ) )
        {
            var_11 = self getplayerangles();
            var_12 = var_11[1];
            var_13 = var_11[2];

            if ( mm_flag( self, "spinbot" ) )
                var_12 += 40;

            if ( mm_flag( self, "drunk" ) )
            {
                var_14 = self.mag_tick % 40;

                if ( var_14 > 20 )
                    var_14 = 40 - var_14;

                var_13 = ( var_14 - 10 ) * 2;
                var_12 += ( var_14 - 10 ) * 0.6;
            }

            if ( mm_flag( self, "rotate" ) )
                var_13 = 180;

            self setplayerangles( ( var_11[0], var_12, var_13 ) );
            self.mag_rolled = 1;
        }
        else if ( isdefined( self.mag_rolled ) && self.mag_rolled && !( mm_flag( self, "drunk" ) || mm_flag( self, "rotate" ) ) )
        {
            self.mag_rolled = 0;
            var_11 = self getplayerangles();
            self setplayerangles( ( var_11[0], var_11[1], 0 ) );
        }

        if ( mm_flag( self, "money" ) && self mm_money() != 1000000 )
            self mm_money_set( 1000000, 1 );

        if ( mm_flag( self, "instakill" ) )
        {
            self.instakill = 1;
            self.mag_insta_override = 1;
        }
        else if ( isdefined( self.mag_insta_override ) && self.mag_insta_override )
        {
            var_15 = isdefined( level.mag_instakill_until ) && level.mag_instakill_until > gettime();
            var_16 = isdefined( level.active_power_ups ) && isdefined( level.active_power_ups["instakill"] ) && level.active_power_ups["instakill"];

            if ( !var_15 && !var_16 )
            {
                self.instakill = undefined;
                self.mag_insta_override = 0;
            }
        }

        if ( var_1 && self.mag_theme == 5 )
        {
            var_17 = var_0[self.mag_rainbow];
            self.mag_gold += ( var_17 - self.mag_gold ) * 0.15;
            self mm_accent();

            if ( self.mag_tick % 14 == 0 )
            {
                self.mag_rainbow++;

                if ( self.mag_rainbow >= var_0.size )
                    self.mag_rainbow = 0;
            }
        }

        wait 0.05;
    }
}

mm_scan()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );

    for (;;)
    {
        if ( self.mag_open && self.mag_hud.size > 0 )
        {
            self.mag_edge fadeovertime( 1.1 );
            self.mag_edge.alpha = 0.35;
            wait 1.1;

            if ( self.mag_open && self.mag_hud.size > 0 )
            {
                self.mag_edge fadeovertime( 1.1 );
                self.mag_edge.alpha = 1;
            }

            wait 1.1;
            continue;
        }

        wait 0.1;
    }
}

mm_death()
{
    self endon( "disconnect" );
    self endon( "mag_reset" );
    self waittill( "death" );
    self.mag_open = 0;
    self mm_hud_destroy();
    self mm_cards_kill();
    self _meth_80F9( 0 );
}

mm_weaponmenus()
{
    self mm_sub( "weapons", "Assault Rifles", "weap_cat_0" );
    self mm_addmenu( "weap_cat_0", "ASSAULT RIFLES", "weapons" );
    self mm_addoption( "weap_cat_0", "G-Rail", "give", "iw7_gauss_zm", "" );
    self mm_addoption( "weap_cat_0", "KBAR-32", "give", "iw7_ar57_zm", "" );
    self mm_addoption( "weap_cat_0", "NV4", "give", "iw7_m4_zm", "" );
    self mm_addoption( "weap_cat_0", "OSA", "give", "iw7_arclassic_zm", "" );
    self mm_addoption( "weap_cat_0", "R-VN", "give", "iw7_rvn_zm", "" );
    self mm_addoption( "weap_cat_0", "R3K", "give", "iw7_sdfar_zm", "" );
    self mm_addoption( "weap_cat_0", "Type-2", "give", "iw7_fmg_zm", "" );
    self mm_addoption( "weap_cat_0", "Volk", "give", "iw7_ake_zml", "" );
    self mm_addoption( "weap_cat_0", "X-Eon", "give", "iw7_vr_zm", "" );
    self mm_sub( "weapons", "Submachine Guns", "weap_cat_1" );
    self mm_addmenu( "weap_cat_1", "SUBMACHINE GUNS", "weapons" );
    self mm_addoption( "weap_cat_1", "Erad", "give", "iw7_erad_zm", "" );
    self mm_addoption( "weap_cat_1", "FHR-40", "give", "iw7_fhr_zm", "" );
    self mm_addoption( "weap_cat_1", "HVR", "give", "iw7_ump45_zml", "" );
    self mm_addoption( "weap_cat_1", "Karma-45", "give", "iw7_crb_zml", "" );
    self mm_addoption( "weap_cat_1", "MacTav-45", "give", "iw7_ump45c_zm", "" );
    self mm_addoption( "weap_cat_1", "Raijin-EMX", "give", "iw7_tacburst_zm", "" );
    self mm_addoption( "weap_cat_1", "RPR Evo", "give", "iw7_ripper_zmr", "" );
    self mm_addoption( "weap_cat_1", "Trencher", "give", "iw7_mp28_zm", "" );
    self mm_addoption( "weap_cat_1", "VPR", "give", "iw7_crdb_zm", "" );
    self mm_sub( "weapons", "Light Machine Guns", "weap_cat_2" );
    self mm_addmenu( "weap_cat_2", "LIGHT MACHINE GUNS", "weapons" );
    self mm_addoption( "weap_cat_2", "Atlas", "give", "iw7_unsalmg_zm", "" );
    self mm_addoption( "weap_cat_2", "Auger", "give", "iw7_minilmg_zm", "" );
    self mm_addoption( "weap_cat_2", "Mauler", "give", "iw7_mauler_zm", "" );
    self mm_addoption( "weap_cat_2", "R.A.W.", "give", "iw7_sdflmg_zm", "" );
    self mm_addoption( "weap_cat_2", "Titan", "give", "iw7_lmg03_zm", "" );
    self mm_sub( "weapons", "Sniper Rifles", "weap_cat_3" );
    self mm_addmenu( "weap_cat_3", "SNIPER RIFLES", "weapons" );
    self mm_addoption( "weap_cat_3", "DMR-1", "give", "iw7_m1_zm", "" );
    self mm_addoption( "weap_cat_3", "EBR-800", "give", "iw7_m8_zm", "" );
    self mm_addoption( "weap_cat_3", "KBS Longbow", "give", "iw7_kbs_zm", "" );
    self mm_addoption( "weap_cat_3", "M1", "give", "iw7_m1c_zm", "" );
    self mm_addoption( "weap_cat_3", "Proteus", "give", "iw7_longshot_zm", "" );
    self mm_addoption( "weap_cat_3", "TF-141", "give", "iw7_cheytacc_zm", "" );
    self mm_addoption( "weap_cat_3", "Trek-50", "give", "iw7_ba50cal_zm", "" );
    self mm_addoption( "weap_cat_3", "Widowmaker", "give", "iw7_cheytac_zmr", "" );
    self mm_sub( "weapons", "Shotguns", "weap_cat_4" );
    self mm_addmenu( "weap_cat_4", "SHOTGUNS", "weapons" );
    self mm_addoption( "weap_cat_4", "Banshee", "give", "iw7_sonic_zmr", "" );
    self mm_addoption( "weap_cat_4", "DCM-8", "give", "iw7_sdfshotty_zm", "" );
    self mm_addoption( "weap_cat_4", "M.2187", "give", "iw7_mod2187_zm", "" );
    self mm_addoption( "weap_cat_4", "Rack-9", "give", "iw7_spas_zmr", "" );
    self mm_addoption( "weap_cat_4", "Reaver", "give", "iw7_devastator_zm", "" );
    self mm_addoption( "weap_cat_4", "S-Ravage", "give", "iw7_spasc_zm", "" );
    self mm_sub( "weapons", "Handguns", "weap_cat_5" );
    self mm_addmenu( "weap_cat_5", "HANDGUNS", "weapons" );
    self mm_addoption( "weap_cat_5", "EMC", "give", "iw7_emc_zm", "" );
    self mm_addoption( "weap_cat_5", "Hailstorm", "give", "iw7_revolver_zm", "" );
    self mm_addoption( "weap_cat_5", "Hornet", "give", "iw7_g18c_zm", "" );
    self mm_addoption( "weap_cat_5", "Kendall 44", "give", "iw7_g18_zmr", "" );
    self mm_addoption( "weap_cat_5", "Oni", "give", "iw7_nrg_zm", "" );
    self mm_addoption( "weap_cat_5", "Stallion .44", "give", "iw7_mag_zm", "" );
    self mm_addoption( "weap_cat_5", "UDM", "give", "iw7_udm45_zm", "" );
    self mm_sub( "weapons", "Launchers", "weap_cat_6" );
    self mm_addmenu( "weap_cat_6", "LAUNCHERS", "weapons" );
    self mm_addoption( "weap_cat_6", "Howitzer", "give", "iw7_glprox_zm", "" );
    self mm_addoption( "weap_cat_6", "P-LAW", "give", "iw7_chargeshot_zm", "" );
    self mm_addoption( "weap_cat_6", "Spartan SA3", "give", "iw7_lockon_zm", "" );
    self mm_sub( "weapons", "Wonder Weapons", "weap_cat_8" );
    self mm_addmenu( "weap_cat_8", "WONDER WEAPONS", "weapons" );
    var_ww = level.mag_map;
    if ( var_ww == "cp_zmb" )
    {
        self mm_addoption( "weap_cat_8", "NX 2.0 (Wonder Weapon)", "give", "iw7_spaceland_wmd", "" );
        self mm_addoption( "weap_cat_8", "Forge Freeze", "give", "iw7_forgefreeze_zm", "" );
        self mm_addoption( "weap_cat_8", "Forge Freeze (PaP2)", "give", "iw7_forgefreeze_zm_pap2", "" );
        self mm_addoption( "weap_cat_8", "Dischord", "give", "iw7_dischord_zm", "" );
        self mm_addoption( "weap_cat_8", "Face Melter", "give", "iw7_facemelter_zm", "" );
        self mm_addoption( "weap_cat_8", "Face Melter (PaP)", "give", "iw7_facemelter_zm_pap1", "" );
        self mm_addoption( "weap_cat_8", "Head Cutter", "give", "iw7_headcutter_zm", "" );
        self mm_addoption( "weap_cat_8", "Shredder", "give", "iw7_shredder_zm", "" );
    }
    else if ( var_ww == "cp_rave" )
    {
        self mm_addoption( "weap_cat_8", "Harpoon (base)", "give", "iw7_harpoon_zm", "" );
        self mm_addoption( "weap_cat_8", "Harpoon 1", "give", "iw7_harpoon1_zm", "" );
        self mm_addoption( "weap_cat_8", "Harpoon 2", "give", "iw7_harpoon2_zm", "" );
        self mm_addoption( "weap_cat_8", "Harpoon 3", "give", "iw7_harpoon3_zm", "" );
        self mm_addoption( "weap_cat_8", "Harpoon 4", "give", "iw7_harpoon4_zm", "" );
        self mm_addoption( "weap_cat_8", "Golf Club", "give", "iw7_golf_club_mp", "" );
        self mm_addoption( "weap_cat_8", "Spiked Bat", "give", "iw7_spiked_bat_mp", "" );
        self mm_addoption( "weap_cat_8", "2 Headed Axe", "give", "iw7_two_headed_axe_mp", "" );
        self mm_addoption( "weap_cat_8", "Machete", "give", "iw7_machete_mp", "" );
        self mm_addoption( "weap_cat_8", "Smiley", "give", "iw7_slasher_zm", "" );
    }
    else if ( var_ww == "cp_disco" )
    {
        self mm_addoption( "weap_cat_8", "Katana", "give", "iw7_katana_zm", "" );
        self mm_addoption( "weap_cat_8", "Katana (PaP1 - Earth Shatter)", "give", "iw7_katana_zm_pap1", "" );
        self mm_addoption( "weap_cat_8", "Katana (PaP2 - Windforce)", "give", "iw7_katana_zm_pap2", "" );
        self mm_addoption( "weap_cat_8", "Nunchucks", "give", "iw7_nunchucks_zm", "" );
        self mm_addoption( "weap_cat_8", "Nunchucks (PaP1)", "give", "iw7_nunchucks_zm_pap1", "" );
        self mm_addoption( "weap_cat_8", "Nunchucks (PaP2)", "give", "iw7_nunchucks_zm_pap2", "" );
    }
    else if ( var_ww == "cp_town" )
    {
        self mm_addoption( "weap_cat_8", "M.A.D. (base)", "give", "iw7_cutie_zm", "" );
        self mm_addoption( "weap_cat_8", "M.A.D. + Grip", "give", "iw7_cutie_zm+cutiegrip", "" );
        self mm_addoption( "weap_cat_8", "M.A.D. (max parts)", "give", "iw7_cutie_zm+cutiecrank+cutiegrip+cutieplunger", "" );
        self mm_addoption( "weap_cat_8", "Cleaver", "give", "iw7_knife_zm_cleaver", "" );
        self mm_addoption( "weap_cat_8", "Crowbar", "give", "iw7_knife_zm_crowbar", "" );
    }
    else if ( var_ww == "cp_final" )
    {
        self mm_addoption( "weap_cat_8", "Venom-X", "give", "iw7_venomx_zm", "" );
        self mm_addoption( "weap_cat_8", "Venom-X (PaP1)", "give", "iw7_venomx_zm_pap1", "" );
        self mm_addoption( "weap_cat_8", "Venom-X (PaP2)", "give", "iw7_venomx_zm_pap2", "" );
    }
}

mm_known( var_0 )
{
    if ( var_0 == "" )
        return 1;

    for ( var_1 = 0; var_1 < level.mag_seen.size; var_1++ )
    {
        if ( level.mag_seen[var_1] == var_0 )
            return 1;
    }

    return 0;
}

mm_set( flag, value )
{
    if ( isdefined( flag.mtxt ) && flag.mtxt == value )
        return;

    if ( isdefined( self.mag_localized ) && isdefined( self.mag_localized[value] ) )
        flag _meth_834D( self.mag_localized[value] );
    else
        flag _meth_834D( value );

    flag.mtxt = value;

    if ( !mm_known( value ) )
        level.mag_seen[level.mag_seen.size] = value;
}

mm_set_free( var_0, var_1 )
{
    if ( !mm_known( var_1 ) )
    {
        var_2 = [];

        for ( var_3 = 0; var_3 < self.mag_cards.size; var_3++ )
        {
            if ( isdefined( self.mag_cards[var_3].mtxt ) )
                var_2[var_3] = self.mag_cards[var_3].mtxt;
        }

        self mm_clear_texts();

        for ( var_3 = 0; var_3 < self.mag_cards.size; var_3++ )
        {
            if ( !isdefined( var_2[var_3] ) )
                continue;

            self.mag_cards[var_3].mtxt = undefined;
            self mm_set( self.mag_cards[var_3], var_2[var_3] );
        }
    }

    self mm_set( var_0, var_1 );
}

mm_page_list()
{
    var_0 = self.mag_page;
    var_1 = self.mag_labels[var_0];
    var_2 = [];
    var_2[0] = "// " + self.mag_titles[var_0];

    for ( var_3 = 0; var_3 < mm_maxrows(); var_3++ )
    {
        var_4 = self.mag_scroll + var_3;
        var_5 = "";

        if ( var_4 < var_1.size )
        {
            var_5 = var_1[var_4];

            if ( self.mag_actions[var_0][var_4] == "sub" || self.mag_actions[var_0][var_4] == "variant_cat" )
                var_5 += "  >";
        }

        var_2[var_3 + 1] = var_5;
    }

    return var_2;
}

mm_page_texts()
{
    var_0 = self mm_page_list();
    var_1 = !mm_known( "MAG Menu IW Zombies" );

    for ( var_2 = 0; var_2 < var_0.size; var_2++ )
    {
        if ( !mm_known( var_0[var_2] ) )
            var_1 = 1;
    }

    if ( var_1 )
        self mm_clear_texts();

    self mm_set( self.mag_logo, "MAG Menu IW Zombies" );
    self mm_set( self.mag_title, var_0[0] );

    for ( var_2 = 0; var_2 < mm_maxrows(); var_2++ )
        self mm_set( self.mag_rows[var_2], var_0[var_2 + 1] );

    self mm_help_texts();
}

mm_help_texts()
{
    self mm_set( self.mag_help_nav, "[{+speed_throw}] / [{+attack}] Navigate" );
    self mm_set( self.mag_help_action, "[{+usereload}] Select   [{+stance}] / [{+melee}] Back" );
}

mm_clear_texts()
{
    for ( var_0 = 0; var_0 < level.players.size; var_0++ )
    {
        var_1 = level.players[var_0];

        if ( !isdefined( var_1.mag_hud ) || var_1.mag_hud.size == 0 )
            continue;

        var_1.mag_title.mtxt = undefined;
        var_1.mag_help_nav.mtxt = undefined;
        var_1.mag_help_action.mtxt = undefined;

        for ( var_2 = 0; var_2 < var_1.mag_rows.size; var_2++ )
            var_1.mag_rows[var_2].mtxt = undefined;
    }

    var_3 = newclienthudelem( self );
    var_3.alpha = 0;
    var_3.archived = 0;
    var_3 _meth_834D( "MAG Menu IW Zombies" );
    var_3 clearalltextafterhudelem();
    var_3 destroy();
    level.mag_seen = [];
    level.mag_seen[0] = "MAG Menu IW Zombies";

    for ( var_0 = 0; var_0 < level.players.size; var_0++ )
    {
        var_1 = level.players[var_0];

        if ( var_1 == self || !isdefined( var_1.mag_hud ) || var_1.mag_hud.size == 0 || !var_1.mag_open )
            continue;

        var_4 = var_1 mm_page_list();
        var_1 mm_set( var_1.mag_title, var_4[0] );

        for ( var_2 = 0; var_2 < mm_maxrows(); var_2++ )
            var_1 mm_set( var_1.mag_rows[var_2], var_4[var_2 + 1] );

        var_1 mm_help_texts();
    }
}

mm_welcome()
{
    var_0 = self.mag_gold;
    var_1 = ( 0.035, 0.02, 0.02 );
    var_2 = 170;
    var_3 = 30;
    var_4 = [];
    var_4[0] = self mm_toast( var_2, var_3, 300, 64, var_1, 0.92, 20, "left" );
    var_4[1] = self mm_toast( var_2, var_3, 3, 64, var_0, 1, 21, "left" );
    var_4[2] = self mm_toast( var_2, var_3, 300, 2, var_0, 1, 21, "left" );
    var_4[3] = self mm_toasttext( var_2 + 14, var_3 + 16, 1.45, "objective", ( 1, 1, 1 ), "MAG Menu IW Zombies" );
    var_4[4] = self mm_toasttext( var_2 + 14, var_3 + 34, 0.95, "default", ( 0.78, 0.8, 0.79 ), "Dev By UrBaaZz & ZERTY" );
    var_4[5] = self mm_toast( var_2 + 300, var_3 + 4, 290, 58, var_1, 1, 23, "right" );
    var_4[6] = self mm_toast( var_2 + 10, var_3 + 7, 2, 50, var_0, 1, 24, "left" );
    var_4[7] = self mm_toasttext( var_2 + 14, var_3 + 51, 0.95, "default", ( 0.9, 0.92, 0.9 ), "Press [{+frag}] & [{+usereload}] to Open" );
    var_4[3].glowcolor = var_0;
    var_4[3].glowalpha = 0.9;

    for ( var_5 = 0; var_5 < var_4.size; var_5++ )
    {
        var_6 = var_4[var_5];
        var_6.y -= 14;
        var_6 moveovertime( 0.35 );
        var_6 fadeovertime( 0.35 );
        var_6.y += 14;
        var_6.alpha = var_6.mmalpha;
    }

    var_4[2] setshader( "white", 1, 2 );
    var_4[2] scaleovertime( 0.45, 300, 2 );
    wait 0.45;
    var_4[5] scaleovertime( 1.3, 1, 58 );
    var_4[6] moveovertime( 1.3 );
    var_4[6].x = var_2 + 298;
    wait 1.3;

    for ( var_7 = 0; var_7 < 6; var_7++ )
    {
        var_4[6] fadeovertime( 0.15 );
        var_4[6].alpha = var_7 % 2;
        wait 0.2;
    }

    var_4[3] fadeovertime( 0.25 );
    var_4[3].glowalpha = 0.2;
    wait 2.6;
    self mm_toast_out();
}

mm_discord()
{
    var_0 = ( 0.2, 1, 0.2 );
    var_1 = [];
    var_1[0] = self mm_toasttext( 0, -12, 1.15, "default", var_0, "Join our Discord for updates" );
    var_1[1] = self mm_toasttext( 0, 12, 1.05, "default", var_0, "discord.gg/FYHewFgZkb" );

    for ( var_2 = 0; var_2 < var_1.size; var_2++ )
    {
        var_3 = var_1[var_2];
        var_3.horzalign = "center";
        var_3.vertalign = "middle";
        var_3.alignx = "center";
        var_3.glowcolor = var_0;
        var_3.glowalpha = 0.25;
        var_3 fadeovertime( 0.35 );
        var_3.alpha = 1;
    }

    wait 7;
    self mm_toast_out();
}

mm_toast_out()
{
    for ( var_0 = 0; var_0 < self.mag_cards.size; var_0++ )
    {
        var_1 = self.mag_cards[var_0];
        var_1 moveovertime( 0.4 );
        var_1 fadeovertime( 0.4 );
        var_1.y -= 14;
        var_1.alpha = 0;
    }

    wait 0.45;
    self mm_cards_clear();
}

mm_toast( var_0, var_1, var_2, var_3, var_4, var_5, var_6, var_7 )
{
    var_8 = newclienthudelem( self );
    var_8.horzalign = "left";
    var_8.vertalign = "top";
    var_8.alignx = var_7;
    var_8.aligny = "top";
    var_8.x = var_0;
    var_8.y = var_1;
    var_8.color = var_4;
    var_8.alpha = 0;
    var_8.mmalpha = var_5;
    var_8.sort = var_6;
    var_8.foreground = 1;
    var_8.archived = 0;
    var_8.hidewheninmenu = 1;
    var_8 setshader( "white", var_2, var_3 );
    self.mag_cards[self.mag_cards.size] = var_8;
    return var_8;
}

mm_toasttext( var_0, var_1, var_2, var_3, var_4, var_5 )
{
    var_6 = newclienthudelem( self );
    var_6.horzalign = "left";
    var_6.vertalign = "top";
    var_6.alignx = "left";
    var_6.aligny = "middle";
    var_6.x = var_0;
    var_6.y = var_1;
    var_6.font = var_3;
    var_6.fontscale = var_2;
    var_6.color = var_4;
    var_6.alpha = 0;
    var_6.mmalpha = 1;
    var_6.sort = 22;
    var_6.foreground = 1;
    var_6.archived = 0;
    var_6.hidewheninmenu = 1;
    self.mag_cards[self.mag_cards.size] = var_6;
    self mm_set_free( var_6, var_5 );
    return var_6;
}

mm_aimtag_set( var_0 )
{
    self.mag_flags["aimhead"] = var_0 == "head";
    self.mag_flags["aimbody"] = var_0 == "body";
    self.mag_flags["aimfeet"] = var_0 == "feet";
}

mm_aimtag()
{
    if ( mm_flag( self, "aimbody" ) )
        return "j_spine4";

    if ( mm_flag( self, "aimfeet" ) )
        return "j_ankle_ri";

    return "j_head";
}

mm_aimpoint( var_0 )
{
    var_1 = var_0 gettagorigin( self mm_aimtag() );

    if ( isdefined( var_1 ) )
        return var_1;

    var_2 = 60;

    if ( mm_flag( self, "aimbody" ) )
        var_2 = 36;

    if ( mm_flag( self, "aimfeet" ) )
        var_2 = 6;

    return var_0.origin + ( 0, 0, var_2 );
}

mm_aimok( var_0, var_1, var_2 )
{
    if ( !isdefined( var_0 ) || var_0 == self || !isalive( var_0 ) )
        return 0;

    if ( isplayer( var_0 ) )
        return 0;

    if ( isdefined( var_0.agent_type ) && var_0.agent_type == "the_hoff" )
        return 0;

    if ( isdefined( var_0.team ) && isdefined( self.team ) && var_0.team == self.team )
        return 0;

    if ( isdefined( var_0.team ) && var_0.team == "spectator" )
        return 0;

    if ( isdefined( level.teambased ) && level.teambased && isdefined( var_0.team ) && isdefined( self.team ) && var_0.team == self.team )
        return 0;

    var_3 = self mm_aimpoint( var_0 );

    if ( !isdefined( var_3 ) )
        return 0;

    if ( !mm_flag( self, "aimunfair" ) && !mm_flag( self, "aimfar" ) && distancesquared( var_1, var_3 ) > 16000000 )
        return 0;

    if ( !mm_flag( self, "aimunfair" ) && mm_flag( self, "aimvis" ) && !sighttracepassed( var_1, var_3, 0, self, var_0 ) )
        return 0;

    return 1;
}

mm_aimtarget( var_0, var_1 )
{
    var_2 = undefined;
    var_3 = 999999999;

    for ( var_4 = 0; var_4 < level.players.size; var_4++ )
    {
        var_5 = level.players[var_4];

        if ( !self mm_aimok( var_5, var_0, var_1 ) )
            continue;

        var_6 = distancesquared( var_0, var_5.origin );

        if ( var_6 < var_3 )
        {
            var_3 = var_6;
            var_2 = var_5;
        }
    }

    if ( isdefined( level.agentarray ) )
    {
        for ( var_4 = 0; var_4 < level.agentarray.size; var_4++ )
        {
            var_7 = level.agentarray[var_4];

            if ( !isdefined( var_7 ) )
                continue;

            if ( isdefined( var_7.isactive ) && !var_7.isactive )
                continue;

            if ( !self mm_aimok( var_7, var_0, var_1 ) )
                continue;

            var_6 = distancesquared( var_0, var_7.origin );

            if ( var_6 < var_3 )
            {
                var_3 = var_6;
                var_2 = var_7;
            }
        }
    }

    return var_2;
}

mm_aimloop()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );
    self.mag_aimshots = 0;
    self thread mm_aimfire();
    var_0 = 0;

    for (;;)
    {
        wait 0.05;
        var_1 = self.mag_aimshots != var_0;
        var_0 = self.mag_aimshots;

        if ( !mm_flag( self, "aim" ) || self.mag_open )
            continue;

        var_2 = self adsbuttonpressed();
        var_3 = mm_flag( self, "aimsilent" );
        var_4 = mm_flag( self, "aimunfair" );

        if ( ( var_3 || var_4 ) && !var_1 )
            continue;

        if ( !var_3 && !var_4 && !( var_2 || mm_flag( self, "aimauto" ) ) )
            continue;

        var_5 = self getvieworigin();
        var_6 = self mm_aimtag();
        var_7 = self mm_aimtarget( var_5, var_6 );

        if ( !isdefined( var_7 ) )
            continue;

        var_8 = self mm_aimpoint( var_7 );

        if ( var_4 )
        {
            self mm_unfair_hit( var_7, var_5, var_8 );
            continue;
        }

        if ( !var_3 )
        {
            self setplayerangles( vectortoangles( var_8 - var_5 ) );
            continue;
        }

        var_9 = self getcurrentweapon();

        if ( var_9 != "none" && var_9 != "" )
            magicbullet( var_9, var_5, var_8, self );
    }
}

mm_unfair_hit( var_0, var_1, var_2 )
{
    if ( !isdefined( var_0 ) || !isalive( var_0 ) )
        return;

    var_3 = self getcurrentweapon();

    if ( var_3 == "none" || var_3 == "" )
        return;

    var_4 = int( var_0.health + 10000 );

    if ( isplayer( var_0 ) )
    {
        if ( !isdefined( level.callbackplayerdamage ) )
            return;

        var_5 = vectornormalize( var_2 - var_1 );
        var_0 [[ level.callbackplayerdamage ]]( self, self, var_4, 0, "MOD_RIFLE_BULLET", var_3, var_2, var_5, "head", 0, 0, self mm_aimtag() );
    }
    else
        var_0 _meth_80B0( var_4, var_2, self, self, "MOD_RIFLE_BULLET", var_3 );
}

mm_aimfire()
{
    self endon( "disconnect" );
    self endon( "death" );
    self endon( "mag_reset" );

    for (;;)
    {
        self waittill( "weapon_fired" );
        self.mag_aimshots++;
    }
}

mm_jumpcmd()
{
    self endon( "disconnect" );
    self.mag_jump_held = 0;
    self notifyonplayercommand( "mag_jump_down", "+gostand" );
    self notifyonplayercommand( "mag_jump_up", "-gostand" );
    self thread mm_jumprelease();

    for (;;)
    {
        self waittill( "mag_jump_down" );
        self.mag_jump_held = 1;
    }
}

mm_jumprelease()
{
    self endon( "disconnect" );

    for (;;)
    {
        self waittill( "mag_jump_up" );
        self.mag_jump_held = 0;
    }
}

mm_meleecmd()
{
    self endon( "disconnect" );
    self notifyonplayercommand( "mag_melee_key", "+melee" );

    for (;;)
    {
        self waittill( "mag_melee_key" );
        self.mag_meleecmd = 1;
    }
}

mm_flying()
{
    return mm_flag( self, "ufo" ) || isdefined( self.mag_ufobind_active ) && self.mag_ufobind_active;
}

mm_flight_update()
{
    var_0 = self mm_flying();

    if ( var_0 == self.mag_flight_active )
        return;

    self.mag_flight_active = var_0;
    self.mag_ufopos = self.origin;
    self setmovespeedscale( self mm_speed() );

    if ( var_0 )
        self getradiuspathsighttestnodes();
    else
    {
        self _meth_8366( ( 0, 0, 0 ) );

        if ( !mm_flag( self, "noweap" ) )
            self enableweapons();

        self.mag_nofall = 1;
        self thread mm_nofall_end();
    }
}

mm_giveweapon( weapon )
{
    if ( isdefined( self.mag_weaponbusy ) && self.mag_weaponbusy )
        return;

    if ( isdefined( self.playingweaponflourish ) && self.playingweaponflourish )
    {
        self iprintlnbold( "^3Wait for the weapon animation to finish" );
        return;
    }

    weapon = mm_weaponattachments( weapon );

    if ( self hasweapon( weapon ) )
    {
        self givemaxammo( weapon );
        self switchtoweapon( weapon );
        return;
    }

    self.mag_weaponbusy = 1;
    var_current = self getcurrentweapon();

    // ADD the weapon first, preserving the player's current loadout. The game
    // enforces the 2/3-weapon slot limit itself — we only intervene if it
    // refuses, by dropping a single spare slot and retrying.
    self mm_giveraw( weapon );

    if ( !self hasweapon( weapon ) )
    {
        // Hit the weapon limit: drop ONE spare primary (prefer not the weapon
        // in hands) to free a slot, then retry. This keeps the limit intact
        // instead of wiping the whole loadout down to a single weapon.
        var_primaries = self getweaponslistprimaries();
        var_dropped = undefined;

        for ( var_i = 0; var_i < var_primaries.size; var_i++ )
        {
            if ( var_primaries[var_i] != var_current )
            {
                var_dropped = self mm_weaponsnapshot( var_primaries[var_i] );
                self _meth_83B8( var_primaries[var_i] );
                break;
            }
        }

        if ( !isdefined( var_dropped ) && var_current != "none" && var_current != "" )
        {
            var_dropped = self mm_weaponsnapshot( var_current );
            self _meth_83B8( var_current );
        }

        self mm_giveraw( weapon );

        if ( !self hasweapon( weapon ) )
        {
            if ( isdefined( var_dropped ) )
                self mm_weaponrestore( var_dropped );

            self.mag_weaponbusy = 0;
            self iprintlnbold( "^1Give failed ^7- previous weapons restored" );
            return;
        }
    }

    self givemaxammo( weapon );
    self switchtoweapon( weapon );
    self.mag_weaponbusy = 0;
}

mm_giveraw( var_0 )
{
    var_1 = 0;

    if ( issubstr( var_0, "_akimbo" ) )
        var_1 = 1;

    self giveweapon( var_0 );
}

mm_weaponsnapshot( var_0 )
{
    var_1 = spawnstruct();
    var_1.name = var_0;
    var_1.clip = self getweaponammoclip( var_0 );
    var_1.stock = self getweaponammostock( var_0 );

    if ( issubstr( var_0, "_akimbo" ) )
        var_1.left = self getweaponammoclip( var_0, "left" );

    return var_1;
}

mm_weaponrestore( var_0 )
{
    self mm_giveraw( var_0.name );

    if ( !self hasweapon( var_0.name ) )
        return;

    self setweaponammoclip( var_0.name, var_0.clip );
    self setweaponammostock( var_0.name, var_0.stock );

    if ( isdefined( var_0.left ) )
        self setweaponammoclip( var_0.name, var_0.left, "left" );
}

mm_weaponlabel( var_0, var_1 )
{
    return var_1;
}

mm_weaponattachments( var_0 )
{
    return var_0;
}

mm_variantmenus()
{

}

mm_variantcategory( var_0 )
{
    return;
}

mm_variantfamily( var_0 )
{
    return;
}

mm_stripvariant( var_0 )
{
    var_1 = strtok( "loot;gold;atlas;blops2;ghosts", ";" );

    for ( var_2 = 0; var_2 < var_0.size; var_2++ )
    {
        for ( var_3 = 0; var_3 < var_1.size; var_3++ )
        {
            if ( var_2 + var_1[var_3].size <= var_0.size && getsubstr( var_0, var_2, var_2 + var_1[var_3].size ) == var_1[var_3] )
                return getsubstr( var_0, 0, var_2 );
        }
    }

    return var_0;
}

mm_money()
{
    return self getrankedplayerdata( "cp", "alienSession", "currency" );
}

mm_money_set( amount, mode )
{
    if ( amount < 0 )
        amount = 0;

    if ( !isdefined( self.maxcurrency ) || amount > self.maxcurrency )
        self.maxcurrency = int( amount );

    self setrankedplayerdata( "cp", "alienSession", "currency", int( amount ) );
    level notify( "currency_changed" );
}

mm_zombies()
{
    var_0 = [];

    if ( !isdefined( level.agentarray ) )
        return var_0;

    for ( var_1 = 0; var_1 < level.agentarray.size; var_1++ )
    {
        var_2 = level.agentarray[var_1];

        if ( !isdefined( var_2 ) || !isdefined( var_2.isactive ) || !var_2.isactive || !isalive( var_2 ) )
            continue;

        if ( isdefined( level.enemyteam ) && isdefined( var_2.team ) && var_2.team != level.enemyteam )
            continue;

        var_0[var_0.size] = var_2;
    }

    return var_0;
}

mm_zkill()
{
    var_0 = mm_zombies();

    for ( var_1 = 0; var_1 < var_0.size; var_1++ )
        var_0[var_1] _meth_80B0( var_0[var_1].health + 10000, var_0[var_1].origin, self, self, "MOD_SUICIDE" );

    self iprintlnbold( "^1" + var_0.size + " ^7zombies killed" );
}

mm_zfreeze()
{
    var_0 = !( isdefined( level.mag_lobby["zfreeze"] ) && level.mag_lobby["zfreeze"] );
    level.mag_lobby["zfreeze"] = var_0;
    level.mag_lobby["lobby_zfreeze"] = var_0;

    if ( var_0 )
    {
        level thread mm_zfreeze_loop();
        self iprintlnbold( "^2Zombies frozen" );
    }
    else
    {
        level notify( "mag_zfreeze_end" );
        self iprintlnbold( "^1Zombies unfrozen" );
    }
}

mm_zfreeze_loop()
{
    level notify( "mag_zfreeze_end" );
    level endon( "mag_zfreeze_end" );
    level endon( "game_ended" );

    for (;;)
    {
        var_0 = mm_zombies();

        for ( var_1 = 0; var_1 < var_0.size; var_1++ )
        {
            if ( !isdefined( var_0[var_1].mag_freezepos ) )
                var_0[var_1].mag_freezepos = var_0[var_1].origin;

            var_0[var_1] setorigin( var_0[var_1].mag_freezepos );
        }

        wait 0.05;
    }
}

mm_zspawns()
{
    var_0 = !( isdefined( level.mag_lobby["zspawnoff"] ) && level.mag_lobby["zspawnoff"] );
    level.mag_lobby["zspawnoff"] = var_0;
    level.mag_lobby["lobby_zspawnoff"] = var_0;

    if ( var_0 )
    {
        // The engine's spawn loop checks both fields (zombies_paused is used
        // by quests/bosses, nuke_zombies_paused by the nuke power-up).
        level.zombies_paused = 1;
        level.nuke_zombies_paused = 1;
        self iprintlnbold( "^1Zombie spawns paused" );
    }
    else
    {
        level.zombies_paused = 0;
        level.nuke_zombies_paused = undefined;
        self iprintlnbold( "^2Zombie spawns resumed" );
    }
}

mm_zteleport( index )
{
    var_1 = mm_zombies();
    var_2 = self getplayerangles();
    var_3 = anglestoforward( ( 0, var_2[1], 0 ) );
    var_4 = anglestoforward( ( 0, var_2[1] + 90, 0 ) );
    var_5 = self.origin;

    if ( index )
        var_5 = self.origin + var_3 * 250;

    for ( var_6 = 0; var_6 < var_1.size; var_6++ )
    {
        var_7 = ( var_6 % 5 - 2 ) * 40;
        var_8 = int( var_6 / 5 ) * 40;
        var_9 = var_5 + var_4 * var_7 + var_3 * var_8;

        if ( !index )
            var_9 = var_5 + var_3 * ( 80 + var_8 ) + var_4 * var_7;

        var_1[var_6].mag_freezepos = var_9;
        var_1[var_6] setorigin( var_9 );
    }

    self iprintlnbold( "^2" + var_1.size + " ^7zombies teleported" );
}

mm_setround( round )
{
    if ( !isdefined( level.wave_num ) )
        return;

    if ( round < 1 )
        round = 1;

    if ( round > 9999 )
        round = 9999;

    level.wave_num = round;

    for ( var_1 = 0; var_1 < level.players.size; var_1++ )
        level.players[var_1] setclientomnvar( "zombie_wave_number", round );

    self iprintlnbold( "^2Round set to ^7" + round );
}

mm_opendoors()
{
    self endon( "disconnect" );

    if ( self != level.mag_host )
        return;

    if ( isdefined( level.mag_doorbusy ) && level.mag_doorbusy )
        return;

    if ( !isdefined( level.all_interaction_structs ) || !isdefined( level.interactions ) )
    {
        self iprintlnbold( "^1Door interactions are not ready" );
        return;
    }

    level.mag_doorbusy = 1;
    self mm_power();
    wait 3;
    var_0 = level.all_interaction_structs;
    var_1 = [];
    var_2 = 0;

    for ( var_3 = 0; var_3 < var_0.size; var_3++ )
    {
        var_4 = var_0[var_3];

        if ( !isdefined( var_4 ) || !isdefined( var_4.script_noteworthy ) )
            continue;

        var_5 = var_4.script_noteworthy;

        if ( !isdefined( level.interactions[var_5] ) )
            continue;

        var_6 = level.interactions[var_5];

        if ( !isdefined( var_6.activation_func ) || !isdefined( var_6.spend_type ) )
            continue;

        if ( var_6.spend_type != "door_buy" && var_6.spend_type != "team_door_buy" )
            continue;

        var_7 = 0;

        for ( var_8 = 0; var_8 < level.current_interaction_structs.size; var_8++ )
        {
            if ( var_4 == level.current_interaction_structs[var_8] )
                var_7 = 1;
        }

        if ( !var_7 )
            continue;

        var_9 = var_5 + "_" + var_3;

        if ( isdefined( var_4.target ) )
            var_9 = var_4.target;

        if ( isdefined( var_1[var_9] ) )
            continue;

        var_1[var_9] = 1;

        if ( var_6.spend_type == "team_door_buy" )
        {
            for ( var_10 = 0; var_10 < 4; var_10++ )
            {
                level [[ var_6.activation_func ]]( var_4, self );
                wait 0.05;
            }
        }
        else
            level [[ var_6.activation_func ]]( var_4, self );

        var_2++;
        wait 0.1;
    }

    if ( isdefined( level.flag ) && isdefined( level.flag["first_door_opened"] ) )
    {
        level.flag["first_door_opened"] = 1;
        level notify( "first_door_opened" );
    }

    level.mag_doorbusy = 0;
    self iprintlnbold( "^2Area doors opened ^7: " + var_2 );
}

mm_power()
{
    if ( self != level.mag_host )
        return;

    if ( !isdefined( level.generators ) || !isdefined( level.interactions ) || !isdefined( level.interactions["generator"] ) || !isdefined( level.interactions["generator"].activation_func ) )
    {
        self iprintlnbold( "^1Generators are not ready" );
        return;
    }

    var_0 = 0;

    for ( var_1 = 0; var_1 < level.generators.size; var_1++ )
    {
        var_2 = level.generators[var_1];

        if ( !isdefined( var_2 ) )
            continue;

        if ( isdefined( var_2.powered_on ) && var_2.powered_on )
            continue;

        if ( isdefined( var_2.mag_power_requested ) && var_2.mag_power_requested )
            continue;

        var_2.mag_power_requested = 1;
        level thread [[ level.interactions["generator"].activation_func ]]( var_2, self );
        var_0++;
        wait 0.1;
    }

    self iprintlnbold( "^2Generator requests sent ^7: " + var_0 );
}

mm_bonus( bonus )
{
    self endon( "disconnect" );

    if ( bonus == "nuke" )
    {
        self mm_zkill();
        return;
    }

    if ( bonus == "ammo" )
    {
        for ( var_1 = 0; var_1 < level.players.size; var_1++ )
            level.players[var_1] mm_refill();

        level notify( "pick_up_max_ammo" );
        return;
    }

    if ( bonus == "fire_sale" )
    {
        if ( isdefined( level.fire_sale_func ) )
            level thread [[ level.fire_sale_func ]]( "fire_30", 30, gettime() );

        return;
    }

    if ( bonus == "insta_kill" )
        bonus = "instakill";

    if ( bonus == "double_points" )
        bonus = "double_money";

    if ( !isdefined( level.power_up_func ) || !isdefined( level.power_up_func[bonus] ) )
        return;

    level thread mm_timedbonus( bonus );
}

// Advanced one-shot features built from the game's own fields and natives.
// All level fields below were recovered from the decompiled game scripts and
// confirmed against the compiler's name table. isdefined() guards keep a
// missing field on a given map a harmless no-op.
mm_advanced( mode )
{
    self endon( "disconnect" );
    self endon( "death" );
    level endon( "game_ended" );

    if ( mode == "doublepoints" )
    {
        level.cash_scalar = 2;
        if ( !isdefined( level.active_power_ups ) )
            level.active_power_ups = [];
        level.active_power_ups["double_money"] = 1;

        for ( var_i = 0; var_i < level.players.size; var_i++ )
            level.players[var_i].double_money = 1;

        self iprintlnbold( "^2Permanent ^7Double Points" );
        return;
    }

    if ( mode == "bossinstakill" )
    {
        // Clearing the immune list makes bosses/specials insta-killable.
        level.instakillimmune = [];
        level.insta_kill = 1;
        self iprintlnbold( "^2Instakill ^7now hits bosses & specials" );
        return;
    }

    if ( mode == "unlimitedgums" )
    {
        level.unlimited_fnf = 1;
        self iprintlnbold( "^2Unlimited ^7gobblegums" );
        return;
    }

    if ( mode == "pap2start" )
    {
        level.pap_max = 3;
        self iprintlnbold( "^2Pack-a-Punch 2 ^7from start" );
        return;
    }

    if ( mode == "nolotdrops" )
    {
        level.no_loot_drop = 1;
        self iprintlnbold( "^1Loot drops ^7disabled" );
        return;
    }

    if ( mode == "eternaldrops" )
    {
        level.loot_time_out = 99999;
        self iprintlnbold( "^2Drops ^7never despawn" );
        return;
    }

    if ( mode == "selfrevive" )
    {
        self.soul_power_earned = 0;
        self.soul_power_displayed = 0;
        self setclientomnvar( "zombie_afterlife_soul_power_needed", -1 );
        self iprintlnbold( "^2Self-Revive ^7given" );
        return;
    }

    if ( mode == "slowmo" )
    {
        setslowmotion( 0.3, 999, 0 );
        self iprintlnbold( "^2Bullet time ^7enabled" );
        return;
    }

    if ( mode == "fastmo" )
    {
        setslowmotion( 2, 999, 0 );
        self iprintlnbold( "^2Fast motion ^7enabled" );
        return;
    }

    if ( mode == "normalspeed" )
    {
        setslowmotion( 1, 1, 0 );
        self iprintlnbold( "^2Normal speed ^7restored" );
        return;
    }

    if ( mode == "quake" )
    {
        earthquake( 0.5, 3, self.origin, 2500 );
        return;
    }

    if ( mode == "nukefx" )
    {
        if ( isdefined( level._effect ) && isdefined( level._effect["big_explo"] ) )
            playfx( level._effect["big_explo"], self.origin );

        self iprintlnbold( "^1NUKE FX" );
        return;
    }

    // ---- Intrusive map-script calls (host only, guarded) -------------------
    if ( self != level.mag_host )
    {
        self iprintlnbold( "^1Host only" );
        return;
    }

    if ( mode == "aicleanup" )
    {
        if ( isdefined( level.ai_cleanup_func ) )
            level thread [[ level.ai_cleanup_func ]]();
        else
            self mm_zkill();
        return;
    }

    if ( mode == "spawnspecial" )
    {
        if ( isdefined( level.special_zombie_spawn_func ) )
            level thread [[ level.special_zombie_spawn_func ]]( 5 );
        else
            self iprintlnbold( "^1Not available on this map" );
        return;
    }

    if ( mode == "boss" )
    {
        if ( isdefined( level.boss_spawn_func ) )
            level thread [[ level.boss_spawn_func ]]();
        else
            self iprintlnbold( "^1Not available on this map" );
        return;
    }

    if ( mode == "event" )
    {
        if ( isdefined( level.available_event_func ) && isdefined( level.event_funcs_start ) )
        {
            var_ev = [[ level.available_event_func ]]( level.wave_num );

            if ( isdefined( var_ev ) )
                level thread [[ level.event_funcs_start ]]( var_ev );
        }
        else
            self iprintlnbold( "^1Events not available on this map" );
        return;
    }

    if ( mode == "gns" )
    {
        if ( isdefined( level.ghost_n_skull_reactivate_func ) )
            level thread [[ level.ghost_n_skull_reactivate_func ]]();
        else
            self iprintlnbold( "^1Not available on this map" );
        return;
    }

    if ( mode == "mephisto" )
    {
        if ( isdefined( level.debugdlc4boss ) )
            level thread [[ level.debugdlc4boss ]]();
        else
            self iprintlnbold( "^1Only on Beast from Beyond" );
        return;
    }
}

mm_perklabel( perk )
{
    if ( perk == "perk_machine_tough" )
        return "Tuff 'Nuff";

    if ( perk == "perk_machine_revive" )
        return "Up 'N Atoms";

    if ( perk == "perk_machine_flash" )
        return "Quickies";

    if ( perk == "perk_machine_more" )
        return "Mule Munchies";

    if ( perk == "perk_machine_rat_a_tat" )
        return "Bang Bangs";

    if ( perk == "perk_machine_run" )
        return "Racin' Stripes";

    if ( perk == "perk_machine_fwoosh" )
        return "Trail Blazers";

    if ( perk == "perk_machine_smack" )
        return "Slappy Taffy";

    if ( perk == "perk_machine_zap" )
        return "Blue Bolts";

    if ( perk == "perk_machine_boom" )
        return "Bombstoppers";

    if ( perk == "perk_machine_deadeye" )
        return "Deadeye Dewdrops";

    if ( perk == "perk_machine_change" )
        return "Change Chews";

    if ( perk.size > 13 && getsubstr( perk, 0, 13 ) == "perk_machine_" )
        return getsubstr( perk, 13, perk.size );

    return perk;
}

mm_allperks()
{
    self endon( "disconnect" );

    if ( !isdefined( level.coop_perk_callbacks ) )
        return;

    var_0 = getarraykeys( level.coop_perk_callbacks );

    for ( var_1 = 0; var_1 < var_0.size; var_1++ )
    {
        self mm_terminalperk( var_0[var_1] );
        wait 0.1;
    }
}

mm_timedbonus( var_0 )
{
    level notify( "mag_bonus_" + var_0 );
    level endon( "mag_bonus_" + var_0 );
    level endon( "game_ended" );

    if ( var_0 == "instakill" )
    {
        level.mag_instakill_until = gettime() + 30000;
        level.insta_kill = 1;
    }

    if ( var_0 == "double_money" )
        level.cash_scalar = 2;

    for ( var_1 = 0; var_1 < level.players.size; var_1++ )
        level thread [[ level.power_up_func[var_0] ]]( level.players[var_1] );

    wait 30;
    var_2 = isdefined( level.active_power_ups ) && isdefined( level.active_power_ups[var_0] ) && level.active_power_ups[var_0];

    if ( var_2 )
        return;

    if ( var_0 == "instakill" )
        level.insta_kill = undefined;

    if ( var_0 == "double_money" )
        level.cash_scalar = 1;

    for ( var_1 = 0; var_1 < level.players.size; var_1++ )
    {
        var_3 = level.players[var_1];

        if ( var_0 == "instakill" && !mm_flag( var_3, "instakill" ) )
            var_3.instakill = undefined;

        if ( var_0 == "double_money" )
            var_3.double_money = undefined;
    }
}

mm_terminalperk( var_0 )
{
    self endon( "disconnect" );

    if ( !isdefined( level.coop_perk_callbacks ) || !isdefined( level.coop_perk_callbacks[var_0] ) )
        return;

    if ( !isdefined( level.coop_perk_callbacks[var_0].set ) )
        return;

    if ( !isdefined( self.zombies_perks ) )
        self.zombies_perks = [];

    if ( isdefined( self.zombies_perks[var_0] ) && self.zombies_perks[var_0] )
        return;

    self.zombies_perks[var_0] = 1;
    self [[ level.coop_perk_callbacks[var_0].set ]]();
    var_1 = tablelookup( "cp/zombies/zombie_perks_bit_mask_table.csv", 1, var_0, 0 );

    if ( var_1 != "" && int( var_1 ) > 0 && int( var_1 ) <= 32 )
        self setclientomnvarbit( "zm_active_perks", int( var_1 ) - 1, 1 );

    self iprintlnbold( "^2Perk applied: ^7" + mm_perklabel( var_0 ) );
}

mm_perkcost( var_0 )
{
    var_1 = [ 0, 100, 200, 250, 300, 400, 500, 600, 700, 750, 800, 900, 1000, 1250, 1500, 1750, 2000, 2500, 3000, 4000, 5000 ];
    var_2 = [ 0, 200, 300, 400, 500, 600, 750, 800, 900, 1000, 1250, 1500, 1500, 1750, 2000, 2500, 2500, 3000, 4000, 5000, 5000 ];

    for ( var_3 = 0; var_3 < var_1.size; var_3++ )
    {
        if ( var_0 == var_1[var_3] )
            return var_2[var_3];
    }

    return 1000;
}
