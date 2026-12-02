#include "widgets.h"
#include <algorithm>
#include <array>

namespace s3::ui {
namespace {
struct Point {float x,y;};
// Same two original contours as assets/logo.svg, filled with 1-unit scan strips.
constexpr std::array<Point,12> s{{{7,0},{29,0},{26,6},{12,6},{11,10},{25,10},{21,28},{0,28},{3,22},{16,22},{17,16},{3,16}}};
constexpr std::array<Point,14> three{{{33,0},{56,0},{51,28},{28,28},{31,22},{44,22},{45,17},{33,17},{34,11},{46,11},{47,6},{32,6},{33,0},{33,0}}};
template<size_t N> void polygon(const Canvas& canvas,const std::array<Point,N>& points,float x,float y,float scale) {
    for(int row=0;row<28;++row) {
        const float scan=static_cast<float>(row)+0.5f;
        std::array<float,N> intersections{};
        size_t count=0;
        for(size_t i=0;i<N;++i) {
            const auto& a=points[i]; const auto& b=points[(i+1)%N];
            if((a.y<=scan && b.y>scan)||(b.y<=scan && a.y>scan))
                intersections[count++]=a.x+(scan-a.y)*(b.x-a.x)/(b.y-a.y);
        }
        std::sort(intersections.begin(),intersections.begin()+static_cast<ptrdiff_t>(count));
        for(size_t i=0;i+1<count;i+=2)
            canvas.rect(x+intersections[i]*scale,y+static_cast<float>(row)*scale,
                        (intersections[i+1]-intersections[i])*scale,scale,canvas.theme.accent);
    }
}
}
void logo(const Canvas& canvas,float x,float y,float scale) {
    polygon(canvas,s,x,y,scale); polygon(canvas,three,x,y,scale);
}
}
