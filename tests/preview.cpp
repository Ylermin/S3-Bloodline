// Emits the actual Renderer draw calls as JSONL. Font metrics are simulated;
// this is a reproducible layout preview, never a screenshot from the game.
#include "ui/ui.h"
#include <cstdio>
#include <cstring>

namespace {
void json_string(const char* value) {
    std::putchar('"');
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(value);*p;++p) {
        if(*p=='"'||*p=='\\') {std::putchar('\\');std::putchar(*p);}
        else if(*p<32) std::printf("\\u%04x",*p);
        else std::putchar(*p);
    }
    std::putchar('"');
}
void VICTORY_MOD_CALL text(float x,float y,float size,uint32_t color,const char* value) {
    std::printf("{\"kind\":\"text\",\"x\":%.3f,\"y\":%.3f,\"size\":%.3f,\"color\":%u,\"text\":",x,y,size,color);
    json_string(value);std::puts("}");
}
void VICTORY_MOD_CALL rect(float x,float y,float width,float height,uint32_t color) {
    std::printf("{\"kind\":\"rect\",\"x\":%.3f,\"y\":%.3f,\"width\":%.3f,\"height\":%.3f,\"color\":%u}\n",x,y,width,height,color);
}
void VICTORY_MOD_CALL measure(float size,const char* value,float* width,float* height) {
    *width=static_cast<float>(std::strlen(value))*size*0.60f;*height=size;
}
}
int main(int argc,char** argv) {
    s3::Config config;config.theme=0;
    s3::View view;view.open=true;view.compatible=true;
    if(argc>1&&std::strcmp(argv[1],"ghost")==0) config.theme=1;
    constexpr const char* labels[]={"Player Options","Weapon Options","Time Options","Teleport Options","Vehicle Options","Weather Options","Settings"};
    view.count=7;
    for(size_t i=0;i<view.count;++i) {
        std::snprintf(view.rows[i].label.data(),view.rows[i].label.size(),"%s",labels[i]);
        view.rows[i].submenu=true;
        view.rows[i].description="Configure the local player in offline story mode.";
    }
    std::snprintf(view.status.data(),view.status.size(),"LAYOUT PREVIEW - simulated SDK host");
    const victory_mod_frame frame{sizeof(victory_mod_frame),1920,1080,1.0f/60.0f,text,measure,nullptr,nullptr,rect};
    s3::ui::Renderer renderer;renderer.draw(&frame,config,view);
    return 0;
}
