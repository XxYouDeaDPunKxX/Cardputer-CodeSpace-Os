#include "csos/local_presenter.hpp"
#include <M5GFX.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
struct Panel : DisplayPort {
    std::vector<std::uint8_t> image=std::vector<std::uint8_t>(320*240*2),held;
    const std::uint8_t* retained=nullptr;PixelRegion region{};unsigned calls=0;
    bool initialize() override {return true;}
    bool beginImage(PixelRegion) override {CHECK(!retained);return true;}
    void endImage() override {CHECK(!retained);}
    bool submit(PixelRegion r,const std::uint8_t* bytes,std::size_t count) override {
        CHECK(!retained && r.x==0 && r.width==320 && r.height>0 && r.height<=16 && count==std::size_t(r.width*r.height*2));
        region=r;retained=bytes;held.assign(bytes,bytes+count);++calls;return true;
    }
    bool completed() override {
        CHECK(retained && std::equal(held.begin(),held.end(),retained));
        std::copy(held.begin(),held.end(),image.begin()+region.y*640);retained=nullptr;return true;
    }
    bool readTouch(RawTouch& out) override {out={};return true;}
    bool close() override {return !retained;}
};
static unsigned hudCalls;
static bool hudWrite(unsigned,unsigned,const std::uint16_t*,std::size_t){++hudCalls;return true;}
static void check_pinned_sprite_storage() {
    M5Canvas canvas;canvas.setPsram(false);canvas.setColorDepth(16);
    CHECK(canvas.createSprite(320,6));
    for(unsigned y=0;y<6;++y)for(unsigned x=0;x<320;++x)
        canvas.drawPixel(x,y,std::uint16_t((x*149+y*311)&0xffff));
    const auto* bytes=static_cast<const std::uint8_t*>(canvas.getBuffer());
    for(unsigned y=0;y<6;++y)for(unsigned x=0;x<320;++x) {
        const auto numeric=canvas.readPixel(x,y);const auto at=(y*320+x)*2;
        CHECK(bytes[at]==(numeric>>8) && bytes[at+1]==(numeric&255));
    }
}
static void same_home_is_restored_after_partial_desktop_drawing() {
    HomeState state;const auto home=homeView(state,1,"fixture-network",HomeFocus::Primary);
    for(unsigned desktopBands=1;desktopBands<=15;++desktopBands) {
        Panel panel;ExternalDisplay display(panel);CHECK(display.initialize()==DisplayResult::Ok);
        LocalRasterizer renderer;std::array<std::uint8_t,ExternalDisplay::MaxRegionBytes> band{};
        LocalPresenter presenter(display,renderer,band.data(),band.size());unsigned now=0;
        const auto finish=[&](std::uint32_t revision) {
            for(unsigned turn=0;turn<40 && presenter.presentedRevision()!=revision;++turn)
                CHECK(presenter.tick(++now)!=DisplayResult::Fault);
            CHECK(revision && presenter.presentedRevision()==revision && !display.pending());
        };
        finish(presenter.queue(home));const auto expected=panel.image;
        CHECK(presenter.suspend()==DisplayResult::Ok);
        CHECK(display.beginImage({0,0,320,240})==DisplayResult::Ok);band.fill(0xA5);
        for(unsigned n=0;n<desktopBands;++n) {
            CHECK(display.present({0,int(n*16),320,16},band.data(),band.size())==DisplayResult::Ok);
            CHECK(display.pollCompletion()==DisplayResult::Ok);
        }
        // A peer can disconnect before the final band; retain no streaming
        // address window or cached local pixels across the owner handoff.
        CHECK(display.abortImage()==DisplayResult::Ok && panel.image!=expected);
        CHECK(presenter.resume());const auto before=panel.calls;
        finish(presenter.queue(home));
        CHECK(panel.calls-before==15 && panel.image==expected);
    }
}
int main() {
    check_pinned_sprite_storage();
    same_home_is_restored_after_partial_desktop_drawing();
    Panel panel;ExternalDisplay display(panel);CHECK(display.initialize()==DisplayResult::Ok);
    LocalRasterizer renderer;std::array<std::uint8_t,3840> wire{};
    LocalPresenter presenter(display,renderer,wire.data(),wire.size());unsigned now=0;
    const auto finish=[&](std::uint32_t revision) {
        for(unsigned n=0;n<100 && presenter.presentedRevision()!=revision;++n)CHECK(presenter.tick(++now)!=DisplayResult::Fault);
        CHECK(presenter.presentedRevision()==revision && !display.pending());
    };
    HomeState state;auto view=homeView(state,1,"",HomeFocus::Primary);
    finish(presenter.queue(view));CHECK(panel.calls==40);const auto original=panel.image;
    panel.calls=0;const auto unchanged=presenter.queue(view);
    // Unchanged content needs no raster/scan cycle. Commit its current input
    // identity in one turn, without scheduling a40-strip refresh.
    CHECK(presenter.tick(++now)==DisplayResult::Ok);
    CHECK(presenter.presentedRevision()==unchanged && panel.calls==0);
    finish(unchanged);CHECK(panel.calls==0 && panel.image==original);
    view.focus=HomeFocus::Manage;finish(presenter.queue(view));CHECK(panel.calls>0 && panel.calls<40);
    std::vector<std::uint8_t> expected(320*240*2);
    for(unsigned top=0;top<240;top+=6)CHECK(renderer.render(view,top,6,expected.data()+top*640,3840));
    CHECK(panel.image==expected);
    panel.calls=0;finish(presenter.queue(view));CHECK(panel.calls==0);
    Panel larger;ExternalDisplay largerDisplay(larger);CHECK(largerDisplay.initialize()==DisplayResult::Ok);
    std::array<std::uint8_t,ExternalDisplay::MaxRegionBytes> band{};
    LocalPresenter fast(largerDisplay,renderer,band.data(),band.size());const auto fastRevision=fast.queue(view);
    unsigned turns=0;
    while(fast.presentedRevision()!=fastRevision && turns<50) {CHECK(fast.tick(++now)!=DisplayResult::Fault);++turns;}
    CHECK(fast.presentedRevision()==fastRevision && larger.calls==15 && turns<=16);
    CHECK(larger.image==expected);
    std::array<std::uint16_t,1440> pixels{};HudPresenter hud(renderer,hudWrite,pixels.data(),pixels.size());
    OperationalHudView controls;auto revision=hud.queue(controls);
    for(unsigned n=0;n<30 && hud.presentedRevision()!=revision;++n)CHECK(hud.tick()!=DisplayResult::Fault);
    CHECK(hud.presentedRevision()==revision && hudCalls==19);
    hudCalls=0;revision=hud.queue(controls);
    CHECK(hud.tick()==DisplayResult::Ok);
    CHECK(hud.presentedRevision()==revision && hudCalls==0);
    for(unsigned n=0;n<30 && hud.presentedRevision()!=revision;++n)CHECK(hud.tick()!=DisplayResult::Fault);
    CHECK(hud.presentedRevision()==revision && hudCalls==0);
    hud.invalidatePixels();hudCalls=0;revision=hud.queue(controls);
    for(unsigned n=0;n<30 && hud.presentedRevision()!=revision;++n)CHECK(hud.tick()!=DisplayResult::Fault);
    CHECK(hud.presentedRevision()==revision && hudCalls==19);
    Guide guide(LocalRasterizer::guideTextWidth);CHECK(guide.open(true));
    const auto guideView=guide.view();revision=hud.queue(guideView,0);
    for(unsigned n=0;n<30 && hud.presentedRevision()!=revision;++n)CHECK(hud.tick()!=DisplayResult::Fault);
    CHECK(hud.presentedRevision()==revision);
    hudCalls=0;revision=hud.queue(guideView,100);
    // Time-independent content must not spend19 app turns comparing identical
    // pixels merely because a selection-age clock advanced (RT-03).
    CHECK(hud.tick()==DisplayResult::Ok);
    CHECK(hud.presentedRevision()==revision && hudCalls==0);
    std::array<std::uint16_t,1440> prior{},next{};
    for(unsigned top=0;top<113;top+=6) {
        const auto rows=std::min(6u,113-top);
        CHECK(renderer.renderHud(guideView,0,top,rows,prior.data(),prior.size()));
        CHECK(renderer.renderHud(guideView,100,top,rows,next.data(),next.size()));
        CHECK(std::equal(prior.begin(),prior.begin()+240*rows,next.begin()));
    }
    const auto marquee=[&](const auto& animated) {
        auto id=hud.queue(animated,0);
        for(unsigned n=0;n<30 && hud.presentedRevision()!=id;++n)CHECK(hud.tick()!=DisplayResult::Fault);
        CHECK(hud.presentedRevision()==id);hudCalls=0;id=hud.queue(animated,3000);
        unsigned turns=0;
        while(hud.presentedRevision()!=id && turns<30){CHECK(hud.tick()!=DisplayResult::Fault);++turns;}
        CHECK(hud.presentedRevision()==id && turns==19 && hudCalls>0);
    };
    MenuView menu;menu.identity.context.inSession=true;menu.rowCount=1;
    menu.rows[0].selected=menu.rows[0].enabled=true;
    std::memset(menu.rows[0].label,'W',sizeof menu.rows[0].label-1);marquee(menu);
    WifiSetupView wifi;wifi.inSession=true;wifi.page=WifiSetupPage::Networks;wifi.rowCount=1;
    wifi.rows[0].selected=true;std::memset(wifi.rows[0].label,'W',sizeof wifi.rows[0].label-1);marquee(wifi);
    AccessView access;access.inSession=true;access.identity.page=AccessPage::Editing;
    std::memset(access.title,'W',sizeof access.title-1);marquee(access);
    std::puts("PASS exact unchanged TFT/HUD pixels cause zero writes; changed strips preserve framebuffer and DMA lifetime");
}
