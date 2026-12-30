#pragma once
#include "csos/local_keys.hpp"
#include "csos/local_navigation_view.hpp"
#include <array>
namespace csos {
struct GuideItem {const char* command=nullptr;const char* text=nullptr;};
struct GuideTopic {const char* title;std::array<GuideItem,8> items;};
const GuideTopic* guideTopic(unsigned index);
using GuideMeasure=unsigned(*)(const char*,bool inSession);
struct GuideView {
    std::uint32_t revision=0;
    unsigned topic=0,part=0,parts=0,rows=0;
    bool inSession=false;
    char title[32]{},command[40]{},lines[4][64]{};
};
std::array<MenuControl,5> guideControls(const GuideView&);
Key guideControlHit(const GuideView&,int x,int y);
// Read-only source guide. Layout uses the actual display font through one
// measurement seam; only the current copied page is retained, no page vector.
class Guide {
public:
    explicit Guide(GuideMeasure measure=nullptr):measure_(measure){}
    bool open(bool inSession);
    void close() {view_={};}
    bool accept(const LocalKey&,const GuideView& displayed);
    GuideView view() const {return view_;}
private:
    bool page(unsigned topic,unsigned part,bool inSession);
    GuideMeasure measure_;
    GuideView view_{};
    std::uint32_t sequence_=0;
};
} // namespace csos
