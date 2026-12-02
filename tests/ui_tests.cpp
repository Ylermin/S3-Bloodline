#include "ui/ui.h"
#include "ui/theme.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace {
int failures=0;
void check(bool condition,const char* name) {
    if(!condition) {std::fprintf(stderr,"FAIL: %s\n",name);++failures;}
}
std::array<bool,256> keys{};
std::vector<s3::Command> commands;
uint32_t captured=0;
int key_calls=0,rectangles=0,texts=0;
float viewport_w=1920,viewport_h=1080;
bool bounds_ok=true;
int VICTORY_MOD_CALL down(uint32_t key) {++key_calls;return key<keys.size()&&keys[key];}
void command(s3::Command value) {commands.push_back(value);}
void capture(uint32_t value) {captured=value;}
void VICTORY_MOD_CALL measure(float size,const char* text,float* width,float* height) {
    *width=static_cast<float>(std::strlen(text))*size*0.5f;*height=size;
}
void VICTORY_MOD_CALL rect(float x,float y,float width,float height,uint32_t) {
    ++rectangles;
    bounds_ok&=std::isfinite(x)&&std::isfinite(y)&&x>=0&&y>=0&&width>0&&height>0&&
               x+width<=viewport_w+0.01f&&y+height<=viewport_h+0.01f;
}
void VICTORY_MOD_CALL text(float x,float y,float size,uint32_t,const char* value) {
    ++texts;float w=0,h=0;measure(size,value,&w,&h);
    bounds_ok&=std::isfinite(x)&&std::isfinite(y)&&x>=0&&y>=0&&size>0&&
               x+w<=viewport_w+0.01f&&y+h<=viewport_h+0.01f;
}
victory_mod_frame frame{sizeof(victory_mod_frame),1920,1080,0.1f,text,measure,down,nullptr,rect};
void clear() {keys.fill(false);commands.clear();captured=0;key_calls=0;rectangles=0;texts=0;bounds_ok=true;}
}
int main() {
    using namespace s3;
    Config cfg;View view;view.open=true;
    ui::Input input;
    clear();input.poll(&frame,cfg,view,command,capture);keys[0x28]=true;input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==1&&commands.back()==Command::Down,"fresh arrow press");
    for(int i=0;i<3;++i) input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==1,"initial repeat delay");
    input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==2,"held arrow repeat after delay");
    input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==3,"steady held arrow repeat");
    keys.fill(false);input.poll(&frame,cfg,view,command,capture);
    keys[0x28]=true;input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==4,"release resets edge");

    clear();input.reset();input.poll(&frame,cfg,view,command,capture);keys[0x68]=true;input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==1&&commands[0]==Command::Up,"numpad8 alias");
    clear();input.reset();input.poll(&frame,cfg,view,command,capture);keys[0x0D]=true;
    for(int i=0;i<20;++i) input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==1&&commands[0]==Command::Select,"activation never repeats");
    clear();input.reset();view.open=false;input.poll(&frame,cfg,view,command,capture);keys[0x28]=true;input.poll(&frame,cfg,view,command,capture);
    check(commands.empty(),"closed menu ignores arrows");
    keys[0x2D]=true;input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==1&&commands[0]==Command::Toggle,"closed menu accepts toggle");

    clear();input.reset();view.open=true;view.capture_key=0;keys[0x0D]=true;
    input.poll(&frame,cfg,view,command,capture);
    check(captured==0&&commands.empty(),"capture waits activating key release");
    keys.fill(false);input.poll(&frame,cfg,view,command,capture);
    keys[0x75]=true;input.poll(&frame,cfg,view,command,capture);
    check(captured==0x75,"released capture accepts next key");
    captured=0;input.poll(&frame,cfg,view,command,capture);
    check(captured==0,"capture does not repeat held key");
    view.capture_key=-1;

    // A movement key used for capture must stay swallowed until released.
    clear();input.reset();view.capture_key=2;
    input.poll(&frame,cfg,view,command,capture);
    keys[0x28]=true;input.poll(&frame,cfg,view,command,capture);
    check(captured==0x28,"capture accepts movement key");
    view.capture_key=-1;
    for(int i=0;i<12;++i) input.poll(&frame,cfg,view,command,capture);
    check(commands.empty(),"captured movement key suppressed until release");

    clear();input.reset();keys[0x2D]=true;
    for(int i=0;i<12;++i) input.poll(&frame,cfg,view,command,capture);
    check(commands.empty(),"focus restoration suppresses held toggle until release");
    keys.fill(false);input.poll(&frame,cfg,view,command,capture);
    keys[0x2D]=true;input.poll(&frame,cfg,view,command,capture);
    check(commands.size()==1&&commands[0]==Command::Toggle,"fresh toggle after focus restoration");

    clear();input.reset();auto old_frame=frame;
    old_frame.struct_size=static_cast<uint32_t>(offsetof(victory_mod_frame,key_down));
    input.poll(&old_frame,cfg,view,command,capture);
    check(key_calls==0&&commands.empty(),"old input ABI does not access missing callback");
    old_frame=frame;old_frame.key_down=nullptr;input.poll(&old_frame,cfg,view,command,capture);
    check(commands.empty(),"null key callback safe");

    ui::Renderer renderer;clear();view.open=false;
    renderer.draw(&frame,cfg,view);
    check(rectangles==0&&texts==0,"closed menu renders nothing");
    cfg.fps=true;renderer.draw(&frame,cfg,view);
    check(texts==1&&rectangles==0,"only explicit fps draws when closed");
    cfg.fps=false;cfg.position=true;std::snprintf(view.position.data(),view.position.size(),"10.0, 20.0, 30.0");
    clear();renderer.draw(&frame,cfg,view);
    check(texts==1&&rectangles==0,"only explicit position draws when closed");cfg.position=false;
    view.open=true;view.count=20;view.selected=19;view.title="WEAPON OPTIONS";
    for(size_t i=0;i<view.rows.size();++i) {
        auto& row=view.rows[i];
        std::snprintf(row.label.data(),row.label.size(),"A very long dynamic weapon name %zu requiring truncation",i);
        std::snprintf(row.value.data(),row.value.size(),"EQUIPPED WITH A VERY LONG VALUE %zu",i);
        row.description="A long feature description that must wrap across two lines without going beyond the panel or viewport.";
    }
    view.rows[19].toggle=true;view.rows[19].checked=true;
    clear();renderer.draw(&frame,cfg,view);
    check(rectangles>0&&texts>0&&bounds_ok,"1080p long labels and scrolling stay in viewport");
    frame.width=320;frame.height=180;viewport_w=320;viewport_h=180;
    cfg.x=50000;cfg.y=50000;cfg.scale=2;
    clear();renderer.draw(&frame,cfg,view);
    check(bounds_ok&&texts>0,"low resolution and extreme position fit viewport");
    cfg.x=std::numeric_limits<float>::quiet_NaN();cfg.y=cfg.x;cfg.scale=cfg.x;cfg.opacity=cfg.x;
    clear();renderer.draw(&frame,cfg,view);
    check(bounds_ok,"nonfinite layout values safely default");
    clear();old_frame=frame;old_frame.struct_size=static_cast<uint32_t>(offsetof(victory_mod_frame,draw_rect));
    renderer.draw(&old_frame,cfg,view);
    check(rectangles==0&&texts==0,"truncated rendering ABI draws nothing");
    clear();old_frame=frame;old_frame.draw_rect=nullptr;renderer.draw(&old_frame,cfg,view);
    check(rectangles==0&&texts==0,"null rectangle callback safe");
    check(ui::ThemeManager::get(0).accent==0xC11232FF,"Bloodline exact accent");
    check(std::strcmp(ui::ThemeManager::get(-1).name,"Ghost")==0,"invalid theme falls back to Ghost");
    check((ui::ThemeManager::alpha(0x123456FF,0.5f)&255u)==127u,"alpha preserves RGB and scales opacity");
    std::printf("UI tests: %s (%d failures)\n",failures?"FAILED":"PASS",failures);
    return failures?1:0;
}
