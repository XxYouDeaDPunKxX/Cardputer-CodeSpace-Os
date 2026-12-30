template<class View> static std::vector<std::uint16_t> hudFrame(LocalRasterizer& painter,const View& view,
                                         std::uint32_t elapsed,unsigned rows) {
    std::vector<std::uint16_t> out(240*113);
    for(unsigned y=0;y<113;y+=rows)
        CHECK(painter.renderHud(view,elapsed,y,std::min(rows,113-y),out.data()+240*y,out.size()-240*y));
    return out;
}
static void saveHud(const std::filesystem::path&,const std::vector<std::uint16_t>&,const std::vector<std::uint16_t>* status=nullptr);
static void checkHudSetup(LocalRasterizer& painter,const std::filesystem::path& output) {
    const char* names[]{"scan","networks","name","password","password-after-tab","forget-confirm"};
    for(unsigned i=0;i<6;++i) {
        auto view=setupScenario(i); view.inSession=true;
        const auto pixels=hudFrame(painter,view,0,6);
        CHECK(pixels==hudFrame(painter,view,0,1));
        saveHud(output/(std::string("hud-setup-")+names[i]+".ppm"),pixels);
        std::array<std::uint8_t,3840> tft; tft.fill(0xA5);
        CHECK(!painter.render(view,0,6,tft.data(),tft.size()));
        CHECK(std::all_of(tft.begin(),tft.end(),[](auto b){return b==0xA5;}));
    }
    auto password=setupScenario(3); password.inSession=true; const auto original=hudFrame(painter,password,0,6);
    auto failedSave=setupScenario(1);failedSave.inSession=true;failedSave.page=WifiSetupPage::Forget;
    failedSave.title=WifiText::Forget;const auto beforeFailure=hudFrame(painter,failedSave,0,6);
    failedSave.notice=WifiText::SaveFailed;const auto afterFailure=hudFrame(painter,failedSave,0,6);
    CHECK(afterFailure!=beforeFailure && afterFailure==hudFrame(painter,failedSave,0,1));
    saveHud(output/"hud-network-save-failed.ppm",afterFailure);
    CHECK(std::strcmp(password.value,"secret12")==0 && password.secret && password.revealed);
    auto afterTab=setupScenario(4); afterTab.inSession=true;
    CHECK(hudFrame(painter,afterTab,0,6)==original);
    std::strcpy(password.value,"changed!"); CHECK(hudFrame(painter,password,0,6)!=original);
    std::array<std::uint16_t,1442> guard; guard.fill(0xA5A5);
    auto malformed=setupScenario(3); malformed.inSession=true; std::memset(malformed.value,'x',sizeof malformed.value);
    CHECK(!painter.renderHud(malformed,0,0,6,guard.data()+1,1440));
    malformed=setupScenario(1); malformed.inSession=true; malformed.rowCount=5;
    CHECK(!painter.renderHud(malformed,0,0,6,guard.data()+1,1440));
    CHECK(!painter.renderHud(setupScenario(1),0,0,6,guard.data()+1,1440));
    CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xA5A5;}));
    std::puts("Session setup HUD: 6 states, plaintext editing, Tab invariance, phase gates, guards and strip seams passed.");
}
static void checkHudNetworkConfirmation(LocalRasterizer& painter,const std::filesystem::path& output) {
    WifiSetupView view; view.inSession=true; view.page=WifiSetupPage::CandidateReady;
    view.title=WifiText::ConfirmChange; view.help=WifiText::ChangeHelp; view.confirmCandidate=true;
    view.candidateRequest=42; std::strcpy(view.label,"next-network");
    const auto pixels=hudFrame(painter,view,0,6); CHECK(pixels==hudFrame(painter,view,0,1));
    saveHud(output/"hud-network-change-confirm.ppm",pixels);
    auto prepared=view; prepared.confirmCandidate=false; prepared.candidateRequest=0;
    CHECK(hudFrame(painter,prepared,0,6)!=pixels);
    std::array<std::uint16_t,1440> guard; guard.fill(0xA5A5);
    auto malformed=view; malformed.candidateRequest=0;
    CHECK(!painter.renderHud(malformed,0,0,6,guard.data(),guard.size()));
    CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xA5A5;}));
    std::puts("Network change HUD: typed deferred confirmation, strip seams and invalid-request rejection passed.");
}
static void saveHud(const std::filesystem::path& path,const std::vector<std::uint16_t>& image,const std::vector<std::uint16_t>* status) {
    CHECK(image.size()==240*113); std::ofstream out(path,std::ios::binary);
    CHECK(!status || status->size()==240*22);
    out<<"P6\n240 135\n255\n";
    for(unsigned y=0;y<135;++y) for(unsigned x=0;x<240;++x) {
        // Menu-only previews have no fabricated status; operational ones use
        // a separately rendered, explicitly supplied status snapshot.
        const unsigned p=y<113?image[y*240+x]:status?(*status)[(y-113)*240+x]:0;
        const char rgb[]{static_cast<char>(((p>>11)&31)*255/31),
                         static_cast<char>(((p>>5)&63)*255/63),static_cast<char>((p&31)*255/31)};
        out.write(rgb,3);
    }
    CHECK(out.good());
}
static void checkHud(LocalRasterizer& painter,const std::filesystem::path& output) {
    LocalNavigation nav; MenuContext context{7,true,false,true}; nav.open(true);
    auto view=menuView(nav,context);
    const auto initial=hudFrame(painter,view,0,6);
    CHECK(initial==hudFrame(painter,view,0,1));
    CHECK(initial[2*240+29]==0x6FF5); // source selection bar RGB3320x7e -> numericRGB565
    CHECK(initial[25*240+29]==0); // only selected row receives a bar
    CHECK(initial[4*240+3]==0x4A55); // source tools rail fill0x4a
    CHECK(std::any_of(initial.begin(),initial.end(),[](auto p){return p!=0;}));
    saveHud(output/"hud-session-controls.ppm",initial);
    // The original selected text scrolls; other rows, rail and footer stay put.
    std::strcpy(view.rows[0].label,"12345678901234567890123456789012");
    view.rows[0].detail[0]=0;
    const auto atStart=hudFrame(painter,view,0,6);
    const auto waiting=hudFrame(painter,view,1800,6); CHECK(atStart==waiting);
    const auto scrolling=hudFrame(painter,view,2800,6); CHECK(scrolling!=atStart);
    CHECK(scrolling==hudFrame(painter,view,2800,1));
    for(unsigned y=0;y<113;++y) for(unsigned x=0;x<240;++x)
        if(x<38 || x>=232 || y<2 || y>=23) CHECK(atStart[y*240+x]==scrolling[y*240+x]);
    saveHud(output/"hud-long-row-scrolling.ppm",scrolling);
    for(unsigned i=0;i<4;++i) menuPress(nav,context,Key::Tab);
    auto scrolled=menuView(nav,context);
    CHECK(scrolled.rows[3].selected && scrolled.position==4);
    saveHud(output/"hud-last-command.ppm",hudFrame(painter,scrolled,0,6));
    menuPress(nav,context,Key::Enter); const auto confirmation=menuView(nav,context);
    CHECK(confirmation.identity.page==MenuPage::Confirm);
    const auto confirmed=hudFrame(painter,confirmation,0,6);
    CHECK(confirmed==hudFrame(painter,confirmation,0,1));
    saveHud(output/"hud-disconnect-confirmation.ppm",confirmed);
    auto translated=confirmation; std::strcpy(translated.title,"Stop label changed");
    CHECK(hudFrame(painter,translated,0,6)==confirmed); // display copy never chooses an action
    // Invalid input cannot alter caller memory, including the status tail.
    std::array<std::uint16_t,240*7+2> guard; guard.fill(0xA5A5);
    for(auto invalid:{0u,7u}) CHECK(!painter.renderHud(view,0,0,invalid,guard.data()+1,guard.size()-2));
    CHECK(!painter.renderHud(view,0,113,1,guard.data()+1,guard.size()-2));
    CHECK(!painter.renderHud(view,0,112,2,guard.data()+1,guard.size()-2));
    CHECK(!painter.renderHud(view,0,0,6,guard.data()+1,1439));
    CHECK(!painter.renderHud(view,0,0,6,nullptr,1440));
    auto bad=view; bad.identity.context.inSession=false;
    CHECK(!painter.renderHud(bad,0,0,6,guard.data()+1,guard.size()-2));
    bad=view; bad.rowCount=5; CHECK(!painter.renderHud(bad,0,0,6,guard.data()+1,guard.size()-2));
    bad=view; std::fill(std::begin(bad.rows[0].label),std::end(bad.rows[0].label),'x');
    CHECK(!painter.renderHud(bad,0,0,6,guard.data()+1,guard.size()-2));
    CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xA5A5;}));
    CHECK(painter.renderHud(view,0,112,1,guard.data()+1,guard.size()-2));
    CHECK(guard.front()==0xA5A5);
    CHECK(std::all_of(guard.begin()+241,guard.end(),[](auto p){return p==0xA5A5;}));
    // Same single canvas remains usable for pre-session TFT after HUD work.
    CHECK(frame(painter,scenario(4),6)==frame(painter,scenario(4),1));
    std::puts("Session HUD: 4 source-layout states, scroll, guards, nativeRGB565 and strip-seam checks passed.");
}
