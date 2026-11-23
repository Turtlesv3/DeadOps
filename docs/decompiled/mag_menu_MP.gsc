// ============================================================================
// DeadOps MAG Menu - IW7 Multiplayer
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
//         Read docs/MENU_REFERENCE.md for the full option/action listing.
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

    if ( getdvarint( "mag_ranked" ) == 1 )
        mm_ranked_apply( 1 );

    level thread mm_damage_setup();
    level thread mm_connections();
}

mm_connections()
{
    for (;;)
    {
        level waittill( "connected", player );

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
        player.mag_theme = 1;
        player.mag_position = 2;
        player.mag_welcomed = 0;
        player.mag_crouched = 0;
        player thread mm_backcmd();
        player thread mm_spawns();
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
    self mm_sub( "master", "Account & Unlocks", "account" );
    self mm_sub( "master", "Messages", "messages" );

    if ( access >= 2 )
        self mm_sub( "master", "VIP Options", "vip" );

    if ( access >= 3 )
        self mm_sub( "master", "Admin Options", "admin" );

    if ( access >= 3 )
        self mm_sub( "master", "All Players", "all" );

    if ( access >= 4 )
        self mm_sub( "master", "Host Options", "host" );

    if ( access >= 4 )
        self mm_sub( "master", "Bots Options", "bots" );

    if ( access >= 4 )
        self mm_sub( "master", "Players List", "players" );

    if ( access >= 4 )
        self mm_sub( "master", "PSN Trophies", "psn_trophies" );

    self mm_sub( "master", "Menu Settings", "menu_settings" );


    self mm_addmenu( "psn_trophies", "PSN TROPHIES", "master" );
    self mm_addoption( "psn_trophies", "Unlock All Trophies", "trophies", "all", "" );
    self mm_addmenu( "player_options", "PLAYER OPTIONS", "master" );
    self mm_addoption( "player_options", "God Mod", "toggle", "god", "god" );
    self mm_addoption( "player_options", "Invisible", "toggle", "inv", "inv" );
    self mm_addoption( "player_options", "Infinite Ammo", "toggle", "ammo", "ammo" );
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
    // Time manipulation / screen effects (engine natives, all maps).
    self mm_addoption( "fun", "Slow Motion (Bullet Time)", "adv", "slowmo", "" );
    self mm_addoption( "fun", "Fast Motion", "adv", "fastmo", "" );
    self mm_addoption( "fun", "Normal Speed", "adv", "normalspeed", "" );
    self mm_addoption( "fun", "Earthquake", "adv", "quake", "" );
    self mm_addmenu( "weapons", "WEAPONS", "master" );
    self mm_addoption( "weapons", "Infinite Ammo", "toggle", "ammo", "ammo" );
    self mm_addoption( "weapons", "Refill Current Weapon", "refill", "", "" );
    self mm_addoption( "weapons", "Max Ammo Stock", "maxstock", "", "" );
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
    self mm_addoption( "aimbot", "Target Bots Only", "toggle", "aimbots", "aimbots" );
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
    self mm_addmenu( "messages", "MESSAGE OPTIONS", "master" );
    self mm_addoption( "messages", "MAG Menu", "message", "This Is ^2MAG Menu IW <3", "" );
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
    self mm_addmenu( "host", "HOST OPTIONS", "master" );
    self mm_addoption( "host", "Lobby God Mode", "lobby", "god", "lobby_god" );
    self mm_addoption( "host", "Lobby Infinite Ammo", "lobby", "ammo", "lobby_ammo" );
    self mm_addoption( "host", "Lobby Super Jump", "lobby", "sjump", "lobby_sjump" );
    self mm_addoption( "host", "Lobby Multi Jumps", "lobby", "mj", "lobby_mj" );
    self mm_addoption( "host", "Lobby Super Speed", "lobby", "speed", "lobby_speed" );
    self mm_addoption( "host", "Lobby Moon Gravity", "lobby", "moon", "lobby_moon" );
    self mm_addoption( "host", "Give Menu To Everyone", "allaccess", 1, "" );
    self mm_addoption( "host", "Remove Menu From Everyone", "allaccess", 0, "" );
    self mm_addoption( "host", "Kick Everyone", "kickall", "", "" );
    self mm_addoption( "host", "Ranked Match (XP / Stats)", "ranked", "", "lobby_ranked" );
    self mm_addoption( "host", "Force Host", "forcehost", "", "lobby_forcehost" );
    self mm_addoption( "host", "Make Unlimited", "unlimited", "", "" );
    self mm_addoption( "host", "End Game", "endgame", "", "" );
    self mm_addoption( "host", "Fast Restart", "restart", "", "" );
    self mm_addmenu( "bots", "BOTS OPTIONS", "master" );
    self mm_addoption( "bots", "Add 1 Bot", "bots_add", 1, "" );
    self mm_addoption( "bots", "Add 3 Bots", "bots_add", 3, "" );
    self mm_addoption( "bots", "Add 5 Bots", "bots_add", 5, "" );
    self mm_addoption( "bots", "Fill Lobby", "bots_add", 17, "" );
    self mm_addoption( "bots", "Kick All Bots", "bots_kick", "", "" );
    self mm_addoption( "bots", "Teleport Bots To Me", "bots_do", "tome", "" );
    self mm_addoption( "bots", "Freeze / Unfreeze Bots", "bots_do", "freeze", "" );
    self mm_addoption( "bots", "Kill All Bots", "bots_do", "kill", "" );
    self mm_addoption( "bots", "Count Bots", "bots_do", "count", "" );
    self mm_addmenu( "account", "ACCOUNT & UNLOCKS", "master" );
    self mm_addoption( "account", "Max Level + Max Prestige", "rankset", "max", "" );
    self mm_sub( "account", "Select Prestige", "acc_prestige" );
    self mm_sub( "account", "Select Level", "acc_level" );
    self mm_addoption( "account", "Unlock All (Challenges / Cards)", "unlockall", "", "" );
    self mm_addmenu( "acc_prestige", "SELECT PRESTIGE", "account" );
    self mm_addoption( "acc_prestige", "No Prestige", "prestigeset", 0, "" );

    for ( var_1 = 1; var_1 <= mm_maxprestige(); var_1++ )
        self mm_addoption( "acc_prestige", "Prestige " + var_1, "prestigeset", var_1, "" );

    self mm_addoption( "acc_prestige", "Max Prestige", "prestigeset", -1, "" );
    self mm_addmenu( "acc_level", "SELECT LEVEL", "account" );
    self mm_addoption( "acc_level", "Level 1", "levelset", 0, "" );

    for ( var_1 = 10; var_1 <= mm_maxrank(); var_1 += 10 )
        self mm_addoption( "acc_level", "Level " + var_1, "levelset", var_1 - 1, "" );

    self mm_addoption( "acc_level", "Max Level (" + ( mm_maxrank() + 1 ) + ")", "levelset", -1, "" );
    self mm_addmenu( "menu_settings", "MENU SETTINGS", "master" );
    self mm_sub( "menu_settings", "Menu Theme", "menu_theme" );
    self mm_sub( "menu_settings", "Menu Position", "menu_pos" );
    self mm_addmenu( "menu_theme", "MENU THEME", "menu_settings" );
    self mm_addoption( "menu_theme", "Tactical Green", "theme", 0, "" );
    self mm_addoption( "menu_theme", "Arctic Blue", "theme", 1, "" );
    self mm_addoption( "menu_theme", "Blood Red", "theme", 2, "" );
    self mm_addoption( "menu_theme", "Gold", "theme", 3, "" );
    self mm_addoption( "menu_theme", "Toxic Purple", "theme", 4, "" );
    self mm_addoption( "menu_theme", "Rainbow (animated)", "theme", 5, "" );
    self mm_addmenu( "menu_pos", "MENU POSITION", "menu_settings" );
    self mm_addoption( "menu_pos", "Left", "position", 0, "" );
    self mm_addoption( "menu_pos", "Center", "position", 1, "" );
    self mm_addoption( "menu_pos", "Right", "position", 2, "" );
}

mm_themecolor( var_0 )
{
    if ( var_0 == 1 )
        return ( 0.25, 0.75, 1 );

    if ( var_0 == 2 )
        return ( 1, 0.22, 0.22 );

    if ( var_0 == 3 )
        return ( 1, 0.78, 0.25 );

    if ( var_0 == 4 )
        return ( 0.72, 0.4, 1 );

    return ( 0.55, 0.95, 0.3 );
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

mm_buildhud()
{
    var_0 = 232;
    self.mag_w = var_0;
    self.mag_bg = self mm_hud( 0, 0, var_0, 196, ( 0.02, 0.035, 0.03 ), 0.9, 1 );
    self.mag_head = self mm_hud( 0, 0, var_0, 42, ( 0.07, 0.08, 0.09 ), 0.96, 2 );
    self.mag_edge = self mm_hud( -3, 0, 3, 196, self.mag_gold, 1, 3 );
    self.mag_top = self mm_hud( 0, 42, var_0, 2, self.mag_gold, 1, 4 );
    self.mag_logo = self mm_text( 12, 15, 1.42, "objective", ( 1, 1, 1 ), 1, "MAG Menu IW" );
    self.mag_logo.glowalpha = 0.55;
    self.mag_title = self mm_text( 12, 32, 0.92, "default", self.mag_gold, 1, "// MAIN OPTIONS" );
    self.mag_cursor_hud = self mm_hud( 0, 48, var_0 - 8, 18, self.mag_gold, 0.2, 4 );
    self.mag_notch = self mm_hud( 0, 48, 3, 18, self.mag_gold, 1, 5 );
    self.mag_indicator = self mm_hud( var_0 - 36, 53, 18, 8, ( 0.62, 0.66, 0.64 ), 0, 6 );
    self.mag_track = self mm_hud( var_0 - 5, 48, 2, 126, ( 1, 1, 1 ), 0.08, 4 );
    self.mag_thumb = self mm_hud( var_0 - 5, 48, 2, 40, self.mag_gold, 0.95, 5 );
    self.mag_rows = [];
    self.mag_shown = [];

    for ( var_1 = 0; var_1 < 7; var_1++ )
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
    self.mag_rowsshown = 7;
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

        var_6[var_7].y = 70 + var_6[var_7].mmy;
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
        var_5.x = var_1 + var_5.mmx;
        var_5.y = 70 + var_5.mmy;

        if ( var_0 )
        {
            var_5.x += var_3;

            if ( var_3 == 0 )
                var_5.y -= 20;

            var_5 moveovertime( 0.25 );
            var_5.x = var_1 + var_5.mmx;
            var_5.y = 70 + var_5.mmy;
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

    if ( var_2 > 7 )
    {
        var_3 = self.mag_cursor - 3;

        if ( var_3 < 0 )
            var_3 = 0;

        if ( var_3 > var_2 - 7 )
            var_3 = var_2 - 7;
    }

    self.mag_scroll = var_3;
    var_4 = var_2;

    if ( var_4 > 7 )
        var_4 = 7;

    if ( var_4 < 1 )
        var_4 = 1;

    if ( var_4 != self.mag_rowsshown )
        self mm_resize( var_4, 1 );

    self mm_page_texts();

    for ( var_5 = 0; var_5 < 7; var_5++ )
    {
        var_6 = var_3 + var_5;
        var_7 = self.mag_rows[var_5];
        var_7 moveovertime( 0.1 );
        var_7 fadeovertime( 0.1 );
        var_7.x = self.mag_base + 14;
        var_7.color = ( 0.74, 0.77, 0.76 );
        var_7.alpha = 0.7;
        var_7.glowalpha = 0;

        if ( var_6 == self.mag_cursor )
        {
            var_7.x = self.mag_base + 20;
            var_7.color = ( 1, 1, 1 );
            var_7.alpha = 1;
            var_7.glowalpha = 0.45;
        }
    }

    var_8 = 48 + ( self.mag_cursor - var_3 ) * 18;
    self.mag_cursor_hud moveovertime( 0.08 );
    self.mag_cursor_hud.y = 70 + var_8;
    self.mag_cursor_hud.alpha = 0.2;
    self.mag_notch moveovertime( 0.08 );
    self.mag_notch.y = 70 + var_8;
    var_9 = "";

    if ( self.mag_cursor < var_1.size )
        var_9 = self.mag_states[var_0][self.mag_cursor];

    self.mag_indicator.alpha = 0;

    if ( var_9 != "" )
    {
        self.mag_indicator.y = 70 + var_8 + 5;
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

    if ( var_2 > 7 )
    {
        var_11 = int( var_10 * 7 / var_2 );

        if ( var_11 < 10 )
            var_11 = 10;

        var_12 += int( ( var_10 - var_11 ) * var_3 / ( var_2 - 7 ) );
    }

    self.mag_thumb scaleovertime( 0.08, 2, var_11 );
    self.mag_thumb moveovertime( 0.08 );
    self.mag_thumb.y = 70 + var_12;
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

    for ( var_0 = 0; var_0 < 7; var_0++ )
        self.mag_rows[var_0].glowcolor = self.mag_gold;

    if ( self.mag_indicator.alpha > 0.5 )
        self.mag_indicator.color = self.mag_gold;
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
                self mm_visibility( 0 );
            else
                self mm_open();

            wait 0.25;

            while ( self usebuttonpressed() )
                wait 0.05;
        }

        if ( !self.mag_open )
        {
            self.mag_backcmd = 0;
            self.mag_meleecmd = 0;
        }

        if ( self.mag_open )
        {
            if ( self.mag_backcmd || self.mag_meleecmd )
            {
                self.mag_backcmd = 0;
                self mm_back();
                wait 0.2;
                self.mag_meleecmd = 0;
                self.mag_backcmd = 0;
            }
            else if ( self adsbuttonpressed() )
            {
                self.mag_cursor--;

                if ( self.mag_cursor < 0 )
                    self.mag_cursor = self.mag_count - 1;

                self mm_draw();
                wait 0.16;
            }
            else if ( self attackbuttonpressed() )
            {
                self.mag_cursor++;

                if ( self.mag_cursor >= self.mag_count )
                    self.mag_cursor = 0;

                self mm_draw();
                wait 0.16;
            }
            else if ( self usebuttonpressed() )
            {
                self mm_select();

                if ( self.mag_open )
                    self mm_draw();

                wait 0.2;

                while ( self usebuttonpressed() )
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

    if ( action == "toggle" )
    {
        self mm_toggle( arg );
        return;
    }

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

    if ( action == "adv" )
    {
        self mm_advanced( arg );
        return;
    }

    if ( action == "message" )
    {
        self thread mm_message( arg );
        return;
    }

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

    if ( action == "forcehost" )
    {
        self mm_forcehost();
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

    if ( action == "give" )
        self mm_giveweapon( arg );

    if ( action == "takeweapon" )
    {
        var_4 = self getcurrentweapon();

        if ( var_4 != "none" && var_4 != "" )
            self _meth_83B8( var_4 );
    }

    if ( action == "takeall" )
        self takeallweapons();

    if ( action == "refill" )
        self mm_refill();

    if ( action == "maxstock" )
    {
        var_4 = self getcurrentweapon();

        if ( var_4 != "none" && var_4 != "" )
        {
            self setweaponammostock( var_4, 999 );
            self givemaxammo( var_4 );
        }
    }

    if ( action == "weapname" )
        self iprintlnbold( "^3" + self getcurrentweapon() );

    if ( action == "speedset" )
    {
        self.mag_speedscale = arg;
        self.mag_flags["speed"] = 0;
        self setmovespeedscale( self mm_speed() );
    }

    if ( action == "fovset" )
    {
        self.mag_flags["fov"] = arg != 65;
        self setclientdvar( "cg_fov", arg );
    }

    if ( action == "launch" )
    {
        self thread mm_push( 0, 0, arg, 1 );
        return;
    }

    if ( action == "dash" )
    {
        var_5 = anglestoforward( self getplayerangles() );
        self thread mm_push( var_5[0] * arg, var_5[1] * arg, 250, 0 );
        return;
    }

    if ( action == "spin" )
    {
        var_6 = self getplayerangles();
        self setplayerangles( ( var_6[0], var_6[1] + arg, var_6[2] ) );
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

// Cross-mode advanced effects built from engine natives. Zombies-only fields
// are intentionally excluded here; see mag_menu_ZM.gsc for those.
mm_advanced( mode )
{
    self endon( "disconnect" );
    self endon( "death" );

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
        self iprintlnbold( "^1MAG Menu IW removed" );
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

    self iprintlnbold( "^3MAG Menu IW ^7: ^2" + mm_accessname( var_0 ) + " ^7| [{+frag}] + [{+usereload}]" );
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
    if ( isdefined( level.maxrank ) )
        return level.maxrank;

    return 54;
}

mm_maxprestige()
{
    return 10;
}

mm_rankxp( var_0, var_1 )
{
    var_2 = 2;
    var_3 = "minXP";

    if ( var_1 )
    {
        var_2 = 7;
        var_3 = "maxXP";
    }

    if ( isdefined( level.ranktable ) && isdefined( level.ranktable[var_0] ) && isdefined( level.ranktable[var_0][var_3] ) )
        return int( level.ranktable[var_0][var_3] );

    return int( tablelookup( "mp/rankTable.csv", 0, var_0, var_2 ) );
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
    self setrankedplayerdata( "mp", "progression", "playerLevel", "xp", var_4 );
    self setrankedplayerdata( "mp", "progression", "playerLevel", "prestige", var_3 );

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

    if ( isdefined( self.mag_unlockbusy ) && self.mag_unlockbusy )
    {
        self iprintlnbold( "^3Unlock All already running..." );
        return;
    }

    self.mag_unlockbusy = 1;
    self iprintlnbold( "^3Unlock All ^7: running, stay in the game..." );
    var_0 = "mp/allChallengesTable.csv";
    var_1 = 0;

    for ( var_2 = 1; var_2 < 8000; var_2++ )
    {
        var_3 = tablelookupbyrow( var_0, var_2, 0 );

        if ( !isdefined( var_3 ) || var_3 == "" )
            break;

        if ( tablelookupbyrow( var_0, var_2, 43 ) == "1" )
            continue;

        if ( getsubstr( var_3, 0, 9 ) == "ch_daily_" || getsubstr( var_3, 0, 17 ) == "ch_attach_unlock_" )
            continue;

        var_4 = 0;
        var_5 = 0;

        for ( var_6 = 1; var_6 < 11; var_6++ )
        {
            var_7 = tablelookupbyrow( var_0, var_2, 10 + ( var_6 - 1 ) * 3 );

            if ( !isdefined( var_7 ) || var_7 == "" || var_7 == "0" )
                break;

            var_4 = var_6;
            var_5 = int( var_7 );
        }

        if ( var_4 == 0 )
            continue;

        if ( var_5 > 32767 )
            var_5 = 32767;

        self setrankedplayerdata( "mp", "challengeState", var_3, var_4 + 1 );
        self setrankedplayerdata( "mp", "challengeProgress", var_3, var_5 );
        var_1++;

        if ( var_1 % 10 == 0 )
            wait 0.05;

        if ( var_1 % 300 == 0 )
            self iprintln( "^3Unlock All ^7: " + var_1 + " challenges..." );
    }

    self.mag_unlockbusy = 0;
    self iprintlnbold( "^2Unlock All done ^7: " + var_1 + " challenges completed" );
    self iprintln( "^3Finish the match (End Game) so the game writes your stats" );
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

    if ( self != level.mag_host )
        return;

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
    if ( !isdefined( level.ontimelimit ) )
    {
        self iprintlnbold( "^1End game not available in this mode" );
        return;
    }

    self iprintlnbold( "^1Ending the game..." );
    level thread [[ level.ontimelimit ]]();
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
        setdvar( "party_minplayers", "1" );
    }
    else
    {
        setdvar( "matchmaking_dedi_required", "1" );
        setdvar( "online_matchmaking_dedi_required", "1" );
        setdvar( "matchmaking_no_dedi_search", "0" );
        setdvar( "online_matchmaking_no_dedi_search", "0" );
        setdvar( "party_minplayers", "2" );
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
    var_0 = "iw7_mauler_mp";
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
    self iprintlnbold( "^1Juggernaut ^7terminé" );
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
            target iprintlnbold( "^3MAG Menu IW ^7| Dev By UrBaaZz & ZERTY" );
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

        if ( var_1 && self.mag_theme == 5 )
        {
            var_15 = var_0[self.mag_rainbow];
            self.mag_gold += ( var_15 - self.mag_gold ) * 0.15;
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
    self mm_addoption( "weap_cat_0", "G-Rail", "give", "iw7_gauss_mp", "" );
    self mm_addoption( "weap_cat_0", "KBAR-32", "give", "iw7_ar57_mp", "" );
    self mm_addoption( "weap_cat_0", "NV4", "give", "iw7_m4_mp", "" );
    self mm_addoption( "weap_cat_0", "OSA", "give", "iw7_arclassic_mp", "" );
    self mm_addoption( "weap_cat_0", "R-VN", "give", "iw7_rvn_mp", "" );
    self mm_addoption( "weap_cat_0", "R3K", "give", "iw7_sdfar_mp", "" );
    self mm_addoption( "weap_cat_0", "Type-2", "give", "iw7_fmg_mp", "" );
    self mm_addoption( "weap_cat_0", "Volk", "give", "iw7_ake_mpl", "" );
    self mm_addoption( "weap_cat_0", "X-Eon", "give", "iw7_vr_mp", "" );
    self mm_sub( "weapons", "Submachine Guns", "weap_cat_1" );
    self mm_addmenu( "weap_cat_1", "SUBMACHINE GUNS", "weapons" );
    self mm_addoption( "weap_cat_1", "Erad", "give", "iw7_erad_mp", "" );
    self mm_addoption( "weap_cat_1", "FHR-40", "give", "iw7_fhr_mp", "" );
    self mm_addoption( "weap_cat_1", "HVR", "give", "iw7_ump45_mpl", "" );
    self mm_addoption( "weap_cat_1", "Karma-45", "give", "iw7_crb_mpl", "" );
    self mm_addoption( "weap_cat_1", "MacTav-45", "give", "iw7_ump45c_mp", "" );
    self mm_addoption( "weap_cat_1", "Raijin-EMX", "give", "iw7_tacburst_mp", "" );
    self mm_addoption( "weap_cat_1", "RPR Evo", "give", "iw7_ripper_mpr", "" );
    self mm_addoption( "weap_cat_1", "Trencher", "give", "iw7_mp28_mp", "" );
    self mm_addoption( "weap_cat_1", "VPR", "give", "iw7_crdb_mp", "" );
    self mm_sub( "weapons", "Light Machine Guns", "weap_cat_2" );
    self mm_addmenu( "weap_cat_2", "LIGHT MACHINE GUNS", "weapons" );
    self mm_addoption( "weap_cat_2", "Atlas", "give", "iw7_unsalmg_mp", "" );
    self mm_addoption( "weap_cat_2", "Auger", "give", "iw7_minilmg_mp", "" );
    self mm_addoption( "weap_cat_2", "Mauler", "give", "iw7_mauler_mp", "" );
    self mm_addoption( "weap_cat_2", "R.A.W.", "give", "iw7_sdflmg_mp", "" );
    self mm_addoption( "weap_cat_2", "Titan", "give", "iw7_lmg03_mp", "" );
    self mm_sub( "weapons", "Sniper Rifles", "weap_cat_3" );
    self mm_addmenu( "weap_cat_3", "SNIPER RIFLES", "weapons" );
    self mm_addoption( "weap_cat_3", "DMR-1", "give", "iw7_m1_mp", "" );
    self mm_addoption( "weap_cat_3", "EBR-800", "give", "iw7_m8_mp", "" );
    self mm_addoption( "weap_cat_3", "KBS Longbow", "give", "iw7_kbs_mp", "" );
    self mm_addoption( "weap_cat_3", "M1", "give", "iw7_m1c_mp", "" );
    self mm_addoption( "weap_cat_3", "Proteus", "give", "iw7_longshot_mp", "" );
    self mm_addoption( "weap_cat_3", "TF-141", "give", "iw7_cheytacc_mp", "" );
    self mm_addoption( "weap_cat_3", "Trek-50", "give", "iw7_ba50cal_mp", "" );
    self mm_addoption( "weap_cat_3", "Widowmaker", "give", "iw7_cheytac_mpr", "" );
    self mm_sub( "weapons", "Shotguns", "weap_cat_4" );
    self mm_addmenu( "weap_cat_4", "SHOTGUNS", "weapons" );
    self mm_addoption( "weap_cat_4", "Banshee", "give", "iw7_sonic_mpr", "" );
    self mm_addoption( "weap_cat_4", "DCM-8", "give", "iw7_sdfshotty_mp", "" );
    self mm_addoption( "weap_cat_4", "M.2187", "give", "iw7_mod2187_mp", "" );
    self mm_addoption( "weap_cat_4", "Rack-9", "give", "iw7_spas_mpr", "" );
    self mm_addoption( "weap_cat_4", "Reaver", "give", "iw7_devastator_mp", "" );
    self mm_addoption( "weap_cat_4", "S-Ravage", "give", "iw7_spasc_mp", "" );
    self mm_sub( "weapons", "Handguns", "weap_cat_5" );
    self mm_addmenu( "weap_cat_5", "HANDGUNS", "weapons" );
    self mm_addoption( "weap_cat_5", "EMC", "give", "iw7_emc_mp", "" );
    self mm_addoption( "weap_cat_5", "Hailstorm", "give", "iw7_revolver_mp", "" );
    self mm_addoption( "weap_cat_5", "Hornet", "give", "iw7_g18c_mp", "" );
    self mm_addoption( "weap_cat_5", "Kendall 44", "give", "iw7_g18_mpr", "" );
    self mm_addoption( "weap_cat_5", "Oni", "give", "iw7_nrg_mp", "" );
    self mm_addoption( "weap_cat_5", "Stallion .44", "give", "iw7_mag_mp", "" );
    self mm_addoption( "weap_cat_5", "UDM", "give", "iw7_udm45_mp", "" );
    self mm_sub( "weapons", "Launchers", "weap_cat_6" );
    self mm_addmenu( "weap_cat_6", "LAUNCHERS", "weapons" );
    self mm_addoption( "weap_cat_6", "Howitzer", "give", "iw7_glprox_mp", "" );
    self mm_addoption( "weap_cat_6", "P-LAW", "give", "iw7_chargeshot_mp", "" );
    self mm_addoption( "weap_cat_6", "Spartan SA3", "give", "iw7_lockon_mp", "" );
    self mm_addoption( "weap_cat_6", "Venom-X", "give", "iw7_venomx_mp", "" );
    self mm_sub( "weapons", "Melee", "weap_cat_7" );
    self mm_addmenu( "weap_cat_7", "MELEE", "weapons" );
    self mm_addoption( "weap_cat_7", "Axe", "give", "iw7_axe_mpr_melee", "" );
    self mm_addoption( "weap_cat_7", "Combat Knife", "give", "iw7_knife_mp", "" );
    self mm_addoption( "weap_cat_7", "Fists", "give", "iw7_fists_mp", "" );
    self mm_addoption( "weap_cat_7", "Katana", "give", "iw7_katana_mp", "" );
    self mm_addoption( "weap_cat_7", "Nunchucks", "give", "iw7_nunchucks_mp", "" );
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

    for ( var_3 = 0; var_3 < 7; var_3++ )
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
    var_1 = !mm_known( "MAG Menu IW" );

    for ( var_2 = 0; var_2 < var_0.size; var_2++ )
    {
        if ( !mm_known( var_0[var_2] ) )
            var_1 = 1;
    }

    if ( var_1 )
        self mm_clear_texts();

    self mm_set( self.mag_logo, "MAG Menu IW" );
    self mm_set( self.mag_title, var_0[0] );

    for ( var_2 = 0; var_2 < 7; var_2++ )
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
    var_3 _meth_834D( "MAG Menu IW" );
    var_3 clearalltextafterhudelem();
    var_3 destroy();
    level.mag_seen = [];
    level.mag_seen[0] = "MAG Menu IW";

    for ( var_0 = 0; var_0 < level.players.size; var_0++ )
    {
        var_1 = level.players[var_0];

        if ( var_1 == self || !isdefined( var_1.mag_hud ) || var_1.mag_hud.size == 0 || !var_1.mag_open )
            continue;

        var_4 = var_1 mm_page_list();
        var_1 mm_set( var_1.mag_title, var_4[0] );

        for ( var_2 = 0; var_2 < 7; var_2++ )
            var_1 mm_set( var_1.mag_rows[var_2], var_4[var_2 + 1] );

        var_1 mm_help_texts();
    }
}

mm_welcome()
{
    var_0 = self.mag_gold;
    var_1 = ( 0.02, 0.035, 0.03 );
    var_2 = 170;
    var_3 = 30;
    var_4 = [];
    var_4[0] = self mm_toast( var_2, var_3, 300, 64, var_1, 0.92, 20, "left" );
    var_4[1] = self mm_toast( var_2, var_3, 3, 64, var_0, 1, 21, "left" );
    var_4[2] = self mm_toast( var_2, var_3, 300, 2, var_0, 1, 21, "left" );
    var_4[3] = self mm_toasttext( var_2 + 14, var_3 + 16, 1.45, "objective", ( 1, 1, 1 ), "MAG Menu IW" );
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

    if ( isdefined( var_0.team ) && var_0.team == "spectator" )
        return 0;

    if ( isdefined( level.teambased ) && level.teambased && isdefined( var_0.team ) && isdefined( self.team ) && var_0.team == self.team )
        return 0;

    if ( mm_flag( self, "aimbots" ) && !mm_isbot( var_0 ) )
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

mm_giveweapon( var_0 )
{
    if ( isdefined( self.mag_weaponbusy ) && self.mag_weaponbusy )
        return;

    if ( isdefined( self.playingweaponflourish ) && self.playingweaponflourish )
    {
        self iprintlnbold( "^3Wait for the weapon animation to finish" );
        return;
    }

    var_0 = mm_weaponattachments( var_0 );

    if ( self hasweapon( var_0 ) )
    {
        self givemaxammo( var_0 );
        self switchtoweapon( var_0 );
        return;
    }

    self.mag_weaponbusy = 1;
    var_1 = self getcurrentweapon();
    var_2 = [];
    var_3 = self getweaponslistprimaries();

    for ( var_4 = 0; var_4 < var_3.size; var_4++ )
    {
        if ( var_3[var_4] == var_1 )
        {
            var_2[var_2.size] = self mm_weaponsnapshot( var_1 );
            self _meth_83B8( var_1 );
            break;
        }
    }

    var_3 = self getweaponslistprimaries();

    for ( var_4 = 0; var_4 < var_3.size - 1; var_4++ )
    {
        var_2[var_2.size] = self mm_weaponsnapshot( var_3[var_4] );
        self _meth_83B8( var_3[var_4] );
    }

    self mm_giveraw( var_0 );

    if ( !self hasweapon( var_0 ) )
    {
        for ( var_4 = 0; var_4 < var_2.size; var_4++ )
            self mm_weaponrestore( var_2[var_4] );

        if ( var_1 != "none" && var_1 != "" && self hasweapon( var_1 ) )
            self switchtoweapon( var_1 );

        self.mag_weaponbusy = 0;
        self iprintlnbold( "^1Give failed ^7- previous weapons restored" );
        return;
    }

    self givemaxammo( var_0 );
    self switchtoweapon( var_0 );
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
    self mm_sub( "weapons", "Assault Rifles", "variant_cat_0" );
    self mm_addmenu( "variant_cat_0", "ASSAULT RIFLES", "weapons" );
    self mm_sub( "variant_cat_0", "G-Rail", "variants_iw7_gauss" );
    self mm_addmenu( "variants_iw7_gauss", "G-Rail VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_gauss", "Standard", "give", "iw7_gauss_mp", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - Barrage", "give", "iw7_gauss_mpl_auto+loot6", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - Barrage [MKII]", "give", "iw7_gauss_mpl_auto+loot38", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - Cyclone", "give", "iw7_gauss_mp_auto+loot5", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - Cyclone [MKII]", "give", "iw7_gauss_mp_auto+loot37", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - Puncture", "give", "iw7_gauss_mp_auto+loot7", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - Puncture [MKII]", "give", "iw7_gauss_mp_auto+loot39", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v1 Vortex", "give", "iw7_gauss_mp+loot0", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v1 Vortex [MKII]", "give", "iw7_gauss_mp+loot32", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v2 Helix", "give", "iw7_gauss_mp_burst2+loot1", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v2 Helix [MKII]", "give", "iw7_gauss_mp_burst2+loot33", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v3 Dirty Bomb", "give", "iw7_gauss_mp_burst3+loot4", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v3 Dirty Bomb [MKII]", "give", "iw7_gauss_mp_burst3+loot36", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v3 Enigma", "give", "iw7_gauss_mp_burst3+loot2", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v3 Enigma [MKII]", "give", "iw7_gauss_mp_burst3+loot34", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v4 Fusillade", "give", "iw7_gauss_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_gauss", "G-Rail - v4 Fusillade [MKII]", "give", "iw7_gauss_mpl+loot35", "" );
    self mm_sub( "variant_cat_0", "KBAR-32", "variants_iw7_ar57" );
    self mm_addmenu( "variants_iw7_ar57", "KBAR-32 VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_ar57", "Standard", "give", "iw7_ar57_mp", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Bounty", "give", "iw7_ar57_mpl+loot8", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Bounty [MKII]", "give", "iw7_ar57_mpl+loot40", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Bunker Buster", "give", "iw7_ar57_mp+loot5", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Bunker Buster [MKII]", "give", "iw7_ar57_mp+loot37", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Haste", "give", "iw7_ar57_mp+loot0", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Haste [MKII]", "give", "iw7_ar57_mp+loot32", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Hoard", "give", "iw7_ar57_mp+loot2", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Hoard [MKII]", "give", "iw7_ar57_mp+loot34", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Igloo Buster", "give", "iw7_ar57_mp+loot6", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Invective", "give", "iw7_ar57_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Invective [MKII]", "give", "iw7_ar57_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Loaded", "give", "iw7_ar57_mp+loot7", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Loaded [MKII]", "give", "iw7_ar57_mp+loot39", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Radiant", "give", "iw7_ar57_mp+loot1", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - Radiant [MKII]", "give", "iw7_ar57_mp+loot33", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - String Theory", "give", "iw7_ar57_mp+loot4", "" );
    self mm_addoption( "variants_iw7_ar57", "KBAR-32 - String Theory [MKII]", "give", "iw7_ar57_mp+loot36", "" );
    self mm_sub( "variant_cat_0", "NV4", "variants_iw7_m4" );
    self mm_addmenu( "variants_iw7_m4", "NV4 VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_m4", "Standard", "give", "iw7_m4_mp", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Black Cat", "give", "iw7_m4_mp+loot9", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Chaos", "give", "iw7_m4_mpr+loot4", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Chaos [MKII]", "give", "iw7_m4_mpr+loot36", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Church Mouse", "give", "iw7_m4_mp+loot7", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Church Mouse [MKII]", "give", "iw7_m4_mp+loot39", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Exalted", "give", "iw7_m4_mp+loot0", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Exalted [MKII]", "give", "iw7_m4_mp+loot32", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Fallout", "give", "iw7_m4_mp+loot2", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Fallout [MKII]", "give", "iw7_m4_mp+loot34", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Flatline", "give", "iw7_m4_mpl_range+loot3", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Flatline [MKII]", "give", "iw7_m4_mpl_range+loot35", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Honey-B", "give", "iw7_m4_mpr_hb+loot10", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Honey-B [MKII]", "give", "iw7_m4_mpr_hb+loot42", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Prosperity", "give", "iw7_m4_mp+loot5", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Prosperity [MKII]", "give", "iw7_m4_mp+loot37", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Recruit", "give", "iw7_m4_mpl_single+loot8", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Recruit [MKII]", "give", "iw7_m4_mpl_single+loot40", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Redemption", "give", "iw7_m4_mp+loot6", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Redemption [MKII]", "give", "iw7_m4_mp+loot38", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Vigilance", "give", "iw7_m4_mp+loot1", "" );
    self mm_addoption( "variants_iw7_m4", "NV4 - Vigilance [MKII]", "give", "iw7_m4_mp+loot33", "" );
    self mm_sub( "variant_cat_0", "OSA", "variants_iw7_arclassic" );
    self mm_addmenu( "variants_iw7_arclassic", "OSA VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_arclassic", "Standard", "give", "iw7_arclassic_mp", "" );
    self mm_sub( "variant_cat_0", "R-VN", "variants_iw7_rvn" );
    self mm_addmenu( "variants_iw7_rvn", "R-VN VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_rvn", "Standard", "give", "iw7_rvn_mp", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Blistering", "give", "iw7_rvn_mp+loot7", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Blistering [MKII]", "give", "iw7_rvn_mp+loot39", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Blowout", "give", "iw7_rvn_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Blowout [MKII]", "give", "iw7_rvn_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Braincase Bruiser", "give", "iw7_rvn_mp+loot1", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Braincase Bruiser [MKII]", "give", "iw7_rvn_mp+loot33", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Duality", "give", "iw7_rvn_mp+loot2", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Duality [MKII]", "give", "iw7_rvn_mp+loot34", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Flare", "give", "iw7_rvn_mp+loot4", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Flare [MKII]", "give", "iw7_rvn_mp+loot36", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Poised", "give", "iw7_rvn_mp+loot6", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Poised [MKII]", "give", "iw7_rvn_mp+loot38", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Quickening", "give", "iw7_rvn_mpl_burst6+loot5", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Quickening [MKII]", "give", "iw7_rvn_mpl_burst6+loot37", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Tickler", "give", "iw7_rvn_mp+loot0", "" );
    self mm_addoption( "variants_iw7_rvn", "R-VN - Tickler [MKII]", "give", "iw7_rvn_mp+loot32", "" );
    self mm_sub( "variant_cat_0", "R3K", "variants_iw7_sdfar" );
    self mm_addmenu( "variants_iw7_sdfar", "R3K VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_sdfar", "Standard", "give", "iw7_sdfar_mp", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Counterbalance", "give", "iw7_sdfar_mp+loot0", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Counterbalance [MKII]", "give", "iw7_sdfar_mp+loot32", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Eclipse", "give", "iw7_sdfar_mp+loot1", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Eclipse [MKII]", "give", "iw7_sdfar_mp+loot33", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Gambit", "give", "iw7_sdfar_mp+loot2", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Gambit [MKII]", "give", "iw7_sdfar_mp+loot34", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Serpent", "give", "iw7_sdfar_mp+loot6", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Serpent [MKII]", "give", "iw7_sdfar_mp+loot38", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Spearhead", "give", "iw7_sdfar_mp+loot5", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Spearhead [MKII]", "give", "iw7_sdfar_mp+loot37", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Wasteland", "give", "iw7_sdfar_mp+loot4", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3K - Wasteland [MKII]", "give", "iw7_sdfar_mp+loot36", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3Kage", "give", "iw7_sdfar_mpl+loot7", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3Kage [MKII]", "give", "iw7_sdfar_mpl+loot39", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3KT", "give", "iw7_sdfar_mpl_auto+loot3", "" );
    self mm_addoption( "variants_iw7_sdfar", "R3KT [MKII]", "give", "iw7_sdfar_mpl_auto+loot35", "" );
    self mm_sub( "variant_cat_0", "Type-2", "variants_iw7_fmg" );
    self mm_addmenu( "variants_iw7_fmg", "Type-2 VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_fmg", "Standard", "give", "iw7_fmg_mp", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Atomic", "give", "iw7_fmg_mp+loot4", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Atomic [MKII]", "give", "iw7_fmg_mp+loot36", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Butcher", "give", "iw7_fmg_mpl_shotgun+loot3", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Butcher [MKII]", "give", "iw7_fmg_mpl_shotgun+loot35", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Counterfeit", "give", "iw7_fmg_mp+loot6", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Counterfeit [MKII]", "give", "iw7_fmg_mp+loot38", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Double Fist", "give", "iw7_fmg_mp+loot5", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Double Fist [MKII]", "give", "iw7_fmg_mp+loot37", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Enforcer", "give", "iw7_fmg_mp+loot2", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Enforcer [MKII]", "give", "iw7_fmg_mp+loot34", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Frenetic", "give", "iw7_fmg_mp+loot0", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Frenetic [MKII]", "give", "iw7_fmg_mp+loot32", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Impulse", "give", "iw7_fmg_mp+loot1", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Impulse [MKII]", "give", "iw7_fmg_mp+loot33", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Taijitu", "give", "iw7_fmg_mpl+loot7", "" );
    self mm_addoption( "variants_iw7_fmg", "Type-2 - Taijitu [MKII]", "give", "iw7_fmg_mpl+loot39", "" );
    self mm_sub( "variant_cat_0", "Volk", "variants_iw7_ake" );
    self mm_addmenu( "variants_iw7_ake", "Volk VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_ake", "Standard", "give", "iw7_ake_mpl", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Aftermath", "give", "iw7_ake_mpl+loot2", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Aftermath [MKII]", "give", "iw7_ake_mpl+loot34", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Beta", "give", "iw7_ake_mpl+loot9", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Beta [MKII]", "give", "iw7_ake_mpl+loot41", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Corruption", "give", "iw7_ake_mpr_hipfire+loot4", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Corruption [MKII]", "give", "iw7_ake_mpr_hipfire+loot36", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Deadeye", "give", "iw7_ake_mpl+loot0", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Deadeye [MKII]", "give", "iw7_ake_mpl+loot32", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Goliath", "give", "iw7_ake_mp_single+loot3", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Goliath [MKII]", "give", "iw7_ake_mp_single+loot35", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Greed", "give", "iw7_ake_mpl+loot1", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Greed [MKII]", "give", "iw7_ake_mpl+loot33", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Regulator", "give", "iw7_ake_mpl+loot6", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Regulator [MKII]", "give", "iw7_ake_mpl+loot38", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Retro", "give", "iw7_ake_mpl_bal+loot8", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Vexed", "give", "iw7_ake_mpl+loot5", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Vexed [MKII]", "give", "iw7_ake_mpl+loot37", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Vintage", "give", "iw7_ake_mpl_bal+loot7", "" );
    self mm_addoption( "variants_iw7_ake", "Volk - Vintage [MKII]", "give", "iw7_ake_mpl_bal+loot39", "" );
    self mm_sub( "variant_cat_0", "X-Eon", "variants_iw7_vr" );
    self mm_addmenu( "variants_iw7_vr", "X-Eon VARIANTS", "variant_cat_0" );
    self mm_addoption( "variants_iw7_vr", "Standard", "give", "iw7_vr_mp", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - EZ", "give", "iw7_vr_mp+loot0", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - EZ [MKII]", "give", "iw7_vr_mp+loot32", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - Farseer", "give", "iw7_vr_mp+loot2", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - Farseer [MKII]", "give", "iw7_vr_mp+loot34", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - H.T.R.", "give", "iw7_vr_mp+loot6", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - H.T.R. [MKII]", "give", "iw7_vr_mp+loot38", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - Horizon", "give", "iw7_vr_mpl_range+loot5", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - Horizon [MKII]", "give", "iw7_vr_mpl_range+loot37", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - MCP", "give", "iw7_vr_mp+loot1", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - MCP [MKII]", "give", "iw7_vr_mp+loot33", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - Neutron", "give", "iw7_vr_mp+loot4", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - Neutron [MKII]", "give", "iw7_vr_mp+loot36", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - VecTR", "give", "iw7_vr_mp+loot7", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - VecTR [MKII]", "give", "iw7_vr_mp+loot39", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - Warsight", "give", "iw7_vr_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_vr", "X-Eon - Warsight [MKII]", "give", "iw7_vr_mpl+loot35", "" );
    self mm_sub( "weapons", "Submachine Guns", "variant_cat_1" );
    self mm_addmenu( "variant_cat_1", "SUBMACHINE GUNS", "weapons" );
    self mm_sub( "variant_cat_1", "Erad", "variants_iw7_erad" );
    self mm_addmenu( "variants_iw7_erad", "Erad VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_erad", "Standard", "give", "iw7_erad_mp", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Ascendant", "give", "iw7_erad_mp+loot0", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Ascendant [MKII]", "give", "iw7_erad_mp+loot32", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Cerberus", "give", "iw7_erad_mpr_shtgn+loot3", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Cerberus [MKII]", "give", "iw7_erad_mpr_shtgn+loot35", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Cyclopean", "give", "iw7_erad_mpl_beam+loot4", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Cyclopean [MKII]", "give", "iw7_erad_mpl_beam+loot36", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Destiny", "give", "iw7_erad_mp+loot5", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Destiny [MKII]", "give", "iw7_erad_mp+loot37", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Equinox", "give", "iw7_erad_mp_jump_spread+loot8", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Finale", "give", "iw7_erad_mp_jump_spread+loot7", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Finale [MKII]", "give", "iw7_erad_mp_jump_spread+loot39", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Merciless", "give", "iw7_erad_mp+loot2", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Merciless [MKII]", "give", "iw7_erad_mp+loot34", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Reckoning", "give", "iw7_erad_mp+loot1", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Reckoning [MKII]", "give", "iw7_erad_mp+loot33", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Scalpel", "give", "iw7_erad_mp+loot6", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Scalpel [MKII]", "give", "iw7_erad_mp+loot38", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Sparrow", "give", "iw7_erad_mp_jump_spread+loot9", "" );
    self mm_addoption( "variants_iw7_erad", "Erad - Sparrow [MKII]", "give", "iw7_erad_mp_jump_spread+loot41", "" );
    self mm_sub( "variant_cat_1", "FHR-40", "variants_iw7_fhr" );
    self mm_addmenu( "variants_iw7_fhr", "FHR-40 VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_fhr", "Standard", "give", "iw7_fhr_mp", "" );
    self mm_addoption( "variants_iw7_fhr", "FHR-40 - Counterweight", "give", "iw7_fhr_mp+loot0", "" );
    self mm_addoption( "variants_iw7_fhr", "FHR-40 - Counterweight [MKII]", "give", "iw7_fhr_mp+loot32", "" );
    self mm_addoption( "variants_iw7_fhr", "FHR-40 - Havoc", "give", "iw7_fhr_mp+loot2", "" );
    self mm_addoption( "variants_iw7_fhr", "FHR-40 - Havoc [MKII]", "give", "iw7_fhr_mp+loot34", "" );
    self mm_addoption( "variants_iw7_fhr", "FHR-40 - Requisition", "give", "iw7_fhr_mp+loot1", "" );
    self mm_addoption( "variants_iw7_fhr", "FHR-40 - Requisition [MKII]", "give", "iw7_fhr_mp+loot33", "" );
    self mm_addoption( "variants_iw7_fhr", "FHR-40 - Windfall", "give", "iw7_fhr_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_fhr", "FHR-40 - Windfall [MKII]", "give", "iw7_fhr_mpl+loot35", "" );
    self mm_sub( "variant_cat_1", "HVR", "variants_iw7_ump45" );
    self mm_addmenu( "variants_iw7_ump45", "HVR VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_ump45", "Standard", "give", "iw7_ump45_mpl", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Atlas", "give", "iw7_ump45_mpl+loot1", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Atlas [MKII]", "give", "iw7_ump45_mpl+loot33", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Carnage", "give", "iw7_ump45_mpl+loot2", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Carnage [MKII]", "give", "iw7_ump45_mpl+loot34", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Forsaken", "give", "iw7_ump45_mpl+loot4", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Forsaken [MKII]", "give", "iw7_ump45_mpl+loot36", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Gemini", "give", "iw7_ump45_mpr_akimbo+loot3", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Gemini [MKII]", "give", "iw7_ump45_mpr_akimbo+loot35", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Gunslinger", "give", "iw7_ump45_mpl+loot0", "" );
    self mm_addoption( "variants_iw7_ump45", "HVR - Gunslinger [MKII]", "give", "iw7_ump45_mpl+loot32", "" );
    self mm_sub( "variant_cat_1", "Karma-45", "variants_iw7_crb" );
    self mm_addmenu( "variants_iw7_crb", "Karma-45 VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_crb", "Standard", "give", "iw7_crb_mpl", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Armageddon", "give", "iw7_crb_mpl+loot5", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Armageddon [MKII]", "give", "iw7_crb_mpl+loot37", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Commission", "give", "iw7_crb_mpl+loot1", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Commission [MKII]", "give", "iw7_crb_mpl+loot33", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Deimos", "give", "iw7_crb_mpr_no_ads+loot4", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Deimos [MKII]", "give", "iw7_crb_mpr_no_ads+loot36", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Glutton", "give", "iw7_crb_mpl+loot0", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Glutton [MKII]", "give", "iw7_crb_mpl+loot32", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Kismet", "give", "iw7_crb_mpl+loot2", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Kismet [MKII]", "give", "iw7_crb_mpl+loot34", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Phobos", "give", "iw7_crb_mp_jump_slide_spread+loot3", "" );
    self mm_addoption( "variants_iw7_crb", "Karma-45 - Phobos [MKII]", "give", "iw7_crb_mp_jump_slide_spread+loot35", "" );
    self mm_sub( "variant_cat_1", "MacTav-45", "variants_iw7_ump45c" );
    self mm_addmenu( "variants_iw7_ump45c", "MacTav-45 VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_ump45c", "Standard", "give", "iw7_ump45c_mp", "" );
    self mm_sub( "variant_cat_1", "Raijin-EMX", "variants_iw7_tacburst" );
    self mm_addmenu( "variants_iw7_tacburst", "Raijin-EMX VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_tacburst", "Standard", "give", "iw7_tacburst_mp", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Blackout", "give", "iw7_tacburst_mp+loot2", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Blackout [MKII]", "give", "iw7_tacburst_mp+loot34", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Eliminator", "give", "iw7_tacburst_mpl_epic2+loot4", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Eliminator [MKII]", "give", "iw7_tacburst_mpl_epic2+loot36", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Flash", "give", "iw7_tacburst_mp+loot1", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Flash [MKII]", "give", "iw7_tacburst_mp+loot33", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Low Pro", "give", "iw7_tacburst_mp+loot5", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Low Pro [MKII]", "give", "iw7_tacburst_mp+loot37", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Piercer", "give", "iw7_tacburst_mp+loot6", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Piercer [MKII]", "give", "iw7_tacburst_mp+loot38", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Squall", "give", "iw7_tacburst_mp+loot0", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Squall [MKII]", "give", "iw7_tacburst_mp+loot32", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Synergy", "give", "iw7_tacburst_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Synergy [MKII]", "give", "iw7_tacburst_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Wakizashi", "give", "iw7_tacburst_mp+loot7", "" );
    self mm_addoption( "variants_iw7_tacburst", "Raijin-EMX - Wakizashi [MKII]", "give", "iw7_tacburst_mp+loot39", "" );
    self mm_sub( "variant_cat_1", "RPR Evo", "variants_iw7_ripper" );
    self mm_addmenu( "variants_iw7_ripper", "RPR Evo VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_ripper", "Standard", "give", "iw7_ripper_mpr", "" );
    self mm_addoption( "variants_iw7_ripper", "Ripper", "give", "iw7_ripper_mp_burst+loot3", "" );
    self mm_addoption( "variants_iw7_ripper", "Ripper [MKII]", "give", "iw7_ripper_mp_burst+loot35", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Bosozoku", "give", "iw7_ripper_mpl_pelvis+loot4", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Bosozoku [MKII]", "give", "iw7_ripper_mpl_pelvis+loot36", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Cheap Shot", "give", "iw7_ripper_mpr+loot5", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Cheap Shot [MKII]", "give", "iw7_ripper_mpr+loot37", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Evac", "give", "iw7_ripper_mpr+loot8", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Evac [MKII]", "give", "iw7_ripper_mpr+loot40", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Fission", "give", "iw7_ripper_mpr+loot7", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Fission [MKII]", "give", "iw7_ripper_mpr+loot39", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Haven", "give", "iw7_ripper_mpr+loot9", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Modular", "give", "iw7_ripper_mpr+loot2", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Modular [MKII]", "give", "iw7_ripper_mpr+loot34", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Revenant", "give", "iw7_ripper_mpr+loot1", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Revenant [MKII]", "give", "iw7_ripper_mpr+loot33", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Sled Shot", "give", "iw7_ripper_mpr+loot6", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Stabilizer", "give", "iw7_ripper_mpr+loot0", "" );
    self mm_addoption( "variants_iw7_ripper", "RPR Evo - Stabilizer [MKII]", "give", "iw7_ripper_mpr+loot32", "" );
    self mm_sub( "variant_cat_1", "Trencher", "variants_iw7_mp28" );
    self mm_addmenu( "variants_iw7_mp28", "Trencher VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_mp28", "Standard", "give", "iw7_mp28_mp", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Air Raid", "give", "iw7_mp28_mp+loot1", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Air Raid [MKII]", "give", "iw7_mp28_mp+loot33", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Blitzkrieg", "give", "iw7_mp28_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Blitzkrieg [MKII]", "give", "iw7_mp28_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Gamma", "give", "iw7_mp28_mp+loot2", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Gamma [MKII]", "give", "iw7_mp28_mp+loot34", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Infiltrator", "give", "iw7_mp28_mp+loot0", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Infiltrator [MKII]", "give", "iw7_mp28_mp+loot32", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Profiteer", "give", "iw7_mp28_mp+loot6", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Profiteer [MKII]", "give", "iw7_mp28_mp+loot38", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Rollin' Bones", "give", "iw7_mp28_mp+loot7", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Rollin' Bones [MKII]", "give", "iw7_mp28_mp+loot39", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Rush", "give", "iw7_mp28_mpl_fasthip+loot4", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Rush [MKII]", "give", "iw7_mp28_mpl_fasthip+loot36", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Vigil", "give", "iw7_mp28_mp+loot5", "" );
    self mm_addoption( "variants_iw7_mp28", "Trencher - Vigil [MKII]", "give", "iw7_mp28_mp+loot37", "" );
    self mm_sub( "variant_cat_1", "VPR", "variants_iw7_crdb" );
    self mm_addmenu( "variants_iw7_crdb", "VPR VARIANTS", "variant_cat_1" );
    self mm_addoption( "variants_iw7_crdb", "Standard", "give", "iw7_crdb_mp", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Descend", "give", "iw7_crdb_mp+loot9", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Descend [MKII]", "give", "iw7_crdb_mp+loot41", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Glide", "give", "iw7_crdb_mp+loot8", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Glide [MKII]", "give", "iw7_crdb_mp+loot40", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Hades", "give", "iw7_crdb_mpl+loot5", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Hades [MKII]", "give", "iw7_crdb_mpl+loot37", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Irascible", "give", "iw7_crdb_mp+loot1", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Irascible [MKII]", "give", "iw7_crdb_mp+loot33", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Lunge", "give", "iw7_crdb_mp+loot7", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Lunge [MKII]", "give", "iw7_crdb_mp+loot39", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Sting", "give", "iw7_crdb_mp+loot0", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Sting [MKII]", "give", "iw7_crdb_mp+loot32", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Vaporize", "give", "iw7_crdb_mp+loot4", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Vaporize [MKII]", "give", "iw7_crdb_mp+loot36", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Venom", "give", "iw7_crdb_mp+loot6", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Venom [MKII]", "give", "iw7_crdb_mp+loot38", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Viper Strike", "give", "iw7_crdb_mp+loot10", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Viper Strike [MKII]", "give", "iw7_crdb_mp+loot42", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Wrath", "give", "iw7_crdb_mp+loot2", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Wrath [MKII]", "give", "iw7_crdb_mp+loot34", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Yokai", "give", "iw7_crdb_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_crdb", "VPR - Yokai [MKII]", "give", "iw7_crdb_mpl+loot35", "" );
    self mm_sub( "weapons", "Light Machine Guns", "variant_cat_2" );
    self mm_addmenu( "variant_cat_2", "LIGHT MACHINE GUNS", "weapons" );
    self mm_sub( "variant_cat_2", "Atlas", "variants_iw7_unsalmg" );
    self mm_addmenu( "variants_iw7_unsalmg", "Atlas VARIANTS", "variant_cat_2" );
    self mm_addoption( "variants_iw7_unsalmg", "Standard", "give", "iw7_unsalmg_mp", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Airborne", "give", "iw7_unsalmg_mp+loot7", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Airborne [MKII]", "give", "iw7_unsalmg_mp+loot39", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Annihilator", "give", "iw7_unsalmg_mpl_auto+loot6", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Annihilator [MKII]", "give", "iw7_unsalmg_mpl_auto+loot38", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Artifice", "give", "iw7_unsalmg_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Artifice [MKII]", "give", "iw7_unsalmg_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Burdened", "give", "iw7_unsalmg_mp+loot5", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Burdened [MKII]", "give", "iw7_unsalmg_mp+loot37", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Cataclysm", "give", "iw7_unsalmg_mp+loot4", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Cataclysm [MKII]", "give", "iw7_unsalmg_mp+loot36", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Overwatch", "give", "iw7_unsalmg_mp+loot2", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Overwatch [MKII]", "give", "iw7_unsalmg_mp+loot34", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Smokescreen", "give", "iw7_unsalmg_mp+loot0", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Smokescreen [MKII]", "give", "iw7_unsalmg_mp+loot32", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Vanquisher", "give", "iw7_unsalmg_mp+loot1", "" );
    self mm_addoption( "variants_iw7_unsalmg", "Atlas - Vanquisher [MKII]", "give", "iw7_unsalmg_mp+loot33", "" );
    self mm_sub( "variant_cat_2", "Auger", "variants_iw7_minilmg" );
    self mm_addmenu( "variants_iw7_minilmg", "Auger VARIANTS", "variant_cat_2" );
    self mm_addoption( "variants_iw7_minilmg", "Standard", "give", "iw7_minilmg_mp", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Abolisher", "give", "iw7_minilmg_mp+loot4", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Abolisher [MKII]", "give", "iw7_minilmg_mp+loot36", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Bastion", "give", "iw7_minilmg_mp+loot2", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Bastion [MKII]", "give", "iw7_minilmg_mp+loot34", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Enabler", "give", "iw7_minilmg_mp+loot8", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Enabler [MKII]", "give", "iw7_minilmg_mp+loot40", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Fury", "give", "iw7_minilmg_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Fury [MKII]", "give", "iw7_minilmg_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Lowdown", "give", "iw7_minilmg_mp+loot7", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Lowdown [MKII]", "give", "iw7_minilmg_mp+loot39", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Perforator", "give", "iw7_minilmg_mp+loot0", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Perforator [MKII]", "give", "iw7_minilmg_mp+loot32", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Primed", "give", "iw7_minilmg_mpl_spooled+loot5", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Primed [MKII]", "give", "iw7_minilmg_mpl_spooled+loot37", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Pulverizer", "give", "iw7_minilmg_mp+loot1", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Pulverizer [MKII]", "give", "iw7_minilmg_mp+loot33", "" );
    self mm_addoption( "variants_iw7_minilmg", "Auger - Pumpkin Pummeler", "give", "iw7_minilmg_mpl_spooled+loot6", "" );
    self mm_sub( "variant_cat_2", "Mauler", "variants_iw7_mauler" );
    self mm_addmenu( "variants_iw7_mauler", "Mauler VARIANTS", "variant_cat_2" );
    self mm_addoption( "variants_iw7_mauler", "Standard", "give", "iw7_mauler_mp", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Ballast", "give", "iw7_mauler_mp+loot6", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Ballast [MKII]", "give", "iw7_mauler_mp+loot38", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Grizzly", "give", "iw7_mauler_mp+loot5", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Grizzly [MKII]", "give", "iw7_mauler_mp+loot37", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Mammoth", "give", "iw7_mauler_mpl_damage+loot3", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Mammoth [MKII]", "give", "iw7_mauler_mpl_damage+loot35", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Rampart", "give", "iw7_mauler_mp+loot7", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Rampart [MKII]", "give", "iw7_mauler_mp+loot39", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Rechamber", "give", "iw7_mauler_mp+loot1", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Rechamber [MKII]", "give", "iw7_mauler_mp+loot33", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Ruin", "give", "iw7_mauler_mp+loot2", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Ruin [MKII]", "give", "iw7_mauler_mp+loot34", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Sentinel", "give", "iw7_mauler_mpr+loot4", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Sentinel [MKII]", "give", "iw7_mauler_mpr+loot36", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Zeal", "give", "iw7_mauler_mp+loot0", "" );
    self mm_addoption( "variants_iw7_mauler", "Mauler - Zeal [MKII]", "give", "iw7_mauler_mp+loot32", "" );
    self mm_sub( "variant_cat_2", "R.A.W.", "variants_iw7_sdflmg" );
    self mm_addmenu( "variants_iw7_sdflmg", "R.A.W. VARIANTS", "variant_cat_2" );
    self mm_addoption( "variants_iw7_sdflmg", "Standard", "give", "iw7_sdflmg_mp", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Benediction", "give", "iw7_sdflmg_mp+loot2", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Benediction [MKII]", "give", "iw7_sdflmg_mp+loot34", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Fervor", "give", "iw7_sdflmg_mp+loot4", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Fervor [MKII]", "give", "iw7_sdflmg_mp+loot36", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Headhunter", "give", "iw7_sdflmg_mp+loot5", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Headhunter [MKII]", "give", "iw7_sdflmg_mp+loot37", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Incision", "give", "iw7_sdflmg_mp+loot6", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Incision [MKII]", "give", "iw7_sdflmg_mp+loot38", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Liberty", "give", "iw7_sdflmg_mpr_ammo+loot3", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Liberty [MKII]", "give", "iw7_sdflmg_mpr_ammo+loot35", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Quickshot", "give", "iw7_sdflmg_mp+loot0", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Quickshot [MKII]", "give", "iw7_sdflmg_mp+loot32", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Repeater", "give", "iw7_sdflmg_mp+loot1", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Repeater [MKII]", "give", "iw7_sdflmg_mp+loot33", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Solar Powered", "give", "iw7_sdflmg_mpr+loot8", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Thermo", "give", "iw7_sdflmg_mpr+loot7", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Thermo [MKII]", "give", "iw7_sdflmg_mpr+loot39", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Thug", "give", "iw7_sdflmg_mpr+loot9", "" );
    self mm_addoption( "variants_iw7_sdflmg", "R.A.W. - Thug [MKII]", "give", "iw7_sdflmg_mpr+loot41", "" );
    self mm_sub( "variant_cat_2", "Titan", "variants_iw7_lmg03" );
    self mm_addmenu( "variants_iw7_lmg03", "Titan VARIANTS", "variant_cat_2" );
    self mm_addoption( "variants_iw7_lmg03", "Standard", "give", "iw7_lmg03_mp", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Expanse", "give", "iw7_lmg03_mpl_silencer+loot8", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Expanse [MKII]", "give", "iw7_lmg03_mpl_silencer+loot40", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Impact", "give", "iw7_lmg03_mp+loot0", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Impact [MKII]", "give", "iw7_lmg03_mp+loot32", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Reconnoiter", "give", "iw7_lmg03_mp+loot5", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Reconnoiter [MKII]", "give", "iw7_lmg03_mp+loot37", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Redeemer", "give", "iw7_lmg03_mp+loot2", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Redeemer [MKII]", "give", "iw7_lmg03_mp+loot34", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Scout", "give", "iw7_lmg03_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Scout [MKII]", "give", "iw7_lmg03_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Slay Guide", "give", "iw7_lmg03_mp+loot6", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Sunburst", "give", "iw7_lmg03_mp+loot7", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Sunburst [MKII]", "give", "iw7_lmg03_mp+loot39", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Vile", "give", "iw7_lmg03_mp+loot4", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Vile [MKII]", "give", "iw7_lmg03_mp+loot36", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Warden", "give", "iw7_lmg03_mp+loot1", "" );
    self mm_addoption( "variants_iw7_lmg03", "Titan - Warden [MKII]", "give", "iw7_lmg03_mp+loot33", "" );
    self mm_sub( "weapons", "Sniper Rifles", "variant_cat_3" );
    self mm_addmenu( "variant_cat_3", "SNIPER RIFLES", "weapons" );
    self mm_sub( "variant_cat_3", "DMR-1", "variants_iw7_m1" );
    self mm_addmenu( "variants_iw7_m1", "DMR-1 VARIANTS", "variant_cat_3" );
    self mm_addoption( "variants_iw7_m1", "Standard", "give", "iw7_m1_mp", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Binary", "give", "iw7_m1_mp+loot4", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Binary [MKII]", "give", "iw7_m1_mp+loot36", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Dart", "give", "iw7_m1_mpr_silencer+loot7", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Dart [MKII]", "give", "iw7_m1_mpr_silencer+loot39", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Fanatic", "give", "iw7_m1_mp+loot0", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Fanatic [MKII]", "give", "iw7_m1_mp+loot32", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Origin", "give", "iw7_m1_mp+loot6", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Origin [MKII]", "give", "iw7_m1_mp+loot38", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Snapfrost", "give", "iw7_m1_mp+loot5", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Snapfrost [MKII]", "give", "iw7_m1_mp+loot37", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Spectacle", "give", "iw7_m1_mpr+loot3", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Spectacle [MKII]", "give", "iw7_m1_mpr+loot35", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Stimulus", "give", "iw7_m1_mp+loot2", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Stimulus [MKII]", "give", "iw7_m1_mp+loot34", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Summit", "give", "iw7_m1_mp+loot1", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - Summit [MKII]", "give", "iw7_m1_mp+loot33", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - True", "give", "iw7_m1_mp+loot8", "" );
    self mm_addoption( "variants_iw7_m1", "DMR-1 - True [MKII]", "give", "iw7_m1_mp+loot40", "" );
    self mm_sub( "variant_cat_3", "EBR-800", "variants_iw7_m8" );
    self mm_addmenu( "variants_iw7_m8", "EBR-800 VARIANTS", "variant_cat_3" );
    self mm_addoption( "variants_iw7_m8", "Standard", "give", "iw7_m8_mp", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Bomber", "give", "iw7_m8_mpl_charge+loot4", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Bomber [MKII]", "give", "iw7_m8_mpl_charge+loot36", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Collateral", "give", "iw7_m8_mp+loot6", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Collateral [MKII]", "give", "iw7_m8_mp+loot38", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Equilibrium", "give", "iw7_m8_mp+loot5", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Equilibrium [MKII]", "give", "iw7_m8_mp+loot37", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Metronome", "give", "iw7_m8_mp+loot7", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Metronome [MKII]", "give", "iw7_m8_mp+loot39", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Osiris", "give", "iw7_m8_mpr+loot3", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Osiris [MKII]", "give", "iw7_m8_mpr+loot35", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Particle", "give", "iw7_m8_mp+loot1", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Particle [MKII]", "give", "iw7_m8_mp+loot33", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Purge", "give", "iw7_m8_mp+loot2", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Purge [MKII]", "give", "iw7_m8_mp+loot34", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Requisition", "give", "iw7_m8_mp+loot0", "" );
    self mm_addoption( "variants_iw7_m8", "EBR-800 - Requisition [MKII]", "give", "iw7_m8_mp+loot32", "" );
    self mm_sub( "variant_cat_3", "KBS Longbow", "variants_iw7_kbs" );
    self mm_addmenu( "variants_iw7_kbs", "KBS Longbow VARIANTS", "variant_cat_3" );
    self mm_addoption( "variants_iw7_kbs", "Standard", "give", "iw7_kbs_mp", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Affliction", "give", "iw7_kbs_mp+loot5", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Affliction [MKII]", "give", "iw7_kbs_mp+loot37", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Big Brother", "give", "iw7_kbs_mpr+loot3", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Big Brother [MKII]", "give", "iw7_kbs_mpr+loot35", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Bombshell", "give", "iw7_kbs_mp+loot6", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Bombshell [MKII]", "give", "iw7_kbs_mp+loot38", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Conjurer", "give", "iw7_kbs_mp+loot7", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Conjurer [MKII]", "give", "iw7_kbs_mp+loot39", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Fortune", "give", "iw7_kbs_mp+loot2", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Fortune [MKII]", "give", "iw7_kbs_mp+loot34", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Ghoul", "give", "iw7_kbs_mp+loot9", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Harbinger", "give", "iw7_kbs_mpl+loot4", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Harbinger [MKII]", "give", "iw7_kbs_mpl+loot36", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - K.E.M.", "give", "iw7_kbs_mp+loot8", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - K.E.M. [MKII]", "give", "iw7_kbs_mp+loot40", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Mirage", "give", "iw7_kbs_mp+loot1", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Mirage [MKII]", "give", "iw7_kbs_mp+loot33", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Recover", "give", "iw7_kbs_mp+loot10", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Recover [MKII]", "give", "iw7_kbs_mp+loot42", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Stasis", "give", "iw7_kbs_mp+loot0", "" );
    self mm_addoption( "variants_iw7_kbs", "KBS Longbow - Stasis [MKII]", "give", "iw7_kbs_mp+loot32", "" );
    self mm_sub( "variant_cat_3", "M1", "variants_iw7_m1c" );
    self mm_addmenu( "variants_iw7_m1c", "M1 VARIANTS", "variant_cat_3" );
    self mm_addoption( "variants_iw7_m1c", "Standard", "give", "iw7_m1c_mp", "" );
    self mm_sub( "variant_cat_3", "Proteus", "variants_iw7_longshot" );
    self mm_addmenu( "variants_iw7_longshot", "Proteus VARIANTS", "variant_cat_3" );
    self mm_addoption( "variants_iw7_longshot", "Standard", "give", "iw7_longshot_mp", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Chimaera", "give", "iw7_longshot_mp+loot2", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Chimaera [MKII]", "give", "iw7_longshot_mp+loot34", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Duet", "give", "iw7_longshot_mp+loot1", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Duet [MKII]", "give", "iw7_longshot_mp+loot33", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Frosty", "give", "iw7_longshot_mp+loot4", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Frosty [MKII]", "give", "iw7_longshot_mp+loot36", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Ice", "give", "iw7_longshot_mp+loot5", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Jaeger", "give", "iw7_longshot_mpl_burst+loot7", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Jaeger [MKII]", "give", "iw7_longshot_mpl_burst+loot39", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Polarity", "give", "iw7_longshot_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Polarity [MKII]", "give", "iw7_longshot_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Praecisio", "give", "iw7_longshot_mp+loot8", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Praecisio [MKII]", "give", "iw7_longshot_mp+loot40", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Scalper", "give", "iw7_longshot_mp+loot9", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Scalper [MKII]", "give", "iw7_longshot_mp+loot41", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Symbiosis", "give", "iw7_longshot_mp+loot0", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Symbiosis [MKII]", "give", "iw7_longshot_mp+loot32", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Woe", "give", "iw7_longshot_mp+loot6", "" );
    self mm_addoption( "variants_iw7_longshot", "Proteus - Woe [MKII]", "give", "iw7_longshot_mp+loot38", "" );
    self mm_sub( "variant_cat_3", "TF-141", "variants_iw7_cheytacc" );
    self mm_addmenu( "variants_iw7_cheytacc", "TF-141 VARIANTS", "variant_cat_3" );
    self mm_addoption( "variants_iw7_cheytacc", "Standard", "give", "iw7_cheytacc_mp", "" );
    self mm_sub( "variant_cat_3", "Trek-50", "variants_iw7_ba50cal" );
    self mm_addmenu( "variants_iw7_ba50cal", "Trek-50 VARIANTS", "variant_cat_3" );
    self mm_addoption( "variants_iw7_ba50cal", "Standard", "give", "iw7_ba50cal_mp", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Bully", "give", "iw7_ba50cal_mp+loot2", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Bully [MKII]", "give", "iw7_ba50cal_mp+loot34", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Bushwacker", "give", "iw7_ba50cal_mp+loot1", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Bushwacker [MKII]", "give", "iw7_ba50cal_mp+loot33", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Obliterator", "give", "iw7_ba50cal_mpl_overkill+loot6", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Obliterator [MKII]", "give", "iw7_ba50cal_mpl_overkill+loot38", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Ranger", "give", "iw7_ba50cal_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Ranger [MKII]", "give", "iw7_ba50cal_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Ruin", "give", "iw7_ba50cal_mp+loot5", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Ruin [MKII]", "give", "iw7_ba50cal_mp+loot37", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Safari", "give", "iw7_ba50cal_mp+loot0", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Safari [MKII]", "give", "iw7_ba50cal_mp+loot32", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Stalwart", "give", "iw7_ba50cal_mp+loot8", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Stalwart [MKII]", "give", "iw7_ba50cal_mp+loot40", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Zephyr", "give", "iw7_ba50cal_mp+loot7", "" );
    self mm_addoption( "variants_iw7_ba50cal", "Trek-50 - Zephyr [MKII]", "give", "iw7_ba50cal_mp+loot39", "" );
    self mm_sub( "variant_cat_3", "Widowmaker", "variants_iw7_cheytac" );
    self mm_addmenu( "variants_iw7_cheytac", "Widowmaker VARIANTS", "variant_cat_3" );
    self mm_addoption( "variants_iw7_cheytac", "Standard", "give", "iw7_cheytac_mpr", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Discipline", "give", "iw7_cheytac_mpr+loot0", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Discipline [MKII]", "give", "iw7_cheytac_mpr+loot32", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Fate", "give", "iw7_cheytac_mpr+loot2", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Fate [MKII]", "give", "iw7_cheytac_mpr+loot34", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Smoke", "give", "iw7_cheytac_mpl_silencer+loot3", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Smoke [MKII]", "give", "iw7_cheytac_mpl_silencer+loot35", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Talisman", "give", "iw7_cheytac_mpr+loot4", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Talisman [MKII]", "give", "iw7_cheytac_mpr+loot36", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Utopian", "give", "iw7_cheytac_mpr+loot1", "" );
    self mm_addoption( "variants_iw7_cheytac", "Widowmaker - Utopian [MKII]", "give", "iw7_cheytac_mpr+loot33", "" );
    self mm_sub( "weapons", "Shotguns", "variant_cat_4" );
    self mm_addmenu( "variant_cat_4", "SHOTGUNS", "weapons" );
    self mm_sub( "variant_cat_4", "Banshee", "variants_iw7_sonic" );
    self mm_addmenu( "variants_iw7_sonic", "Banshee VARIANTS", "variant_cat_4" );
    self mm_addoption( "variants_iw7_sonic", "Standard", "give", "iw7_sonic_mpr", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Blaze", "give", "iw7_sonic_mpr+loot7", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Blaze [MKII]", "give", "iw7_sonic_mpr+loot39", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Contract", "give", "iw7_sonic_mpr+loot2", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Contract [MKII]", "give", "iw7_sonic_mpr+loot34", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Doppler", "give", "iw7_sonic_mpl+loot4", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Doppler [MKII]", "give", "iw7_sonic_mpl+loot36", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Expose", "give", "iw7_sonic_mpr+loot1", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Expose [MKII]", "give", "iw7_sonic_mpr+loot33", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Icarus", "give", "iw7_sonic_mpr+loot6", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Icarus [MKII]", "give", "iw7_sonic_mpr+loot38", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Rocksteady", "give", "iw7_sonic_mpr+loot0", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Rocksteady [MKII]", "give", "iw7_sonic_mpr+loot32", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Siren", "give", "iw7_sonic_mp+loot3", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Siren [MKII]", "give", "iw7_sonic_mp+loot35", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Slither", "give", "iw7_sonic_mpr+loot5", "" );
    self mm_addoption( "variants_iw7_sonic", "Banshee - Slither [MKII]", "give", "iw7_sonic_mpr+loot37", "" );
    self mm_sub( "variant_cat_4", "DCM-8", "variants_iw7_sdfshotty" );
    self mm_addmenu( "variants_iw7_sdfshotty", "DCM-8 VARIANTS", "variant_cat_4" );
    self mm_addoption( "variants_iw7_sdfshotty", "Standard", "give", "iw7_sdfshotty_mp", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Contingency", "give", "iw7_sdfshotty_mp+loot1", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Contingency [MKII]", "give", "iw7_sdfshotty_mp+loot33", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Dogfighter", "give", "iw7_sdfshotty_mp+loot6", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Dogfighter [MKII]", "give", "iw7_sdfshotty_mp+loot38", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Epitaph", "give", "iw7_sdfshotty_mpr_accurate+loot4", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Epitaph [MKII]", "give", "iw7_sdfshotty_mpr_accurate+loot36", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Even Keel", "give", "iw7_sdfshotty_mp+loot5", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Even Keel [MKII]", "give", "iw7_sdfshotty_mp+loot37", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Masochist", "give", "iw7_sdfshotty_mpl_infinite+loot3", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Masochist [MKII]", "give", "iw7_sdfshotty_mpl_infinite+loot35", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Overdraft", "give", "iw7_sdfshotty_mp+loot0", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Overdraft [MKII]", "give", "iw7_sdfshotty_mp+loot32", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Purifier", "give", "iw7_sdfshotty_mp+loot2", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Purifier [MKII]", "give", "iw7_sdfshotty_mp+loot34", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Shadow Run", "give", "iw7_sdfshotty_mp+loot7", "" );
    self mm_addoption( "variants_iw7_sdfshotty", "DCM-8 - Shadow Run [MKII]", "give", "iw7_sdfshotty_mp+loot39", "" );
    self mm_sub( "variant_cat_4", "M.2187", "variants_iw7_mod2187" );
    self mm_addmenu( "variants_iw7_mod2187", "M.2187 VARIANTS", "variant_cat_4" );
    self mm_addoption( "variants_iw7_mod2187", "Standard", "give", "iw7_mod2187_mp", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Alacrity", "give", "iw7_mod2187_mp+loot10", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Alacrity [MKII]", "give", "iw7_mod2187_mp+loot42", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Crackback", "give", "iw7_mod2187_mp+loot9", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Crackback [MKII]", "give", "iw7_mod2187_mp+loot41", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Garrison", "give", "iw7_mod2187_mp+loot4", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Garrison [MKII]", "give", "iw7_mod2187_mp+loot36", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Graveyard", "give", "iw7_mod2187_mp+loot8", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Limbo", "give", "iw7_mod2187_mp+loot5", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Manhattan", "give", "iw7_mod2187_mp+loot6", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Manhattan [MKII]", "give", "iw7_mod2187_mp+loot38", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Mule", "give", "iw7_mod2187_mp+loot0", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Mule [MKII]", "give", "iw7_mod2187_mp+loot32", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Salvo", "give", "iw7_mod2187_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Salvo [MKII]", "give", "iw7_mod2187_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Shadow", "give", "iw7_mod2187_mp+loot2", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Shadow [MKII]", "give", "iw7_mod2187_mp+loot34", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Storm", "give", "iw7_mod2187_mp+loot1", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Storm [MKII]", "give", "iw7_mod2187_mp+loot33", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Thunderstruck", "give", "iw7_mod2187_mpl_epic2+loot7", "" );
    self mm_addoption( "variants_iw7_mod2187", "M.2187 - Thunderstruck [MKII]", "give", "iw7_mod2187_mpl_epic2+loot39", "" );
    self mm_sub( "variant_cat_4", "Rack-9", "variants_iw7_spas" );
    self mm_addmenu( "variants_iw7_spas", "Rack-9 VARIANTS", "variant_cat_4" );
    self mm_addoption( "variants_iw7_spas", "Standard", "give", "iw7_spas_mpr", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Firebug", "give", "iw7_spas_mpl+loot8", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Firebug [MKII]", "give", "iw7_spas_mpl+loot40", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Godsend", "give", "iw7_spas_mpr+loot2", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Godsend [MKII]", "give", "iw7_spas_mpr+loot34", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Guerilla", "give", "iw7_spas_mpr+loot0", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Guerilla [MKII]", "give", "iw7_spas_mpr+loot32", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Lance", "give", "iw7_spas_mpr_focus+loot6", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Lance [MKII]", "give", "iw7_spas_mpr_focus+loot38", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Precision Strike", "give", "iw7_spas_mpr+loot5", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Precision Strike [MKII]", "give", "iw7_spas_mpr+loot37", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Radioactive", "give", "iw7_spas_mpr+loot7", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Radioactive [MKII]", "give", "iw7_spas_mpr+loot39", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Ravager", "give", "iw7_spas_mpr+loot1", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Ravager [MKII]", "give", "iw7_spas_mpr+loot33", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Rebel", "give", "iw7_spas_mpr+loot9", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Rebel [MKII]", "give", "iw7_spas_mpr+loot41", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Smoothbore", "give", "iw7_spas_mpl_slug+loot3", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Smoothbore [MKII]", "give", "iw7_spas_mpl_slug+loot35", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Volatile", "give", "iw7_spas_mpr+loot4", "" );
    self mm_addoption( "variants_iw7_spas", "Rack-9 - Volatile [MKII]", "give", "iw7_spas_mpr+loot36", "" );
    self mm_sub( "variant_cat_4", "Reaver", "variants_iw7_devastator" );
    self mm_addmenu( "variants_iw7_devastator", "Reaver VARIANTS", "variant_cat_4" );
    self mm_addoption( "variants_iw7_devastator", "Standard", "give", "iw7_devastator_mp", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Desolate", "give", "iw7_devastator_mp+loot0", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Desolate [MKII]", "give", "iw7_devastator_mp+loot32", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Illusive", "give", "iw7_devastator_mp+loot1", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Illusive [MKII]", "give", "iw7_devastator_mp+loot33", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Judgement", "give", "iw7_devastator_mp+loot7", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Judgement [MKII]", "give", "iw7_devastator_mp+loot39", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Machete", "give", "iw7_devastator_mpl_melee+loot4", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Machete [MKII]", "give", "iw7_devastator_mpl_melee+loot36", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Reanimate", "give", "iw7_devastator_mp+loot2", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Reanimate [MKII]", "give", "iw7_devastator_mp+loot34", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - RODEO", "give", "iw7_devastator_mpr+loot3", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - RODEO [MKII]", "give", "iw7_devastator_mpr+loot35", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Skiver", "give", "iw7_devastator_mp+loot5", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Skiver [MKII]", "give", "iw7_devastator_mp+loot37", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Toro", "give", "iw7_devastator_mp+loot6", "" );
    self mm_addoption( "variants_iw7_devastator", "Reaver - Toro [MKII]", "give", "iw7_devastator_mp+loot38", "" );
    self mm_sub( "variant_cat_4", "S-Ravage", "variants_iw7_spasc" );
    self mm_addmenu( "variants_iw7_spasc", "S-Ravage VARIANTS", "variant_cat_4" );
    self mm_addoption( "variants_iw7_spasc", "Standard", "give", "iw7_spasc_mp", "" );
    self mm_sub( "weapons", "Handguns", "variant_cat_5" );
    self mm_addmenu( "variant_cat_5", "HANDGUNS", "weapons" );
    self mm_sub( "variant_cat_5", "EMC", "variants_iw7_emc" );
    self mm_addmenu( "variants_iw7_emc", "EMC VARIANTS", "variant_cat_5" );
    self mm_addoption( "variants_iw7_emc", "Standard", "give", "iw7_emc_mp", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Avalanche", "give", "iw7_emc_mpr_burst+loot3", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Avalanche [MKII]", "give", "iw7_emc_mpr_burst+loot35", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Brawler", "give", "iw7_emc_mp+loot0", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Brawler [MKII]", "give", "iw7_emc_mp+loot32", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Calamity", "give", "iw7_emc_mp+loot2", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Calamity [MKII]", "give", "iw7_emc_mp+loot34", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Champ", "give", "iw7_emc_mp+loot6", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Champ [MKII]", "give", "iw7_emc_mp+loot38", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Headrush", "give", "iw7_emc_mp+loot7", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Headrush [MKII]", "give", "iw7_emc_mp+loot39", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Heavy Weight", "give", "iw7_emc_mp+loot5", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Heavy Weight [MKII]", "give", "iw7_emc_mp+loot37", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Mulligen", "give", "iw7_emc_mp+loot1", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Mulligen [MKII]", "give", "iw7_emc_mp+loot33", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Switchblade", "give", "iw7_emc_mpl_spread+loot4", "" );
    self mm_addoption( "variants_iw7_emc", "EMC - Switchblade [MKII]", "give", "iw7_emc_mpl_spread+loot36", "" );
    self mm_sub( "variant_cat_5", "Hailstorm", "variants_iw7_revolver" );
    self mm_addmenu( "variants_iw7_revolver", "Hailstorm VARIANTS", "variant_cat_5" );
    self mm_addoption( "variants_iw7_revolver", "Standard", "give", "iw7_revolver_mp", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Culling", "give", "iw7_revolver_mp+loot6", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Culling [MKII]", "give", "iw7_revolver_mp+loot38", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Longshot", "give", "iw7_revolver_mp+loot7", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Longshot [MKII]", "give", "iw7_revolver_mp+loot39", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Malevolent", "give", "iw7_revolver_mp+loot2", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Malevolent [MKII]", "give", "iw7_revolver_mp+loot34", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Ordnance", "give", "iw7_revolver_mpl_single+loot3", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Ordnance [MKII]", "give", "iw7_revolver_mpl_single+loot35", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Thunder", "give", "iw7_revolver_mpr_explosive+loot4", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Tracer", "give", "iw7_revolver_mp+loot1", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Tracer [MKII]", "give", "iw7_revolver_mp+loot33", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Vertex", "give", "iw7_revolver_mp+loot5", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Vertex [MKII]", "give", "iw7_revolver_mp+loot37", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Void", "give", "iw7_revolver_mp+loot0", "" );
    self mm_addoption( "variants_iw7_revolver", "Hailstorm - Void [MKII]", "give", "iw7_revolver_mp+loot32", "" );
    self mm_sub( "variant_cat_5", "Hornet", "variants_iw7_g18c" );
    self mm_addmenu( "variants_iw7_g18c", "Hornet VARIANTS", "variant_cat_5" );
    self mm_addoption( "variants_iw7_g18c", "Standard", "give", "iw7_g18c_mp", "" );
    self mm_sub( "variant_cat_5", "Kendall 44", "variants_iw7_g18" );
    self mm_addmenu( "variants_iw7_g18", "Kendall 44 VARIANTS", "variant_cat_5" );
    self mm_addoption( "variants_iw7_g18", "Standard", "give", "iw7_g18_mpr", "" );
    self mm_addoption( "variants_iw7_g18", "Kendall 44 - Advantage", "give", "iw7_g18_mpr+loot2", "" );
    self mm_addoption( "variants_iw7_g18", "Kendall 44 - Advantage [MKII]", "give", "iw7_g18_mpr+loot34", "" );
    self mm_addoption( "variants_iw7_g18", "Kendall 44 - Cartel", "give", "iw7_g18_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_g18", "Kendall 44 - Cartel [MKII]", "give", "iw7_g18_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_g18", "Kendall 44 - Dominion", "give", "iw7_g18_mpr+loot0", "" );
    self mm_addoption( "variants_iw7_g18", "Kendall 44 - Dominion [MKII]", "give", "iw7_g18_mpr+loot32", "" );
    self mm_addoption( "variants_iw7_g18", "Kendall 44 - Wraith", "give", "iw7_g18_mpr+loot1", "" );
    self mm_addoption( "variants_iw7_g18", "Kendall 44 - Wraith [MKII]", "give", "iw7_g18_mpr+loot33", "" );
    self mm_sub( "variant_cat_5", "Oni", "variants_iw7_nrg" );
    self mm_addmenu( "variants_iw7_nrg", "Oni VARIANTS", "variant_cat_5" );
    self mm_addoption( "variants_iw7_nrg", "Standard", "give", "iw7_nrg_mp", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Amped", "give", "iw7_nrg_mp+loot5", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Amped [MKII]", "give", "iw7_nrg_mp+loot37", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Bulwark", "give", "iw7_nrg_mp+loot6", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Bulwark [MKII]", "give", "iw7_nrg_mp+loot38", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Exile", "give", "iw7_nrg_mp+loot1", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Exile [MKII]", "give", "iw7_nrg_mp+loot33", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Fortuitous", "give", "iw7_nrg_mp+loot2", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Fortuitous [MKII]", "give", "iw7_nrg_mp+loot34", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Ion", "give", "iw7_nrg_mp+loot7", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Ion [MKII]", "give", "iw7_nrg_mp+loot39", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Kaiken", "give", "iw7_nrg_mpl_charge+loot3", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Kaiken [MKII]", "give", "iw7_nrg_mpl_charge+loot35", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Tengu", "give", "iw7_nrg_mpr_smart+loot4", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Tengu [MKII]", "give", "iw7_nrg_mpr_smart+loot36", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Unshakeable", "give", "iw7_nrg_mp+loot0", "" );
    self mm_addoption( "variants_iw7_nrg", "Oni - Unshakeable [MKII]", "give", "iw7_nrg_mp+loot32", "" );
    self mm_sub( "variant_cat_5", "Stallion .44", "variants_iw7_mag" );
    self mm_addmenu( "variants_iw7_mag", "Stallion .44 VARIANTS", "variant_cat_5" );
    self mm_addoption( "variants_iw7_mag", "Standard", "give", "iw7_mag_mp", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Cowboy", "give", "iw7_mag_mp+loot1", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Cowboy [MKII]", "give", "iw7_mag_mp+loot33", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Gale", "give", "iw7_mag_mp+loot0", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Gale [MKII]", "give", "iw7_mag_mp+loot32", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Holliday", "give", "iw7_mag_mpl_epic2+loot6", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Holliday [MKII]", "give", "iw7_mag_mpl_epic2+loot38", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Kickback", "give", "iw7_mag_mp+loot5", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Kickback [MKII]", "give", "iw7_mag_mp+loot37", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Marauder", "give", "iw7_mag_mp+loot8", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Marauder [MKII]", "give", "iw7_mag_mp+loot40", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Marshall", "give", "iw7_mag_mp+loot2", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Marshall [MKII]", "give", "iw7_mag_mp+loot34", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Peacekeeper", "give", "iw7_mag_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Peacekeeper [MKII]", "give", "iw7_mag_mpl+loot35", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Stampede", "give", "iw7_mag_mp+loot4", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Stampede [MKII]", "give", "iw7_mag_mp+loot36", "" );
    self mm_addoption( "variants_iw7_mag", "Stallion .44 - Trick or Treat", "give", "iw7_mag_mp+loot7", "" );
    self mm_sub( "variant_cat_5", "UDM", "variants_iw7_udm45" );
    self mm_addmenu( "variants_iw7_udm45", "UDM VARIANTS", "variant_cat_5" );
    self mm_addoption( "variants_iw7_udm45", "Standard", "give", "iw7_udm45_mp", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Bonanza", "give", "iw7_udm45_mp+loot1", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Bonanza [MKII]", "give", "iw7_udm45_mp+loot33", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Fleet", "give", "iw7_udm45_mp+loot0", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Fleet [MKII]", "give", "iw7_udm45_mp+loot32", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Mod-3", "give", "iw7_udm45_mp+loot2", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Mod-3 [MKII]", "give", "iw7_udm45_mp+loot34", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Raze", "give", "iw7_udm45_mpl+loot4", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Raze [MKII]", "give", "iw7_udm45_mpl+loot36", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Spectre", "give", "iw7_udm45_mpl_stealth+loot5", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Spectre [MKII]", "give", "iw7_udm45_mpl_stealth+loot37", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Stalker", "give", "iw7_udm45_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_udm45", "UDM - Stalker [MKII]", "give", "iw7_udm45_mpl+loot35", "" );
    self mm_sub( "weapons", "Launchers", "variant_cat_6" );
    self mm_addmenu( "variant_cat_6", "LAUNCHERS", "weapons" );
    self mm_sub( "variant_cat_6", "Howitzer", "variants_iw7_glprox" );
    self mm_addmenu( "variants_iw7_glprox", "Howitzer VARIANTS", "variant_cat_6" );
    self mm_addoption( "variants_iw7_glprox", "Standard", "give", "iw7_glprox_mp", "" );
    self mm_sub( "variant_cat_6", "P-LAW", "variants_iw7_chargeshot" );
    self mm_addmenu( "variants_iw7_chargeshot", "P-LAW VARIANTS", "variant_cat_6" );
    self mm_addoption( "variants_iw7_chargeshot", "Standard", "give", "iw7_chargeshot_mp", "" );
    self mm_sub( "variant_cat_6", "Spartan SA3", "variants_iw7_lockon" );
    self mm_addmenu( "variants_iw7_lockon", "Spartan SA3 VARIANTS", "variant_cat_6" );
    self mm_addoption( "variants_iw7_lockon", "Standard", "give", "iw7_lockon_mp", "" );
    self mm_sub( "variant_cat_6", "Venom-X", "variants_iw7_venomx" );
    self mm_addmenu( "variants_iw7_venomx", "Venom-X VARIANTS", "variant_cat_6" );
    self mm_addoption( "variants_iw7_venomx", "Standard", "give", "iw7_venomx_mp", "" );
    self mm_sub( "weapons", "Melee", "variant_cat_7" );
    self mm_addmenu( "variant_cat_7", "MELEE", "weapons" );
    self mm_sub( "variant_cat_7", "Axe", "variants_iw7_axe" );
    self mm_addmenu( "variants_iw7_axe", "Axe VARIANTS", "variant_cat_7" );
    self mm_addoption( "variants_iw7_axe", "Standard", "give", "iw7_axe_mpr_melee", "" );
    self mm_addoption( "variants_iw7_axe", "Axe - Headsman", "give", "iw7_axe_mp+loot0", "" );
    self mm_addoption( "variants_iw7_axe", "Axe - Headsman [MKII]", "give", "iw7_axe_mp+loot32", "" );
    self mm_sub( "variant_cat_7", "Combat Knife", "variants_iw7_knife" );
    self mm_addmenu( "variants_iw7_knife", "Combat Knife VARIANTS", "variant_cat_7" );
    self mm_addoption( "variants_iw7_knife", "Standard", "give", "iw7_knife_mp", "" );
    self mm_sub( "variant_cat_7", "Fists", "variants_iw7_fists" );
    self mm_addmenu( "variants_iw7_fists", "Fists VARIANTS", "variant_cat_7" );
    self mm_addoption( "variants_iw7_fists", "Standard", "give", "iw7_fists_mp", "" );
    self mm_sub( "variant_cat_7", "Katana", "variants_iw7_katana" );
    self mm_addmenu( "variants_iw7_katana", "Katana VARIANTS", "variant_cat_7" );
    self mm_addoption( "variants_iw7_katana", "Standard", "give", "iw7_katana_mp", "" );
    self mm_addoption( "variants_iw7_katana", "Katana - Masamune", "give", "iw7_katana_mp+loot3", "" );
    self mm_addoption( "variants_iw7_katana", "Katana - Masamune [MKII]", "give", "iw7_katana_mp+loot35", "" );
    self mm_sub( "variant_cat_7", "Nunchucks", "variants_iw7_nunchucks" );
    self mm_addmenu( "variants_iw7_nunchucks", "Nunchucks VARIANTS", "variant_cat_7" );
    self mm_addoption( "variants_iw7_nunchucks", "Standard", "give", "iw7_nunchucks_mp", "" );
    self mm_addoption( "variants_iw7_nunchucks", "Nunchucks - Twin Dragons", "give", "iw7_nunchucks_mpl+loot3", "" );
    self mm_addoption( "variants_iw7_nunchucks", "Nunchucks - Twin Dragons [MKII]", "give", "iw7_nunchucks_mpl+loot35", "" );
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
