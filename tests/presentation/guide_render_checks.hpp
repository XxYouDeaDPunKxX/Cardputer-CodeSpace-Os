#include "csos/guide.hpp"
static void checkGuide(LocalRasterizer& painter,const std::filesystem::path& output) {
    bool headingsFit=true;
    for(bool small:{false,true}) {
        Guide guide(LocalRasterizer::guideTextWidth);CHECK(guide.open(small));
        for(unsigned topic=0;topic<13;++topic) {
            const auto parts=guide.view().parts;
            for(unsigned part=0;part<parts;++part) {
                const auto view=guide.view();M5Canvas measure;measure.setFont(&fonts::Font4);
                measure.setTextSize(small?.65f:.95f);
                if(measure.textWidth(view.title)>(small?194:304)){std::fprintf(stderr,"guide title too wide small=%u: %s\n",small,view.title);headingsFit=false;}
                measure.setTextSize(small?.80f:.90f);
                if(measure.textWidth(view.command)>(small?194:304)){std::fprintf(stderr,"guide command too wide small=%u: %s\n",small,view.command);headingsFit=false;}
                for(unsigned row=0;row<view.rows;++row)CHECK(measure.textWidth(view.lines[row])<=(small?194:292));
                if(small) {
                    const auto pixels=hudFrame(painter,view,0,6);
                    if(!part)CHECK(pixels==hudFrame(painter,view,0,1));
                    if(topic==7 && !part)saveHud(output/"hud-guide-view.ppm",pixels);
                    std::array<std::uint8_t,3840> guarded;guarded.fill(0xA5);
                    CHECK(!painter.render(view,0,6,guarded.data(),guarded.size()));
                    CHECK(std::all_of(guarded.begin(),guarded.end(),[](auto b){return b==0xA5;}));
                }else {
                    const auto pixels=frame(painter,view,6);if(!part)CHECK(pixels==frame(painter,view,1));
                    if(topic==7 && !part)savePpm(output/"tft-guide-view.ppm",pixels);
                    std::array<std::uint16_t,1440> guarded;guarded.fill(0xA5A5);
                    CHECK(!painter.renderHud(view,0,0,6,guarded.data(),guarded.size()));
                    CHECK(std::all_of(guarded.begin(),guarded.end(),[](auto p){return p==0xA5A5;}));
                }
                guide.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},view);
            }
            guide.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},guide.view());
        }
    }
    CHECK(headingsFit);
    std::puts("PASS all13 source guide topics/parts with actual Font4, body/heading fit, TFT/HUD ownership, strip seams and guards");
}
