#include "widgets.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace s3::ui {
void Canvas::rect(float px,float py,float w,float h,uint32_t color,float alpha) const {
    const float left=std::clamp(x+px*scale,0.0f,static_cast<float>(frame->width));
    const float top=std::clamp(y+py*scale,0.0f,static_cast<float>(frame->height));
    const float right=std::clamp(x+(px+w)*scale,left,static_cast<float>(frame->width));
    const float bottom=std::clamp(y+(py+h)*scale,top,static_cast<float>(frame->height));
    if(right>left && bottom>top) frame->draw_rect(left,top,right-left,bottom-top,ThemeManager::alpha(color,opacity*alpha));
}
float Canvas::width(float size,const char* value) const {
    if(!value) return 0.0f;
    float w=0.0f,h=0.0f;
    if(frame->measure_text) frame->measure_text(size*scale,value,&w,&h);
    else w=static_cast<float>(std::strlen(value))*size*scale*0.65f;
    return std::isfinite(w) && w>=0.0f ? w/scale : 0.0f;
}
namespace {
void remove_codepoint(char* value) {
    size_t n=std::strlen(value);
    if(!n) return;
    --n;
    while(n>0 && (static_cast<unsigned char>(value[n])&0xC0)==0x80) --n;
    value[n]='\0';
}
}
void Canvas::text(float px,float py,float size,uint32_t color,const char* value,float max_width) const {
    if(!value || !*value || max_width<=0.0f || size<=0.0f) return;
    const float left=x+px*scale, top=y+py*scale;
    if(left<0.0f || top<0.0f || top+size*scale>static_cast<float>(frame->height)) return;
    max_width=std::min(max_width,(static_cast<float>(frame->width)-left)/scale);
    if(max_width<=0.0f) return;
    char copy[256]{};
    std::snprintf(copy,sizeof(copy),"%s",value);
    if(width(size,copy)>max_width) {
        const float dots=width(size,"...");
        if(dots>max_width) return;
        while(copy[0] && width(size,copy)+dots>max_width) remove_codepoint(copy);
        const size_t n=std::strlen(copy);
        if(n+3<sizeof(copy)) std::memcpy(copy+n,"...",4);
    }
    frame->draw_text(left,top,size*scale,color,copy);
}
void Canvas::wrapped(float px,float py,float size,uint32_t color,const char* value,float max_width,int lines) const {
    if(!value) return;
    const char* cursor=value;
    for(int line=0;line<lines && *cursor;++line) {
        if(line==lines-1) { text(px,py+static_cast<float>(line)*(size+4),size,color,cursor,max_width); break; }
        char buffer[256]{};
        size_t used=0,last_space=0;
        while(cursor[used] && used<sizeof(buffer)-1) {
            buffer[used]=cursor[used]; buffer[used+1]='\0';
            if(cursor[used]==' ') last_space=used;
            if(width(size,buffer)>max_width) break;
            ++used;
        }
        if(cursor[used] && last_space>0) used=last_space;
        if(used==0) { text(px,py+static_cast<float>(line)*(size+4),size,color,cursor,max_width); break; }
        // Never split inside a UTF-8 code point.
        while(used>0 && (static_cast<unsigned char>(cursor[used])&0xC0)==0x80) --used;
        if(used==0) break;
        buffer[used]='\0';
        text(px,py+static_cast<float>(line)*(size+4),size,color,buffer,max_width);
        cursor+=used;
        while(*cursor==' ') ++cursor;
    }
}
}
