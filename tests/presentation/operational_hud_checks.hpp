#include "csos/operational_hud.hpp"
static std::vector<std::uint16_t> statusFrame(LocalRasterizer& painter,const HudStatusView& view,unsigned rows) {
    std::vector<std::uint16_t> pixels(240*22);
    for(unsigned top=113;top<135;top+=rows)
        CHECK(painter.renderHudStatus(view,top,std::min(rows,135-top),pixels.data()+(top-113)*240,pixels.size()-(top-113)*240));
    return pixels;
}
static void checkOperationalHud(LocalRasterizer& painter,const std::filesystem::path& output) {
    HudStatusView status; const auto unknown=statusFrame(painter,status,6);
    CHECK(unknown==statusFrame(painter,status,1) && unknown[0]==0x212A);
    status.online=status.ready=true;status.rssi=-40;status.batteryPercent=73;status.cpuPercent=42;status.fps=17;
    const auto known=statusFrame(painter,status,6); CHECK(known!=unknown && known==statusFrame(painter,status,1));
    const char* names[]{"type","type-fn","type-shift","type-ctrl","type-alt-fn","type-super-fn","control","window","drag","blank"};
    for(unsigned i=0;i<10;++i) {
        OperationalHudView view;
        if(i==1) view.input.fn=true;
        if(i==2) view.input.uppercase=true;
        if(i==3) view.input.pending=1;
        if(i==4) {view.input.held=2;view.input.fn=true;}
        if(i==5) {view.input.pending=8;view.input.fn=true;}
        if(i>=6) view.input.mode=RemoteMode::Control;
        view.input.window=i==7;view.input.drag=i==8;view.blank=i==9;view.zoomPercent=150;
        const auto image=hudFrame(painter,view,0,6); CHECK(image==hudFrame(painter,view,0,1));
        if(i==0) CHECK(image[4*240+4]==0x2255);
        if(i==2) CHECK(image[240+195]==0x037F); // Source AaFace RGB3320x0F.
        if(i==6) { CHECK(image[4*240+4]==0x036A);CHECK(image[20*240+134]==0xFFFF); }
        if(i==7 || i==8) CHECK(image[4*240+4]==0x6A4A);
        status.input=view.input;
        const auto footer=statusFrame(painter,status,6);
        saveHud(output/(std::string("hud-operational-")+names[i]+".ppm"),image,&footer);
    }
    std::array<std::uint16_t,1442> guard;guard.fill(0xA5A5);
    OperationalHudView body;
    CHECK(!painter.renderHud(body,0,113,1,guard.data()+1,1440));
    CHECK(!painter.renderHud(body,0,112,2,guard.data()+1,1440));
    CHECK(!painter.renderHudStatus(status,112,1,guard.data()+1,1440));
    CHECK(!painter.renderHudStatus(status,134,2,guard.data()+1,1440));
    CHECK(!painter.renderHudStatus(status,113,6,guard.data()+1,1439));
    status.batteryPercent=101;CHECK(!painter.renderHudStatus(status,113,6,guard.data()+1,1440));
    CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xA5A5;}));
    CHECK(painter.renderHud(body,0,112,1,guard.data()+1,1440));
    CHECK(guard.front()==0xA5A5 && guard.back()==0xA5A5);
    {
        std::array<std::uint16_t,1440> strip{};bool changed=true;
        HudStatusView old;auto next=old;
        for(unsigned top=113;top<135;top+=6) {
            CHECK(painter.renderHudStatusDifference(old,next,top,std::min(6u,135-top),strip.data(),strip.size(),changed));
            CHECK(!changed);
        }
        next.input.fn=true;
        CHECK(painter.renderHudStatusDifference(old,next,113,6,strip.data(),strip.size(),changed));CHECK(changed);
        next=old;next.input.held=1;CHECK(hudStatusIdentity(old)==hudStatusIdentity(next));
        next.input.held=4;CHECK(hudStatusIdentity(old)!=hudStatusIdentity(next));
    }
    std::puts("Operational HUD: 10 source Type/Control/window/drag/blank states and disjoint status/guard/seam checks passed.");
}
