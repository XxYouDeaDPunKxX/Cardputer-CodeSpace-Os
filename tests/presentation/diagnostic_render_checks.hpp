#include "csos/diagnostic_document.hpp"
static void checkDiagnostics(LocalRasterizer& painter,const std::filesystem::path& output) {
    for(bool small:{false,true})for(unsigned type=0;type<4;++type) {
        DiagnosticDocument doc(LocalRasterizer::guideTextWidth);DiagnosticFacts facts;
        facts.home.online=true;facts.device.available=facts.device.detailedAvailable=facts.device.chipTemperatureValid=true;
        facts.device.cpuPercent=100;facts.device.freeInternalBytes=190000;facts.device.minimumInternalBytes=100000;
        facts.device.largestInternalBytes=120000;facts.device.chipCelsius=80;facts.device.detailedUs=1234000000;
        facts.batteryPercent=100;facts.rssi=-100;facts.channel=14;facts.address=0xffffffff;
        facts.videoSample=true;facts.fps=30;facts.receivedKiBs=512;facts.calibrationValid=true;
        DiagnosticLog log;CHECK(log.fault(DiagnosticArea::Storage,DiagnosticFault::StorageVerify,-2147483647,4294967295u));
        CHECK(log.session(DiagnosticExit::ReceiveTask,4294967295u));doc.update(facts,log.snapshot());
        CHECK(doc.open(static_cast<DiagnosticDocumentKind>(type),small));const auto pages=doc.view().pages;
        for(unsigned n=0;n<pages;++n) {
            const auto view=doc.view();M5Canvas measure;measure.setFont(&fonts::Font4);measure.setTextSize(small?.8f:.9f);
            CHECK(measure.textWidth(view.title)<=(small?194:220));
            for(unsigned row=0;row<view.rows;++row)CHECK(measure.textWidth(view.lines[row])<=(small?194:268));
            if(small) {
                const auto pixels=hudFrame(painter,view,0,6);CHECK(pixels==hudFrame(painter,view,0,1));
                if(type==0 && n==1)saveHud(output/"hud-diagnostics.ppm",pixels);
                std::array<std::uint8_t,3840> guard;guard.fill(0xa5);CHECK(!painter.render(view,0,6,guard.data(),guard.size()));
                CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xa5;}));
            }else {
                const auto pixels=frame(painter,view,6);CHECK(pixels==frame(painter,view,1));
                if(type==0 && n==1)savePpm(output/"tft-diagnostics.ppm",pixels);
                std::array<std::uint16_t,1440> guard;guard.fill(0xa5a5);CHECK(!painter.renderHud(view,0,0,6,guard.data(),guard.size()));
                CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xa5a5;}));
            }
            doc.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},view);
        }
        auto invalid=doc.view();invalid.rows=5;std::array<std::uint8_t,3840> guard;guard.fill(0xa5);
        CHECK(!painter.render(invalid,0,6,guard.data(),guard.size()));CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xa5;}));
    }
    std::puts("PASS four source diagnostic documents, actual Font4/row budgets, two-screen ownership, strip seams and guards");
}
