// Uses the same renderer/frame exporter declared by the host presentation test.
#include <cstring>

struct NoSetupIo : BlobPort {
    BlobResult read(std::uint8_t*,std::size_t,std::size_t& size) override { size=0; return BlobResult::Missing; }
    BlobResult write(const std::uint8_t*,std::size_t) override { CHECK(false); return BlobResult::Io; }
    BlobResult commit() override { CHECK(false); return BlobResult::Io; }
};
static WifiSetupView setupScenario(unsigned index) {
    NoSetupIo port; WifiSettingsStore store(port); WifiProfiles saved;
    WifiProfile entry{}; std::strcpy(entry.ssid,"saved-office"); std::strcpy(entry.password,"sample-pass");
    CHECK(saved.remember(entry));
    WifiSetup setup(store,saved); LocalKeys keys;
    const auto tap=[&](Key key) {
        setup.accept(keys.accept({0,key,KeyEdge::Down})); setup.accept(keys.accept({0,key,KeyEdge::Up}));
    };
    CHECK(setup.open());
    if(index==0) return wifiSetupView(setup);
    const WifiScanEntry scan[]={{"sample-network",-42,false},{"public-network",-65,true}};
    CHECK(setup.scanned(setup.scanRequest(),scan,2,20,true));
    if(index==1) return wifiSetupView(setup);
    if(index==5) {
        for(unsigned i=0;i<setup.count()+1;++i) tap(Key::Tab);
        tap(Key::Enter); tap(Key::Enter); return wifiSetupView(setup);
    }
    for(unsigned i=0;i<setup.count();++i) tap(Key::Tab);
    tap(Key::Enter); tap(Key::A); tap(Key::Digit1);
    if(index==2) return wifiSetupView(setup);
    tap(Key::Enter);
    for(auto key:{Key::S,Key::E,Key::C,Key::R,Key::E,Key::T,Key::Digit1,Key::Digit2}) tap(key);
    if(index==4) tap(Key::Tab);
    return wifiSetupView(setup);
}
static void checkSetup(LocalRasterizer& painter,const std::filesystem::path& output) {
    std::array<std::uint8_t,Width*6*2+2> guarded; guarded.fill(0xA5);
    auto invalid=setupScenario(1); invalid.rowCount=5;
    CHECK(!painter.render(invalid,0,6,guarded.data()+1,guarded.size()-2));
    invalid=setupScenario(3); std::fill(std::begin(invalid.value),std::end(invalid.value),'x');
    CHECK(!painter.render(invalid,0,6,guarded.data()+1,guarded.size()-2));
    invalid=setupScenario(1); std::fill(std::begin(invalid.rows[0].label),std::end(invalid.rows[0].label),'x');
    CHECK(!painter.render(invalid,0,6,guarded.data()+1,guarded.size()-2));
    CHECK(std::all_of(guarded.begin(),guarded.end(),[](auto byte){return byte==0xA5;}));
    CHECK(painter.render(setupScenario(1),43,6,guarded.data()+1,guarded.size()-2));
    CHECK(guarded.front()==0xA5 && guarded.back()==0xA5);
    M5Canvas measure; measure.setFont(&fonts::Font4); measure.setTextSize(.85f);
    for(auto text:{WifiText::Networks,WifiText::Name,WifiText::Password,WifiText::Forget,WifiText::ConfirmForget})
        CHECK(measure.textWidth(wifiText(text))<=304);
    measure.setTextSize(.50f);
    for(auto text:{WifiText::ListHelp,WifiText::SecretHelp,WifiText::ScanFailed,WifiText::Limited})
        CHECK(measure.textWidth(wifiText(text))<=304);
    const char* names[]{"scan","networks","name","password","password-after-tab","forget-confirm"};
    const auto homeBefore=frame(painter,scenario(4),6);
    for(unsigned i=0;i<6;++i) {
        const auto view=setupScenario(i);
        const auto rendered=frame(painter,view,6);
        CHECK(rendered==frame(painter,view,1));
        CHECK(std::any_of(rendered.begin(),rendered.end(),[](auto byte){return byte!=0;}));
        savePpm(output/(std::string("setup-")+names[i]+".ppm"),rendered);
    }
    CHECK(frame(painter,scenario(4),6)==homeBefore); // same canvas reused across pages
    CHECK(std::strcmp(setupScenario(3).value,"secret12")==0);
    CHECK(frame(painter,setupScenario(3),6)==frame(painter,setupScenario(4),6));
    auto longValue=setupScenario(4); std::fill(std::begin(longValue.value),std::end(longValue.value)-1,'W');
    CHECK(frame(painter,longValue,6)==frame(painter,longValue,1));
    std::puts("Setup raster: 6 real-M5GFX states, plaintext editing, Tab invariance, guards, text fit and strip seams passed.");
}
