#include "core/app.h"
#include <bloodline_distance.h>
#include "core/build_guard.h"
#include "config/config.h"
#include <Windows.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

namespace {
int failures = 0, checks = 0;
#define CHECK(expression) do { ++checks; if (!(expression)) { ++failures; std::printf("FAIL line %d: %s\n",__LINE__,#expression); } } while(false)
std::array<unsigned char,1024> image{};
uintptr_t base_value = 0x100000;
victory_game_api api{};
victory_mod_host_api host{};
std::array<bool,VICTORY_GAME_FEATURE_COUNT> capabilities{};
int god=0, ammo=0, police=0, god_writes=0, time_writes=0, time_reads=0, game_reads=0, give_calls=0;
uint32_t hour=23,minute=59;
victory_game_result give_state=VICTORY_GAME_PENDING;
uint32_t returned_type=123;
bool no_player=false;
uintptr_t VICTORY_MOD_CALL title_base() { return base_value; }
size_t VICTORY_MOD_CALL title_size() { return 0x0B06D000; }
int VICTORY_MOD_CALL read_memory(uintptr_t address,void* out,size_t size) {
    if (address < base_value || address-base_value > image.size() || size > image.size()-(address-base_value)) return 0;
    std::memcpy(out,image.data()+(address-base_value),size); return 1;
}
const victory_game_api* VICTORY_MOD_CALL game_api() { ++game_reads; return &api; }
int VICTORY_MOD_CALL available(victory_game_feature feature) { return capabilities[feature] ? 1 : 0; }
int VICTORY_MOD_CALL get_god() { return god; }
int VICTORY_MOD_CALL get_ammo() { return ammo; }
victory_game_result VICTORY_MOD_CALL set_god(int value) { ++god_writes; god=value; return VICTORY_GAME_OK; }
victory_game_result VICTORY_MOD_CALL set_ammo(int value) { ammo=value; return VICTORY_GAME_OK; }
victory_wanted_mode VICTORY_MOD_CALL get_police() { return static_cast<victory_wanted_mode>(police); }
victory_game_result VICTORY_MOD_CALL set_police(victory_wanted_mode value) { police=value; return VICTORY_GAME_OK; }
victory_game_result VICTORY_MOD_CALL get_time(uint32_t* h,uint32_t* m) { ++time_reads; *h=hour; *m=minute; return VICTORY_GAME_OK; }
victory_game_result VICTORY_MOD_CALL set_time(uint32_t h,uint32_t m) { ++time_writes; hour=h; minute=m; return VICTORY_GAME_OK; }
victory_game_result VICTORY_MOD_CALL position(victory_vec3* p) { if(no_player)return VICTORY_GAME_NO_PLAYER; *p={10,20,30}; return VICTORY_GAME_OK; }
victory_game_result VICTORY_MOD_CALL waypoint(victory_vec3*) { return VICTORY_GAME_NO_WAYPOINT; }
victory_game_result VICTORY_MOD_CALL teleport(const victory_vec3*) { return VICTORY_GAME_OK; }
uint32_t VICTORY_MOD_CALL count() { return 2; }
victory_game_result VICTORY_MOD_CALL weapon(uint32_t index,victory_weapon_info* info) {
    if(index>=2)return VICTORY_GAME_INVALID_ARGUMENT;
    info->type=index ? 456 : 123; std::snprintf(info->name,sizeof(info->name),"Weapon %u",index);return VICTORY_GAME_OK;
}
int VICTORY_MOD_CALL equipped(uint32_t type) { return type == 456 ? 1 : 0; }
victory_game_result VICTORY_MOD_CALL give(uint32_t,uint32_t) { ++give_calls; return VICTORY_GAME_PENDING; }
victory_game_result VICTORY_MOD_CALL give_result(uint32_t* type) { *type=returned_type; return give_state; }
void setup() {
    image={}; base_value=0x100000;
    IMAGE_DOS_HEADER dos{};dos.e_magic=IMAGE_DOS_SIGNATURE;dos.e_lfanew=128;
    IMAGE_NT_HEADERS64 nt{};nt.Signature=IMAGE_NT_SIGNATURE;nt.FileHeader.Machine=IMAGE_FILE_MACHINE_AMD64;
    nt.FileHeader.TimeDateStamp=0x6AF783D4;nt.FileHeader.SizeOfOptionalHeader=sizeof(IMAGE_OPTIONAL_HEADER64);
    nt.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR64_MAGIC;nt.OptionalHeader.SizeOfImage=0x0B06D000;
    std::memcpy(image.data(),&dos,sizeof(dos));std::memcpy(image.data()+128,&nt,sizeof(nt));
    api={};api.struct_size=sizeof(api);api.available=available;
    api.god_mode=get_god;api.set_god_mode=set_god;api.unlimited_ammo=get_ammo;api.set_unlimited_ammo=set_ammo;
    api.wanted_mode=get_police;api.set_wanted_mode=set_police;api.world_time=get_time;api.set_world_time=set_time;
    api.player_position=position;api.waypoint=waypoint;api.teleport_player=teleport;
    api.weapon_count=count;api.weapon_info=weapon;api.weapon_equipped=equipped;api.give_weapon=give;api.give_weapon_result=give_result;
    host={};host.struct_size=sizeof(host);host.abi_version=VICTORY_MOD_SDK_ABI_VERSION;
    host.title_base=title_base;host.title_size=title_size;host.read_memory=read_memory;host.game=game_api;
    capabilities.fill(true);god=ammo=police=god_writes=time_writes=time_reads=game_reads=give_calls=0;
    hour=23;minute=59;give_state=VICTORY_GAME_PENDING;returned_type=123;no_player=false;
}
void tick(s3::App& app,float delta=.1f) { victory_mod_frame frame{};frame.struct_size=sizeof(frame);frame.delta_seconds=delta;app.update(&frame); }
void choose(s3::App& app,const char* label) {
    const auto& view=app.view();size_t wanted=view.count;
    for(size_t i=0;i<view.count;++i)if(std::strcmp(view.rows[i].label.data(),label)==0){wanted=i;break;}
    CHECK(wanted<view.count);if(wanted>=view.count)return;
    for(size_t i=0;i<view.count && app.view().selected!=wanted;++i)app.command(s3::Command::Down);
}
void open(s3::App& app,const char* page) {
    app.command(s3::Command::Toggle);choose(app,page);app.command(s3::Command::Select);
}
void sdk_extension_tests() {
    victory_waypoint_distance distance{};
    CHECK(bloodline::measure_distance({0,0,0},{3,4,12},distance)==VICTORY_GAME_OK);
    CHECK(distance.horizontal_metres==5.0 && distance.spatial_metres==13.0);
    CHECK(bloodline::measure_distance({0,0,0},{0,0,0},distance)==VICTORY_GAME_OK);
    CHECK(distance.horizontal_metres==0.0 && distance.spatial_metres==0.0);
    CHECK(bloodline::measure_distance({0,0,0},{std::numeric_limits<float>::quiet_NaN(),0,0},distance)==VICTORY_GAME_FAILED);
    setup();s3::Game game;game.bind(&api);
    CHECK(game.waypoint_distance(distance)==VICTORY_GAME_UNAVAILABLE);
    api.waypoint_distance=[](victory_waypoint_distance* out)->victory_game_result { *out={5,13};return VICTORY_GAME_OK; };
    CHECK(game.waypoint_distance(distance)==VICTORY_GAME_OK && distance.horizontal_metres==5);
    api.struct_size=offsetof(victory_game_api,waypoint_distance);
    CHECK(game.waypoint_distance(distance)==VICTORY_GAME_UNAVAILABLE);
    api.struct_size=sizeof(api);capabilities[VICTORY_GAME_FEATURE_PLAYER]=false;
    CHECK(game.waypoint_distance(distance)==VICTORY_GAME_UNAVAILABLE);
    setup();s3::App app;app.load(&host);tick(app);open(app,"Developer");
    choose(app,"Title Build");CHECK(std::strcmp(app.view().rows[app.view().selected].value.data(),"6AF783D4")==0);app.unload();
    setup();app.load(&host);tick(app);open(app,"Police Options");
    choose(app,"Wanted Level");CHECK(std::strcmp(app.view().rows[app.view().selected].value.data(),"UNAVAILABLE")==0);app.unload();
}
void identity_tests() {
    setup();CHECK(s3::valid_host(&host));CHECK(s3::compatible_title(&host));
    host.abi_version=99;CHECK(!s3::compatible_title(&host));host.abi_version=1;
    host.struct_size=offsetof(victory_mod_host_api,read_memory);CHECK(!s3::compatible_title(&host));host.struct_size=sizeof(host);
    image[128+8]^=1;CHECK(!s3::compatible_title(&host));image[128+8]^=1;
    host.read_memory=nullptr;CHECK(!s3::compatible_title(&host));host.read_memory=read_memory;
    const int32_t negative=-1;std::memcpy(image.data()+offsetof(IMAGE_DOS_HEADER,e_lfanew),&negative,sizeof(negative));CHECK(!s3::compatible_title(&host));
    CHECK(!s3::compatible_title(nullptr));
}
void app_tests() {
    setup();s3::App app;app.load(&host);CHECK(time_reads==0 && game_reads==0);tick(app);CHECK(app.view().compatible);
    open(app,"Player Options");choose(app,"God Mode");app.command(s3::Command::Select);CHECK(god==1);app.unload();CHECK(god==0 && god_writes==2);
    setup();app.load(&host);tick(app);open(app,"Player Options");choose(app,"God Mode");app.command(s3::Command::Select);
    god=0;app.unload();CHECK(god_writes==1); // Another mod changed our state; do not overwrite it.
    setup();god=1;app.load(&host);tick(app);app.unload();CHECK(god==1 && god_writes==0); // Untouched state is not ours.
    setup();api.struct_size=offsetof(victory_game_api,set_god_mode);app.load(&host);tick(app);open(app,"Player Options");
    choose(app,"God Mode");CHECK(!app.view().rows[app.view().selected].enabled);app.command(s3::Command::Select);CHECK(god_writes==0);app.unload();
    setup();host.abi_version=2;app.load(&host);tick(app);CHECK(!app.view().compatible && game_reads==0);app.unload();
    setup();base_value=0;app.load(&host);tick(app);CHECK(!app.view().compatible);base_value=0x100000;tick(app,1.f);CHECK(app.view().compatible);app.unload();
    setup();app.load(&host);tick(app);open(app,"Time Options");choose(app,"Hours");app.command(s3::Command::Right);CHECK(hour==0 && minute==59);
    choose(app,"Minutes");app.command(s3::Command::Right);CHECK(minute==0);choose(app,"18:00");app.command(s3::Command::Select);CHECK(hour==18 && minute==0);
    choose(app,"Freeze Time");app.command(s3::Command::Select);
    hour=19;minute=2;tick(app,.2f);CHECK(hour==18 && minute==0);
    const auto held_writes=time_writes;tick(app,.2f);CHECK(time_writes==held_writes);
    choose(app,"Hours");app.command(s3::Command::Right);CHECK(hour==19);
    hour=20;tick(app,.2f);CHECK(hour==19);
    choose(app,"Freeze Time");app.command(s3::Command::Select);
    hour=21;tick(app,.2f);CHECK(hour==21);
    choose(app,"18:00");
    capabilities[VICTORY_GAME_FEATURE_WORLD_CLOCK]=false;const auto writes=time_writes;app.command(s3::Command::Select);CHECK(time_writes==writes);app.unload();
    setup();app.load(&host);tick(app);open(app,"Weapon Options");choose(app,"Give Weapon");app.command(s3::Command::Select);CHECK(give_calls==1);
    app.command(s3::Command::Select);CHECK(give_calls==1);tick(app);CHECK(std::strstr(app.view().status.data(),"PENDING")!=nullptr || std::strstr(app.view().status.data(),"locked")!=nullptr);
    give_state=VICTORY_GAME_OK;tick(app);CHECK(std::strstr(app.view().status.data(),"Give weapon: OK")!=nullptr);
    choose(app,"Equipped Weapon");CHECK(std::strcmp(app.view().rows[app.view().selected].value.data(),"Weapon 1")==0);app.unload();
    setup();app.load(&host);tick(app);open(app,"Teleport Options");choose(app,"Teleport to Waypoint");app.command(s3::Command::Select);
    CHECK(std::strstr(app.view().status.data(),"NO WAYPOINT")!=nullptr);app.unload();
    setup();s3::Game backend;backend.bind(&api);CHECK(backend.set_time(24,0)==VICTORY_GAME_INVALID_ARGUMENT && time_writes==0);
    CHECK(backend.teleport({std::numeric_limits<float>::quiet_NaN(),0,0})==VICTORY_GAME_INVALID_ARGUMENT);
}
void config_tests(const std::filesystem::path& directory) {
    const auto path=directory/L"validation.ini";
    {std::ofstream out(path);out<<"theme=99\nscale=nan\nx=-4\nopacity=inf\nkey0=38\nkey1=38\nfavorite0=1,2,3\nfavorite1=nan,2,3\n";}
    s3::Config c;CHECK(s3::load_config(c,path));CHECK(c.theme==1 && c.scale==1 && c.x==24 && c.opacity==.94f);
    CHECK(c.keys==s3::Config{}.keys);CHECK(c.favorite_count==1 && c.favorites[0].z==3);
    c.theme=0;c.opacity=.7f;c.fps=true;CHECK(s3::save_config(c,path));s3::Config restored;CHECK(s3::load_config(restored,path));
    CHECK(restored.theme==0 && restored.opacity==.7f && restored.fps && restored.favorite_count==1);
    CHECK(!s3::valid_key(VK_ESCAPE) && !s3::valid_key(VK_F5) && s3::valid_key(VK_INSERT));
}
void additional_feature_tests() {
    setup();s3::App app;app.load(&host);tick(app);open(app,"Weapon Options");
    choose(app,"Unlimited Ammo");app.command(s3::Command::Select);CHECK(ammo==1);
    // The enabled switch remains active across catalogue changes; SDK owns weapon pointers.
    choose(app,"Weapon");app.command(s3::Command::Right);CHECK(ammo==1);
    CHECK(std::strcmp(app.view().rows[app.view().selected].value.data(),"Weapon 1")==0);
    app.unload();CHECK(ammo==0);
    setup();app.load(&host);tick(app);open(app,"Player Options");choose(app,"Police Mode");
    app.command(s3::Command::Left);CHECK(police==2);app.unload();CHECK(police==0);
    setup();app.load(&host);tick(app);open(app,"Time Options");
    hour=24;tick(app);choose(app,"Hours");CHECK(!app.view().rows[app.view().selected].enabled);
    app.command(s3::Command::Right);CHECK(time_writes==0);app.unload();
    setup();image[128+8]^=1;app.load(&host);tick(app);
    CHECK(!app.view().compatible && game_reads==0);app.unload();
    setup();app.load(&host);tick(app);open(app,"Weapon Options");choose(app,"Give Weapon");
    app.command(s3::Command::Select);give_state=VICTORY_GAME_OK;returned_type=456;tick(app);
    CHECK(std::strstr(app.view().status.data(),"another request")!=nullptr);app.unload();
    setup();app.load(&host);tick(app);open(app,"Weapon Options");choose(app,"Give Weapon");
    app.command(s3::Command::Select);for(int i=0;i<11;++i)tick(app,1.f);
    CHECK(give_calls==1 && std::strstr(app.view().status.data(),"timed out")!=nullptr);app.unload();
    setup();app.load(&host);tick(app);open(app,"Teleport Options");choose(app,"Save Current Position");
    no_player=true;app.command(s3::Command::Select);CHECK(app.config().favorite_count==0);
    no_player=false;app.command(s3::Command::Select);CHECK(app.config().favorite_count==1);
    app.unload();s3::Config saved;CHECK(s3::load_config(saved,s3::config_path()));
    CHECK(saved.favorite_count==1 && saved.favorites[0].x==10);
}
}
int main() {
    const auto directory=std::filesystem::temp_directory_path()/(L"S3-core-tests-"+std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(directory);SetEnvironmentVariableW(L"S3_CONFIG_DIR",directory.c_str());
    identity_tests();sdk_extension_tests();app_tests();additional_feature_tests();config_tests(directory);
    SetEnvironmentVariableW(L"S3_CONFIG_DIR",nullptr);std::filesystem::remove_all(directory);
    std::printf("S3 core: %d checks, %d failures\n",checks,failures);return failures ? 1 : 0;
}
