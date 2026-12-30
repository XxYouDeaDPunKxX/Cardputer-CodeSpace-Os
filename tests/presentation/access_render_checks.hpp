static AccessView accessScenario(unsigned index,bool inSession) {
    NoSetupIo port; AccessSettingsStore store(port); AccessSettings settings; AccessSetup setup(store,settings);
    CHECK(setup.open(index==4?AccessGroup::Github:AccessGroup::Desktop,"sample-8089.app.github.dev"));
    if(index!=4) {
        for(const char* p="sample-code";*p;++p) {
            LocalKey key{}; key.event={0,Key::A,KeyEdge::Down}; key.text=*p; setup.accept(key,setup.view().identity);
        }
    }
    LocalKey key{}; key.event={0,Key::Tab,KeyEdge::Down};
    if(index==2) setup.accept(key,setup.view().identity);
    key.event.key=Key::Enter;
    if(index==3 || index==4) setup.accept(key,setup.view().identity);
    return setup.view(inSession);
}
static AccessView recoveryAccessScenario(AccessGroup group) {
    struct CorruptPort : BlobPort {
        BlobResult read(std::uint8_t*,std::size_t,std::size_t& size) override {size=0;return BlobResult::Corrupt;}
        BlobResult write(const std::uint8_t*,std::size_t) override {CHECK(false);return BlobResult::WriteFailed;}
        BlobResult commit() override {CHECK(false);return BlobResult::CommitFailed;}
    } port;
    AccessSettings settings;AccessSettingsStore store(port);AccessSetup setup(store,settings);
    CHECK(setup.open(group,"sample-8089.app.github.dev"));
    const auto type=[&](const char* text){for(;*text;++text){LocalKey key;key.event={0,Key::A,KeyEdge::Down};key.text=*text;setup.accept(key,setup.view().identity);}};
    const auto enter=[&]{setup.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},setup.view().identity);};
    type(group==AccessGroup::Github?"sample":"sample-value");enter();
    if(group!=AccessGroup::Desktop){type("sample-secret");enter();}
    enter();CHECK(setup.view().recovery);return setup.view();
}
static void checkAccess(LocalRasterizer& painter,const std::filesystem::path& output) {
    const char* names[]{"edit","hidden","visible","confirm","required"};
    for(unsigned i=1;i<5;++i) {
        auto view=accessScenario(i,false);
        const auto pixels=frame(painter,view,6); CHECK(pixels==frame(painter,view,1));
        CHECK(std::any_of(pixels.begin(),pixels.end(),[](auto p){return p!=0;}));
        savePpm(output/(std::string("access-")+names[i]+".ppm"),pixels);
        view.inSession=true; const auto hud=hudFrame(painter,view,0,6);
        CHECK(hud==hudFrame(painter,view,0,1)); saveHud(output/(std::string("hud-access-")+names[i]+".ppm"),hud);
        std::array<std::uint8_t,3840> wire; wire.fill(0xA5);
        CHECK(!painter.render(view,0,6,wire.data(),wire.size()));
        CHECK(std::all_of(wire.begin(),wire.end(),[](auto p){return p==0xA5;}));
    }
    const auto hidden=accessScenario(1,false), visible=accessScenario(2,false);
    CHECK(std::strcmp(hidden.value,"sample-code")==0 && std::strcmp(visible.value,"sample-code")==0);
    CHECK(frame(painter,hidden,6)==frame(painter,visible,6));
    auto toggled=hidden; toggled.revealed=true; CHECK(frame(painter,toggled,6)==frame(painter,hidden,6));
    const auto required=accessScenario(4,false); CHECK(required.title[0] && required.label[0]);
    std::array<std::uint16_t,1442> guard; guard.fill(0xA5A5);
    auto malformed=accessScenario(1,true); std::memset(malformed.value,'x',sizeof malformed.value);
    CHECK(!painter.renderHud(malformed,0,0,6,guard.data()+1,1440));
    CHECK(!painter.renderHud(hidden,0,0,6,guard.data()+1,1440));
    CHECK(!painter.renderHud(accessScenario(1,true),0,112,2,guard.data()+1,1440));
    CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xA5A5;}));
    M5Canvas measure;measure.setFont(&fonts::Font4);
    for(auto group:{AccessGroup::Github,AccessGroup::Service,AccessGroup::Desktop}) {
        auto view=recoveryAccessScenario(group);measure.setTextSize(.85f);CHECK(measure.textWidth(view.title)<=304);
        for(const auto& line:view.recoveryLines){measure.setTextSize(.65f);CHECK(measure.textWidth(line)<=194);}
        const auto image=frame(painter,view,6);CHECK(image==frame(painter,view,1));
        auto ordinary=view;ordinary.recovery=false;
        CHECK(image!=frame(painter,ordinary,6));
        if(group==AccessGroup::Desktop)savePpm(output/"access-recovery.ppm",image);
        view.inSession=true;const auto small=hudFrame(painter,view,0,6);CHECK(small==hudFrame(painter,view,0,1));
        CHECK(small==hudFrame(painter,view,3000,6)); // Recovery scope must fit at once, without waiting for title scrolling.
        measure.setTextSize(.65f);CHECK(measure.textWidth(view.title)<=194);
        ordinary=view;std::strcpy(ordinary.recoveryLines[2]," ");
        CHECK(small!=hudFrame(painter,ordinary,0,6)); // Final consent-scope line is actually drawn.
        if(group==AccessGroup::Desktop)saveHud(output/"hud-access-recovery.ppm",small);
        std::memset(view.recoveryLines[2],'x',sizeof view.recoveryLines[2]);
        CHECK(!painter.renderHud(view,0,0,6,guard.data()+1,1440));
    }
    std::puts("Access raster: 4 TFT + 4 HUD states, plaintext values, result, phase gates and strip seams passed.");
}
