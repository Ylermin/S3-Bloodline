#include "ui.h"
#include "widgets.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace s3::ui {
namespace {
float finite_or(float value,float fallback) {return std::isfinite(value)?value:fallback;}
}
void Renderer::reset() {
    selection_=selection_start_=selection_target_=0.0f;selection_time_=0.15f;
    fps_=0.0f;title_=nullptr;was_open_=false;
}
void Renderer::draw(const victory_mod_frame* f,const Config& cfg,const View& view) {
    if(!f || f->struct_size<offsetof(victory_mod_frame,draw_rect)+sizeof(f->draw_rect) ||
       !f->draw_rect || !f->draw_text || f->width<2 || f->height<2) return;
    const float dt=std::clamp(finite_or(f->delta_seconds,0.0f),0.0f,0.1f);
    if(dt>0.0f) { const float current=1.0f/dt; fps_=fps_>0.0f?fps_+(current-fps_)*std::min(dt*4.0f,1.0f):current; }
    const Theme& theme=ThemeManager::get(cfg.theme);
    const float base_scale=std::max(0.9f,static_cast<float>(f->height)/1080.0f)*std::clamp(finite_or(cfg.scale,1.0f),0.5f,2.0f);
    const size_t count=std::min(view.count,view.rows.size());
    const float target_scale=std::min(base_scale,static_cast<float>(f->width)/364.0f);
    const float fit_rows=std::floor((static_cast<float>(f->height)/target_scale-254.0f)/31.0f);
    const size_t visible=std::min(count,static_cast<size_t>(std::clamp(fit_rows,1.0f,10.0f)));
    const float panel_height=230.0f+static_cast<float>(visible)*31.0f;
    const float scale=std::min({base_scale,static_cast<float>(f->width)/364.0f,static_cast<float>(f->height)/(panel_height+24.0f)});
    if(scale<=0.0f) return;
    const float opacity=std::clamp(finite_or(cfg.opacity,0.94f),0.2f,1.0f);
    if(cfg.fps || cfg.position) {
        const Canvas hud{f,std::max(0.0f,static_cast<float>(f->width)-348.0f*scale),8.0f*scale,scale,theme,opacity};
        float y=0.0f;
        if(cfg.fps) {
            char fps[32];std::snprintf(fps,sizeof(fps),"S3  |  %.0f FPS",fps_);
            hud.text(0,y,14,theme.secondary,fps,340);y+=20;
        }
        if(cfg.position) hud.text(0,y,14,theme.secondary,view.position.data(),340);
    }
    if(!view.open) {was_open_=false;return;}
    const float x=std::clamp(finite_or(cfg.x,24.0f)*scale,0.0f,std::max(0.0f,static_cast<float>(f->width)-340.0f*scale));
    const float y=std::clamp(finite_or(cfg.y,24.0f)*scale,0.0f,std::max(0.0f,static_cast<float>(f->height)-panel_height*scale));
    const Canvas c{f,x,y,scale,theme,opacity};
    c.rect(0,0,340,panel_height,theme.background);
    c.rect(0,0,340,78,theme.surface);
    logo(c,16,16,1.4f);
    c.text(111,19,21,theme.text,"S3",210);
    c.text(111,46,10,theme.secondary,"B L O O D L I N E",212);
    c.rect(0,78,340,2,theme.accent);
    char breadcrumb[96];std::snprintf(breadcrumb,sizeof(breadcrumb),"S3 / %s",view.title?view.title:"HOME");
    c.text(14,91,14,theme.secondary,breadcrumb,306);
    const size_t selected=count?std::min(view.selected,count-1):0;
    const size_t first=selected>=visible && visible?selected-visible+1:0;
    const float target=static_cast<float>(selected-first)*31.0f;
    if(!was_open_ || title_!=view.title || std::abs(selection_-target)>310.0f) {
        selection_=selection_start_=selection_target_=target;selection_time_=0.15f;
    } else {
        if(selection_target_!=target) {
            selection_start_=selection_;selection_target_=target;selection_time_=0.0f;
        }
        selection_time_=std::min(selection_time_+dt,0.15f);
        const float t=selection_time_/0.15f;
        selection_=selection_start_+(selection_target_-selection_start_)*t*t*(3.0f-2.0f*t);
    }
    title_=view.title;was_open_=true;
    if(count) {
        c.rect(0,114+selection_,340,31,theme.accent,0.15f);
        c.rect(0,114+selection_,3,31,theme.accent);
    }
    for(size_t i=0;i<visible;++i) {
        const Row& row=view.rows[first+i];
        const float ry=114+static_cast<float>(i)*31;
        const uint32_t text_color=row.enabled?theme.text:theme.secondary;
        const char* value=row.value.data();
        if(!row.enabled && !*value) value="UNAVAILABLE";
        float value_width=std::min(c.width(14,value),124.0f);
        if(row.submenu) value_width=14;
        if(row.toggle && row.enabled) value_width=43;
        const float label_width=std::max(20.0f,304.0f-value_width-12.0f);
        c.text(14,ry+6,17,text_color,row.label.data(),label_width);
        if(row.toggle && row.enabled) {
            c.rect(283,ry+7,43,18,row.checked?theme.accent:theme.surface);
            c.text(290,ry+8,13,row.checked?theme.text:theme.secondary,row.checked?"ON":"OFF",31);
        } else if(row.submenu) {
            c.text(314,ry+7,15,theme.secondary,">",12);
        } else {
            c.text(326-value_width,ry+7,14,text_color,value,value_width);
        }
    }
    const float footer=114+static_cast<float>(visible)*31;
    c.rect(0,footer+2,340,1,theme.surface);
    char counter[48];std::snprintf(counter,sizeof(counter),"%zu / %zu",count?selected+1:0,count);
    c.text(14,footer+12,13,theme.secondary,theme.name,218);
    c.text(272,footer+12,13,theme.secondary,counter,54);
    c.wrapped(14,footer+32,14,theme.text,count?view.rows[selected].description:"No options available.",312,2);
    c.text(14,footer+72,13,view.compatible?theme.secondary:theme.accent,
           view.capture_key>=0?"Release keys, then press a new key":view.status.data(),312);
    c.text(14,footer+94,12,theme.secondary,"ENTER select    BACK return    INS close",312);
}
}
