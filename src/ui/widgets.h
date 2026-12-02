#pragma once
#include "core/model.h"
#include "theme.h"

namespace s3::ui {
// Stack-only drawing adapter. All coordinates are local to the panel, in 1080p units.
struct Canvas {
    const victory_mod_frame* frame;
    float x,y,scale;
    const Theme& theme;
    float opacity;
    void rect(float px,float py,float w,float h,uint32_t color,float alpha=1.0f) const;
    float width(float size,const char* text) const;
    void text(float px,float py,float size,uint32_t color,const char* value,float max_width) const;
    void wrapped(float px,float py,float size,uint32_t color,const char* value,float max_width,int lines) const;
};
void logo(const Canvas&,float x,float y,float scale);
}
