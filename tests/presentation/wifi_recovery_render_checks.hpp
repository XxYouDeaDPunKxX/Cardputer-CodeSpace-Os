static void checkWifiRecovery(LocalRasterizer& painter,const std::filesystem::path& output) {
    NoSetupIo port;WifiSettingsStore store(port);WifiProfiles saved;WifiSetup setup(store,saved);setup.observeArchive(BlobResult::Corrupt);
    CHECK(setup.open());const WifiScanEntry entry[]={{"selected-network",-40,false}};
    CHECK(setup.scanned(setup.scanRequest(),entry,1,1,true));LocalKeys keys;
    const auto press=[&](Key key){setup.accept(keys.accept({0,key,KeyEdge::Down}));setup.accept(keys.accept({0,key,KeyEdge::Up}));};
    press(Key::Enter);press(Key::A);press(Key::Enter);auto view=wifiSetupView(setup);
    CHECK(view.page==WifiSetupPage::ConfirmRecovery && std::strcmp(wifiText(view.title),"Replace Wi-Fi archive?")==0);
    CHECK(std::strcmp(view.label,"selected-network")==0 && !view.value[0] && !view.secret);
    const auto large=frame(painter,view,6);CHECK(large==frame(painter,view,1));
    bool scopeInk=false;for(unsigned y=60;y<82;++y)for(unsigned x=8;x<304;++x)scopeInk|=large[(y*320+x)*2]||large[(y*320+x)*2+1];CHECK(scopeInk);
    savePpm(output/"wifi-recovery.ppm",large);
    view.inSession=true;const auto small=hudFrame(painter,view,0,6);CHECK(small==hudFrame(painter,view,0,1));
    CHECK(small==hudFrame(painter,view,3000,6));saveHud(output/"hud-wifi-recovery.ppm",small);
    bool keptInk=false;for(unsigned y=74;y<87;++y)for(unsigned x=38;x<230;++x)keptInk|=small[y*240+x]!=0;CHECK(keptInk);
    M5Canvas measure;measure.setFont(&fonts::Font4);measure.setTextSize(.65f);CHECK(measure.textWidth(wifiText(view.title))<=194);
    std::fill(std::begin(view.label),std::end(view.label)-1,'W');CHECK(hudFrame(painter,view,0,6)!=hudFrame(painter,view,3000,6));
    std::array<std::uint8_t,3840> wire;CHECK(!painter.render(view,0,6,wire.data(),wire.size()));
    std::puts("PASS Wi-Fi recovery real TFT/HUD fonts, complete scope, selected-name scrolling, no password, phase and strip seams");
}
