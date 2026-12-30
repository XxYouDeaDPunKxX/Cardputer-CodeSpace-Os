static void checkDeviceRecovery(LocalRasterizer& painter,const std::filesystem::path& output) {
    struct DamagedPort : BlobPort {
        BlobResult read(std::uint8_t* out,std::size_t,std::size_t& size) override {out[0]=1;size=1;return BlobResult::Ok;}
        BlobResult write(const std::uint8_t*,std::size_t) override {CHECK(false);return BlobResult::WriteFailed;}
        BlobResult commit() override {CHECK(false);return BlobResult::CommitFailed;}
    } port;
    DeviceSettingsStore store(port);M5Canvas measure;measure.setFont(&fonts::Font4);
    for(unsigned hud:{1u,10u})for(unsigned tft:{1u,10u})for(unsigned quality:{0u,1u,2u})for(unsigned fps:{0u,1u,2u,3u,4u}) {
        DeviceSettings applied{std::uint8_t(hud),std::uint8_t(tft),std::uint8_t(quality),std::uint8_t(fps)};
        DeviceRecovery owner(store,applied);CHECK(owner.save()==BlobResult::Corrupt);auto view=owner.view();
        measure.setTextSize(.65f);CHECK(measure.textWidth(view.title)<=194);
        for(const auto& line:view.lines)CHECK(measure.textWidth(line)<=194);
        const auto large=frame(painter,view,6);CHECK(large==frame(painter,view,1));
        if(hud==10 && tft==10 && quality==1 && fps==4)savePpm(output/"device-recovery.ppm",large);
        view.inSession=true;const auto small=hudFrame(painter,view,0,6);CHECK(small==hudFrame(painter,view,0,1));
        if(hud==10 && tft==10 && quality==1 && fps==4)saveHud(output/"hud-device-recovery.ppm",small);
    }
    DeviceSettings applied;DeviceRecovery owner(store,applied);CHECK(owner.save()==BlobResult::Corrupt);auto view=owner.view();
    std::array<std::uint8_t,3840> wire;wire.fill(0xA5);view.inSession=true;CHECK(!painter.render(view,0,6,wire.data(),wire.size()));
    CHECK(std::all_of(wire.begin(),wire.end(),[](auto n){return n==0xA5;}));
    std::array<std::uint16_t,1440> pixels;pixels.fill(0xA5A5);view.inSession=false;CHECK(!painter.renderHud(view,0,0,6,pixels.data(),pixels.size()));
    view.inSession=true;view.candidate.hudBrightness=0;CHECK(!painter.renderHud(view,0,0,6,pixels.data(),pixels.size()));
    view=owner.view(true);std::memset(view.lines[2],'x',sizeof view.lines[2]);CHECK(!painter.renderHud(view,0,0,6,pixels.data(),pixels.size()));
    CHECK(std::all_of(pixels.begin(),pixels.end(),[](auto n){return n==0xA5A5;}));
    std::puts("PASS device preference recovery: all60 source boundary candidates, actual fonts, TFT/HUD phase/value/string/strip guards");
}
