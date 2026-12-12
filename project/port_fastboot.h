/* Developer fast boot for automated test runs (opt-in, default off; tools\fastboot.ps1 sets these):
 *   PORT_FAST_BOOT=1            skip the start-up logo / intro movies (SKIP_INTRO=1).
 *   PORT_FAST_BOOT_CUTSCENES=1  also skip story movies, through the port's own cutscene skip (r2_pcextra.cpp).
 *   PORT_BOOT_LEVEL=<where>     start in that level, straight from boot: no auto-save notice, epilepsy warning, title
 *                               or front end. Right after the boot state's enter (func_002C8F4C) has loaded the
 *                               global data with the level list, the game's own "start level, checkpoint"
 *                               (func_0012EC44, as Load Level calls it) runs (hooks in tools/hooks/r2.json,
 *                               r2_pcextra.cpp r2x_direct_early / r2x_boot_direct); gameplay about 24 s after launch.
 *                               If the level list is not there yet, it starts when the title asks for the front end
 *                               instead (func_006BF6DC(sm, 9)), the port pressing Cross / Start to get there.
 *                               <where> is a level folder from the table below or a checkpoint row of iceland (1 = first).
 *   PORT_FAST_BOOT_AT=9         start at the title's front-end request instead of right after boot.
 *   PORT_FAST_BOOT_MENUS=1      reach the level through the menus instead: the old driver presses the pad through
 *                               them (r2_pcextra.cpp fb_drive_tick): auto-save notice, Campaign, Load Level,
 *                               checkpoint row <n> of the first level (Holar), Normal, then the start is
 *                               redirected to the level of the anchor checkpoint.
 *   PORT_BOOT_CHECKPOINT=<cp>   start at that checkpoint: a name from port_fastboot_cps below (the game's Load Level
 *                               table, e.g. cp_boss_catwalks1; the name also picks the level) or a 0-based index in
 *                               the level (r2_pcextra.cpp fb_direct_cp / r2x_boot_checkpoint).
 *   PORT_FAST_BOOT_DUMP=1       log the game's whole level/checkpoint table when it is built ("[fastboot-cp] level
 *                               index name"; with -Menus), to refresh port_fastboot_cps.
 *   PORT_BOOT_DIFFICULTY=<d>    casual / hard / superhuman instead of Normal (direct start: written to the game's
 *                               difficulty int; menus: the driver's difficulty step).
 *   PORT_FAST_BOOT_TRACE=1      log every menu FSCommand once.
 * Once the player is in control, "[fastboot] gameplay ..." is printed (r2_pcextra.cpp). */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>

/* name (the level's folder in packed\levels) -> Load Level checkpoint row of the first level (menu driver), and the
 * anchor checkpoint (a define_checkpoint name only that level has, from its levelconfig.lua) that finds the level in
 * the game's level/checkpoint table, and the level's id in that table (BCES00226 1.00; the direct start uses it when the
 * table is not loaded yet, as the title screen's own commands do: func_00280DBC calls func_0012EC44(6, 0x1E)). */
static const struct { const char* name; int row; const char* anchor; const char* title; int id; } port_fastboot_levels[] = {
    { "iceland", 1, "s00_ic_vtol_hv", "Holar, Iceland (the opening)", 0 },
    { "iceland2", 1, "cp_node_interior_3", "", 7 },
    { "twin falls", 1, "tower_battle", "Twin Falls, Idaho", 4 },
    { "bayou", 1, "OUTPOST_WAVE3", "", 8 },
    { "chicago", 1, "s17_cp_leviathan_2", "Chicago, Illinois", 6 },
    { "badlands", 1, "s19_cp_titan_battle_2", "", 5 },
    { "bay area", 1, "cp_helipad", "", 1 },
    { "scotia", 1, "LOADING_DOCK", "", 2 },
    { "scotia ship", 1, "ALAMO", "", 3 },
    { "chicxulub", 1, "cp_boss_catwalks1", "Chicxulub, Mexico (the final level)", 9 },
};

/* the campaign's level/checkpoint table (level id, checkpoint index, name), as the game builds it for Load Level
 * (dumped with PORT_FAST_BOOT_DUMP=1 from a -Menus run). The direct start runs before the game builds it, so
 * PORT_BOOT_CHECKPOINT=<name> is looked up here then. */
struct port_fastboot_cp { int level, index; const char* name; };
static const port_fastboot_cp port_fastboot_cps[] = {
    { 5, 0, "s00_cp_start_area_1" },
    { 5, 1, "s01_cp_front_cliffs_1" },
    { 5, 2, "s01_cp_front_cliffs_2" },
    { 5, 3, "s01_cp_front_cliffs_3" },
    { 5, 4, "s02_cp_back_cliffs_1" },
    { 5, 5, "s03_cp_spinner_cave_1" },
    { 5, 6, "s03_cp_spinner_cave_2" },
    { 5, 7, "s04_cp_leaper_cave_1" },
    { 5, 8, "s05_cp_cliff_tubes_1" },
    { 5, 9, "s05_cp_cliff_tubes_2" },
    { 5, 10, "s06_cp_bridge_battle_1" },
    { 5, 11, "s07_cp_swarm_teaser_1" },
    { 5, 12, "s07_cp_swarm_teaser_2" },
    { 5, 13, "s08_cp_underground_tubes_1" },
    { 5, 14, "s09_cp_swarm_tube_chase_1" },
    { 5, 15, "s10_cp_swarm_tube_chase_1" },
    { 5, 16, "s10_cp_swarm_tube_chase_2" },
    { 5, 17, "s11_cp_control_room_1" },
    { 5, 18, "s11_cp_control_room_2" },
    { 5, 19, "s12_cp_catwalks_1" },
    { 5, 20, "s12_cp_catwalks_2" },
    { 5, 21, "s13_cp_first_generator_1" },
    { 5, 22, "s13_cp_first_generator_2" },
    { 5, 23, "s14_cp_second_generator_1" },
    { 5, 24, "s14_cp_second_generator_2" },
    { 5, 25, "s15_cp_pit_1" },
    { 5, 26, "s15_cp_pit_2" },
    { 5, 27, "s16_cp_elevator_1" },
    { 5, 28, "s17_cp_swarm_battle_1" },
    { 5, 29, "s17_cp_swarm_battle_2" },
    { 5, 30, "s18_cp_elevator_ride_1" },
    { 5, 31, "s18_cp_elevator_ride_2" },
    { 5, 32, "s19_cp_titan_battle_1" },
    { 5, 33, "s19_cp_titan_battle_2" },
    { 1, 0, "cp_halevision_start" },
    { 1, 1, "cp_gameplay_start" },
    { 1, 2, "cp_meetfuries" },
    { 1, 3, "cp_hallambush" },
    { 1, 4, "cp_moonpool_1" },
    { 1, 5, "cp_moonpool_2" },
    { 1, 6, "cp_moonpool_3" },
    { 1, 7, "cp_engine_room_0" },
    { 1, 8, "cp_engine_room_1" },
    { 1, 9, "cp_engine_room_1b" },
    { 1, 10, "cp_engine_room_1c" },
    { 1, 11, "cp_engine_room_1d" },
    { 1, 12, "cp_engine_room_2" },
    { 1, 13, "cp_prisons_1" },
    { 1, 14, "cp_weapons_lab_1" },
    { 1, 15, "cp_weapons_lab_2" },
    { 1, 16, "cp_weapons_lab_3" },
    { 1, 17, "cp_weapons_lab_4" },
    { 1, 18, "cp_battery1" },
    { 1, 19, "cp_battery2" },
    { 1, 20, "cp_subdocks_bf_1" },
    { 1, 21, "cp_subdocks_bf_2" },
    { 1, 22, "cp_subdocks_quiet" },
    { 1, 23, "cp_subdocks_titans" },
    { 1, 24, "cp_subdocks_titans_one_dead" },
    { 1, 25, "cp_subdocks_titans_dead" },
    { 1, 26, "cp_motor_pool_start" },
    { 1, 27, "cp_motor_pool_midpoint" },
    { 1, 28, "cp_motor_pool_end" },
    { 1, 29, "cp_corridors_3_start" },
    { 1, 30, "cp_malikov_lab" },
    { 1, 31, "cp_final_water_1" },
    { 1, 32, "cp_final_water_2" },
    { 1, 33, "cp_helipad" },
    { 8, 0, "START" },
    { 8, 1, "TREELINE" },
    { 8, 2, "TREX" },
    { 8, 3, "DOCK_HEAD" },
    { 8, 4, "DOCK_JUMP" },
    { 8, 5, "DEAD_ROOFIES" },
    { 8, 6, "DOWNSTAIRS" },
    { 8, 7, "RIVERBOAT_HEAD" },
    { 8, 8, "RIVERBOAT_TOP" },
    { 8, 9, "TITANS_DEAD" },
    { 8, 10, "STREETFIGHT" },
    { 8, 11, "STREET_AMBUSH" },
    { 8, 12, "BRIDGE_HEAD" },
    { 8, 13, "UNDERBRIDGE" },
    { 8, 14, "FOREST" },
    { 8, 15, "TUNNELS" },
    { 8, 16, "LAGOON" },
    { 8, 17, "TURRET_TOWN" },
    { 8, 18, "BELOW_CARGO_PLATFORM" },
    { 8, 19, "OUTPOST" },
    { 8, 20, "OUTPOST_WAVE2" },
    { 8, 21, "OUTPOST_WAVE3" },
    { 6, 0, "s01_cp_start_area_1" },
    { 6, 1, "s01_cp_alleyways_1" },
    { 6, 2, "s02_cp_alleyways_1" },
    { 6, 3, "s02_cp_alleyways_2" },
    { 6, 4, "s02_cp_alleyways_3" },
    { 6, 5, "s02_cp_alleyways_4" },
    { 6, 6, "s02_cp_alleyways_5" },
    { 6, 7, "s04_cp_floodedhotel_1" },
    { 6, 8, "s04_cp_floodedhotel_2" },
    { 6, 9, "s05_cp_floodedstreets_1" },
    { 6, 10, "s05_cp_floodedstreets_2" },
    { 6, 11, "s05_cp_floodedstreets_3" },
    { 6, 12, "s06_cp_construction_1" },
    { 6, 13, "s06_cp_construction_2" },
    { 6, 14, "s08_cp_leechhotel_1" },
    { 6, 15, "s08_cp_leechhotel_2" },
    { 6, 16, "s08_cp_leechhotel_3" },
    { 6, 17, "s09_cp_bridgebattle_1" },
    { 6, 18, "s09_cp_bridgebattle_2" },
    { 6, 19, "s09_cp_bridgebattle_3" },
    { 6, 20, "s10_cp_squarebattle_1" },
    { 6, 21, "s10_cp_squarebattle_2" },
    { 6, 22, "s10_cp_squarebattle_3" },
    { 6, 23, "s10_cp_squarebattle_4" },
    { 6, 24, "s12_cp_transition_1" },
    { 6, 25, "s13_cp_balconies_1" },
    { 6, 26, "s14_cp_balconies_1" },
    { 6, 27, "s14_cp_balconies_2" },
    { 6, 28, "s15_cp_deptstore_1" },
    { 6, 29, "s16_cp_leviathan_1" },
    { 6, 30, "s16_cp_leviathan_2" },
    { 6, 31, "s16_cp_leviathan_3" },
    { 6, 32, "s17_cp_leviathan_1" },
    { 6, 33, "s17_cp_leviathan_2" },
    { 9, 0, "cp_gameplay_start" },
    { 9, 1, "cp_hanger_elevator" },
    { 9, 2, "cp_mall_elevator" },
    { 9, 3, "cp_mall_steelhead_ambush" },
    { 9, 4, "cp_towers_start" },
    { 9, 5, "cp_stalker_room" },
    { 9, 6, "cp_stalker_fight" },
    { 9, 7, "cp_stalker_dead" },
    { 9, 8, "cp_boiler_intro" },
    { 9, 9, "cp_boiler_room2" },
    { 9, 10, "cp_boiler_chameleon_ambush2" },
    { 9, 11, "cp_boiler_room4" },
    { 9, 12, "cp_final_boiler_room" },
    { 9, 13, "cp_boiler_room_complete" },
    { 9, 14, "cp_trex" },
    { 9, 15, "cp_trex_room_complete" },
    { 9, 16, "cp_decks1_start" },
    { 9, 17, "cp_titan_dead" },
    { 9, 18, "cp_2x_titan_fight" },
    { 9, 19, "cp_hanger2_start" },
    { 9, 20, "cp_hanger2_midpoint" },
    { 9, 21, "cp_hanger2_end" },
    { 9, 22, "cp_vertigo" },
    { 9, 23, "cp_boss_catwalks1" },
    { 9, 24, "cp_boss_end_catwalks1" },
    { 9, 25, "cp_boss_arena" },
    { 9, 26, "cp_boss_movie" },
    { 9, 27, "cp_do_the_collapse_1" },
    { 9, 28, "cp_do_the_collapse_2" },
    { 9, 29, "cp_do_the_collapse_3" },
    { 0, 0, "s00_ic_vtol_hv" },
    { 0, 1, "s01_ic_start_area_1" },
    { 0, 2, "s01_ic_on_the_ledge" },
    { 0, 3, "s02_ic_in_the_hut" },
    { 0, 4, "s03_ic_battlefield_start" },
    { 0, 5, "s04_ic_start_prison_pits" },
    { 0, 6, "s05_ic_prison_chase" },
    { 0, 7, "s05_ic_prison_2" },
    { 0, 8, "s07_ic_Dedalus_holding_area" },
    { 0, 9, "s08_ic_drop" },
    { 0, 10, "s08_ic_goliath2" },
    { 0, 11, "s10_ic_bridge" },
    { 0, 12, "s11_ic_tunnel_start" },
    { 0, 13, "s11_ic_maintenance" },
    { 7, 0, "cp_gameplay_start" },
    { 7, 1, "cp_flagfield" },
    { 7, 2, "cp_interior_1" },
    { 7, 3, "cp_helipad_1" },
    { 7, 4, "cp_helipad_2" },
    { 7, 5, "cp_supply_room" },
    { 7, 6, "cp_rundown" },
    { 7, 7, "cp_sniper_alley_1" },
    { 7, 8, "cp_elevator_1" },
    { 7, 9, "cp_battlefield_1" },
    { 7, 10, "cp_battlefield_2" },
    { 7, 11, "cp_battlefield_3" },
    { 7, 12, "cp_node_interior_1" },
    { 7, 13, "cp_node_interior_2" },
    { 7, 14, "cp_node_interior_3" },
    { 2, 0, "START" },
    { 2, 1, "CONVOY_0" },
    { 2, 2, "CONVOY_1" },
    { 2, 3, "CONVOY_2" },
    { 2, 4, "CREEK_HEAD" },
    { 2, 5, "CREEK_END" },
    { 2, 6, "POST_SWARM" },
    { 2, 7, "MID_FOREST" },
    { 2, 8, "CLEARCUT_HEAD" },
    { 2, 9, "PRE_SPINNER_RD" },
    { 2, 10, "SPINNER_CREEK" },
    { 2, 11, "TOWN_INTRO" },
    { 2, 12, "PRE_TOWN" },
    { 2, 13, "POST_TITAN" },
    { 2, 14, "PRE_TRAINPLAT" },
    { 2, 15, "TRAINPLAT" },
    { 2, 16, "POST_TRAINPLAT" },
    { 2, 17, "LUMBERMILL_START" },
    { 2, 18, "RAZE" },
    { 2, 19, "WAREHOUSE_START" },
    { 2, 20, "CATWALK" },
    { 2, 21, "BALCONY" },
    { 2, 22, "WOODPILES" },
    { 2, 23, "LOADING_DOCK" },
    { 3, 0, "LANDING_BAY" },
    { 3, 1, "START_HALL" },
    { 3, 2, "TUBES" },
    { 3, 3, "PRE_CHASM_A" },
    { 3, 4, "CHASM_A" },
    { 3, 5, "POST_CHASM_A" },
    { 3, 6, "PRE_CONTROL_ROOM" },
    { 3, 7, "CONTROL_ROOM" },
    { 3, 8, "POST_CONTROL_ROOM" },
    { 3, 9, "PRE_CHASM_B" },
    { 3, 10, "MEET_CAPELLI" },
    { 3, 11, "ALAMO" },
    { 4, 0, "start" },
    { 4, 1, "after_movie" },
    { 4, 2, "before_hawthorne" },
    { 4, 3, "after_hawthorne" },
    { 4, 4, "saved_warner" },
    { 4, 5, "streets" },
    { 4, 6, "before_diner" },
    { 4, 7, "interiors" },
    { 4, 8, "after_warehouse" },
    { 4, 9, "before_theater" },
    { 4, 10, "townsquare" },
    { 4, 11, "alley" },
    { 4, 12, "trainyard" },
    { 4, 13, "bridge" },
    { 4, 14, "base" },
    { 4, 15, "tower_chase" },
    { 4, 16, "tower_battle" },
};
static inline const port_fastboot_cp* port_fastboot_find_cp(const char* name)
{
    for (const port_fastboot_cp& c : port_fastboot_cps) if (!_stricmp(c.name, name)) return &c;
    return nullptr;
}

static inline int port_fastboot_env_on(const char* name)
{
    const char* e = getenv(name);
    return e && *e && *e != '0';
}

static inline std::string port_fastboot_level_name(void)
{
    if (!port_fastboot_env_on("PORT_FAST_BOOT")) return std::string();   /* dev tooling: PORT_FAST_BOOT=1 only */
    const char* e = getenv("PORT_BOOT_LEVEL");
    std::string v(e ? e : "");
    const size_t s = v.find_last_of("/\\");                 /* "levels/iceland" works too */
    if (s != std::string::npos) v = v.substr(s + 1);
    for (auto& c : v) c = (char)tolower((unsigned char)c);
    return v;
}
/* PORT_BOOT_LEVEL -> its anchor checkpoint name, or null */
static inline const char* port_fastboot_anchor(void)
{
    const std::string v = port_fastboot_level_name();
    for (auto& l : port_fastboot_levels) if (v == l.name) return l.anchor;
    return nullptr;
}
/* PORT_BOOT_LEVEL -> its level id (-1 = a row number / unknown) */
static inline int port_fastboot_level_id(void)
{
    const std::string v = port_fastboot_level_name();
    for (auto& l : port_fastboot_levels) if (v == l.name) return l.id;
    return -1;
}
/* PORT_BOOT_LEVEL -> Load Level row 1.. (0 = none) */
static inline int port_fastboot_row(void)
{
    if (!port_fastboot_env_on("PORT_FAST_BOOT")) return 0;
    const char* e = getenv("PORT_BOOT_LEVEL");
    if (!e || !*e) return 0;
    const std::string v = port_fastboot_level_name();
    for (auto& l : port_fastboot_levels) if (v == l.name) return l.row;
    if (!v.empty() && v.find_first_not_of("0123456789") == std::string::npos && atoi(v.c_str()) >= 1) return atoi(v.c_str());
    fprintf(stderr, "[fastboot] PORT_BOOT_LEVEL=%s: unknown (a name such as iceland, or a Load Level row number)\n", e);
    return 0;
}

/* PORT_BOOT_LEVEL straight from boot (default) or through the menus (PORT_FAST_BOOT_MENUS=1) */
static inline int port_fastboot_direct(void)
{
    return port_fastboot_row() > 0 && !port_fastboot_env_on("PORT_FAST_BOOT_MENUS");
}

static inline void port_fastboot_putenv(const char* k, const char* v)
{
#ifdef _WIN32
    std::string s = std::string(k) + "=" + v;
    _putenv(s.c_str());
#else
    setenv(k, v, 1);
#endif
}

/* main(), before the guest starts */
static inline void port_fastboot_init(void)
{
    if (port_fastboot_env_on("PORT_FAST_BOOT")) {
        port_fastboot_putenv("SKIP_INTRO", "1");
        fprintf(stderr, "[fastboot] PORT_FAST_BOOT=1: intro movies skipped%s\n",
                port_fastboot_env_on("PORT_FAST_BOOT_CUTSCENES") ? ", cutscenes skipped (PORT_FAST_BOOT_CUTSCENES=1)" : "");
    }
    const int row = port_fastboot_row();
    const char* an = port_fastboot_anchor();
    if (row && !port_fastboot_env_on("PORT_FAST_BOOT_MENUS"))
        fprintf(stderr, "[fastboot] PORT_BOOT_LEVEL=%s: started directly, no front end (%s%s)\n", getenv("PORT_BOOT_LEVEL"),
                an ? "level of " : "iceland, checkpoint row ", an ? an : std::to_string(row).c_str());
    else if (row) fprintf(stderr, "[fastboot] PORT_BOOT_LEVEL=%s: the menus are driven to Campaign > Load Level, checkpoint row %d%s%s%s\n",
                     getenv("PORT_BOOT_LEVEL"), row, an ? ", then the start is redirected to the level of " : "", an ? an : "",
                     an ? " (found by name)" : "");
    const char* cp = getenv("PORT_BOOT_CHECKPOINT");
    if (port_fastboot_env_on("PORT_FAST_BOOT") && cp && *cp && *cp != '0') fprintf(stderr, "[fastboot] PORT_BOOT_CHECKPOINT=%s: the level starts at that checkpoint\n", cp);
}
