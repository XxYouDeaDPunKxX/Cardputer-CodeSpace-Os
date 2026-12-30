static void menuPress(LocalNavigation& nav,const MenuContext& context,Key key) {
    LocalKeys keys; nav.accept(keys.accept({0,key,KeyEdge::Down}),nav.snapshot(context),context);
}
static MenuView menuScenario(unsigned index) {
    LocalNavigation nav; MenuContext context{17,index==1 || index==2,true,true};
    nav.open(index==1 || index==2);
    if(index==2) context.captureWanted=true;
    if(index==3) {
        context.inSession=false; menuPress(nav,context,Key::Tab); menuPress(nav,context,Key::Tab);
        menuPress(nav,context,Key::Enter); menuPress(nav,context,Key::Tab);
    }
    if(index==4) {
        menuPress(nav,context,Key::Tab); menuPress(nav,context,Key::Enter);
        for(unsigned i=1;i<nav.count();++i) menuPress(nav,context,Key::Tab);
    }
    if(index==5) {
        for(unsigned i=0;i<3;++i) menuPress(nav,context,Key::Tab);
        menuPress(nav,context,Key::Enter); menuPress(nav,context,Key::Tab); menuPress(nav,context,Key::Tab);
        menuPress(nav,context,Key::Enter);
    }
    return menuView(nav,context);
}
static void checkMenus(LocalRasterizer& painter,const std::filesystem::path& output) {
    M5Canvas measure; measure.setFont(&fonts::Font4);
    const char* names[]{"menu-tools","menu-quick","menu-microphone-requested","menu-audio-offline","menu-scrolled","menu-stop-confirmation"};
    for(unsigned i=0;i<6;++i) {
        const auto view=menuScenario(i);
        if (view.identity.context.inSession) {
            std::array<std::uint8_t,3840> guarded; guarded.fill(0xA5);
            CHECK(!painter.render(view,0,6,guarded.data(),guarded.size()));
            CHECK(std::all_of(guarded.begin(),guarded.end(),[](auto b){return b==0xA5;}));
            continue;
        }
        measure.setTextSize(.85f); CHECK(measure.textWidth(view.title)<=220);
        measure.setTextSize(.50f); CHECK(measure.textWidth(view.notice)<=304);
        CHECK(measure.textWidth(view.help)<=272);
        for(unsigned row=0;row<view.rowCount;++row) {
            measure.setTextSize(.80f);
            CHECK(measure.textWidth(view.rows[row].label)<=(view.rows[row].detail[0]?208:292));
        }
        const auto pixels=frame(painter,view,6); CHECK(pixels==frame(painter,view,1));
        const auto color=[&](unsigned x,unsigned y){const auto at=(y*320+x)*2;return unsigned(pixels[at])<<8|pixels[at+1];};
        CHECK(color(276,3)!=0); // Actual source Esc face, not just a hit rectangle.
        if(view.identity.page==MenuPage::Confirm)CHECK(color(180,180)!=0 && color(20,180)!=0);
        else CHECK(color(20,225)!=0 && color(52,220)!=0);
        CHECK(std::any_of(pixels.begin(),pixels.end(),[](auto b){return b!=0;}));
        savePpm(output/(std::string(names[i])+".ppm"),pixels);
    }
    std::array<std::uint8_t,3842> guarded; guarded.fill(0xA5); auto malformed=menuScenario(0);
    malformed.rowCount=5;
    CHECK(!painter.render(malformed,0,6,guarded.data()+1,3840));
    malformed=menuScenario(0); std::fill(std::begin(malformed.title),std::end(malformed.title),'x');
    CHECK(!painter.render(malformed,0,6,guarded.data()+1,3840));
    CHECK(std::all_of(guarded.begin(),guarded.end(),[](auto b){return b==0xA5;}));
    CHECK(painter.render(menuScenario(0),0,6,guarded.data()+1,3840));
    CHECK(guarded.front()==0xA5 && guarded.back()==0xA5);
    std::puts("Pre-session TFT menu raster: 4 states passed; 2 session menus rejected without writes.");
}
